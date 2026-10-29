// A GENERIC scanner for write-only model fields.
//
// Three rounds of hand-written probes have each found the same class of
// defect: a public model field that the sync pass never pushes into the
// native control. The first round found `text` / `checked` / `value`,
// the second found `items`, the third found the creation-time style bits.
//
// Hand-written probes do not scale: every new field is another one to
// remember, and three rounds of "remembering" have each turned up
// something new. This scanner replaces the remembering.
//
// THE METHOD
//
// For a widget W and one of its public fields F:
//
//   1. take a SNAPSHOT of the native control's observable state;
//   2. set F to a non-default value;
//   3. run a sync pass;
//   4. take the snapshot again.
//
// If the two snapshots are IDENTICAL, the field did not reach the native
// control — it is write-only.
//
// The snapshot is generic: it asks the control everything it can be
// asked about — window text, style, extended style, item count,
// selected index, check state, text limit, selection, scroll position —
// and folds the answers into one comparable blob.
//
// WHAT IT CANNOT SEE
//
// A field whose effect is invisible to a snapshot (one that changes only
// HOW the control looks) shows up as "no change", which is
// indistinguishable from "write-only". So this scanner produces
// CANDIDATES, not verdicts — each candidate needs a targeted probe (or
// a human) to confirm.
//
// The style bits ARE caught: the style word is part of the snapshot.
//
// Every candidate here was confirmed by a targeted probe, and the
// targeted probe lives next to the check.
#include "../gui.hpp"
#include <cstdio>
#include <string>
#include <vector>

using namespace gui;

// ───────────────────── the native-state snapshot ─────────────────────

