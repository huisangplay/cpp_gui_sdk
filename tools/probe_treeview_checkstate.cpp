// probe_treeview_checkstate.cpp
//
// Category A2 / A3 — the TreeView's check-box state.
//
// What this pins down:
//
//   1. `TreeNode::checked` is part of the model: a node built with a
//      tick shows the tick, and the model remembers it.
//   2. The tick SURVIVES a rebuild. The tree is rebuilt from the model
//      on every structural change, so a tick that only reached the
//      native control would disappear at the next AddNode.
//   3. `SetNodeChecked` / `IsNodeChecked` agree with the control.
//   4. A user's tick is written back into the model, and `onNodeCheck`
//      fires exactly once for it.
//
// The user tick is simulated the way Win32 delivers it: the native tree
// view sends TVN_ITEMCHANGED with the state-image bits changed.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

// The native tree's state image for a node, or -1 when the node is not
// there.
static int NativeStateImage(HWND tv, HTREEITEM item) {
    const UINT state = (UINT)::SendMessageW(tv, TVM_GETITEMSTATE,
        (WPARAM)item, TVIS_STATEIMAGEMASK);
    return (int)((state & TVIS_STATEIMAGEMASK) >> 12);
}

int main() {
    Application app;

    auto tv = std::make_unique<TreeView_>();
    tv->checkboxes = true;
    TreeNode root;
    root.text = L"root";
    root.checked = false;
    TreeNode kid;
    kid.text = L"kid";
    kid.checked = true;
    root.children.push_back(kid);
    tv->roots.push_back(root);

    auto rootStack = std::make_unique<VStack>();
    rootStack->Add(std::move(tv));
    Window w;
    w.title = L"tv-checkstate";
    w.size  = { 500, 320 };
    w.content = std::move(rootStack);
    w.show(app);

    auto* t = dynamic_cast<TreeView_*>(app.windows.back()->root->children[0].get());
    if (!t) { std::printf("  FAIL the tree view was not created\n"); return 1; }

    std::printf("TreeView check state\n");

    // ── the tick reaches the control ───────────────────────────────────
    check(t->nodeHandles.size() == 2, "the tree has two nodes");
    if (t->nodeHandles.size() != 2) { std::printf("%d passed, %d failed\n", g_pass, g_fail); return 1; }
    check(NativeStateImage(t->hwnd, t->nodeHandles[1]) == 2,
          "the child node shows its tick (from the model)");
    check(NativeStateImage(t->hwnd, t->nodeHandles[0]) == 1,
          "the root node shows no tick");

    // ── the API agrees with the control ────────────────────────────────
    check(t->IsNodeChecked(1), "IsNodeChecked(1) is true");
    check(!t->IsNodeChecked(0), "IsNodeChecked(0) is false");

    // ── SetNodeChecked ─────────────────────────────────────────────────
    t->SetNodeChecked(0, true);
    check(NativeStateImage(t->hwnd, t->nodeHandles[0]) == 2,
          "SetNodeChecked(0, true) ticks the node");
    check(t->IsNodeChecked(0), "IsNodeChecked(0) is true after the set");
    check(t->roots[0].checked, "the model holds the tick");

    // ── the tick survives a rebuild ────────────────────────────────────
    //
    // The tree is rebuilt from the model on every structural change. The
    // tick has to come back.
    TreeNode extra;
    extra.text = L"extra";
    t->roots.push_back(extra);
    app.syncAll(*app.windows.back());
    check(t->nodeHandles.size() == 3, "the tree grew to three nodes");
    if (t->nodeHandles.size() != 3) { std::printf("%d passed, %d failed\n", g_pass, g_fail); return 1; }
    check(NativeStateImage(t->hwnd, t->nodeHandles[0]) == 2,
          "the root keeps its tick after a rebuild");
    check(NativeStateImage(t->hwnd, t->nodeHandles[1]) == 2,
          "the child keeps its tick after a rebuild");

    // ── a user's tick is written back into the model ───────────────────
    int checkEvents = 0;
    int lastIndex = -1;
    bool lastChecked = false;
    t->onNodeCheck.connect([&](const SelectEvent& ev) {
        ++checkEvents;
        lastIndex = ev.index;
        lastChecked = ev.checked;
    });

    // Clear the model's ticks so the notification is a real change.
    t->SetNodeChecked(0, false);
    t->SetNodeChecked(1, false);
    checkEvents = 0;

    NMTREEVIEW nm{};
    nm.hdr.hwndFrom = t->hwnd;
    nm.hdr.idFrom = 0;
    nm.hdr.code = TVN_ITEMCHANGED;
    nm.itemOld.hItem = t->nodeHandles[2];
    nm.itemOld.state = INDEXTOSTATEIMAGEMASK(1);   // was unchecked
    nm.itemNew.hItem = t->nodeHandles[2];
    nm.itemNew.state = INDEXTOSTATEIMAGEMASK(2);   // now checked
    ::SendMessageW(app.windows.back()->hwnd, WM_NOTIFY, 0, (LPARAM)&nm);

    check(checkEvents == 1, "the user's tick fires onNodeCheck exactly once");
    check(lastIndex == 2, "the event names the node that changed");
    check(lastChecked, "the event carries the NEW state");
    // The DFS index 2 is the THIRD node: root(0), kid(1), extra(2). The
    // model's `roots` is a two-level forest, so the third node is
    // roots[1] ("extra") — the DFS index and the roots index are not
    // the same space.
    check(t->roots.size() == 2 && t->roots[1].checked,
          "the model's node was updated");

    // ── an unchanged state is not reported ─────────────────────────────
    checkEvents = 0;
    NMTREEVIEW nm2 = nm;
    nm2.itemOld.state = INDEXTOSTATEIMAGEMASK(2);
    nm2.itemNew.state = INDEXTOSTATEIMAGEMASK(2);
    ::SendMessageW(app.windows.back()->hwnd, WM_NOTIFY, 0, (LPARAM)&nm2);
    check(checkEvents == 0, "an unchanged state fires nothing");

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
