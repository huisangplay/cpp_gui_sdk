// Functional probe: inserting an item BEFORE the selected one must keep the
// selection pointing at the SAME ITEM.
//
// Inserting at position i shifts every later item down by one, so a
// selection at i+1 becomes i. The native control adjusts its own selection
// index when it inserts; if the SDK's model does NOT adjust `selectedIndex`
// to match, the two disagree — and the model's index is what the SDK
// reports through `onSelect` and what `OnSync` pushes back into the
// control, so the visible selection SNAPS to a different row.
//
// The probe inserts an item in front of the selection in a ComboBox, a
// ListBox and a ListView, and checks that the model and the native control
// still agree AND that the selected ITEM (not just the index) is unchanged.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    Application app;

    // ---- ComboBox ------------------------------------------------------
    auto combo = std::make_unique<ComboBox>();
    combo->items = { L"Alpha", L"Beta", L"Gamma" };
    combo->selectedIndex = 2;                       // "Gamma"

    // ---- ListBox -------------------------------------------------------
    auto list = std::make_unique<ListBox>();
    list->items = { L"Alpha", L"Beta", L"Gamma" };
    list->selectedIndex = 2;                        // "Gamma"

    // ---- ListView ------------------------------------------------------
    auto lv = std::make_unique<ListView>();
    lv->columns.push_back({ L"Name" });
    lv->items.push_back({ { L"Alpha" } });
    lv->items.push_back({ { L"Beta" } });
    lv->items.push_back({ { L"Gamma" } });
    lv->selectedIndex = 2;                          // "Gamma"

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

    // Sanity: the model and the control agree to begin with.
    check(cb->selectedIndex == 2 && cb->GetItemCount() == 3,
          "combo starts with the third item selected");
    check(lb->selectedIndex == 2, "list starts with the third item selected");
    check(lvp->selectedIndex == 2, "listview starts with the third row selected");

    // ---- insert in front of the selection --------------------------------
    cb->InsertItem(0, L"New first");
    check(cb->selectedIndex == 3,
          "combo model follows the selected item when one is inserted before it");
    check(cb->GetItemCount() == 4, "combo has the new item");
    check(cb->GetItemText(cb->selectedIndex) == L"Gamma",
          "combo still has 'Gamma' selected");

    lb->InsertItem(0, L"New first");
    check(lb->selectedIndex == 3,
          "list model follows the selected item when one is inserted before it");
    check(lb->GetItemText(lb->selectedIndex) == L"Gamma",
          "list still has 'Gamma' selected");

    lvp->InsertRow(0, { { L"New first" } });
    check(lvp->selectedIndex == 3,
          "listview model follows the selected row when one is inserted before it");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
