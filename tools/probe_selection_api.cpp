// Functional probe: the selection API of ComboBox, ListBox and ListView.
//
// Every one of these three controls keeps a MODEL (`selectedIndex` plus an
// item list) next to the native control, which owns a selection of its
// own. The two have to agree, and the SDK's contract about *who* changed
// the selection has to hold:
//
//   * a PROGRAMMATIC change (SetSelectedIndex) updates the model and the
//     control, and does NOT raise the selection signal — a programmatic
//     change is not a user action;
//   * a USER change updates the model and DOES raise the signal.
//
// Six defects were found:
//
//  1. ListView::SetSelectedIndex(-1) did not clear the selection. The
//     native call was `ListView_SetItemState(hwnd, -1, ...)`, and in the
//     Win32 API an item index of -1 means "apply to EVERY row" — so
//     asking for "no selection" marked the whole list as selected.
//
//  2. ListView::SetSelectedIndex wiped the application's own state bits.
//     The state mask was 0x0F, which covers LVIS_FOCUSED, LVIS_SELECTED,
//     LVIS_CUT and LVIS_DROPHILITED — so selecting a row silently cleared
//     the "cut" and "drophilited" marks.
//
//  3. SetSelectedIndex accepted an out-of-range index on all three
//     controls. The model then pointed at a row that did not exist, and
//     the next OnSync pushed that index into the native control.
//
//  4. A programmatic SetSelectedIndex fired the selection signal TWICE:
//     once from the LVN_ITEMCHANGED the control sends in response, and
//     once from the SDK.
//
//  5. Removing the SELECTED row lost the selection entirely. The
//     removal's own LVN_ITEMCHANGED arrived before the SDK had re-applied
//     the selection and overwrote the corrected index with "nothing is
//     selected" — so the row ended up unselected in both the model and
//     the control.
//
//  6. ComboBox and ListBox had no GetSelectedIndex() at all, so the
//     selection could only be read from the public `selectedIndex` field —
//     which is not necessarily what the control shows.
//
// The probe drives the real native controls and inspects both sides.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// The native selection, read straight from the control. The SDK's own
// accessors are not used here — the point is to see what the CONTROL
// thinks, independently of what the SDK reports.
int ComboNative(ComboBox* c) {
    return c->hwnd ? (int)::SendMessageW(c->hwnd, CB_GETCURSEL, 0, 0) : -99;
}
int ListNative(ListBox* l) {
    return l->hwnd ? (int)::SendMessageW(l->hwnd, LB_GETCURSEL, 0, 0) : -99;
}
int LvNative(ListView* l) {
    return l->hwnd ? ListView_GetNextItem(l->hwnd, -1, LVNI_SELECTED) : -99;
}

// Simulate the USER picking a row in a combo box. The control notifies its
// parent with WM_COMMAND / CBN_SELCHANGE, which is what the top-level
// window dispatches into the widget.
void UserPicksCombo(ComboBox* c) {
    ::SendMessageW(GetParent(c->hwnd), WM_COMMAND,
                   MAKEWPARAM(GetDlgCtrlID(c->hwnd), CBN_SELCHANGE),
                   (LPARAM)c->hwnd);
}

// The same for a list box.
void UserPicksList(ListBox* l) {
    ::SendMessageW(GetParent(l->hwnd), WM_COMMAND,
                   MAKEWPARAM(GetDlgCtrlID(l->hwnd), LBN_SELCHANGE),
                   (LPARAM)l->hwnd);
}

// Pump the message queue for a short while.
//
// The click is POSTED and then pumped. Sending the mouse messages
// directly makes the list view enter a tracking loop that never returns
// without a real message pump.
void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
}

// Click a row of the list view the way the user's mouse would.
void ClickRow(ListView* lv, int row) {
    RECT r{};
    if (!ListView_GetItemRect(lv->hwnd, row, &r, LVIR_BOUNDS) || r.bottom <= r.top)
        return;
    POINT p{ r.left + 4, (r.top + r.bottom) / 2 };
    LPARAM pt = MAKELPARAM(p.x, p.y);
    PostMessageW(lv->hwnd, WM_LBUTTONDOWN, MK_LBUTTON, pt);
    PostMessageW(lv->hwnd, WM_LBUTTONUP, 0, pt);
    Pump(120);
}
} // namespace

