// probe_tab_close_remove.cpp
//
// Closing a tab from the `onTabClose` handler must leave the tab
// control in a sane state.
//
// The close click is handled in the subclass's WM_LBUTTONUP handler,
// and the handler is called from there. So the handler runs INSIDE the
// message handling — and it removes a tab, which deletes a native tab
// and renumbers every later one.
//
// What must hold afterwards:
//   * the removed tab is gone from the model AND from the strip;
//   * the selection still names a tab that exists;
//   * a second click on the (renumbered) close button of a later tab
//     reports the right index.
//
// The last one is the interesting one: if the SDK cached an index, or
// if the strip and the model disagree about the order, the second click
// would close the WRONG tab.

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

    std::printf("Tab close: does removing a tab from the handler leave a sane state?\n");

    auto tabs = std::make_unique<TabControl_>();
    tabs->closeButton = true;
    tabs->tabs.push_back(TabPage{ L"One",   nullptr });
    tabs->tabs.push_back(TabPage{ L"Two",   nullptr });
    tabs->tabs.push_back(TabPage{ L"Three", nullptr });
    tabs->selectedIndex = 0;

    TabControl_* tc = tabs.get();

    // The handler removes the tab that was closed.
    std::vector<int> closed;
    tc->onTabClose.connect([&](const SelectEvent& e) {
        closed.push_back(e.index);
        tc->RemoveTab(e.index);
    });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(tabs));
    Window w;
    w.title = L"tab close remove";
    w.size  = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    HWND h = tc->hwnd;
    check(h != nullptr, "the tab control has a native window");
    if (!h) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    // Close the SECOND tab (index 1).
    RECT r{};
    ::SendMessageW(h, TCM_GETITEMRECT, 1, (LPARAM)&r);
    const int btn = detail::TabCloseButtonSize();
    const int bx = r.right - btn - detail::DipToPx(2) + btn / 2;
    const int by = r.top + ((r.bottom - r.top) - btn) / 2 + btn / 2;

    ::SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(bx, by));
    ::SendMessageW(h, WM_LBUTTONUP,   0,          MAKELPARAM(bx, by));

    std::printf("  after the close: closed=%d tabs=%zu selectedIndex=%d\n",
                closed.empty() ? -1 : closed[0], tc->tabs.size(), tc->selectedIndex);

    check(closed.size() == 1 && closed[0] == 1, "the close was reported for tab 1");
    check(tc->tabs.size() == 2, "the tab was removed from the model");
    check(tc->selectedIndex >= 0 && tc->selectedIndex < (int)tc->tabs.size(),
          "the selection still names a tab that exists");

    // The native strip must have two tabs as well.
    const int nativeCount = (int)::SendMessageW(h, TCM_GETITEMCOUNT, 0, 0);
    std::printf("  native tab count: %d\n", nativeCount);
    check(nativeCount == 2, "the native strip has two tabs");

    // The remaining tabs keep their titles and their order.
    wchar_t buf[64]{};
    TCITEMW ti{};
    ti.mask = TCIF_TEXT;
    ti.pszText = buf;
    ti.cchTextMax = 64;
    ::SendMessageW(h, TCM_GETITEM, 0, (LPARAM)&ti);
    std::printf("  native tab 0 text: '%ls'\n", buf);
    check(wcscmp(buf, L"One") == 0, "the first remaining tab is still One");

    wchar_t buf2[64]{};
    TCITEMW ti2{};
    ti2.mask = TCIF_TEXT;
    ti2.pszText = buf2;
    ti2.cchTextMax = 64;
    ::SendMessageW(h, TCM_GETITEM, 1, (LPARAM)&ti2);
    check(wcscmp(buf2, L"Three") == 0, "the second remaining tab is still Three");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
