// probe_listbox_setmodel_mutators.cpp
//
// A multi-select list box carries TWO models: the caret index
// (`bindValue`) and the selected SET (`bindSelection`).
//
// The SDK's own mutators — AddItem / InsertItem / RemoveItem / Clear —
// update the caret model but NOT the set model. So after removing a row
// the set model still names indices that have shifted, and after
// clearing the list it still names rows that no longer exist.
//
// The symptom: the model says "row 2 is selected" while the list has
// one row, and the next sync pass pushes that stale set back into the
// control.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

int main() {
    Application app;

    std::printf("ListBox: does the bound selection SET follow the mutators?\n");

    Observable<int> caret{ 0 };
    Observable<std::vector<int>> sel{ { 1, 2 } };

    auto lb = std::make_unique<ListBox_>();
    lb->items = { L"A", L"B", L"C", L"D" };
    lb->multiSelect = true;

    auto root = std::make_unique<VStack>();
    root->Add(std::move(lb));
    Window w;
    w.title = L"listbox set model";
    w.size  = { 300, 200 };
    w.content = std::move(root);
    w.show(app);

    ListBox_* lbw = nullptr;
    detail::Walk(app.windows.back()->root, [&](Widget& wd) {
        if (!lbw && wd.kind() && wcscmp(wd.kind(), L"ListBox") == 0) {
            lbw = static_cast<ListBox_*>(&wd);
        }
    });
    check(lbw != nullptr, "the list box was found");
    if (!lbw || !lbw->hwnd) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    lbw->bind(&caret);
    lbw->bindMulti(&sel);
    // The bound set has to reach the control.
    lbw->SetSelectedIndices({ 1, 2 });

    check(lbw->GetSelectedIndices().size() == 2,
          "the control has the two selected items");

    // ── RemoveItem ───────────────────────────────────────────────────
    // Removing row 0 ("A") shifts every later row down one, so the
    // selected set {1, 2} becomes {0, 1}.
    lbw->RemoveItem(0);
    std::printf("  after RemoveItem(0): model set = {");
    for (size_t i = 0; i < sel.get().size(); ++i)
        std::printf("%d%s", sel.get()[i], i + 1 < sel.get().size() ? "," : "");
    std::printf("}\n");
    {
        const std::vector<int> want = { 0, 1 };
        check(sel.get() == want,
              "the set model followed the removal's index shift");
    }

    // ── InsertItem ───────────────────────────────────────────────────
    // Inserting at row 0 shifts the other way, so {0, 1} becomes {1, 2}.
    lbw->InsertItem(0, L"Z");
    std::printf("  after InsertItem(0): model set = {");
    for (size_t i = 0; i < sel.get().size(); ++i)
        std::printf("%d%s", sel.get()[i], i + 1 < sel.get().size() ? "," : "");
    std::printf("}\n");
    {
        const std::vector<int> want = { 1, 2 };
        check(sel.get() == want,
              "the set model followed the insertion's index shift");
    }

    // ── Clear ────────────────────────────────────────────────────────
    // Nothing is left, so nothing can be selected.
    lbw->Clear();
    std::printf("  after Clear(): model set size = %zu\n", sel.get().size());
    check(sel.get().empty(),
          "the set model was cleared with the list");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