int main() {
    Application app;

    auto combo = std::make_unique<ComboBox>();
    combo->items = { L"Alpha", L"Beta", L"Gamma" };

    auto list = std::make_unique<ListBox>();
    list->items = { L"Alpha", L"Beta", L"Gamma" };

    auto lv = std::make_unique<ListView>();
    lv->columns.push_back({ L"Name" });
    for (auto s : { L"Alpha", L"Beta", L"Gamma" })
        lv->items.push_back({ { s } });

    Window window;
    window.title = L"probe";
    window.size = { 640, 480 };
    auto root = std::make_unique<VStack>();
    root->Add(std::move(combo));
    root->Add(std::move(list));
    root->Add(std::move(lv));
    window.content = std::move(root);
    window.show(app);

    ComboBox* cb = nullptr;
    ListBox*  lb = nullptr;
    ListView* lvp = nullptr;
    for (auto& w : app.windows) {
        detail::WalkDeep(w->root, [&](Widget& c) {
            if (!c.kind()) return;
            if (!cb && wcscmp(c.kind(), L"ComboBox") == 0) cb = static_cast<ComboBox*>(&c);
            if (!lb && wcscmp(c.kind(), L"ListBox")  == 0) lb = static_cast<ListBox*>(&c);
            if (!lvp && wcscmp(c.kind(), L"ListView") == 0) lvp = static_cast<ListView*>(&c);
        });
        break;
    }
    if (!cb || !lb || !lvp) { std::printf("widget not found\n"); return 1; }

    // Count the selection signals so we can tell a programmatic change
    // from a user action. The index of the last event is kept too — a
    // burst of notifications must not report a transient "nothing
    // selected" as a selection of row -1.
    int comboHits = 0, listHits = 0, lvHits = 0;
    int lastIndex = -12345;
    cb->onSelect.connect([&](const SelectEvent&) { ++comboHits; });
    lb->onSelect.connect([&](const SelectEvent&) { ++listHits; });
    lvp->onItemSelect.connect([&](const SelectEvent& e) { ++lvHits; lastIndex = e.index; });

    // ---- 1. SetSelectedIndex(-1) must CLEAR the selection ----------------
    cb->SetSelectedIndex(1);
    lb->SetSelectedIndex(1);
    lvp->SetSelectedIndex(1);
    check(LvNative(lvp) == 1, "the list view starts with one row selected");

    cb->SetSelectedIndex(-1);
    lb->SetSelectedIndex(-1);
    lvp->SetSelectedIndex(-1);

    check(ComboNative(cb) == -1, "combo: -1 clears the native selection");
    check(ListNative(lb) == -1, "list: -1 clears the native selection");
    check(LvNative(lvp) == -1, "listview: -1 clears the native selection");
    check(lvp->GetSelectedCount() == 0,
          "listview: -1 leaves no row selected (it must not select ALL)");
    check(cb->selectedIndex == -1 && lb->selectedIndex == -1 &&
          lvp->selectedIndex == -1, "-1 is recorded in the model");

    // ---- 2. the application's own state bits must survive -----------------
    // LVIS_CUT (0x4) and LVIS_DROPHILITED (0x8) belong to the
    // application — selecting a row must not wipe them.
    ListView_SetItemState(lvp->hwnd, 0, LVIS_CUT | LVIS_DROPHILITED,
                           LVIS_CUT | LVIS_DROPHILITED);
    const UINT before = lvp->GetItemState(0);
    lvp->SetSelectedIndex(0);
    const UINT after = lvp->GetItemState(0);
    check((before & LVIS_CUT) != 0 && (before & LVIS_DROPHILITED) != 0,
          "listview: the row carries CUT and DROPHILITED to begin with");
    check((after & LVIS_CUT) != 0 && (after & LVIS_DROPHILITED) != 0,
          "listview: selecting a row keeps the CUT and DROPHILITED marks");

    // ---- 3. an out-of-range index is not a selection ----------------------
    cb->SetSelectedIndex(99);
    lb->SetSelectedIndex(99);
    lvp->SetSelectedIndex(99);
    check(cb->selectedIndex == -1, "combo: an out-of-range index is rejected");
    check(lb->selectedIndex == -1, "list: an out-of-range index is rejected");
    check(lvp->selectedIndex == -1, "listview: an out-of-range index is rejected");
    check(ComboNative(cb) == -1, "combo: the out-of-range index never reaches the control");
    check(ListNative(lb) == -1, "list: the out-of-range index never reaches the control");
    check(LvNative(lvp) == -1, "listview: the out-of-range index never reaches the control");

    // ---- 4. a programmatic change must not raise the signal ---------------
    comboHits = listHits = lvHits = 0;
    cb->SetSelectedIndex(1);
    lb->SetSelectedIndex(1);
    lvp->SetSelectedIndex(1);
    check(comboHits == 0, "combo: a programmatic selection raises no signal");
    check(listHits == 0, "list: a programmatic selection raises no signal");
    check(lvHits == 0, "listview: a programmatic selection raises no signal");
    check(LvNative(lvp) == 1, "listview: the programmatic selection took effect");

    // ---- 5. removing the SELECTED row keeps a selection -------------------
    // Rows: [Alpha, Beta, Gamma], selection on row 1 (Beta).
    lvp->SetSelectedIndex(1);
    check(lvp->selectedIndex == 1, "listview: row 1 is selected before the removal");
    lvp->RemoveRow(1);
    // Rows are now [Alpha, Gamma]; the neighbour that slid into row 1's
    // place takes over the selection.
    check(lvp->selectedIndex == 1,
          "listview: removing the selected row selects its neighbour");
    check(LvNative(lvp) == 1,
          "listview: the control agrees after removing the selected row");
    check(lvp->GetSelectedCount() == 1,
          "listview: exactly one row is selected after the removal");

    // ---- 6. removing a row BEFORE the selection keeps the same row -------
    // Rows: [Alpha, Gamma], selection on row 1 (Gamma).
    lvp->SetSelectedIndex(1);
    lvp->RemoveRow(0);
    // Rows are now [Gamma]; Gamma used to be row 1 and is now row 0.
    check(lvp->selectedIndex == 0,
          "listview: removing an earlier row keeps the same row selected");
    check(LvNative(lvp) == 0, "listview: the control follows the same row");
    check(lvp->GetSelectedCount() == 1,
          "listview: exactly one row is selected after the earlier removal");

    // Put the list back into a known shape for the remaining checks.
    lvp->AddRow({ { L"Delta" } });
    lvp->AddRow({ { L"Epsilon" } });
    lvp->AddRow({ { L"Zeta" } });
    check(lvp->GetItemCount() == 4, "listview: the rows were re-added");

    // ---- 7. a USER change still raises the signal -------------------------
    // The list view reports a native selection change through
    // LVN_ITEMCHANGED, which is what a mouse click produces.
    //
    // A click that CHANGES the selection makes the control send a BURST of
    // notifications: the old row loses focus, the old row is deselected
    // (during which the control transiently has nothing selected), and
    // the new row is selected. Only the last one carries the real change,
    // so the SDK must report the selection EXACTLY ONCE.
    lvHits = 0;
    ListView_SetItemState(lvp->hwnd, 2, LVIS_SELECTED, LVIS_SELECTED);
    check(lvHits == 1, "listview: a native selection change raises the signal");
    check(lvp->selectedIndex == 2,
          "listview: a native selection change is mirrored into the model");

    // The burst itself: switching from one row to another. The control
    // sends the deselect of the old row and the select of the new one,
    // and the transient "nothing is selected" state in between must not
    // be reported as a selection of row -1.
    lvHits = 0;
    lastIndex = -12345;
    ListView_SetItemState(lvp->hwnd, 0, LVIS_SELECTED, LVIS_SELECTED);
    check(lvHits == 1, "listview: switching rows raises the signal once");
    check(lastIndex == 0,
          "listview: the reported index is the new row, not a transient -1");
    check(lvp->selectedIndex == 0, "listview: the model holds the new row");

    // Re-selecting the SAME row changes nothing, so nothing is reported.
    lvHits = 0;
    ListView_SetItemState(lvp->hwnd, 0, LVIS_SELECTED, LVIS_SELECTED);
    check(lvHits == 0, "listview: re-selecting the same row raises no signal");

    // The combo and the list box report a user change through
    // CBN_SELCHANGE / LBN_SELCHANGE.
    comboHits = listHits = 0;
    ::SendMessageW(cb->hwnd, CB_SETCURSEL, 2, 0);
    UserPicksCombo(cb);
    check(comboHits == 1, "combo: a user selection raises the signal");
    check(cb->selectedIndex == 2,
          "combo: a user selection is mirrored into the model");

    ::SendMessageW(lb->hwnd, LB_SETCURSEL, 2, 0);
    UserPicksList(lb);
    check(listHits == 1, "list: a user selection raises the signal");
    check(lb->selectedIndex == 2,
          "list: a user selection is mirrored into the model");

    // ---- 8. a REAL mouse click -------------------------------------------
    // The strongest test of the notification-burst fix: an actual click,
    // delivered the way the user's mouse delivers it.
    //
    // The click is posted and then pumped. Sending the mouse messages
    // directly makes the control enter a tracking loop that never returns
    // without a real message pump.
    //
    // Row 0 is selected at this point, so the first click targets row 1.
    lvHits = 0; lastIndex = -12345;
    ClickRow(lvp, 1);
    check(lvHits == 1, "listview: a real click raises the signal once");
    check(lastIndex == 1, "listview: a real click reports the clicked row");
    check(lvp->selectedIndex == 1, "listview: a real click updates the model");

    // Clicking a DIFFERENT row is the case that used to report twice: the
    // old row's deselect arrives while the control transiently has
    // nothing selected.
    lvHits = 0; lastIndex = -12345;
    ClickRow(lvp, 2);
    check(lvHits == 1, "listview: a real click on another row raises it once");
    check(lastIndex == 2, "listview: a real click on another row reports the new row");
    check(lvp->selectedIndex == 2, "listview: the model holds the newly clicked row");

    // Clicking the ALREADY-selected row changes nothing, so nothing is
    // reported — the old code reported it a second time.
    lvHits = 0; lastIndex = -12345;
    ClickRow(lvp, 2);
    check(lvHits == 0, "listview: a real click on the selected row raises nothing");

    // ---- 9. the new accessors agree with the model -----------------------
    cb->SetSelectedIndex(1);
    lb->SetSelectedIndex(1);
    lvp->SetSelectedIndex(1);
    check(cb->GetSelectedIndex() == 1, "combo: GetSelectedIndex reports the selection");
    check(lb->GetSelectedIndex() == 1, "list: GetSelectedIndex reports the selection");
    check(lvp->GetSelectedIndex() == 1, "listview: GetSelectedIndex reports the selection");
    cb->SetSelectedIndex(-1);
    check(cb->GetSelectedIndex() == -1, "combo: GetSelectedIndex reports no selection");
    lb->SetSelectedIndex(-1);
    check(lb->GetSelectedIndex() == -1, "list: GetSelectedIndex reports no selection");
    // ---- 9. the TabControl's two accessors tell different things ---------
    // `GetSelectedIndex()` answers "what does the user see?" and
    // `GetModelSelectedIndex()` answers "what does the model say?".
    // They used to report the SAME number, and the model accessor even
    // claimed to be the model's answer while returning the native one.
    auto tabs = std::make_unique<TabControl>();
    for (int i = 0; i < 3; ++i) {
        TabPage page;
        page.title = L"Tab " + std::to_wstring(i);
        page.body = std::make_unique<VStack>();
        tabs->tabs.push_back(std::move(page));
    }
    Window tabWindow;
    tabWindow.title = L"probe tabs";
    tabWindow.size = { 640, 480 };
    auto tabRoot = std::make_unique<VStack>();
    tabRoot->Add(std::move(tabs));
    tabWindow.content = std::move(tabRoot);
    tabWindow.show(app);

    TabControl* tc = nullptr;
    for (auto& w : app.windows) {
        detail::WalkDeep(w->root, [&](Widget& c) {
            if (!tc && c.kind() && wcscmp(c.kind(), L"TabControl") == 0)
                tc = static_cast<TabControl*>(&c);
        });
    }
    if (!tc) { std::printf("no tabcontrol found\n"); return 1; }

    tc->SetSelectedIndex(2);
    check(tc->GetSelectedIndex() == 2, "tabs: GetSelectedIndex reports the selection");
    check(tc->GetModelSelectedIndex() == 2,
          "tabs: GetModelSelectedIndex reports the model's selection");
    // A direct field assignment bypasses the native control, so the two
    // accessors must be able to disagree.
    tc->selectedIndex = 1;
    check(tc->GetModelSelectedIndex() == 1,
          "tabs: GetModelSelectedIndex follows a direct field assignment");
    check(tc->GetSelectedIndex() == 2,
          "tabs: GetSelectedIndex still reports what the control shows");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