// Everything a native control can be asked about, folded into one string.
// Two snapshots that are equal mean the control did not change.
static std::string Snapshot(HWND h) {
    if (!h) return "<no hwnd>";
    std::string s;
    char buf[96];

    // The window text.
    {
        int n = ::GetWindowTextLengthW(h);
        std::wstring t((size_t)(n > 0 ? n : 0) + 1, L'\0');
        ::GetWindowTextW(h, &t[0], n + 1);
        s += "text=" + std::to_string((int)t.size()) + ":";
        for (wchar_t c : t) { if (c) s += (char)c; }
        s += "|";
    }

    // The window style and extended style.
    std::snprintf(buf, sizeof(buf), "style=%08lx|", (long)::GetWindowLongW(h, GWL_STYLE));
    s += buf;
    std::snprintf(buf, sizeof(buf), "ex=%08lx|", (long)::GetWindowLongW(h, GWL_EXSTYLE));
    s += buf;

    // The state every control can be asked about. Each message is only
    // meaningful for some controls, so each contributes its answer
    // unconditionally — two different controls answering the same
    // message with the same value is harmless, because a change in any
    // of them still shows up as a change.
    //
    // A few of these messages are DANGEROUS on the wrong control:
    // EM_GETSEL writes two offsets through lParam, and some controls
    // treat a non-null lParam as a pointer to write to. So the ones
    // that pass a pointer are only asked of the control that owns them.
    auto add = [&](const char* tag, LRESULT v) {
        std::snprintf(buf, sizeof(buf), "%s=%ld|", tag, (long)v);
        s += buf;
    };

    // The window class decides which messages are safe to ask.
    wchar_t cls[64]{};
    ::GetClassNameW(h, cls, 64);

    const bool isEdit = (wcscmp(cls, L"Edit") == 0) || (wcscmp(cls, L"RICHEDIT50W") == 0) ||
                        (wcscmp(cls, L"RICHEDIT") == 0) || (wcscmp(cls, L"RichEdit50W") == 0);
    const bool isListView = (wcscmp(cls, WC_LISTVIEWW) == 0);
    const bool isCombo    = (wcscmp(cls, L"ComboBox") == 0);
    const bool isListBox  = (wcscmp(cls, L"ListBox") == 0);
    const bool isTree     = (wcscmp(cls, WC_TREEVIEWW) == 0);
    const bool isTab      = (wcscmp(cls, WC_TABCONTROLW) == 0);
    const bool isTrack    = (wcscmp(cls, TRACKBAR_CLASS) == 0);
    const bool isProgress = (wcscmp(cls, PROGRESS_CLASSW) == 0);
    const bool isScroll   = (wcscmp(cls, L"ScrollBar") == 0);
    const bool isButton   = (wcscmp(cls, L"Button") == 0);
    const bool isHotkey   = (wcscmp(cls, HOTKEY_CLASS) == 0);
    const bool isDateTime = (wcscmp(cls, L"SysDateTimePick32") == 0);
    const bool isMonthCal = (wcscmp(cls, L"SysMonthCal32") == 0);
    const bool isToolbar  = (wcscmp(cls, TOOLBARCLASSNAME) == 0);
    const bool isStatus   = (wcscmp(cls, L"msctls_statusbar32") == 0);
    const bool isPager    = (wcscmp(cls, L"Pager") == 0);
    

    if (isCombo)    add("cbcount", ::SendMessageW(h, CB_GETCOUNT, 0, 0));
    if (isListBox)  add("lbcount", ::SendMessageW(h, LB_GETCOUNT, 0, 0));
    if (isListView) add("lvcnt",   ::SendMessageW(h, LVM_GETITEMCOUNT, 0, 0));
    if (isTree)     add("tvcnt",   ::SendMessageW(h, TVM_GETCOUNT, 0, 0));
    if (isTab)      add("tcnt",    ::SendMessageW(h, TCM_GETITEMCOUNT, 0, 0));
    if (isToolbar)  add("tbcnt",   ::SendMessageW(h, TB_BUTTONCOUNT, 0, 0));
    if (isStatus)   add("sbcnt",   ::SendMessageW(h, SB_GETPARTS, 0, 0));

    if (isCombo)    add("cbsel",   ::SendMessageW(h, CB_GETCURSEL, 0, 0));
    if (isListBox)  add("lbsel",   ::SendMessageW(h, LB_GETCURSEL, 0, 0));
    if (isTab)      add("tcursel", ::SendMessageW(h, TCM_GETCURSEL, 0, 0));

    if (isTrack)    add("tbpos",   ::SendMessageW(h, TBM_GETPOS, 0, 0));
    if (isProgress) add("pbpos",   ::SendMessageW(h, PBM_GETPOS, 0, 0));
    if (isScroll) {
        add("sbpos", ::SendMessageW(h, SBM_GETPOS, 0, 0));
        // The range matters as much as the position: a scrollbar whose
        // min/max did not reach the control still changed — just not in
        // a way SBM_GETPOS can show.
        SCROLLINFO si{}; si.cbSize = sizeof(si); si.fMask = SIF_RANGE | SIF_PAGE;
        if (GetScrollInfo(h, SB_CTL, &si)) {
            std::snprintf(buf, sizeof(buf), "sbrange=%d:%d:%d|",
                si.nMin, si.nMax, (int)si.nPage);
            s += buf;
        }
    }

    if (isButton)   add("bmchk",   ::SendMessageW(h, BM_GETCHECK, 0, 0));
    if (isEdit) {
        add("emlim", ::SendMessageW(h, EM_GETLIMITTEXT, 0, 0));
        // EM_GETSEL writes two 16-bit offsets through lParam — it needs
        // a real pointer, so it only goes to a real edit control.
        DWORD sel = 0;
        add("emsel", ::SendMessageW(h, EM_GETSEL, (WPARAM)&sel, (LPARAM)&sel));
    }

    // The hot key combo — the whole value of a Hotkey widget.
    if (isHotkey) {
        add("hotkey", ::SendMessageW(h, HKM_GETHOTKEY, 0, 0));
    }

    // The date / time — the whole value of a DateTimePicker.
    if (isDateTime) {
        SYSTEMTIME st{};
        if (::SendMessageW(h, DTM_GETSYSTEMTIME, 0, (LPARAM)&st)) {
            std::snprintf(buf, sizeof(buf), "dt=%04d-%02d-%02d %02d:%02d:%02d|",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            s += buf;
        }
    }

    // The selected date — the whole value of a MonthCalendar.
    //
    // A multi-select calendar does not support MCM_GETCURSEL (measured:
    // it always fails), so the range pair is the only way to read it.
    if (isMonthCal) {
        const DWORD st = detail::WindowStyle(h);
        if (st & MCS_MULTISELECT) {
            SYSTEMTIME rng[2] = {};
            if (::SendMessageW(h, MCM_GETSELRANGE, 0, (LPARAM)rng)) {
                std::snprintf(buf, sizeof(buf), "mc=%04d-%02d-%02d..%04d-%02d-%02d|",
                    rng[0].wYear, rng[0].wMonth, rng[0].wDay,
                    rng[1].wYear, rng[1].wMonth, rng[1].wDay);
                s += buf;
            }
        } else {
            SYSTEMTIME st2{};
            if (::SendMessageW(h, MCM_GETCURSEL, 0, (LPARAM)&st2)) {
                std::snprintf(buf, sizeof(buf), "mc=%04d-%02d-%02d|",
                    st2.wYear, st2.wMonth, st2.wDay);
                s += buf;
            }
        }
        // The selectable range — MCM_GETRANGE reports which ends are
        // bounded and what they are.
        {
            SYSTEMTIME rg[2] = {};
            const DWORD have = (DWORD)::SendMessageW(h, MCM_GETRANGE, 0, (LPARAM)rg);
            std::snprintf(buf, sizeof(buf), "mcrange=%lu:%04d-%02d-%02d:%04d-%02d-%02d|",
                (unsigned long)have,
                rg[0].wYear, rg[0].wMonth, rg[0].wDay,
                rg[1].wYear, rg[1].wMonth, rg[1].wDay);
            s += buf;
        }
    }

    // The pager's scroll position.
    if (isPager) {
        SCROLLINFO si{}; si.cbSize = sizeof(si); si.fMask = SIF_POS;
        if (GetScrollInfo(h, SB_CTL, &si)) add("pgpos", (LRESULT)si.nPos);
    }

    // The list view's first row text (the item list itself).
    if (isListView) {
        wchar_t row[64]{};
        LVITEMW it{};
        it.iSubItem = 0;
        it.cchTextMax = 64;
        it.pszText = row;
        if (::SendMessageW(h, LVM_GETITEMTEXTW, 0, (LPARAM)&it) != -1) {
            s += "row0=";
            for (wchar_t c : row) { if (c) s += (char)c; }
            s += "|";
        }
    }

    // The toolbar's button text.
    if (isToolbar) {
        wchar_t tbtext[64]{};
        LRESULT n = ::SendMessageW(h, TB_GETBUTTONTEXT, 0, (LPARAM)tbtext);
        if (n != -1) {
            s += "tb0=";
            for (wchar_t c : tbtext) { if (c) s += (char)c; }
            s += "|";
        }
    }

    // A COMPOSITE widget (IpAddress is four Edit fields; a Rebar is a
    // band with a child) keeps its value in its CHILD windows, not in
    // its own. So the snapshot has to look at the children too — or
    // every composite field looks write-only.
    {
        std::vector<HWND> kids;
        ::EnumChildWindows(h, [](HWND kid, LPARAM lp) -> BOOL {
            reinterpret_cast<std::vector<HWND>*>(lp)->push_back(kid);
            return TRUE;
        }, (LPARAM)&kids);
        int k = 0;
        for (HWND kid : kids) {
            if (k++ > 8) break;           // a handful is enough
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

// ───────────────────── the scanner ─────────────────────

static int g_candidates = 0;
static int g_checked = 0;

// Assign one field, sync, and report whether the native control changed.
//
// OBJ is a pointer to the widget. FIELD is the member. TESTVAL is the
// value to assign. LABEL names the field in the output.
#define CHECK_FIELD(OBJ, FIELD, TESTVAL, LABEL)                                 \
    do {                                                                        \
        auto* _o = (OBJ);                                                       \
        if (!_o || !_o->hwnd) { std::printf("  SKIP %-26s : no hwnd\n", (LABEL)); break; } \
        std::printf("  ... %s\n", (LABEL)); std::fflush(stdout);                   \
        const std::string _before = Snapshot(_o->hwnd);                         \
        const DWORD _sBefore = detail::WindowStyle(_o->hwnd);                  \
        _o->FIELD = (TESTVAL);                                                  \
        app.syncAll(*app.windows.back());                                       \
        const std::string _after = Snapshot(_o->hwnd);                          \
        const DWORD _sAfter = detail::WindowStyle(_o->hwnd);                   \
        ++g_checked;                                                            \
        if (_before == _after) {                                                \
            std::printf("  CANDIDATE  %-26s : style %08lx -> %08lx\n",          \
                        (LABEL), (long)_sBefore, (long)_sAfter);                \
            ++g_candidates;                                                     \
        }                                                                       \
    } while (0)

// The same, but for a change that is not a plain member assignment (a
// setter method, or a container).
#define CHECK_CALL(OBJ, CALL, LABEL)                                           \
    do {                                                                        \
        auto* _o = (OBJ);                                                       \
        if (!_o || !_o->hwnd) { std::printf("  SKIP %-26s : no hwnd\n", (LABEL)); break; } \
        const std::string _before = Snapshot(_o->hwnd);                         \
        (void)_o; CALL;                                                         \
        app.syncAll(*app.windows.back());                                       \
        const std::string _after = Snapshot(_o->hwnd);                          \
        ++g_checked;                                                            \
        if (_before == _after) {                                                \
            std::printf("  CANDIDATE  %-26s : the native control did not change\n",\
                        (LABEL));                                               \
            ++g_candidates;                                                     \
        }                                                                       \
    } while (0)

// Build a widget and hand back a pointer to it.
//
// ALL widgets live in ONE window. That keeps the window lifetime simple
// (the Application owns them), and the scan only needs ONE sync pass
// target — `app.windows.back()`.
#define IN_WINDOW(UNIQUE, CTOR, TITLE, OUTPTR)                                 \
    auto UNIQUE##_holder = CTOR();                                              \
    auto* OUTPTR = UNIQUE##_holder.get();                                      \
    _root->Add(std::move(UNIQUE##_holder));

int main() {
    Application app;

    // One window, one stack, every widget in it. The widgets are built
    // and added FIRST, and the checks run AFTER the window is on screen
    // — a widget has no HWND until then.
    auto _root = std::make_unique<VStack>();

    // Build every widget up front.
    auto hk_holder   = std::make_unique<Hotkey>();
    auto dt_holder   = std::make_unique<DateTimePicker>();
    auto ip_holder   = std::make_unique<IpAddress_>();
    auto mc_holder   = std::make_unique<MonthCalendar_>();
    auto tb_holder   = std::make_unique<Toolbar_>();
    auto sb_holder   = std::make_unique<Statusbar_>();
    auto rb_holder   = std::make_unique<Rebar_>();
    auto pg_holder   = std::make_unique<Pager_>();
    auto an_holder   = std::make_unique<Animate_>();
    auto re_holder   = std::make_unique<RichEdit_>();
    auto sb2_holder  = std::make_unique<Scrollbar_>();
    auto gb_holder   = std::make_unique<GroupBox_>();
    auto mb_holder   = std::make_unique<MenuBar_>();
    auto im_holder   = std::make_unique<Image>();

    auto* hkv  = hk_holder.get();
    auto* dtv  = dt_holder.get();
    auto* ipv  = ip_holder.get();
    auto* mcv  = mc_holder.get();
    auto* tbv  = tb_holder.get();
    auto* sbv  = sb_holder.get();
    auto* rbv  = rb_holder.get();
    auto* pgv  = pg_holder.get();
    auto* anv  = an_holder.get();
    auto* rev  = re_holder.get();
    auto* sb2v = sb2_holder.get();
    auto* gbv  = gb_holder.get();
    auto* mbv  = mb_holder.get();
    auto* imv  = im_holder.get();

    _root->Add(std::move(hk_holder));
    _root->Add(std::move(dt_holder));
    _root->Add(std::move(ip_holder));
    _root->Add(std::move(mc_holder));
    _root->Add(std::move(tb_holder));
    _root->Add(std::move(sb_holder));
    _root->Add(std::move(rb_holder));
    _root->Add(std::move(pg_holder));
    _root->Add(std::move(an_holder));
    _root->Add(std::move(re_holder));
    _root->Add(std::move(sb2_holder));
    _root->Add(std::move(gb_holder));
    _root->Add(std::move(mb_holder));
    _root->Add(std::move(im_holder));

    Window _w;
    _w.title = L"field scan";
    _w.size  = { 640, 900 };
    _w.content = std::move(_root);
    _w.show(app);

    {
        std::printf("Hotkey\n");
        CHECK_FIELD(hkv, modifiers, 0x0003, "modifiers");  // MOD_ALT|MOD_CONTROL
        CHECK_FIELD(hkv, vkey, 0x41, "vkey");               // 'A'
    }
    {
        std::printf("DateTimePicker\n");
        CHECK_FIELD(dtv, showUpDown, true, "showUpDown");
        CHECK_FIELD(dtv, showNone, true, "showNone");
        CHECK_FIELD(dtv, rightAlign, true, "rightAlign");
        CHECK_FIELD(dtv, longFormat, false, "longFormat");
        CHECK_FIELD(dtv, customFormat, L"yyyy-MM-dd", "customFormat");
    }
    {
        std::printf("IpAddress\n");
        CHECK_FIELD(ipv, a, 192, "a");
        CHECK_FIELD(ipv, b, 168, "b");
        CHECK_FIELD(ipv, c, 1, "c");
        CHECK_FIELD(ipv, d, 42, "d");
    }
    {
        std::printf("MonthCalendar\n");
        CHECK_FIELD(mcv, multiSelect, true, "multiSelect");
        // The selection and the range are the calendar's model. They used
        // to be write-only in multi-select mode, where the control ignores
        // MCM_SETCURSEL altogether.
        {
            auto* _o = mcv;
            ++g_checked;
            SYSTEMTIME want{};
            want.wYear = 2026; want.wMonth = 10; want.wDay = 15;
            const std::string _before = Snapshot(_o->hwnd);
            _o->value = want;
            app.syncAll(*app.windows.back());
            const std::string _after = Snapshot(_o->hwnd);
            if (_before == _after) {
                std::printf("  CANDIDATE  %-26s : the selection did not change\n", "value");
                ++g_candidates;
            }
        }
        {
            auto* _o = mcv;
            ++g_checked;
            SYSTEMTIME mn{};
            mn.wYear = 2026; mn.wMonth = 1; mn.wDay = 1;
            SYSTEMTIME mx{};
            mx.wYear = 2026; mx.wMonth = 3; mx.wDay = 31;
            const std::string _before = Snapshot(_o->hwnd);
            _o->rangeMin = mn;
            _o->rangeMax = mx;
            app.syncAll(*app.windows.back());
            const std::string _after = Snapshot(_o->hwnd);
            if (_before == _after) {
                std::printf("  CANDIDATE  %-26s : the range did not change\n", "range");
                ++g_candidates;
            }
        }
    }
    {
        std::printf("Toolbar\n");
        CHECK_FIELD(tbv, textRightOfIcon, true, "textRightOfIcon");
    }
    {
        std::printf("Statusbar\n");
        CHECK_CALL(sbv, sbv->parts.push_back(StatusbarPart{ L"hello", 80 }), "parts");
    }
    {
        std::printf("Rebar\n");
        CHECK_CALL(rbv, rbv->AddBand(std::make_unique<Button>(), L"band"), "bands");
    }
    {
        std::printf("Pager\n");
        CHECK_FIELD(pgv, horizontal, false, "horizontal");
    }
    {
        std::printf("Animate\n");
        CHECK_FIELD(anv, autoPlay, true, "autoPlay");
    }
    {
        std::printf("RichEdit\n");
        CHECK_FIELD(rev, text, L"hello", "text");
        CHECK_FIELD(rev, readOnly, true, "readOnly");
    }
    {
        std::printf("Scrollbar\n");
        CHECK_FIELD(sb2v, value, 20, "value");
        CHECK_FIELD(sb2v, minValue, 5, "minValue");
        CHECK_FIELD(sb2v, maxValue, 80, "maxValue");
    }
    {
        std::printf("GroupBox\n");
        CHECK_FIELD(gbv, title, L"Group", "title");
    }
    {
        std::printf("MenuBar\n");
        // A MenuBar has NO window of its own — the native menu is
        // installed on the TOP-LEVEL window — so the generic snapshot
        // has nothing to look at. The menu is checked directly instead:
        // the top-level window's menu must contain the new entry.
        ++g_checked;
        const HWND top = app.windows.back()->hwnd;
        const HMENU before = ::GetMenu(top);
        const int beforeCount = before ? ::GetMenuItemCount(before) : -1;
        mbv->menus.push_back(MenuEntry{ L"File", {} });
        app.syncAll(*app.windows.back());
        const HMENU after = ::GetMenu(top);
        const int afterCount = after ? ::GetMenuItemCount(after) : -1;
        if (afterCount <= beforeCount) {
            std::printf("  CANDIDATE  %-26s : the native menu did not grow\n",
                        "menus");
            ++g_candidates;
        }
    }
    {
        std::printf("Image\n");
        // The source must be a REAL, loadable file — a path that does not
        // exist fails to load, and a failed load leaves the native state
        // unchanged, which would look exactly like a write-only field.
        //
        // So the scanner writes a real BMP and points the widget at it.
        //
        // The BMP is written by hand rather than through GDI+, and the
        // header has to be EXACTLY 70 bytes: 14 for the file header, 40
        // for the info header, 16 for the two padded pixel rows. A
        // hand-written header that is four bytes short (biClrUsed and
        // biClrImportant are four bytes each, not two) produces a file
        // GDI+ reports as 0x0 — which reads as "the picture did not
        // load" and turns a working field into a false candidate.
        const std::wstring bmpPath = L"probe_field_scanner_tmp.bmp";
        {
            const unsigned char bmp[] = {
                // ── BITMAPFILEHEADER (14 bytes) ──
                'B', 'M',
                0x46, 0, 0, 0,       // bfSize = 70
                0, 0, 0, 0,          // bfReserved1, bfReserved2
                0x36, 0, 0, 0,       // bfOffBits = 54
                // ── BITMAPINFOHEADER (40 bytes) ──
                0x28, 0, 0, 0,       // biSize
                0x02, 0, 0, 0,       // biWidth  = 2
                0x02, 0, 0, 0,       // biHeight = 2
                0x01, 0,             // biPlanes
                0x18, 0,             // biBitCount = 24
                0, 0, 0, 0,          // biCompression = BI_RGB
                0x10, 0, 0, 0,       // biSizeImage = 16
                0, 0, 0, 0,          // biXPelsPerMeter
                0, 0, 0, 0,          // biYPelsPerMeter
                0, 0, 0, 0,          // biClrUsed
                0, 0, 0, 0,          // biClrImportant
                // ── pixel data (16 bytes: two rows of 2 pixels, padded) ──
                0, 0, 255, 0,        // row 1, pixel 1 (blue)
                255, 255, 255, 0,    // row 1, pixel 2 (white)
                0, 0, 255, 0,        // row 2, pixel 1 (blue)
                255, 255, 255, 0     // row 2, pixel 2 (white)
            };
            HANDLE hf = ::CreateFileW(bmpPath.c_str(), GENERIC_WRITE, 0,
                                      nullptr, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hf != INVALID_HANDLE_VALUE) {
                DWORD written = 0;
                ::WriteFile(hf, bmp, (DWORD)sizeof(bmp), &written, nullptr);
                ::CloseHandle(hf);
            }
        }
        // An Image is a STATIC control that paints the picture itself, so
        // the picture is NOT in the native control's state — it lives in
        // the widget's `gdiImage`. The generic snapshot cannot see it, so
        // this field is checked against that member directly.
        {
            ++g_checked;
            imv->filePath = bmpPath;
            app.syncAll(*app.windows.back());
            if (!imv->gdiImage) {
                std::printf("  CANDIDATE  %-26s : the picture was not loaded\n",
                            "filePath");
                ++g_candidates;
            }
        }
        {
            ++g_checked;
            imv->filePath.clear();
            app.syncAll(*app.windows.back());
            if (imv->gdiImage) {
                std::printf("  CANDIDATE  %-26s : the picture was not cleared\n",
                            "filePath (cleared)");
                ++g_candidates;
            }
        }
        ::DeleteFileW(bmpPath.c_str());
    }

    std::printf("\n%d fields checked, %d candidates\n", g_checked, g_candidates);
    return g_candidates ? 1 : 0;
}
