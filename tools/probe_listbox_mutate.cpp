// Bug-hunt probe #8: a list box that is mutated keeps its model in step.
//
// The list box's `items` vector is PUBLIC, and the SDK offers
// `AddItem` / `InsertItem` / `RemoveItem` / `Clear` to change it.
//
// Three of those change the SELECTION INDEX as a side effect:
//
//   * `InsertItem(i, s)` — every item at or after `i` shifts down, so a
//     selection at `i` becomes `i + 1`.
//   * `RemoveItem(i)` — every item after `i` shifts up, so a selection
//     after `i` becomes one less. Removing the SELECTED item moves the
//     selection to its neighbour.
//   * `Clear()` — there is nothing left, so the selection is -1.
//
// The index is updated, but the BOUND MODEL is not: `bindValue` keeps
// the OLD index. So the model and the widget disagree — and the next
// sync pass pushes the stale index back into the widget, undoing the
// change the caller just made.
//
// The questions:
//
//   AG. Inserting an item BEFORE the selection moves the model too.
//   AH. Removing an item AFTER the selection moves the model too.
//   AI. Removing the SELECTED item moves the model to the neighbour.
//   AJ. Clearing the list clears the model.
#include "gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-72s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

std::string Narrow(const std::wstring& s) {
    if (s.empty()) return "(empty)";
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, s.c_str(),
                                        (int)s.size(), nullptr, 0,
                                        nullptr, nullptr);
    std::string out((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(),
                          out.data(), n, nullptr, nullptr);
    return out;
}
} // namespace

int main() {
    Application app;

    std::printf("=== AG. inserting before the selection moves the model ===\n");
    {
        Observable<int> obs(-1);
        ListBox_ lb(ListBox_::Options{ .items = {L"a", L"b", L"c"},
                                       .bindValue = &obs });
        lb.SetSelectedIndex(2);
        check(obs.get() == 2, "the model starts at 2");

        // Insert at the FRONT — the selected "c" moves to index 3.
        lb.InsertItem(0, L"new");
        std::printf("  selectedIndex=%d model=%d\n", lb.selectedIndex, obs.get());
        check(lb.selectedIndex == 3, "the widget's index moved to 3");
        check(obs.get() == 3, "the model moved to 3 as well");
    }

    std::printf("\n=== AH. removing after the selection moves the model ===\n");
    {
        Observable<int> obs(-1);
        ListBox_ lb(ListBox_::Options{ .items = {L"a", L"b", L"c"},
                                       .bindValue = &obs });
        lb.SetSelectedIndex(0);
        check(obs.get() == 0, "the model starts at 0");

        // Remove the LAST item — the selection at 0 is unaffected.
        lb.RemoveItem(2);
        std::printf("  selectedIndex=%d model=%d\n", lb.selectedIndex, obs.get());
        check(lb.selectedIndex == 0, "the widget's index is still 0");
        check(obs.get() == 0, "the model is still 0");
    }

    std::printf("\n=== AI. removing the selected item moves the model ===\n");
    {
        Observable<int> obs(-1);
        ListBox_ lb(ListBox_::Options{ .items = {L"a", L"b", L"c"},
                                       .bindValue = &obs });
        lb.SetSelectedIndex(1);
        check(obs.get() == 1, "the model starts at 1");

        // Remove the SELECTED item — "b" — and the neighbour "c" slides
        // into its place, so the selection stays at index 1.
        lb.RemoveItem(1);
        std::printf("  selectedIndex=%d model=%d\n", lb.selectedIndex, obs.get());
        check(lb.selectedIndex == 1, "the widget's index stayed at 1");
        check(obs.get() == 1, "the model stayed at 1");
    }

    std::printf("\n=== AJ. clearing the list clears the model ===\n");
    {
        Observable<int> obs(-1);
        ListBox_ lb(ListBox_::Options{ .items = {L"a", L"b", L"c"},
                                       .bindValue = &obs });
        lb.SetSelectedIndex(2);
        check(obs.get() == 2, "the model starts at 2");

        lb.Clear();
        std::printf("  selectedIndex=%d model=%d\n", lb.selectedIndex, obs.get());
        check(lb.selectedIndex == -1, "the widget's index is -1");
        check(obs.get() == -1, "the model is -1 as well");
    }

    std::printf("\n=== AK. removing an item BEFORE the selection moves the model ===\n");
    {
        Observable<int> obs(-1);
        ListBox_ lb(ListBox_::Options{ .items = {L"a", L"b", L"c"},
                                       .bindValue = &obs });
        lb.SetSelectedIndex(2);
        check(obs.get() == 2, "the model starts at 2");

        // Remove "a" — "c" slides up to index 1.
        lb.RemoveItem(0);
        std::printf("  selectedIndex=%d model=%d\n", lb.selectedIndex, obs.get());
        check(lb.selectedIndex == 1, "the widget's index moved to 1");
        check(obs.get() == 1, "the model moved to 1 as well");
    }

    std::printf("\n=== AL. ComboBox: the same, with a TEXT model ===\n");
    {
        Observable<std::wstring> obs;
        ComboBox_ cb(ComboBox_::Options{ .items = {L"a", L"b", L"c"},
                                          .bindText = &obs });
        cb.SetSelectedIndex(2);
        check(obs.get() == L"c", "the model starts with \"c\"");

        // Insert at the FRONT — "c" moves to index 3.
        cb.InsertItem(0, L"new");
        std::printf("  selectedIndex=%d model=%s\n", cb.selectedIndex,
                    Narrow(obs.get()).c_str());
        check(cb.selectedIndex == 3, "the widget's index moved to 3");
        check(obs.get() == L"c",
              "the model still names the same SELECTED item");

        // Remove the selected item — "c" is gone, so the selection moves
        // to its neighbour, "b" (which slides up into its place).
        cb.RemoveItem(3);
        std::printf("  selectedIndex=%d model=%s\n", cb.selectedIndex,
                    Narrow(obs.get()).c_str());
        check(cb.selectedIndex == 2, "the widget's index moved to 2");
        check(obs.get() == L"b", "the model names the new selection");

        // Clearing the list clears the model.
        cb.Clear();
        std::printf("  selectedIndex=%d model=%s\n", cb.selectedIndex,
                    Narrow(obs.get()).c_str());
        check(obs.get().empty(), "the model is empty when nothing is selected");
    }

    std::printf("\n=== AM. ListView: removing a row moves the model ===\n");
    {
        Observable<int> obs(-1);
        ListView_ lv(ListView_::Options{ .bindValue = &obs });
        lv.columns.push_back(ListViewColumn{ .text = L"C1" });
        lv.items.push_back(ListViewRow{ .cells = {L"row1"} });
        lv.items.push_back(ListViewRow{ .cells = {L"row2"} });
        lv.items.push_back(ListViewRow{ .cells = {L"row3"} });
        lv.SetSelectedIndex(2);
        check(obs.get() == 2, "the model starts at 2");

        // Remove the FIRST row — the selection slides up to index 1.
        lv.RemoveRow(0);
        std::printf("  selectedIndex=%d model=%d\n", lv.selectedIndex, obs.get());
        check(lv.selectedIndex == 1, "the widget's index moved to 1");
        check(obs.get() == 1, "the model moved to 1 as well");

        // Clearing the list clears the model.
        lv.ClearRows();
        std::printf("  selectedIndex=%d model=%d\n", lv.selectedIndex, obs.get());
        check(lv.selectedIndex == -1, "the widget's index is -1");
        check(obs.get() == -1, "the model is -1 as well");
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
