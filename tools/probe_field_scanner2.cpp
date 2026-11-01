// The second round of the generic "write-only field" scanner.
//
// The first round (probe_field_scanner.cpp) covered the widgets whose
// value lives in a COMPOSITE native control: Hotkey, DateTimePicker,
// IpAddress, MonthCalendar, Toolbar, Statusbar, Rebar, Pager, Animate,
// RichEdit, Scrollbar, GroupBox, MenuBar and Image.
//
// The widgets the first round could NOT cover are the ones whose native
// control is an ordinary BUTTON / EDIT / STATIC / COMBOBOX / LISTBOX /
// LISTVIEW / TREEVIEW / TAB / TRACKBAR / PROGRESS.
//
// This round covers them with the SAME method — snapshot, change the
// field, sync, snapshot again — but with a snapshot that reads each
// control's own state properly.
//
// What is checked:
//
//   Button       text, primary
//   Checkbox     checked, checkState, triState
//   Radio        checked
//   Edit         text, maxChars, password, readOnly
//   Label        text, align, link, frameEtched
//   ComboBox     items, selectedIndex
//   ListBox      items, selectedIndex
//   ListView     columns, rows, selectedIndex
//   TreeView     nodes, selectedIndex
//   TabControl   tabs, selectedIndex
//   Slider       value, minValue, maxValue, tickFreq
//   Progress     value, minValue, maxValue
//
// A candidate is a field whose assignment produced NO change in the
// native control. Every candidate needs a targeted probe to confirm.
#include "../gui.hpp"
#include <cstdio>
#include <string>
#include <vector>

using namespace gui;

