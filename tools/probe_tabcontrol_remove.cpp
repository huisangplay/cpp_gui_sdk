// Functional probe: TabControl model/view synchronization.
//
// The TabControl keeps a MODEL (`selectedIndex` + the `tabs` vector) next
// to the native SysTabControl32 (which owns the tab strip and its own
// current selection). Three defects were found:
//
//  1. OnCreate never pushed the model's `selectedIndex` into the native
//     control. The native control always started on tab 0, while the
//     model's `selectedIndex` (say 2) decided which BODY was made
//     visible. Result: the tab strip highlighted tab 0 while the panel
//     showed tab 2's content, and clicking tab 0 changed nothing.
//
//  2. RemoveTab did not adjust `selectedIndex` when a tab BEFORE the
//     selected one was removed. Removing tab 0 from a 5-tab control with
//     tab 3 selected left the model at 3 — a DIFFERENT tab.
//
//  3. RemoveTab did not re-apply the body visibility. When the SELECTED
//     tab was removed, the newly selected tab's body was still hidden
//     from the previous OnAfterSync pass, so the panel went blank.
//
// The probe drives the real native control and inspects both sides.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-56s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// Is the body of tab `i` actually visible on screen?
bool BodyVisible(TabControl* tc, int i) {
    bool anyVisible = false;
    if (!tc->tabs[i].body) return false;
    detail::WalkDeep(tc->tabs[i].body.get(), [&](Widget& cw) {
        if (cw.hwnd && IsWindowVisible(cw.hwnd)) anyVisible = true;
    });
    return anyVisible;
}

TabControl* FindTabs(Application& app) {
    TabControl* tc = nullptr;
    for (auto& w : app.windows) {
        detail::WalkDeep(w->root, [&](Widget& c) {
            if (!tc && c.kind() && wcscmp(c.kind(), L"TabControl") == 0)
                tc = static_cast<TabControl*>(&c);
        });
        break;
    }
    return tc;
}
} // namespace

int main() {
    Application app;

    // ---- five tabs, third one selected from the start -------------------
    auto tabs = std::make_unique<TabControl>();
    for (int i = 0; i < 5; ++i) {
        TabPage page;
        page.title = L"Tab " + std::to_wstring(i);
        auto body = std::make_unique<VStack>();
        body->Add(Label{ Label::Options{ .text = L"Body " + std::to_wstring(i) } });
        page.body = std::move(body);
        tabs->tabs.push_back(std::move(page));
    }
    tabs->selectedIndex = 2;

    Window window;
    window.title = L"probe";
    window.size = { 640, 480 };
    auto layout = std::make_unique<VStack>();
    layout->Add(std::move(tabs));
    window.content = std::move(layout);
    window.show(app);

    TabControl* tc = FindTabs(app);
    if (!tc) { std::printf("no tabcontrol found\n"); return 1; }

    // ---- 1. the native control must adopt the model's selection --------
    check(tc->GetSelectedIndex() == 2,
          "the native control honours the model's selectedIndex");
    check(tc->GetSelectedIndex() == tc->selectedIndex,
          "model and native selection agree after creation");
    check(BodyVisible(tc, 2), "the selected tab's body is visible");
    check(!BodyVisible(tc, 0), "an unselected tab's body is hidden");

    // ---- 2. removing an EARLIER tab keeps the same tab selected ---------
    tc->RemoveTab(0);
    check(tc->GetTabCount() == 4, "one tab was removed");
    check(tc->selectedIndex == 1,
          "the model follows the selected tab when an earlier one goes");
    check(tc->GetSelectedIndex() == 1,
          "the native selection follows the model");
    check(BodyVisible(tc, 1), "the selected tab's body stays visible");

    // ---- 3. removing the SELECTED tab reveals a neighbour ---------------
    tc->RemoveTab(1);   // this was the selected one
    check(tc->GetTabCount() == 3, "the selected tab was removed");
    check(tc->selectedIndex >= 0 && tc->selectedIndex < 3,
          "the model still points at a real tab");
    check(tc->GetSelectedIndex() == tc->selectedIndex,
          "model and native selection agree after removing the selection");
    check(BodyVisible(tc, tc->selectedIndex),
          "the newly selected tab's body is shown, not a blank panel");

    // ---- 4. removing the LAST tab clamps the selection ------------------
    tc->RemoveTab(2);
    tc->RemoveTab(1);
    tc->RemoveTab(0);
    check(tc->GetTabCount() == 0, "all tabs were removed");
    check(tc->selectedIndex == 0 || tc->selectedIndex == -1,
          "the model index is sane when no tabs are left");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
