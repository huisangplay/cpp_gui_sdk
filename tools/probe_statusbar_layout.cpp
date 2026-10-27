// Functional probe: an overlay Statusbar must be ARRANGED, not just measured.
//
// layoutRoot() reserves a bottom strip for every `Statusbar` in
// `win->children` (the ones that come from `Window::overlays`) — it measures
// the bar and subtracts its height from the root content rect. But it never
// ARRANGES the bar: `bounds_` stays at its (0,0,0,0) default, and the sync
// pass then does SetWindowPos(hwnd, 0, 0, 0, 0) on it.
//
// The visible symptom: the status bar sits as a zero-sized window in the
// top-left corner. Its text is never drawn, and the bottom strip it reserved
// is blank.
//
// This probe drives the real show() path and compares the bar's native rect
// against the window's client area.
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

    auto status = std::make_unique<Statusbar>(Statusbar::Options{});
    status->parts.push_back({});
    status->parts[0].text = L"ready";
    Statusbar* bar = status.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::make_unique<Label>(Label::Options{ .text = L"body" }));

    Window window;
    window.title = L"probe_statusbar_layout";
    window.size = { 800, 500 };
    window.content = std::move(root);
    window.overlays.push_back(std::move(status));
    window.show(app);

    HWND top = nullptr;
    for (auto& w : app.windows) { top = w->hwnd; break; }
    if (!top || !bar->hwnd) { std::printf("no window\n"); return 1; }

    RECT client{};
    ::GetClientRect(top, &client);
    RECT barRc{};
    ::GetWindowRect(bar->hwnd, &barRc);
    ::MapWindowPoints(nullptr, top, (POINT*)&barRc, 2);

    std::printf("client  = %ld x %ld\n", client.right - client.left, client.bottom - client.top);
    std::printf("bar at  = (%ld,%ld) %ld x %ld\n", barRc.left, barRc.top,
                barRc.right - barRc.left, barRc.bottom - barRc.top);

    check(barRc.right - barRc.left > 0, "status bar has a non-zero width");
    check(barRc.bottom - barRc.top > 0, "status bar has a non-zero height");
    check(barRc.right - barRc.left >= client.right - client.left - 2,
          "status bar spans the window width");
    check(barRc.bottom == client.bottom,
          "status bar sits flush with the bottom of the client area");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
