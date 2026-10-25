// Functional probe: TreeView::AddNode must add to the RIGHT parent.
//
// `AddNode` resolves the parent's model node by DFS index and appends the
// new node to that node's children. The walk it uses counts "node first,
// then its children", which matches the index space the rest of the SDK
// uses:
//
//     for (auto& nn : v) {
//         if (cur == targetIdx) return &nn;
//         ++cur;                              // this node
//         TreeNode* r = find(nn.children);    // then its children
//         if (r) return r;
//     }
//
// The probe adds a child to a node that is NOT the first root, and checks
// that the new node landed under the right parent.
//
// The tree:
//
//     0: Root A
//     1: Root B          <- the new node is added here
//
// After AddNode, Root B must have one child, and Root A must have none.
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

    TreeNode a{ L"Root A" };
    TreeNode b{ L"Root B" };

    auto tree = std::make_unique<TreeView>();
    tree->roots.push_back(a);
    tree->roots.push_back(b);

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
    if (tv->nodeHandles.size() < 2) { std::printf("not enough handles\n"); return 1; }

    // Add a child under "Root B" (DFS index 1).
    HTREEITEM parentB = tv->nodeHandles[1];
    TreeNode child{ L"New Child" };
    HTREEITEM added = tv->AddNode(child, parentB);

    check(added != nullptr, "AddNode returned a handle");

    check(tv->roots.size() == 2, "the root count is unchanged");
    check(tv->roots[0].children.empty(), "Root A did not get the child");
    check(tv->roots[1].children.size() == 1, "Root B got the child");
    if (tv->roots[1].children.size() == 1)
        check(tv->roots[1].children[0].text == L"New Child",
              "the child's text landed in the model");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
