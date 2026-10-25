// Functional probe: TreeView::RemoveNode must remove the RIGHT model node.
//
// `RemoveNode` finds the model node by DFS index and erases it. The
// recursion that did the erasing had a bug: after recursing into a
// node's children it did NOT advance the DFS counter by the number of
// nodes it visited, and its `return` only unwound ONE level.
//
//     std::function<void(std::vector<TreeNode>&)> removeAt =
//         [&](std::vector<TreeNode>& v) {
//         for (size_t i = 0; i < v.size(); ++i) {
//             if (cur == targetIdx) { v.erase(v.begin() + i); return; }
//             ++cur;
//             removeAt(v[i].children);   // <- cur not advanced by the
//         }                              //    number of children visited
//     };
//
// The result: removing a node that was NOT the first child removed the
// WRONG model node — typically the node's own sibling — and the model
// and the view drifted apart permanently.
//
// The probe builds a tree with a nested subtree and TWO roots, removes a
// node from inside the subtree, and checks that exactly one node
// disappeared.
//
// The tree:
//
//     0: Root
//     1:   Child A
//     2:     Grandchild 1      <- removed
//     3:     Grandchild 2
//     4:   Child B
//     5: Second Root
//
// Removing index 2 must leave: Root, Child A (with Grandchild 2),
// Child B, Second Root — 5 nodes, not 4.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-52s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

int CountNodes(const std::vector<TreeNode>& roots) {
    int n = 0;
    for (auto& r : roots) n += 1 + CountNodes(r.children);
    return n;
}

bool HasNode(const std::vector<TreeNode>& roots, const wchar_t* text) {
    for (auto& r : roots) {
        if (r.text == text) return true;
        if (HasNode(r.children, text)) return true;
    }
    return false;
}
} // namespace

int main() {
    Application app;

    TreeNode root{ L"Root", false, -1, {
        TreeNode{ L"Child A", false, -1, {
            TreeNode{ L"Grandchild 1" },
            TreeNode{ L"Grandchild 2" },
        }},
        TreeNode{ L"Child B" },
    }};
    TreeNode secondRoot{ L"Second Root" };

    auto tree = std::make_unique<TreeView>();
    tree->roots.push_back(root);
    tree->roots.push_back(secondRoot);

    Window window;
    window.title = L"probe";
    window.size = { 500, 400 };
    auto layout = std::make_unique<VStack>();
    layout->Add(std::move(tree));
    window.content = std::move(layout);
    window.show(app);

    TreeView* tv = nullptr;
    for (auto& w : app.windows) {
        detail::WalkDeep(w->root, [&](Widget& c) {
            if (!tv && c.kind() && wcscmp(c.kind(), L"TreeView") == 0)
                tv = static_cast<TreeView*>(&c);
        });
        break;
    }
    if (!tv) { std::printf("no treeview found\n"); return 1; }
    if (tv->nodeHandles.size() < 3) { std::printf("not enough handles\n"); return 1; }

    check(CountNodes(tv->roots) == 6, "the model starts with 6 nodes");

    // The handle for "Grandchild 1" is DFS index 2.
    HTREEITEM target = tv->nodeHandles[2];
    tv->RemoveNode(target);

    check(!HasNode(tv->roots, L"Grandchild 1"), "the removed node is gone");
    check(HasNode(tv->roots, L"Grandchild 2"), "the sibling node survived");
    check(HasNode(tv->roots, L"Child B"), "the uncle node survived");
    check(HasNode(tv->roots, L"Second Root"), "the second root survived");
    check(CountNodes(tv->roots) == 5, "exactly one node was removed");

    // The model's index space must still line up with the view's, so the
    // handle/index mapping is rebuilt consistently.
    check(tv->nodeHandles.size() == 5, "the handle index was rebuilt");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
