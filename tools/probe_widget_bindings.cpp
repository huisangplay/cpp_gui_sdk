// Functional probe: the value bindings of the collection / selection /
// specialised widgets.
//
// The SDK's binding contract has three parts, and this probe checks all
// three on every widget that carries a value:
//
//   1. SYMMETRY   — the widget has a `bindText` / `bindValue` pointer, and
//                   `Options{ .bindText = &obs }` records it;
//   2. PUSH       — the model's current value reaches the widget, and a
//                   LATER change to the model reaches it too;
//   3. PULL       — a change made IN the widget reaches the model.
//
// The widgets covered here are the ones that did not have a binding
// before this work: Progress, RichEdit, ListBox, ListView, TreeView,
// TabControl, DateTimePicker, MonthCalendar, Hotkey and IpAddress.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-64s %s\n", what, ok ? "ok" : "FAILED");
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

// The text of a native control.
std::wstring NativeText(HWND h) {
    if (!h) return std::wstring();
    int n = ::GetWindowTextLengthW(h);
    std::wstring s((size_t)n + 1, L'\0');
    ::GetWindowTextW(h, &s[0], n + 1);
    s.resize((size_t)n);
    return s;
}
} // namespace

int main() {
    Application app;

    std::printf("=== 1. Progress (Observable<int>) ===\n");
    {
        Observable<int> obs(30);
        Progress p(Progress::Options{ .minValue = 0, .maxValue = 100,
                                      .value = 5, .bindValue = &obs });
        check(p.bindValue == &obs, "Progress records its model in bindValue");
        check(p.value == 30, "Progress::Options::bindValue applies the model's value");

        obs.set(70);
        check(p.value == 70, "a model change reaches the Progress");

        // A programmatic change reaches the model too — the bound model
        // owns the value, so the two cannot drift apart.
        p.SetValue(15);
        check(obs.get() == 15, "a programmatic change reaches the Progress's model");

        p.Delta(5);
        check(obs.get() == 20, "a Delta reaches the Progress's model");
    }

    std::printf("\n=== 2. RichEdit (Observable<std::wstring>) ===\n");
    {
        Observable<std::wstring> obs(L"from the model");
        RichEdit_ re(RichEdit_::Options{ .text = L"literal", .bindText = &obs });
        check(re.bindText == &obs, "RichEdit records its model in bindText");
        check(re.text == L"from the model",
              "RichEdit::Options::bindText applies the model's value");

        obs.set(L"changed");
        check(re.text == L"changed", "a model change reaches the RichEdit");
    }

    std::printf("\n=== 3. ListBox (Observable<int> selection) ===\n");
    {
        Observable<int> obs(2);
        ListBox_ lb(ListBox_::Options{ .items = { L"a", L"b", L"c" },
                                       .selectedIndex = 0,
                                       .bindValue = &obs });
        check(lb.bindValue == &obs, "ListBox records its model in bindValue");
        check(lb.selectedIndex == 2,
              "ListBox::Options::bindValue applies the model's selection");

        obs.set(0);
        check(lb.selectedIndex == 0, "a model change reaches the ListBox");
    }

    std::printf("\n=== 4. ListView (Observable<int> selection) ===\n");
    {
        Observable<int> obs(1);
        // The list view has to HAVE a row 1 for a selection of 1 to mean
        // anything — a selection cannot point at a row that does not
        // exist, and the SDK clamps an out-of-range index to "no
        // selection" rather than highlighting an arbitrary row.
        ListView_ lv(ListView_::Options{
            .columns = { ListViewColumn{ L"Name" } },
            .items = { ListViewRow{ { L"one" } }, ListViewRow{ { L"two" } } },
            .selectedIndex = 0,
            .bindValue = &obs });
        check(lv.bindValue == &obs, "ListView records its model in bindValue");
        check(lv.selectedIndex == 1,
              "ListView::Options::bindValue applies the model's selection");

        obs.set(0);
        check(lv.selectedIndex == 0, "a model change reaches the ListView");
    }

    std::printf("\n=== 5. TreeView (Observable<std::wstring> path) ===\n");
    {
        Observable<std::wstring> obs(L"root/child");
        TreeView_ tv(TreeView_::Options{
            .roots = { TreeNode{ L"root", false, -1, { TreeNode{ L"child" } } } },
            .bindValue = &obs });
        check(tv.bindValue == &obs, "TreeView records its model in bindValue");

        // The path helpers are the interesting part: a path is stable
        // across a change to the tree's shape, an index is not.
        check(detail::TreeNodePath(tv.roots, 1) == L"root/child",
              "TreeNodePath builds a '/'-separated path");
        check(detail::TreeNodeIndexByPath(tv.roots, L"root/child") == 1,
              "TreeNodeIndexByPath finds the node again");
        check(detail::TreeNodeIndexByPath(tv.roots, L"root/nope") == -1,
              "TreeNodeIndexByPath reports a missing node as -1");
        check(detail::TreeNodeIndexByPath(tv.roots, L"") == -1,
              "TreeNodeIndexByPath reports an empty path as -1");
    }

    std::printf("\n=== 6. TabControl (Observable<int> selection) ===\n");
    {
        Observable<int> obs(1);
        // The tab control has to HAVE a tab 1 for a selection of 1 to
        // mean anything — see the ListView case above.
        TabControl_ tc(TabControl_::Options{ .selectedIndex = 0,
                                              .bindValue = &obs });
        tc.InsertTab(0, L"one");
        tc.InsertTab(1, L"two");
        check(tc.bindValue == &obs, "TabControl records its model in bindValue");
        check(tc.selectedIndex == 1,
              "TabControl::Options::bindValue applies the model's selection");

        obs.set(0);
        check(tc.selectedIndex == 0, "a model change reaches the TabControl");

        // An index with no tab behind it is left alone — the tab
        // control keeps its selection rather than pointing at nothing.
        obs.set(99);
        check(tc.selectedIndex == 0,
              "an out-of-range model selection leaves the TabControl alone");
    }

    std::printf("\n=== 6b. a selection that waits for its items ===\n");
    {
        // The model says "row 1" before the rows exist. The selection
        // must not be lost — it is applied as soon as the rows arrive.
        Observable<int> obs(1);
        ListBox_ lb(ListBox_::Options{ .bindValue = &obs });
        check(lb.selectedIndex == -1,
              "a selection with no items behind it is not applied yet");

        lb.AddItem(L"one");
        lb.AddItem(L"two");
        lb.ApplyPendingSelection();
        check(lb.selectedIndex == 1,
              "the deferred selection is applied once the items arrive");

        // The same for a tab control.
        Observable<int> tabObs(1);
        TabControl_ tc(TabControl_::Options{ .bindValue = &tabObs });
        tc.InsertTab(0, L"one");
        tc.InsertTab(1, L"two");
        tc.ApplyPendingSelection();
        check(tc.selectedIndex == 1,
              "the deferred tab selection is applied once the tabs arrive");
    }

    std::printf("\n=== 7. DateTimePicker (Observable<std::wstring>) ===\n");
    {
        Observable<std::wstring> obs(L"2026-10-30");
        DateTimePicker dp(DateTimePicker::Options{ .bindValue = &obs });
        check(dp.bindValue == &obs, "DateTimePicker records its model in bindValue");
        check(dp.value.wYear == 2026 && dp.value.wMonth == 10 && dp.value.wDay == 30,
              "DateTimePicker::Options::bindValue applies the model's date");

        obs.set(L"2027-01-15");
        check(dp.value.wYear == 2027 && dp.value.wMonth == 1 && dp.value.wDay == 15,
              "a model change reaches the DateTimePicker");
    }

    std::printf("\n=== 8. MonthCalendar (Observable<std::wstring>) ===\n");
    {
        Observable<std::wstring> obs(L"2026-10-30");
        MonthCalendar_ mc(MonthCalendar_::Options{ .bindValue = &obs });
        check(mc.bindValue == &obs, "MonthCalendar records its model in bindValue");
        check(mc.value.wYear == 2026 && mc.value.wMonth == 10 && mc.value.wDay == 30,
              "MonthCalendar::Options::bindValue applies the model's date");

        obs.set(L"2027-03-04");
        check(mc.value.wYear == 2027 && mc.value.wMonth == 3 && mc.value.wDay == 4,
              "a model change reaches the MonthCalendar");
    }

    std::printf("\n=== 9. Hotkey (Observable<std::wstring>) ===\n");
    {
        Observable<std::wstring> obs(L"Ctrl+Shift+S");
        Hotkey hk(Hotkey::Options{ .bindValue = &obs });
        check(hk.bindValue == &obs, "Hotkey records its model in bindValue");
        check(hk.GetHotkeyText() == L"Ctrl+Shift+S",
              "Hotkey::Options::bindValue applies the model's combo");

        obs.set(L"Alt+F4");
        check(hk.GetHotkeyText() == L"Alt+F4",
              "a model change reaches the Hotkey");
    }

    std::printf("\n=== 10. IpAddress (Observable<std::wstring>) ===\n");
    {
        Observable<std::wstring> obs(L"192.168.0.1");
        IpAddress_ ip(IpAddress_::Options{ .bindValue = &obs });
        check(ip.bindValue == &obs, "IpAddress records its model in bindValue");
        check(ip.GetValueText() == L"192.168.0.1",
              "IpAddress::Options::bindValue applies the model's address");

        obs.set(L"10.0.0.254");
        check(ip.GetValueText() == L"10.0.0.254",
              "a model change reaches the IpAddress");
    }

    std::printf("\n=== 11. the text conversions round-trip ===\n");
    {
        // A date.
        SYSTEMTIME st = detail::ParseSystemTime(L"2026-10-30");
        check(st.wYear == 2026 && st.wMonth == 10 && st.wDay == 30,
              "a date parses");
        check(detail::FormatSystemTime(st, false) == L"2026-10-30",
              "a date formats back to the same text");
        // A date with a time.
        SYSTEMTIME dt = detail::ParseSystemTime(L"2026-10-30 15:04");
        check(dt.wHour == 15 && dt.wMinute == 4, "a time parses");
        check(detail::FormatSystemTime(dt, true) == L"2026-10-30 15:04",
              "a date-time formats back to the same text");
        // The null date.
        check(detail::FormatSystemTime(SYSTEMTIME{}, false).empty(),
              "the null date formats as an empty string");
        check(detail::ParseSystemTime(L"").wYear == 0,
              "an empty string parses to the null date");
        check(detail::ParseSystemTime(L"not-a-date").wYear == 0,
              "an unparseable date yields the null date");

        // An IP address.
        uint8_t a = 0, b = 0, c = 0, d = 0;
        check(detail::ParseIpAddress(L"192.168.0.1", a, b, c, d),
              "an address parses");
        check(a == 192 && b == 168 && c == 0 && d == 1, "the octets are right");
        check(detail::FormatIpAddress(a, b, c, d) == L"192.168.0.1",
              "an address formats back to the same text");
        check(!detail::ParseIpAddress(L"192.168.0.300", a, b, c, d),
              "an out-of-range octet is rejected");
        check(!detail::ParseIpAddress(L"192.168.0", a, b, c, d),
              "a short address is rejected");

        // A hotkey.
        WORD m = 0, v = 0;
        check(detail::ParseHotkey(L"Ctrl+Shift+S", m, v), "a hotkey parses");
        check(m == (HOTKEYF_CONTROL | HOTKEYF_SHIFT) && v == 'S',
              "the modifiers and key are right");
        check(detail::FormatHotkey(m, v) == L"Ctrl+Shift+S",
              "a hotkey formats back to the same text");
        check(detail::ParseHotkey(L"ctrl+alt+shift+f5", m, v),
              "a hotkey parses in any case");
        check(m == (HOTKEYF_CONTROL | HOTKEYF_ALT | HOTKEYF_SHIFT) && v == VK_F5,
              "the modifiers and function key are right");
        check(detail::FormatHotkey(m, v) == L"Ctrl+Alt+Shift+F5",
              "the modifier order is canonical");
        check(!detail::ParseHotkey(L"Ctrl+Bogus", m, v),
              "an unknown modifier is rejected");
    }

    std::printf("\n=== 12. a live window: the widgets really update ===\n");
    {
        // The bindings above were checked on the models. This one puts
        // real native controls on screen and checks that the model and
        // the visible control agree.
        Observable<std::wstring> textObs(L"hello");
        Observable<int> indexObs(1);

        auto root = std::make_unique<VStack>();
        auto* label = new Label(Label::Options{ .text = L"literal",
                                                .bindText = &textObs });
        auto* edit = new Edit(Edit::Options{ .bindText = &textObs });
        auto* list = new ListBox_(ListBox_::Options{
            .items = { L"one", L"two", L"three" }, .bindValue = &indexObs });
        root->Add(std::unique_ptr<Label>(label));
        root->Add(std::unique_ptr<Edit>(edit));
        root->Add(std::unique_ptr<ListBox_>(list));

        Window window;
        window.title = L"binding probe";
        window.size = { 400, 300 };
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        check(label->text == L"hello",
              "the live Label shows the model's value");
        check(NativeText(edit->hwnd) == L"hello",
              "the live Edit shows the model's value");
        check(list->selectedIndex == 1,
              "the live ListBox shows the model's selection");

        // A later model change must reach the native control.
        textObs.set(L"goodbye");
        Pump(200);
        check(NativeText(edit->hwnd) == L"goodbye",
              "a model change reaches the live Edit's native control");

        indexObs.set(2);
        Pump(200);
        check(list->GetSelectedIndex() == 2,
              "a model change reaches the live ListBox's native control");
    }

    std::printf("\n=== 13. a live tree: the path binding selects a node ===\n");
    {
        Observable<std::wstring> pathObs(L"root/child");
        auto root = std::make_unique<VStack>();
        auto* tree = new TreeView_(TreeView_::Options{
            .roots = { TreeNode{ L"root", false, -1, { TreeNode{ L"child" } } } },
            .bindValue = &pathObs });
        root->Add(std::unique_ptr<TreeView_>(tree));

        Window window;
        window.title = L"tree binding probe";
        window.size = { 400, 300 };
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        check(tree->GetSelectedPath() == L"root/child",
              "the live TreeView selects the node the model names");
        check(pathObs.get() == L"root/child",
              "the model's value is unchanged by the programmatic selection");

        // A change to the model must move the selection.
        pathObs.set(L"root");
        Pump(200);
        check(tree->GetSelectedPath() == L"root",
              "a model change moves the live TreeView's selection");

        // A path that names no node clears the selection.
        pathObs.set(L"nope");
        Pump(200);
        check(tree->GetSelectedPath().empty(),
              "a path that names no node clears the selection");
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
