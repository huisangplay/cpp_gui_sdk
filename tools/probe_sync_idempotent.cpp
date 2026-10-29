// Is a sync pass IDEMPOTENT?
//
// A sync pass pushes the model into the native controls. It must only
// change something when the MODEL changed — otherwise every layout pass
// (a window resize, a focus change, a click) would issue native
// operations for no reason.
//
// The symptom of a non-idempotent push is subtle: the control still looks
// right, but it re-positions itself, re-runs its non-client layout, or
// loses a piece of state the user had set (the caret, the sort indicator,
// the expansion state).
//
// So: snapshot every child window's rectangle, run a sync pass, and
// compare. Any window that moved was moved for no reason.

#include "../gui.hpp"
#include <cstdio>
#include <map>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

// Every descendant window's rectangle, keyed by its handle.
static std::map<HWND, RECT> Snapshot(HWND root) {
    std::map<HWND, RECT> out;
    ::EnumChildWindows(root, [](HWND h, LPARAM lp) -> BOOL {
        auto* m = reinterpret_cast<std::map<HWND, RECT>*>(lp);
        RECT r{};
        ::GetWindowRect(h, &r);
        (*m)[h] = r;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&out));
    return out;
}

static void Compare(const std::map<HWND, RECT>& before,
                    const std::map<HWND, RECT>& after,
                    const char* what) {
    bool moved = false;
    for (const auto& kv : before) {
        auto it = after.find(kv.first);
        if (it == after.end()) {
            std::printf("      a window disappeared\n");
            moved = true;
            break;
        }
        if (it->second.left != kv.second.left || it->second.top != kv.second.top ||
            it->second.right != kv.second.right || it->second.bottom != kv.second.bottom) {
            std::printf("      a window moved: (%ld,%ld,%ld,%ld) -> (%ld,%ld,%ld,%ld)\n",
                        (long)kv.second.left, (long)kv.second.top,
                        (long)kv.second.right, (long)kv.second.bottom,
                        (long)it->second.left, (long)it->second.top,
                        (long)it->second.right, (long)it->second.bottom);
            moved = true;
            break;
        }
    }
    if (!moved && before.size() != after.size()) {
        std::printf("      the window count changed: %zu -> %zu\n",
                    before.size(), after.size());
        moved = true;
    }
    check(!moved, what);
}

// Build a window with one of every interesting widget, sync it twice and
// compare the two snapshots.
static void SyncTwiceIsStable(const char* what, void (*build)(Widget* root)) {
    Application app;
    auto root = std::make_unique<VStack>();
    build(root.get());
    Window w; w.title = L"idem"; w.size = { 800, 600 }; w.content = std::move(root);
    w.show(app);

    // One sync to settle everything.
    app.syncAll(*app.windows.back());
    const std::map<HWND, RECT> before = Snapshot(app.windows.back()->hwnd);

    app.syncAll(*app.windows.back());
    const std::map<HWND, RECT> after = Snapshot(app.windows.back()->hwnd);

    Compare(before, after, what);
}

static void BuildTabControl(Widget* root) {
    auto tc = std::make_unique<TabControl_>();
    for (int i = 0; i < 3; ++i) {
        TabPage p; p.title = L"Tab " + std::to_wstring(i);
        auto body = std::make_unique<VStack>();
        auto lbl = std::make_unique<Label>();
        lbl->text = L"page " + std::to_wstring(i);
        body->Add(std::move(lbl));
        p.body = std::move(body);
        tc->tabs.push_back(std::move(p));
    }
    root->Add(std::move(tc));
}

static void BuildGroupBox(Widget* root) {
    auto gb = std::make_unique<GroupBox_>();
    gb->title = L"box";
    auto body = std::make_unique<VStack>();
    auto lbl = std::make_unique<Label>();
    lbl->text = L"inside";
    body->Add(std::move(lbl));
    gb->body = std::move(body);
    root->Add(std::move(gb));
}

static void BuildScrollView(Widget* root) {
    auto sv = std::make_unique<ScrollView_>();
    auto body = std::make_unique<VStack>();
    auto lbl = std::make_unique<Label>();
    lbl->text = L"scrolled";
    body->Add(std::move(lbl));
    sv->body = std::move(body);
    root->Add(std::move(sv));
}

static void BuildListView(Widget* root) {
    auto lv = std::make_unique<ListView_>();
    lv->columns.push_back(ListViewColumn{ L"Name", 150 });
    lv->columns.push_back(ListViewColumn{ L"Qty", 60, Align::Right });
    lv->items.push_back(ListViewRow{ { L"alpha", L"1" } });
    lv->items.push_back(ListViewRow{ { L"beta",  L"2" } });
    root->Add(std::move(lv));
}

static void BuildTreeView(Widget* root) {
    auto tv = std::make_unique<TreeView_>();
    tv->roots.push_back(TreeNode{ L"root", false, -1, { TreeNode{ L"child" } } });
    root->Add(std::move(tv));
}

static void BuildMixed(Widget* root) {
    auto gb = std::make_unique<GroupBox_>();
    gb->title = L"box";
    auto body = std::make_unique<VStack>();
    auto e = std::make_unique<Edit>();
    e->text = L"hello";
    body->Add(std::move(e));
    auto cb = std::make_unique<ComboBox_>();
    cb->items = { L"one", L"two" };
    body->Add(std::move(cb));
    gb->body = std::move(body);
    root->Add(std::move(gb));

    auto lv = std::make_unique<ListView_>();
    lv->columns.push_back(ListViewColumn{ L"C", 100 });
    lv->items.push_back(ListViewRow{ { L"v" } });
    root->Add(std::move(lv));
}

int main() {
    SyncTwiceIsStable("a TabControl does not move its windows on a second sync",
                      BuildTabControl);
    SyncTwiceIsStable("a GroupBox does not move its windows on a second sync",
                      BuildGroupBox);
    SyncTwiceIsStable("a ScrollView does not move its windows on a second sync",
                      BuildScrollView);
    SyncTwiceIsStable("a ListView does not move its windows on a second sync",
                      BuildListView);
    SyncTwiceIsStable("a TreeView does not move its windows on a second sync",
                      BuildTreeView);
    SyncTwiceIsStable("a mixed tree does not move its windows on a second sync",
                      BuildMixed);

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
