// probe_listview_mutate — a list view that is mutated or sorted keeps
// its bound model in step.
//
// The list view's `items` vector is PUBLIC and the SDK offers
// `AddRow` / `InsertRow` / `RemoveRow` / `ClearRows` / `SortRows` to
// change it.
//
// Three of those change the SELECTION INDEX as a side effect:
//
//   * `InsertRow(i, r)` — every row at or after `i` shifts down, so a
//     selection at `i` becomes `i + 1`.
//   * `RemoveRow(i)` — every row after `i` shifts up.
//   * `SortRows(...)` — the selected ROW moves to a new index.
//
// Two of those did not write the new index back to the bound model:
//
//   * `InsertRow` shifted `selectedIndex` and left `bindValue` at the
//     OLD index.
//   * `SortRows` moved the selected row and left `bindValue` at the
//     OLD index.
//
// So the model and the widget disagreed — and the next sync pass pushed
// the stale index back into the widget, undoing the caller's change.
//
// The checks below are on the MODEL and on the WIDGET together.
#include "gui.hpp"
#include <cstdio>
#include <memory>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

static ListViewRow Row(const wchar_t* a, const wchar_t* b) {
    ListViewRow r;
    r.cells = { a, b };
    return r;
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    Application app;

    // ---------------------------------------------------------------
    std::printf("Inserting a row before the selection moves the model\n");
    {
        Observable<int> model(-1);
        ListView_ lv(ListView_::Options{
            .items = { Row(L"a", L"1"), Row(L"b", L"2"), Row(L"c", L"3") },
            .bindValue = &model });
        lv.SetSelectedIndex(2);
        check(model.get() == 2, "the model starts at 2");

        // Insert at the FRONT — the selected "c" moves to index 3.
        lv.InsertRow(0, Row(L"new", L"0"));
        std::printf("    (selectedIndex=%d, model=%d)\n", lv.selectedIndex, model.get());
        check(lv.selectedIndex == 3, "the widget's index moved to 3");
        check(model.get() == 3, "the model moved to 3 as well");
    }

    // ---------------------------------------------------------------
    std::printf("\nRemoving a row before the selection moves the model\n");
    {
        Observable<int> model(-1);
        ListView_ lv(ListView_::Options{
            .items = { Row(L"a", L"1"), Row(L"b", L"2"), Row(L"c", L"3") },
            .bindValue = &model });
        lv.SetSelectedIndex(2);
        check(model.get() == 2, "the model starts at 2");

        // Remove "a" — "c" slides up to index 1.
        lv.RemoveRow(0);
        std::printf("    (selectedIndex=%d, model=%d)\n", lv.selectedIndex, model.get());
        check(lv.selectedIndex == 1, "the widget's index moved to 1");
        check(model.get() == 1, "the model moved to 1 as well");
    }

    // ---------------------------------------------------------------
    std::printf("\nSorting moves the selected row, so the model moves\n");
    {
        Observable<int> model(-1);
        ListView_ lv(ListView_::Options{
            .items = { Row(L"c", L"3"), Row(L"a", L"1"), Row(L"b", L"2") },
            .bindValue = &model });
        lv.SetSelectedIndex(0);
        check(model.get() == 0, "the model starts at 0");

        // Sort by the first column — "c" (index 0) ends up LAST.
        lv.SortRows(0, true);
        std::printf("    (selectedIndex=%d, model=%d)\n", lv.selectedIndex, model.get());
        check(lv.selectedIndex == 2, "the widget's index moved to 2");
        check(model.get() == 2, "the model moved to 2 as well");
        check(lv.items[2].cells[0] == L"c",
              "the selected row is still the same row");
    }

    // ---------------------------------------------------------------
    std::printf("\nA descending sort moves it the other way\n");
    {
        Observable<int> model(-1);
        ListView_ lv(ListView_::Options{
            .items = { Row(L"a", L"1"), Row(L"b", L"2"), Row(L"c", L"3") },
            .bindValue = &model });
        lv.SetSelectedIndex(2);
        check(model.get() == 2, "the model starts at 2");

        lv.SortRows(0, false);
        std::printf("    (selectedIndex=%d, model=%d)\n", lv.selectedIndex, model.get());
        check(lv.selectedIndex == 0, "the widget's index moved to 0");
        check(model.get() == 0, "the model moved to 0 as well");
    }

    // ---------------------------------------------------------------
    std::printf("\nClearing the rows clears the model\n");
    {
        Observable<int> model(-1);
        ListView_ lv(ListView_::Options{
            .items = { Row(L"a", L"1"), Row(L"b", L"2") },
            .bindValue = &model });
        lv.SetSelectedIndex(1);
        check(model.get() == 1, "the model starts at 1");

        lv.ClearRows();
        std::printf("    (selectedIndex=%d, model=%d)\n", lv.selectedIndex, model.get());
        check(lv.selectedIndex == -1, "the widget's index is -1");
        check(model.get() == -1, "the model is -1 as well");
    }

    // ---------------------------------------------------------------
    std::printf("\nAppending a row does not move the selection\n");
    {
        Observable<int> model(-1);
        ListView_ lv(ListView_::Options{
            .items = { Row(L"a", L"1"), Row(L"b", L"2") },
            .bindValue = &model });
        lv.SetSelectedIndex(0);
        check(model.get() == 0, "the model starts at 0");

        // AddRow appends — the selection is unaffected.
        lv.AddRow(Row(L"c", L"3"));
        std::printf("    (selectedIndex=%d, model=%d)\n", lv.selectedIndex, model.get());
        check(lv.selectedIndex == 0, "the widget's index is still 0");
        check(model.get() == 0, "the model is still 0");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