namespace {

int g_candidates = 0;
int g_checked = 0;

void add(std::string& s, const char* tag, LRESULT v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s=%lld|", tag, (long long)v);
    s += buf;
}

// ───────────────────── the native-state snapshot ─────────────────────

// Everything a native control can be asked about, folded into one string.
static std::string Snapshot(HWND h) {
    if (!h) return "<no hwnd>";
    std::string s;
    char buf[128];

    {
        int n = ::GetWindowTextLengthW(h);
        std::wstring t((size_t)(n > 0 ? n : 0) + 1, L'\0');
        ::GetWindowTextW(h, &t[0], n + 1);
        s += "text=" + std::to_string((int)t.size()) + ":";
        for (wchar_t c : t) { if (c) s += (char)c; }
        s += "|";
    }

    std::snprintf(buf, sizeof(buf), "style=%08lx|", (long)::GetWindowLongW(h, GWL_STYLE));
    s += buf;
    std::snprintf(buf, sizeof(buf), "ex=%08lx|", (long)::GetWindowLongW(h, GWL_EXSTYLE));
    s += buf;

    wchar_t cls[64]{};
    ::GetClassNameW(h, cls, 64);
    const bool isCombo    = (wcscmp(cls, L"ComboBox") == 0);
    const bool isListBox  = (wcscmp(cls, L"ListBox") == 0);
    const bool isListView = (wcscmp(cls, WC_LISTVIEWW) == 0);
    const bool isTree     = (wcscmp(cls, WC_TREEVIEWW) == 0);
    const bool isTab      = (wcscmp(cls, WC_TABCONTROLW) == 0);
    const bool isTrack    = (wcscmp(cls, TRACKBAR_CLASSW) == 0);
    const bool isProgress = (wcscmp(cls, PROGRESS_CLASSW) == 0);
    const bool isButton   = (wcscmp(cls, L"Button") == 0);
    const bool isEdit     = (wcscmp(cls, L"Edit") == 0);
    const bool isRichEdit = (wcscmp(cls, L"RichEdit") == 0);

    if (isCombo) {
        add(s, "cbcount", ::SendMessageW(h, CB_GETCOUNT, 0, 0));
        add(s, "cbsel",   ::SendMessageW(h, CB_GETCURSEL, 0, 0));
    }
    if (isListBox) {
        add(s, "lbcount", ::SendMessageW(h, LB_GETCOUNT, 0, 0));
        add(s, "lbsel",   ::SendMessageW(h, LB_GETCURSEL, 0, 0));
    }
    if (isListView) {
        add(s, "lvcnt", ::SendMessageW(h, LVM_GETITEMCOUNT, 0, 0));
        // The selection is a separate piece of state from the row list:
        // LVM_GETNEXTITEM would only find the next SELECTED row, which
        // is -1 when nothing is selected — the same answer as "the
        // selection changed from row 0 to nothing". The COUNT of the
        // selected rows tells the two apart.
        add(s, "lvselcnt", ::SendMessageW(h, LVM_GETSELECTEDCOUNT, 0, 0));
        {
            HWND hdr = (HWND)::SendMessageW(h, LVM_GETHEADER, 0, 0);
            if (hdr) {
                add(s, "lvhc", ::SendMessageW(hdr, HDM_GETITEMCOUNT, 0, 0));
                wchar_t cap[64]{};
                HDITEMW it{};
                it.mask = HDI_TEXT;
                it.cchTextMax = 64;
                it.pszText = cap;
                if (::SendMessageW(hdr, HDM_GETITEMW, 0, (LPARAM)&it) != -1) {
                    s += "lvh0=";
                    for (wchar_t c : cap) { if (c) s += (char)c; }
                    s += "|";
                }
            }
        }
    }
    if (isTree) {
        add(s, "tvcnt", ::SendMessageW(h, TVM_GETCOUNT, 0, 0));
        // The selected item's text.
        {
            HTREEITEM it = (HTREEITEM)::SendMessageW(h, TVM_GETNEXTITEM,
                                                       TVGN_CARET, 0);
            if (it) {
                wchar_t buf2[64]{};
                TVITEMW tvi{};
                tvi.mask = TVIF_TEXT;
                tvi.hItem = it;
                tvi.pszText = buf2;
                tvi.cchTextMax = 64;
                if (::SendMessageW(h, TVM_GETITEMW, 0, (LPARAM)&tvi) != -1) {
                    s += "tvsel=";
                    for (wchar_t c : buf2) { if (c) s += (char)c; }
                    s += "|";
                }
            }
        }
    }
    if (isTab) {
        add(s, "tcnt",    ::SendMessageW(h, TCM_GETITEMCOUNT, 0, 0));
        add(s, "tcursel", ::SendMessageW(h, TCM_GETCURSEL, 0, 0));
    }
    if (isTrack) {
        add(s, "tbpos", ::SendMessageW(h, TBM_GETPOS, 0, 0));
        add(s, "tbmin", ::SendMessageW(h, TBM_GETRANGEMIN, 0, 0));
        add(s, "tbmax", ::SendMessageW(h, TBM_GETRANGEMAX, 0, 0));
        add(s, "tbtic", ::SendMessageW(h, TBM_GETNUMTICS, 0, 0));
    }
    if (isProgress) {
        add(s, "pbpos", ::SendMessageW(h, PBM_GETPOS, 0, 0));
        // PBM_GETRANGE writes TWO DWORDs through the lParam pointer (the
        // low limit first, then the high limit) and returns the high
        // limit as the message's result. Reading the return value's
        // LOWORD/HIWORD would give the same number twice — the limits
        // have to come from the buffer.
        {
            DWORD rg[2] = { 0, 0 };
            ::SendMessageW(h, PBM_GETRANGE, 0, (LPARAM)rg);
            add(s, "pbmin", (LRESULT)rg[0]);
            add(s, "pbmax", (LRESULT)rg[1]);
        }
    }
    if (isButton) {
        add(s, "bmchk", ::SendMessageW(h, BM_GETCHECK, 0, 0));
    }
    if (isEdit || isRichEdit) {
        add(s, "emlim", ::SendMessageW(h, EM_GETLIMITTEXT, 0, 0));
    }

    // A COMPOSITE widget (IpAddress is four Edit fields) keeps its value
    // in its CHILD windows, so the snapshot has to look at them too.
    {
        std::vector<HWND> kids;
        ::EnumChildWindows(h, [](HWND kid, LPARAM lp) -> BOOL {
            reinterpret_cast<std::vector<HWND>*>(lp)->push_back(kid);
            return TRUE;
        }, (LPARAM)&kids);
        int k = 0;
        for (HWND kid : kids) {
            if (k++ > 8) break;
            int n = ::GetWindowTextLengthW(kid);
            std::wstring t((size_t)(n > 0 ? n : 0) + 1, L'\0');
            ::GetWindowTextW(kid, &t[0], n + 1);
            s += "kid" + std::to_string(k) + "=";
            for (wchar_t c : t) { if (c) s += (char)c; }
            s += "|";
        }
    }
    return s;
}

// ───────────────────── the checks ─────────────────────

#define CHECK_FIELD(OBJ, FIELD, TESTVAL, LABEL)                                 \
    do {                                                                        \
        auto* _o = (OBJ);                                                       \
        if (!_o || !_o->hwnd) { std::printf("  SKIP %-26s : no hwnd\n", (LABEL)); break; } \
        const std::string _before = Snapshot(_o->hwnd);                          \
        _o->FIELD = (TESTVAL);                                                   \
        app.syncAll(*app.windows.back());                                        \
        const std::string _after = Snapshot(_o->hwnd);                           \
        ++g_checked;                                                            \
        if (_before == _after) {                                                \
            std::printf("  CANDIDATE  %-26s : the native control did not change\n",\
                        (LABEL));                                               \
            ++g_candidates;                                                     \
        }                                                                       \
    } while (0)

} // namespace

