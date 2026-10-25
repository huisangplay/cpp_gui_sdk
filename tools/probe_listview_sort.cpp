// Functional probe: ListView::SortRows must keep the SELECTED ROW selected.
//
// The sort reorders the model, so the row's INDEX changes. The selection
// has to follow the ROW, not the index.
//
// The old code identified the row by comparing its cells:
//
//     if (items[i].cells == selRow.cells) { selectedIndex = i; ... }
//
// That matches the FIRST row with the same cells, so with duplicate rows
// the selection lands on the wrong one — and the user sees a different row
// highlighted than the one they sorted on.
//
// The probe builds a list with two identical rows, selects the SECOND one,
// sorts, and checks that the selection stayed on the second one.
//
// The check is on the INDEX the SDK reports, read back from the model.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-52s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    Application app;

    auto list = std::make_unique<ListView>();
    list->columns.push_back({ L"Name" });
    list->columns.push_back({ L"Qty" });

    // Two rows with IDENTICAL cells, so the identity test cannot tell them
    // apart, plus one distinct row.
    list->items.push_back({ { L"Widget", L"10" } });
    list->items.push_back({ { L"Widget", L"10" } });   // the duplicate
    list->items.push_back({ { L"Alpha",  L"1"  } });

    Window window;
    window.title = L"probe";
    window.size = { 500, 300 };
    auto root = std::make_unique<VStack>();
    root->Add(std::move(list));
    window.content = std::move(root);
    window.show(app);

    // Find the ListView back. It is the only child of the VStack.
    ListView* lv = nullptr;
    for (auto& w : app.windows) {
        detail::WalkDeep(w->root, [&](Widget& c) {
            if (!lv && c.kind() && wcscmp(c.kind(), L"ListView") == 0)
                lv = static_cast<ListView*>(&c);
        });
        break;
    }
    if (!lv) { std::printf("no listview found\n"); return 1; }

    // Select the SECOND duplicate (index 1).
    lv->SetSelectedIndex(1);

    // Sort by column 0 ascending. "Alpha" sorts first, so the duplicates
    // move to indices 1 and 2 — and their relative order is preserved by
    // the stable sort, so the selected row should now be at index 2.
    lv->SortRows(0, true);

    check(lv->selectedIndex == 2,
          "the selection followed the row, not the index");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
