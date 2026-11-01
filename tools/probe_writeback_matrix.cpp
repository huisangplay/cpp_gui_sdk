// Bug-hunt probe #6: every bound widget's programmatic setter reaches
// its model.
//
// The SDK's contract (DESIGN.md §3.6) is that a bound model OWNS the
// value, in BOTH directions:
//
//   * the model changes  -> the widget shows it,
//   * the widget changes -> the model learns it.
//
// The second half has to happen for EVERY programmatic setter, not
// just the ones that happen to be covered elsewhere. A setter that
// updates the screen but not the model leaves the two disagreeing, and
// the next sync pass pulls the model back — so the change the caller
// made silently does not stick.
//
// This probe walks every value-bearing widget and checks that its
// programmatic setter reaches the bound Observable, and that a setter
// THAT CHANGES NOTHING does NOT notify.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-72s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    Application app;

    std::printf("=== A. Button: SetText reaches the model ===\n");
    {
        Observable<std::wstring> obs(L"before");
        Button b(Button::Options{ .text = L"before", .bindText = &obs });
        b.SetText(L"after");
        check(obs.get() == L"after", "Button::SetText reaches the model");

        int notified = 0;
        obs.connect([&](const std::wstring&) { ++notified; });
        b.SetText(L"after");
        check(notified == 0, "an unchanged Button::SetText does not notify");
    }

    std::printf("\n=== B. Edit: SetText reaches the model ===\n");
    {
        Observable<std::wstring> obs(L"before");
        Edit e(Edit::Options{ .text = L"before", .bindText = &obs });
        e.SetText(L"after");
        check(obs.get() == L"after", "Edit::SetText reaches the model");
    }

    std::printf("\n=== C. ComboBox: SetSelectedIndex reaches the model ===\n");
    {
        Observable<std::wstring> obs;
        ComboBox_ cb(ComboBox_::Options{ .items = {L"one", L"two", L"three"},
                                          .bindText = &obs });
        cb.SetSelectedIndex(2);
        check(obs.get() == L"three", "ComboBox::SetSelectedIndex reaches the model");

        int notified = 0;
        obs.connect([&](const std::wstring&) { ++notified; });
        cb.SetSelectedIndex(2);
        check(notified == 0, "an unchanged ComboBox selection does not notify");
    }

    std::printf("\n=== D. ListBox: SetSelectedIndex reaches the model ===\n");
    {
        Observable<int> obs(-1);
        ListBox_ lb(ListBox_::Options{ .items = {L"a", L"b", L"c"},
                                       .bindValue = &obs });
        lb.SetSelectedIndex(1);
        check(obs.get() == 1, "ListBox::SetSelectedIndex reaches the model");
    }

    std::printf("\n=== E. ListView: SetSelectedIndex reaches the model ===\n");
    {
        Observable<int> obs(-1);
        ListView_ lv(ListView_::Options{ .bindValue = &obs });
        lv.columns.push_back(ListViewColumn{ .text = L"C1" });
        lv.items.push_back(ListViewRow{ .cells = {L"row1"} });
        lv.items.push_back(ListViewRow{ .cells = {L"row2"} });
        lv.SetSelectedIndex(1);
        check(obs.get() == 1, "ListView::SetSelectedIndex reaches the model");
    }

    std::printf("\n=== F. TreeView: SelectPath reaches the model ===\n");
    {
        Observable<std::wstring> obs;
        TreeView_ tv(TreeView_::Options{ .bindValue = &obs });
        tv.roots.push_back(TreeNode(L"root"));
        tv.roots[0].children.push_back(TreeNode(L"leaf"));
        tv.SelectPath(L"root/leaf");
        check(obs.get() == L"root/leaf", "TreeView::SelectPath reaches the model");
    }

    std::printf("\n=== G. TabControl: SetSelectedIndex reaches the model ===\n");
    {
        Observable<int> obs(-1);
        TabControl_ tc(TabControl_::Options{ .bindValue = &obs });
        tc.tabs.push_back(TabPage{ .title = L"one" });
        tc.tabs.push_back(TabPage{ .title = L"two" });
        tc.SetSelectedIndex(1);
        check(obs.get() == 1, "TabControl::SetSelectedIndex reaches the model");
    }

    std::printf("\n=== H. Slider / Scrollbar: SetValue reaches the model ===\n");
    {
        Observable<int> sObs(0), bObs(0);
        Slider s(Slider::Options{ .minValue = 0, .maxValue = 100,
                                   .bindValue = &sObs });
        s.SetValue(42);
        check(sObs.get() == 42, "Slider::SetValue reaches the model");

        Scrollbar_ sb(Scrollbar_::Options{ .minValue = 0, .maxValue = 100,
                                           .bindValue = &bObs });
        sb.SetValue(7);
        check(bObs.get() == 7, "Scrollbar::SetValue reaches the model");
    }

    std::printf("\n=== I. Checkbox / Radio: the checked state reaches the model ===\n");
    {
        Observable<bool> cObs(false), rObs(false);
        Checkbox c(Checkbox::Options{ .text = L"C", .bindValue = &cObs });
        c.SetChecked(true);
        check(cObs.get() == true, "Checkbox::SetChecked reaches the model");

        Radio r(Radio::Options{ .text = L"R", .bindValue = &rObs });
        r.SetChecked(true);
        check(rObs.get() == true, "Radio::SetChecked reaches the model");
    }

    std::printf("\n=== J. IpAddress / MonthCalendar / DateTimePicker ===\n");
    {
        Observable<std::wstring> ipObs;
        IpAddress_ ip(IpAddress_::Options{ .bindValue = &ipObs });
        ip.SetValueText(L"10.0.0.5");
        check(ipObs.get() == L"10.0.0.5", "IpAddress::SetValueText reaches the model");

        Observable<std::wstring> mcObs;
        MonthCalendar_ mc(MonthCalendar_::Options{ .bindValue = &mcObs });
        mc.SetSelectionText(L"2026-03-04");
        check(mcObs.get() == L"2026-03-04",
              "MonthCalendar::SetSelectionText reaches the model");

        Observable<std::wstring> dtObs;
        DateTimePicker dt(DateTimePicker::Options{ .bindValue = &dtObs });
        SYSTEMTIME st{};
        st.wYear = 2026; st.wMonth = 11; st.wDay = 5;
        dt.SetValue(st);
        check(dtObs.get() == L"2026-11-05",
              "DateTimePicker::SetValue reaches the model");
    }

    std::printf("\n=== K. Hotkey: SetHotkeyText reaches the model ===\n");
    {
        Observable<std::wstring> obs;
        Hotkey hk(Hotkey::Options{ .bindValue = &obs });
        hk.SetHotkeyText(L"Alt+F4");
        check(obs.get() == L"Alt+F4", "Hotkey::SetHotkeyText reaches the model");
    }

    std::printf("\n=== L. RichEdit: SetText reaches the model ===\n");
    {
        Observable<std::wstring> obs;
        RichEdit_ re(RichEdit_::Options{ .bindText = &obs });
        re.SetText(L"hello");
        check(obs.get() == L"hello", "RichEdit::SetText reaches the model");
    }

    std::printf("\n=== M. no setter notifies when nothing changed ===\n");
    {
        Observable<int> obs(5);
        Slider s(Slider::Options{ .minValue = 0, .maxValue = 100,
                                   .bindValue = &obs });
        s.SetValue(5);
        int notified = 0;
        obs.connect([&](const int&) { ++notified; });
        s.SetValue(5);
        check(notified == 0, "an unchanged Slider::SetValue does not notify");
    }
    {
        Observable<std::wstring> obs(L"same");
        Edit e(Edit::Options{ .text = L"same", .bindText = &obs });
        e.SetText(L"same");
        int notified = 0;
        obs.connect([&](const std::wstring&) { ++notified; });
        e.SetText(L"same");
        check(notified == 0, "an unchanged Edit::SetText does not notify");
    }
    {
        Observable<std::wstring> obs(L"same");
        Button b(Button::Options{ .text = L"same", .bindText = &obs });
        b.SetText(L"same");
        int notified = 0;
        obs.connect([&](const std::wstring&) { ++notified; });
        b.SetText(L"same");
        check(notified == 0, "an unchanged Button::SetText does not notify");
    }

    std::printf("\n=== N. a bound widget still shows what the model says ===\n");
    {
        Observable<int> obs(0);
        Slider s(Slider::Options{ .minValue = 0, .maxValue = 100,
                                   .bindValue = &obs });
        obs.set(33);
        check(s.value == 33, "the model drives the slider's value");
    }
    {
        Observable<std::wstring> obs(L"model");
        Button b(Button::Options{ .text = L"initial", .bindText = &obs });
        check(b.text == L"model", "the model drives the button's caption");
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
