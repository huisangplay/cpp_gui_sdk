// probe_listbox_multiselect.cpp
//
// Category A4 — the ListBox's multi-selection binding.
//
// What this pins down:
//
//   1. The selected SET can be bound to a model (`bindMulti`).
//   2. A change in the model reaches the control.
//   3. The user's pick is written back into the model.
//   4. The caret index (`bindValue`) and the selected SET are two
//      independent things — a user can select three items with Ctrl,
//      and the caret is on one of them.
//
// The user's pick is simulated the way Win32 delivers it: the control
// sends LBN_SELCHANGE, and the SDK reads the selection back with
// LB_GETSEL.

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

    Observable<std::vector<int>> selection{ { 1, 3 } };

    auto lb = std::make_unique<ListBox_>();
    lb->multiSelect = true;
    lb->items = { L"zero", L"one", L"two", L"three", L"four" };

    auto root = std::make_unique<VStack>();
    root->Add(std::move(lb));
    Window w;
    w.title = L"lb-multi";
    w.size  = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    auto* v = dynamic_cast<ListBox_*>(app.windows.back()->root->children[0].get());
    if (!v) { std::printf("  FAIL the list box was not created\n"); return 1; }

    std::printf("ListBox multi-selection\n");

    // ── the binding applies the model's value ──────────────────────────
    v->bindMulti(&selection);
    // The binding applies the model's CURRENT value immediately.
    const std::vector<int> sel = v->GetSelectedIndices();
    check(sel.size() == 2, "the model's two indices are selected");
    check(sel.size() == 2 && sel[0] == 1 && sel[1] == 3,
          "the right indices are selected");

    // ── the API agrees with the control ────────────────────────────────
    check(v->IsSelected(1) && v->IsSelected(3), "IsSelected agrees");
    check(!v->IsSelected(0) && !v->IsSelected(2), "the others are not selected");

    // ── a change in the model reaches the control ──────────────────────
    selection.set(std::vector<int>{ 0, 2, 4 });
    // The binding's watcher fires synchronously on `set`.
    const std::vector<int> sel2 = v->GetSelectedIndices();
    check(sel2.size() == 3, "the new model value is selected");
    check(sel2.size() == 3 && sel2[0] == 0 && sel2[1] == 2 && sel2[2] == 4,
          "the right three indices are selected");
    check(!v->IsSelected(1), "the old selection is gone");

    // ── an out-of-range index is ignored ───────────────────────────────
    selection.set(std::vector<int>{ 1, 99 });
    const std::vector<int> sel3 = v->GetSelectedIndices();
    check(sel3.size() == 1 && sel3[0] == 1,
          "an out-of-range index is ignored");

    // ── an empty set clears the selection ──────────────────────────────
    selection.set(std::vector<int>{});
    check(v->GetSelectedIndices().empty(), "an empty set clears the selection");

    // ── the user's pick is written back ────────────────────────────────
    //
    // The user selects items 2 and 4 in the control; the SDK reads the
    // selection back and writes it into the model.
    ::SendMessageW(v->hwnd, LB_SETSEL, TRUE, (LPARAM)2);
    ::SendMessageW(v->hwnd, LB_SETSEL, TRUE, (LPARAM)4);
    ::SendMessageW(v->hwnd, LB_SETCURSEL, (WPARAM)2, 0);
    ::SendMessageW(app.windows.back()->hwnd, WM_COMMAND,
        MAKEWPARAM(0, LBN_SELCHANGE), (LPARAM)v->hwnd);

    const std::vector<int>& model = selection.get();
    check(model.size() == 2, "the model holds the user's two picks");
    check(model.size() == 2 && model[0] == 2 && model[1] == 4,
          "the model holds the right indices");

    // ── the caret and the set are independent ──────────────────────────
    //
    // The caret is on item 2, but the set has two members. Both models
    // can be bound at once, and they do not fight.
    //
    // The caret model is bound with the index the caret is actually on —
    // a model that says -1 means "nothing is the caret", and binding it
    // applies that.
    Observable<int> caret(2);
    v->bind(&caret);
    check(caret.get() == 2, "the caret model holds the caret index");
    check(v->GetSelectedIndex() == 2, "the control's caret is on item 2");
    // The SET is untouched by the caret binding.
    const std::vector<int>& stillTwo = selection.get();
    check(stillTwo.size() == 2 && stillTwo[0] == 2 && stillTwo[1] == 4,
          "the selected set is untouched by the caret binding");

    // And a change in the caret model reaches the control.
    caret.set(4);
    check(v->GetSelectedIndex() == 4, "the caret model change reaches the control");

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