int main() {
    Application app;

    auto root = std::make_unique<VStack>();

    auto btn_h   = std::make_unique<Button>();
    auto cb_h    = std::make_unique<Checkbox>();
    auto rad_h   = std::make_unique<Radio>();
    auto ed_h    = std::make_unique<Edit>();
    auto lb_h    = std::make_unique<Label>();
    auto cbx_h   = std::make_unique<ComboBox_>();
    auto lbox_h  = std::make_unique<ListBox_>();
    auto lv_h    = std::make_unique<ListView_>();
    auto tv_h    = std::make_unique<TreeView_>();
    auto tab_h   = std::make_unique<TabControl_>();
    auto sl_h    = std::make_unique<Slider>();
    auto pg_h    = std::make_unique<Progress>();
    auto re_h    = std::make_unique<RichEdit_>();

    auto* btn = btn_h.get();
    auto* cb  = cb_h.get();
    auto* rad = rad_h.get();
    auto* ed  = ed_h.get();
    auto* lb  = lb_h.get();
    auto* cbx = cbx_h.get();
    auto* lbox = lbox_h.get();
    auto* lv  = lv_h.get();
    auto* tv  = tv_h.get();
    auto* tab = tab_h.get();
    auto* sl  = sl_h.get();
    auto* pg  = pg_h.get();
    auto* re  = re_h.get();

    root->Add(std::move(btn_h));
    root->Add(std::move(cb_h));
    root->Add(std::move(rad_h));
    root->Add(std::move(ed_h));
    root->Add(std::move(lb_h));
    root->Add(std::move(cbx_h));
    root->Add(std::move(lbox_h));
    root->Add(std::move(lv_h));
    root->Add(std::move(tv_h));
    root->Add(std::move(tab_h));
    root->Add(std::move(sl_h));
    root->Add(std::move(pg_h));
    root->Add(std::move(re_h));

    Window w;
    w.title = L"field scan 2";
    w.size  = { 800, 1000 };
    w.content = std::move(root);
    w.show(app);

    {
        std::printf("Button\n");
        CHECK_FIELD(btn, text, L"clicked", "text");
        CHECK_FIELD(btn, primary, true, "primary");
    }
    {
        std::printf("Checkbox\n");
        CHECK_FIELD(cb, checked, true, "checked");
        CHECK_FIELD(cb, checkState, 2, "checkState");
        CHECK_FIELD(cb, triState, true, "triState");
    }
    {
        std::printf("Radio\n");
        CHECK_FIELD(rad, checked, true, "checked");
    }
    {
        std::printf("Edit\n");
        CHECK_FIELD(ed, text, L"hello", "text");
        CHECK_FIELD(ed, maxChars, 5, "maxChars");
        CHECK_FIELD(ed, password, true, "password");
        CHECK_FIELD(ed, readOnly, true, "readOnly");
    }
    {
        std::printf("Label\n");
        CHECK_FIELD(lb, text, L"hello", "text");
        CHECK_FIELD(lb, align, Align::Center, "align");
        CHECK_FIELD(lb, link, true, "link");
        CHECK_FIELD(lb, frameEtched, true, "frameEtched");
    }
    {
        std::printf("ComboBox\n");
        // The items have to be there BEFORE the selection can mean
        // anything: an index of 0 in an EMPTY combo box is invalid, and
        // the control silently ignores it — which looks exactly like a
        // write-only field.
        {
            ++g_checked;
            const std::string before = Snapshot(cbx->hwnd);
            cbx->items.push_back(L"Apple");
            app.syncAll(*app.windows.back());
            if (before == Snapshot(cbx->hwnd)) {
                std::printf("  CANDIDATE  %-26s : the native control did not change\n", "items");
                ++g_candidates;
            }
        }
        CHECK_FIELD(cbx, selectedIndex, 0, "selectedIndex");
    }
    {
        std::printf("ListBox\n");
        {
            ++g_checked;
            const std::string before = Snapshot(lbox->hwnd);
            lbox->items.push_back(L"Apple");
            app.syncAll(*app.windows.back());
            if (before == Snapshot(lbox->hwnd)) {
                std::printf("  CANDIDATE  %-26s : the native control did not change\n", "items");
                ++g_candidates;
            }
        }
        CHECK_FIELD(lbox, selectedIndex, 0, "selectedIndex");
    }
    {
        std::printf("ListView\n");
        {
            ++g_checked;
            const std::string before = Snapshot(lv->hwnd);
            ListViewColumn c{ L"Name", 120, Align::Left };
            lv->columns.push_back(c);
            app.syncAll(*app.windows.back());
            if (before == Snapshot(lv->hwnd)) {
                std::printf("  CANDIDATE  %-26s : the native control did not change\n", "columns");
                ++g_candidates;
            }
        }
        {
            ++g_checked;
            const std::string before = Snapshot(lv->hwnd);
            ListViewRow r{};
            r.cells.push_back(L"Alpha");
            lv->items.push_back(r);
            app.syncAll(*app.windows.back());
            if (before == Snapshot(lv->hwnd)) {
                std::printf("  CANDIDATE  %-26s : the native control did not change\n", "items");
                ++g_candidates;
            }
        }
        CHECK_FIELD(lv, selectedIndex, 0, "selectedIndex");
    }
    {
        std::printf("TreeView\n");
        {
            ++g_checked;
            const std::string before = Snapshot(tv->hwnd);
            TreeNode n{};
            n.text = L"Root";
            tv->roots.push_back(n);
            app.syncAll(*app.windows.back());
            if (before == Snapshot(tv->hwnd)) {
                std::printf("  CANDIDATE  %-26s : the native control did not change\n", "roots");
                ++g_candidates;
            }
        }
    }
    {
        std::printf("TabControl\n");
        {
            ++g_checked;
            const std::string before = Snapshot(tab->hwnd);
            TabPage p{};
            p.title = L"Tab1";
            p.body = std::make_unique<VStack>();
            tab->tabs.push_back(std::move(p));
            TabPage p2{};
            p2.title = L"Tab2";
            p2.body = std::make_unique<VStack>();
            tab->tabs.push_back(std::move(p2));
            app.syncAll(*app.windows.back());
            if (before == Snapshot(tab->hwnd)) {
                std::printf("  CANDIDATE  %-26s : the native control did not change\n", "tabs");
                ++g_candidates;
            }
        }
        // The model's default index is 0, so the target has to be a
        // DIFFERENT one — assigning the same value cannot change
        // anything, and would look like a write-only field.
        CHECK_FIELD(tab, selectedIndex, 1, "selectedIndex");
    }
    {
        std::printf("Slider\n");
        CHECK_FIELD(sl, value, 20, "value");
        CHECK_FIELD(sl, minValue, 5, "minValue");
        CHECK_FIELD(sl, maxValue, 80, "maxValue");
        CHECK_FIELD(sl, tickFreq, 5, "tickFreq");
    }
    {
        std::printf("Progress\n");
        CHECK_FIELD(pg, value, 20, "value");
        CHECK_FIELD(pg, minValue, 5, "minValue");
        CHECK_FIELD(pg, maxValue, 80, "maxValue");
    }
    {
        std::printf("RichEdit\n");
        CHECK_FIELD(re, text, L"hello", "text");
        CHECK_FIELD(re, readOnly, true, "readOnly");
    }

    std::printf("\n%d fields checked, %d candidates\n", g_checked, g_candidates);
    return g_candidates ? 1 : 0;
}
