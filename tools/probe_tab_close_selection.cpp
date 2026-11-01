// probe_tab_close_selection.cpp
//
// Clicking a tab's close button must NOT change the selection.
//
// The SDK's comment on the close-button click handler says:
//
//   "The click landed on a close button. The tab control would ALSO
//    move the selection, so the message is consumed here and the
//    selection is left where it was."
//
// But the handler intercepts WM_LBUTTONUP, and a Win32 tab control
// moves the selection on WM_LBUTTONDOWN — the UP message is just where
// the mouse is released. So by the time the SDK sees WM_LBUTTONUP the
// selection has ALREADY moved, and the notification (TCN_SELCHANGE)
// has already fired.
//
// The visible symptom: clicking the X on the SECOND tab selects the
// second tab (and fires onSelect) before the app ever hears about the
// close. An app that closes the tab then finds the selection pointing
// at a tab that no longer exists.
//
// This probe drives a real mouse-down / mouse-up sequence at the X of
// the SECOND tab and checks that the selection did not move.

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

    std::printf("Tab close button: does clicking the X move the selection?\n");

    auto tabs = std::make_unique<TabControl_>();
    tabs->closeButton = true;
    tabs->tabs.push_back(TabPage{ L"One",   nullptr });
    tabs->tabs.push_back(TabPage{ L"Two",   nullptr });
    tabs->tabs.push_back(TabPage{ L"Three", nullptr });
    tabs->selectedIndex = 0;

    auto root = std::make_unique<VStack>();
    root->Add(std::move(tabs));

    Window w;
    w.title = L"tab close selection";
    w.size  = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    HWND top = app.windows.back()->hwnd;

    // Find the tab control widget in the tree.
    TabControl_* tc = nullptr;
    for (auto& winRef : app.windows) {
        auto* win = winRef.get();
        detail::Walk(win->root, [&](Widget& wd) {
            if (!tc && wd.kind() && wcscmp(wd.kind(), L"TabControl") == 0) {
                tc = static_cast<TabControl_*>(&wd);
            }
        });
        if (tc) break;
    }
    check(tc != nullptr, "the tab control widget was found");
    if (!tc) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    HWND hwnd = tc->hwnd;
    check(hwnd != nullptr, "the tab control has a native window");
    if (!hwnd) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    // The X of the SECOND tab — the one that is NOT selected.
    RECT r{};
    ::SendMessageW(hwnd, TCM_GETITEMRECT, 1, (LPARAM)&r);
    const int btn = detail::TabCloseButtonSize();
    const int bx = r.right - btn - detail::DipToPx(2) + btn / 2;
    const int by = r.top + ((r.bottom - r.top) - btn) / 2 + btn / 2;

    // Watch what the SDK reports.
    int closedIndex = -1;
    int selectCount = 0;
    tc->onTabClose.connect([&](const SelectEvent& e) { closedIndex = e.index; });
    tc->onSelect.connect([&](const SelectEvent&) { ++selectCount; });

    const int before = tc->selectedIndex;
    check(before == 0, "the first tab is selected to begin with");

    // A real click is DOWN then UP. The SDK only intercepts the UP, so
    // the DOWN is what actually moves the selection.
    ::SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(bx, by));
    ::SendMessageW(hwnd, WM_LBUTTONUP,   0,          MAKELPARAM(bx, by));

    std::printf("  after the click: selectedIndex=%d closedIndex=%d onSelect fired %d time(s)\n",
                tc->selectedIndex, closedIndex, selectCount);

    check(closedIndex == 1, "onTabClose reports the tab that was clicked");

    // The whole point: the selection must not have moved.
    check(tc->selectedIndex == before,
          "clicking the X did NOT move the selection");
    check(selectCount == 0,
          "clicking the X did NOT fire onSelect for the closed tab");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
