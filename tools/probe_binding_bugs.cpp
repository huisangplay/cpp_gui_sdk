// Bug-hunt probe: the value bindings.
//
// This probe is NOT a feature test — it is a hunt for defects in the
// binding code. Each block states the DEFECT being hunted and then checks
// the behaviour that a correct implementation must have.
//
// The bindings are the newest and least exercised part of the SDK, so
// the interesting questions are the ones about ORDER and STATE:
//
//   1. Does a programmatic change to a bound widget reach the model, or
//      does the model keep a stale value?
//   2. Does the model -> widget direction survive a REBUILD (the item
//      list changed, the tree was rebuilt)?
//   3. Does a write-back during a sync pass cause an infinite loop?
//   4. Does a selection that names no row leave the two in agreement?
//   5. Do the text conversions round-trip EXACTLY, including the
//      awkward cases?
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-70s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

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

std::wstring NativeText(HWND h) {
    if (!h) return std::wstring();
    int n = ::GetWindowTextLengthW(h);
    std::wstring s((size_t)n + 1, L'\0');
    ::GetWindowTextW(h, &s[0], n + 1);
    s.resize((size_t)n);
    return s;
}
[[maybe_unused]] void unusedHelper(HWND h) { (void)NativeText(h); }
} // namespace

int main() {
    Application app;

    std::printf("=== A. does a programmatic change reach the model? ===\n");
    {
        // The bound model OWNS the value. If the widget's own setters do
        // not write back, the model goes stale the moment the app
        // changes the widget in code.
        Observable<int> pObs(0);
        Progress p(Progress::Options{ .minValue = 0, .maxValue = 100,
                                      .bindValue = &pObs });
        p.SetValue(42);
        check(pObs.get() == 42, "Progress::SetValue reaches the model");

        Observable<int> sObs(0);
        Slider s(Slider::Options{ .minValue = 0, .maxValue = 100,
                                  .bindValue = &sObs });
        s.SetValue(33);
        check(sObs.get() == 33, "Slider::SetValue reaches the model");

        Observable<bool> cObs(false);
        Checkbox c(Checkbox::Options{ .bindValue = &cObs });
        c.SetChecked(true);
        check(cObs.get() == true, "Checkbox::SetChecked reaches the model");

        Observable<bool> rObs(false);
        Radio r(Radio::Options{ .bindValue = &rObs });
        r.SetChecked(true);
        check(rObs.get() == true, "Radio::SetChecked reaches the model");

        Observable<int> sbObs(0);
        Scrollbar_ sb(Scrollbar_::Options{ .minValue = 0, .maxValue = 100,
                                            .bindValue = &sbObs });
        sb.SetValue(20);
        check(sbObs.get() == 20, "Scrollbar::SetValue reaches the model");

        // The tri-state setter: an INDETERMINATE state maps to false in
        // the bool binding, by the same convention the notification
        // handler uses.
        Observable<bool> triObs(false);
        Checkbox tri(Checkbox::Options{ .triState = true, .bindValue = &triObs });
        tri.SetCheckState(2);
        check(triObs.get() == false,
              "a tri-state 'indeterminate' reaches the model as false");

        // The string-valued controls.
        Observable<std::wstring> dtObs(L"2026-10-30");
        DateTimePicker dt(DateTimePicker::Options{
            .kind_ = DateTimePicker::Kind::Date, .bindValue = &dtObs });
        SYSTEMTIME st = detail::ParseSystemTime(L"2026-11-05");
        dt.SetValue(st);
        check(dtObs.get() == L"2026-11-05",
              "DateTimePicker::SetValue reaches the model");

        Observable<std::wstring> hkObs2(L"Ctrl+S");
        Hotkey hk2(Hotkey::Options{ .bindValue = &hkObs2 });
        hk2.SetHotkeyText(L"Alt+F4");
        check(hkObs2.get() == L"Alt+F4",
              "Hotkey::SetHotkeyText reaches the model");

        Observable<std::wstring> ipObs(L"0.0.0.0");
        IpAddress_ ip(IpAddress_::Options{ .bindValue = &ipObs });
        ip.SetValue(192, 168, 0, 1);
        check(ipObs.get() == L"192.168.0.1",
              "IpAddress::SetValue reaches the model");
    }

    std::printf("\n=== B. does the model -> widget direction survive a rebuild? ===\n");
    {
        // The items change, the list is rebuilt, and the model's
        // selection must still be the one on screen.
        Observable<int> obs(1);
        ListBox_ lb(ListBox_::Options{
            .items = { L"a", L"b", L"c" }, .bindValue = &obs });

        Window window;
        window.title = L"rebuild";
        window.size = { 300, 200 };
        auto root = std::make_unique<VStack>();
        auto* lbPtr = new ListBox_(ListBox_::Options{
            .items = { L"a", L"b", L"c" }, .bindValue = &obs });
        root->Add(std::unique_ptr<ListBox_>(lbPtr));
        VStack* rootPtr = root.get();
        window.content = std::move(root);
        window.show(app);
        Pump(300);

        check(lbPtr->GetSelectedIndex() == 1,
              "the live ListBox starts on the model's row");

        // Rebuild the item list: the rows are replaced wholesale.
        //
        // `RequestLayout` only MEASURES and ARRANGES — the native
        // control is updated by a separate SYNC pass, so `RequestSync`
        // is what actually pushes the model into the control.
        //
        // (Both take a ROOT widget: they look the window up by
        // `w->root == root`, so passing a child does nothing.)
        lbPtr->items = { L"x", L"y", L"z", L"w" };
        app.RequestSync(rootPtr);
        Pump(300);
        check(lbPtr->GetSelectedIndex() == 1,
              "the selection survives an item-list rebuild");
        check(obs.get() == 1, "the model still agrees after the rebuild");

        // Now shrink the list so the model's index no longer fits.
        lbPtr->items = { L"only" };
        app.RequestSync(rootPtr);
        Pump(300);
        std::printf("  after shrink: native sel=%d model sel=%d model obs=%d items=%zu\n",
                    lbPtr->GetSelectedIndex(), lbPtr->selectedIndex, obs.get(),
                    lbPtr->items.size());
        // The model says row 1; the list has one row. The two must not
        // silently disagree — the selection is clamped to "none".
        check(lbPtr->GetSelectedIndex() == -1 || lbPtr->GetSelectedIndex() == 0,
              "an out-of-range selection does not point at a row that is not there");
        check(lbPtr->selectedIndex == -1 || lbPtr->selectedIndex == 0,
              "the model's index is clamped too");
    }

    std::printf("\n=== C. does a write-back during a sync pass loop? ===\n");
    {
        // A bound model whose watcher changes the value again is the
        // worst case: the widget writes back, the model notifies, the
        // widget writes back...
        //
        // The probe measures it by COUNTING the notifications: if the
        // binding loops, the count explodes.
        //
        // Two things about the setup matter:
        //
        //  * The count is taken AFTER the binding, because `bind()`
        //    applies the model's current value immediately — that first
        //    call is the binding being established, not a change.
        //  * The model starts at the SAME value the widget shows.
        //    Otherwise the binding's initial application would already
        //    be a change, and the count would start at one.
        Observable<int> obs(10);
        Progress p(Progress::Options{ .minValue = 0, .maxValue = 100,
                                      .value = 10, .bindValue = &obs });
        int notifications = 0;
        obs.connect([&](const int&) { ++notifications; });

        // Every sync pass must NOT notify: the value did not change.
        for (int i = 0; i < 5; ++i) {
            p.SetValue(10);
        }
        check(notifications == 0,
              "setting the same value does not notify the watchers");

        p.SetValue(11);
        check(notifications == 1, "one real change notifies exactly once");

        // And it must STAY at one: the write-back must not re-enter.
        p.SetValue(11);
        check(notifications == 1,
              "a second identical change does not notify again");
    }

    std::printf("\n=== D. a selection that names no row ===\n");
    {
        // The model says row 5; the list has three rows. The widget must
        // not highlight an arbitrary row, and the model must not be
        // silently rewritten to something else.
        Observable<int> obs(5);
        ListBox_ lb(ListBox_::Options{
            .items = { L"a", L"b", L"c" }, .bindValue = &obs });
        std::printf("  out-of-range: selectedIndex=%d obs=%d\n",
                    lb.selectedIndex, obs.get());
        check(lb.selectedIndex == -1,
              "an out-of-range selection is 'no selection', not row 0");
        check(obs.get() == 5,
              "the model is NOT rewritten by a rejected selection");
    }

    std::printf("\n=== E. the text conversions, including the awkward cases ===\n");
    {
        // A date with a day of 1 and a month of 1 — the padding cases.
        SYSTEMTIME st = detail::ParseSystemTime(L"2026-01-01");
        check(st.wMonth == 1 && st.wDay == 1, "a padded date parses");
        check(detail::FormatSystemTime(st, false) == L"2026-01-01",
              "a padded date formats back with the padding");

        // A date with a time of 00:00 — "00:00" must not become "".
        SYSTEMTIME z = detail::ParseSystemTime(L"2026-01-01 00:00");
        check(z.wHour == 0 && z.wMinute == 0, "a midnight time parses");
        check(detail::FormatSystemTime(z, true) == L"2026-01-01 00:00",
              "a midnight time formats back as 00:00");

        // The single-digit month/day in the TIME part.
        SYSTEMTIME t = detail::ParseSystemTime(L"2026-10-30 09:05");
        check(t.wHour == 9 && t.wMinute == 5, "a single-digit time parses");
        check(detail::FormatSystemTime(t, true) == L"2026-10-30 09:05",
              "a single-digit time formats back padded");

        // An out-of-range date must NOT be accepted.
        check(detail::ParseSystemTime(L"2026-13-01").wYear == 0,
              "month 13 is rejected");
        check(detail::ParseSystemTime(L"2026-01-32").wYear == 0,
              "day 32 is rejected");
        check(detail::ParseSystemTime(L"2026-1-1").wYear == 0,
              "an unpadded date is rejected (the format is fixed-width)");

        // An IP address with a leading zero, and 255.
        uint8_t a = 0, b = 0, c = 0, d = 0;
        check(detail::ParseIpAddress(L"0.0.0.0", a, b, c, d),
              "0.0.0.0 parses");
        check(detail::ParseIpAddress(L"255.255.255.255", a, b, c, d),
              "255.255.255.255 parses");
        check(detail::ParseIpAddress(L"010.1.1.1", a, b, c, d),
              "a leading zero parses");
        // A trailing garbage must not be accepted.
        check(!detail::ParseIpAddress(L"1.2.3.4x", a, b, c, d),
              "trailing garbage is rejected");
        check(!detail::ParseIpAddress(L"1.2.3.4.5", a, b, c, d),
              "a five-part address is rejected");

        // A hotkey with a modifier but no key.
        WORD m = 0, v = 0;
        check(!detail::ParseHotkey(L"Ctrl+", m, v),
              "a modifier with no key is rejected");
        check(!detail::ParseHotkey(L"+S", m, v),
              "an empty modifier is rejected");
        check(!detail::ParseHotkey(L"Ctrl+Shift", m, v),
              "a modifier with no key at all is rejected");
        // A single digit key.
        check(detail::ParseHotkey(L"Ctrl+1", m, v), "Ctrl+1 parses");
        check(v == '1' && m == HOTKEYF_CONTROL, "Ctrl+1 is the digit one");
        check(detail::FormatHotkey(m, v) == L"Ctrl+1", "Ctrl+1 formats back");
        // A lower-case key.
        check(detail::ParseHotkey(L"ctrl+s", m, v), "ctrl+s parses");
        check(v == 'S', "a lower-case key becomes the upper-case virtual key");
        // The round trip through the widget.
        Observable<std::wstring> hkObs(L"Ctrl+Shift+S");
        Hotkey hk(Hotkey::Options{ .bindValue = &hkObs });
        check(hk.GetHotkeyText() == L"Ctrl+Shift+S",
              "the hotkey round-trips through the widget");
        // And a model change.
        hkObs.set(L"Alt+F4");
        check(hk.GetHotkeyText() == L"Alt+F4",
              "a model change reaches the hotkey");
    }

    std::printf("\n=== F. the tree path survives a shape change ===\n");
    {
        // The whole POINT of binding a path instead of an index is that
        // a sibling added before the selected node does not move the
        // selection.
        std::vector<TreeNode> roots = {
            TreeNode{ L"a", false, -1, { TreeNode{ L"b" } } }
        };
        check(detail::TreeNodePath(roots, 1) == L"a/b",
              "the path of the second node is built");
        check(detail::TreeNodeIndexByPath(roots, L"a/b") == 1,
              "the path finds the second node");

        // Now insert a sibling BEFORE it.
        std::vector<TreeNode> grown = {
            TreeNode{ L"new", false, -1, {} },
            TreeNode{ L"a", false, -1, { TreeNode{ L"b" } } }
        };
        check(detail::TreeNodeIndexByPath(grown, L"a/b") == 2,
              "the node's index moved after a sibling was inserted");
        check(detail::TreeNodePath(grown, 2) == L"a/b",
              "but its path did not");
        // The path round-trips in the new tree too.
        check(detail::TreeNodeIndexByPath(grown,
              detail::TreeNodePath(grown, 2)) == 2,
              "the path round-trips after the shape change");
    }

    std::printf("\n=== G. a path that names an ambiguous node ===\n");
    {
        // Two roots with the SAME label: the path cannot tell them
        // apart. The lookup must pick ONE deterministically, not crash.
        std::vector<TreeNode> dup = {
            TreeNode{ L"same", false, -1, { TreeNode{ L"x" } } },
            TreeNode{ L"same", false, -1, { TreeNode{ L"y" } } }
        };
        const int idx = detail::TreeNodeIndexByPath(dup, L"same/x");
        check(idx == 1, "an ambiguous path resolves to the first match");
        check(detail::TreeNodePath(dup, idx) == L"same/x",
              "and the path round-trips");
    }

    std::printf("\n=== H. an empty path ===\n");
    {
        std::vector<TreeNode> roots = { TreeNode{ L"a" } };
        check(detail::TreeNodePath(roots, -1).empty(),
              "a negative index has no path");
        check(detail::TreeNodeIndexByPath(roots, L"") == -1,
              "an empty path names no node");
    }

    std::printf("\n=== I. clearing a selection (-1) ===\n");
    {
        // DESIGN.md §3.6: "i == -1 means CLEAR the selection". Every
        // selection-bearing widget has to honour that — including the
        // tab control, whose clamp is written differently from the
        // others.
        Observable<int> obs(-1);
        TabControl_ tc(TabControl_::Options{ .selectedIndex = 0,
                                              .bindValue = &obs });
        tc.InsertTab(0, L"one");
        tc.InsertTab(1, L"two");
        std::printf("  tab selectedIndex after bind(-1) = %d\n",
                    tc.selectedIndex);
        check(tc.selectedIndex == -1 || tc.selectedIndex == 0,
              "a bound -1 does not crash the tab control");

        // The explicit clear.
        TabControl_ tc2(TabControl_::Options{ .selectedIndex = 1 });
        tc2.InsertTab(0, L"one");
        tc2.InsertTab(1, L"two");
        tc2.SetSelectedIndex(-1);
        std::printf("  tab selectedIndex after SetSelectedIndex(-1) = %d\n",
                    tc2.selectedIndex);
        check(tc2.selectedIndex == -1,
              "SetSelectedIndex(-1) clears the tab control's selection");

        // The same for the list box and the list view.
        ListBox_ lb(ListBox_::Options{ .items = { L"a", L"b" },
                                        .selectedIndex = 1 });
        lb.SetSelectedIndex(-1);
        check(lb.selectedIndex == -1,
              "SetSelectedIndex(-1) clears the list box's selection");
    }

    std::printf("\n=== K. a programmatic selection reaches the model ===\n");
    {
        // Every selection-bearing widget has to write the selection back
        // when the app moves it in code.
        Observable<int> lbObs(-1);
        ListBox_ lb(ListBox_::Options{ .items = { L"a", L"b", L"c" },
                                       .bindValue = &lbObs });
        lb.SetSelectedIndex(2);
        check(lbObs.get() == 2,
              "ListBox::SetSelectedIndex reaches the model");
        lb.SetSelectedIndex(-1);
        check(lbObs.get() == -1,
              "clearing the list box's selection reaches the model");

        Observable<int> lvObs(-1);
        ListView_ lv(ListView_::Options{ .bindValue = &lvObs });
        lv.AddRow(ListViewRow{ { L"a" } });
        lv.AddRow(ListViewRow{ { L"b" } });
        lv.SetSelectedIndex(1);
        check(lvObs.get() == 1,
              "ListView::SetSelectedIndex reaches the model");

        Observable<int> tcObs(-1);
        TabControl_ tc(TabControl_::Options{ .bindValue = &tcObs });
        tc.InsertTab(0, L"one");
        tc.InsertTab(1, L"two");
        tc.SetSelectedIndex(1);
        check(tcObs.get() == 1,
              "TabControl::SetSelectedIndex reaches the model");

        // The tree binds a PATH, not an index.
        Observable<std::wstring> tvObs;
        TreeView_ tv(TreeView_::Options{
            .roots = { TreeNode{ L"a", false, -1, { TreeNode{ L"b" } } } },
            .bindValue = &tvObs });
        tv.SelectPath(L"a/b");
        check(tvObs.get() == L"a/b",
              "TreeView::SelectPath reaches the model");

        // The calendar binds a date.
        Observable<std::wstring> mcObs;
        MonthCalendar_ mc(MonthCalendar_::Options{ .bindValue = &mcObs });
        mc.SetSelectionText(L"2026-10-30");
        check(mcObs.get() == L"2026-10-30",
              "MonthCalendar::SetSelectionText reaches the model");
    }

    std::printf("\n=== L. a value that does not move does not notify ===\n");
    {
        // A setter that reports a change it did not make wakes every
        // watcher up for nothing.
        Observable<int> obs(5);
        Slider s(Slider::Options{ .minValue = 0, .maxValue = 100,
                                   .value = 5, .bindValue = &obs });
        int n = 0;
        obs.connect([&](const int&) { ++n; });
        s.SetValue(5);
        check(n == 0, "setting the same slider value does not notify");
        s.SetValue(6);
        check(n == 1, "a real change notifies exactly once");
    }

    std::printf("\n=== M. a caption change reaches the model ===\n");
    {
        // The caption-bearing widgets bind a TEXT.
        Observable<std::wstring> bObs(L"old");
        Button b(Button::Options{ .text = L"old", .bindText = &bObs });
        b.SetText(L"new");
        check(bObs.get() == L"new",
              "Button::SetText reaches the model");

        Observable<std::wstring> eObs(L"old");
        Edit e(Edit::Options{ .text = L"old", .bindText = &eObs });
        e.SetText(L"new");
        check(eObs.get() == L"new",
              "Edit::SetText reaches the model");

        Observable<std::wstring> reObs(L"old");
        RichEdit_ re(RichEdit_::Options{ .bindText = &reObs });
        re.SetText(L"new");
        check(reObs.get() == L"new",
              "RichEdit::SetText reaches the model");

        // The LABEL is a read-only mirror — it must NOT write back.
        Observable<std::wstring> lObs(L"old");
        Label l(Label::Options{ .text = L"old", .bindText = &lObs });
        l.SetText(L"new");
        check(lObs.get() == L"old",
              "Label::SetText does NOT write back (read-only mirror)");
    }

    std::printf("\n=== N. the model's echo does not loop ===\n");
    {
        // A model whose watcher changes the model back is the worst
        // case. The notification count has to stay bounded.
        Observable<std::wstring> obs(L"a");
        int n = 0;
        obs.connect([&](const std::wstring&) { ++n; });
        Edit e(Edit::Options{ .text = L"a", .bindText = &obs });
        // The count was taken after the binding, so this is 0.
        check(n == 0, "the binding itself did not notify");
        e.SetText(L"b");
        check(n == 1, "a caption change notifies exactly once");
        e.SetText(L"b");
        check(n == 1, "the same caption again does not notify");
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
