// Functional probe: a MenuBar declared in the CONTENT tree must still
// receive its menu commands.
//
// The menu dispatcher used to look for the MenuBar only in
// `Window::extras` (which lands in `win->children`). A MenuBar placed in
// the content tree — a VStack holding one, which is a natural thing to
// write — was never found, so every menu item silently did nothing.
//
// The probe puts a MenuBar in the content tree, sends the WM_COMMAND that
// the menu bar's own item would produce, and checks that the handler ran.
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

    bool fired = false;
    uint16_t seenModifiers = 0xFFFF;
    Point  seenPos{ -1, -1 };

    // The MenuBar lives in the CONTENT tree, not in `extras`.
    auto root = std::make_unique<VStack>();
    auto menu = std::make_unique<MenuBar>();
    MenuEntry& file = menu->menus.emplace_back();
    file.text = L"File";
    MenuItem& item = file.items.emplace_back();
    item.text = L"New";
    item.onClick.connect([&](const ClickEvent& e) {
        fired = true;
        seenModifiers = e.modifiers;
        seenPos = e.screenPos;
    });
    root->Add(std::move(menu));

    Window window;
    window.title = L"probe";
    window.size = { 400, 200 };
    window.content = std::move(root);
    window.show(app);

    // Find the window's HWND and post the command the menu item would
    // produce. The id space is owned by MenuBar::kindId: 5000 + menu*100
    // + item, so menu 0 / item 0 is 5000.
    HWND hwnd = nullptr;
    for (auto& w : app.windows) { hwnd = w->hwnd; break; }
    if (!hwnd) {
        std::printf("no window was created\n");
        return 1;
    }

    // A menu command: lParam == 0, id == 5000.
    ::SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(5000, 0), 0);

    check(fired, "a MenuBar in the content tree gets its commands");

    // The position must not be (0,0) — that is the old bug, where lParam
    // (which is 0 for a menu command) was read as the cursor position.
    check(seenPos.x != 0 || seenPos.y != 0,
          "the reported position is not (0,0)");

    // The modifiers must not be the command id's low bits.
    check(seenModifiers != (5000 & 0xFFFF),
          "the reported modifiers are not the command id");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
