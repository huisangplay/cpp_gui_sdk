// probe_treeview_checkboxes_runtime.cpp
//
// `TVS_CHECKBOXES` is a creation-time style bit: the tree view reads it
// when it is created and keeps its behaviour afterwards.
//
// The SDK pushes it with `ApplyStyleBits` — a `SetWindowLongW` style
// rewrite. That changes the style WORD. Whether the control's BEHAVIOUR
// follows is the question.
//
// Two bits in this SDK turned out to be exactly this kind of bit, where
// the style word changed and the behaviour did not:
//
//   * `LBS_EXTENDEDSEL` — the list box could not express a selected set
//     at all (DESIGN.md §16.21);
//   * `CBS_SORT` — the combo box did not sort (DESIGN.md §16.22).
//
// The tree's check box is the same shape of bit, and the tree has a
// CHECKED MODEL behind it (`TreeNode::checked`), so a mismatch would
// show up as a tick that is in the model but not on screen.
//
// The behaviour is observable: a tree with `TVS_CHECKBOXES` shows a
// check box next to every item, and `TVM_GETITEMSTATE` reports the state
// image. Without the bit the tree shows no check boxes at all.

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

    std::printf("TreeView: does turning `checkboxes` on at runtime take effect?\n");
    {
        TreeNode n;
        n.text = L"Root";
        auto tv = std::make_unique<TreeView_>();
        tv->roots.push_back(n);
        auto root = std::make_unique<VStack>();
        root->Add(std::move(tv));
        Window w; w.title = L"tree checkboxes"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        TreeView_* tree = nullptr;
        detail::Walk(app.windows.back()->root, [&](Widget& wd) {
            if (!tree && wd.kind() && wcscmp(wd.kind(), L"TreeView") == 0)
                tree = static_cast<TreeView_*>(&wd);
        });
        if (!tree || !tree->hwnd) { std::printf("  FAIL no tree view\n"); return 1; }

        std::printf("  before: style has TVS_CHECKBOXES = %s\n",
            (::GetWindowLongW(tree->hwnd, GWL_STYLE) & TVS_CHECKBOXES)
                ? "yes" : "no");

        // Turn the check boxes on, at runtime.
        tree->checkboxes = true;
        app.relayout(tree);

        std::printf("  after:  style has TVS_CHECKBOXES = %s\n",
            (::GetWindowLongW(tree->hwnd, GWL_STYLE) & TVS_CHECKBOXES)
                ? "yes" : "no");

        check((::GetWindowLongW(tree->hwnd, GWL_STYLE) & TVS_CHECKBOXES) != 0,
              "the style word reports the new bit");

        // The BEHAVIOUR: with TVS_CHECKBOXES on, an item carries a state
        // IMAGE — the check box. Reading it back tells us whether the
        // control really grew the check boxes.
        //
        // The node handle is needed, and the tree keeps its handles in
        // step with the model, so the first one names the root node.
        if (tree->nodeHandles.empty()) {
            std::printf("  FAIL no node handles\n");
            return 1;
        }
        const UINT state = (UINT)::SendMessageW(tree->hwnd, TVM_GETITEMSTATE,
            (WPARAM)tree->nodeHandles[0], TVIS_STATEIMAGEMASK);
        std::printf("  the root node's state image is 0x%02X\n",
                    (unsigned)(state & TVIS_STATEIMAGEMASK));

        // A state image of 0 means the item has NO check box — the bit
        // did not take effect in the control's behaviour.
        check((state & TVIS_STATEIMAGEMASK) != 0,
              "the node really carries a check box — the bit took effect");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
