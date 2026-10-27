// Contract probe: a PROGRAMMATIC TreeView selection must not emit onSelect.
//
// DESIGN.md §3.6 states the selection contract for every list-like control:
// user-driven changes emit, programmatic ones do not. TreeView::Select() is
// programmatic — it is the SDK-side "point the caret at this node" call —
// but it issued TVM_SELECTITEM straight at the control, which replies with
// TVN_SELCHANGED, which the handler turned into an onSelect emission.
//
// The same applied to RemoveNode(): deleting the selected node makes the
// control relocate the caret, and that relayed as a user pick.
//
// Both are checked here, plus the one thing that must still work: a real
// user selection (simulated with TVM_SELECTITEM issued outside the SDK)
// MUST still emit.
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

    TreeNode r0; r0.text = L"alpha";
    TreeNode r1; r1.text = L"beta";
    TreeNode r2; r2.text = L"gamma";
    auto tv = std::make_unique<TreeView>(TreeView::Options{});
    tv->roots = { r0, r1, r2 };
    TreeView* tree = tv.get();

    int emitted = 0;
    int lastIndex = -99;
    tree->onSelect.connect([&](const SelectEvent& e) {
        ++emitted;
        lastIndex = e.index;
    });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(tv));

    Window window;
    window.title = L"probe_treeview_select";
    window.size = { 400, 400 };
    window.content = std::move(root);
    window.show(app);

    if (!tree->hwnd) { std::printf("no treeview\n"); return 1; }

    // ---- 1. Programmatic Select() must not emit -------------------------
    tree->Select(tree->GetRoot());           // select "alpha"
    emitted = 0; lastIndex = -99;
    HTREEITEM b = tree->GetNextSiblingNode(tree->GetRoot());
    if (!b) { std::printf("no second root\n"); return 1; }
    tree->Select(b);
    check(emitted == 0, "Select() to another node does not emit onSelect");
    check(tree->GetSelection() == b, "Select() really moved the native caret");

    // ---- 2. A user-driven selection MUST still emit ---------------------
    emitted = 0; lastIndex = -99;
    HTREEITEM g = tree->GetNextSiblingNode(b);
    ::SendMessageW(tree->hwnd, TVM_SELECTITEM, TVGN_CARET, (LPARAM)g);
    check(emitted == 1, "a user selection emits onSelect exactly once");
    check(lastIndex == 2, "the emitted index is the DFS index of the node");

    // ---- 3. RemoveNode of the selected node must not emit ---------------
    emitted = 0; lastIndex = -99;
    tree->RemoveNode(g);
    check(emitted == 0, "RemoveNode of the selected node does not emit");

    // ---- 4. The suppression is scoped, not global ----------------------
    //
    // After the two suppressed calls above, a real user selection must
    // STILL emit. A flag that leaked (left set) would silence every
    // subsequent user pick — the opposite failure, and the one that is
    // easy to introduce by returning early without clearing.
    //
    // The target is whichever node the caret is NOT already on: deleting
    // the selected node makes the control relocate the caret to a
    // neighbour by itself, so selecting that neighbour would be a no-op
    // and the probe would measure nothing.
    emitted = 0; lastIndex = -99;
    HTREEITEM a = tree->GetRoot();
    HTREEITEM b2 = a ? tree->GetNextSiblingNode(a) : nullptr;
    if (!a || !b2) { std::printf("not enough nodes left\n"); return 1; }
    const HTREEITEM target = (tree->GetSelection() == a) ? b2 : a;
    const int wantIndex = (target == a) ? 0 : 1;
    ::SendMessageW(tree->hwnd, TVM_SELECTITEM, TVGN_CARET, (LPARAM)target);
    check(emitted == 1, "a user selection after the suppressed ones still emits");
    check(lastIndex == wantIndex, "and it still reports the right DFS index");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
