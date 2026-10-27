// Functional probe: the `visible` flag must actually hide the native window.
//
// `visible` is a public field on Widget, and the documented contract is
// that it is applied on the next sync pass (README: "No OnVisibleChanged
// callback - `visible` is applied on the next sync pass").
//
// The visibility is pushed down in Widget::SyncPosAndEnable():
//
//     if (visibleApplied_ != visible) {
//         ShowWindow(hwnd, visible ? SW_SHOW : SW_HIDE);
//         visibleApplied_ = visible;
//     }
//
// But three widgets do NOT call SyncPosAndEnable() — they hand-roll the
// position/enable pair instead:
//
//     ComboBox_::OnSync()  -> SetWindowPosDip(hwnd, bounds_); EnableWindow(...)
//     IpAddress_::OnSync()  -> SetWindowPosDip(hwnd, bounds_);
//     (ScrollView_ has no hwnd, so it uses ApplyVisible — that one is fine)
//
// For those two, the `visible` flag is never applied: the control stays on
// screen even though the layout engine correctly stops giving it space.
//
// The probe builds a window with a ComboBox and an IpAddress, hides both,
// forces a sync pass, and checks the native visibility with
// IsWindowVisible().
//
// Build with -D_GLIBCXX_ASSERTIONS so any container misuse aborts.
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

    auto layout = std::make_unique<VStack>();

    auto combo = std::make_unique<ComboBox>();
    combo->items.push_back(L"One");
    combo->items.push_back(L"Two");
    layout->Add(std::move(combo));

    auto ip = std::make_unique<IpAddress>();
    layout->Add(std::move(ip));

    // A control that DOES go through SyncPosAndEnable(), for comparison.
    auto label = std::make_unique<Label>();
    label->text = L"visible label";
    layout->Add(std::move(label));

    Window window;
    window.title = L"probe_visible";
    window.size = { 400, 300 };
    window.content = std::move(layout);
    window.show(app);

    // Hide everything through the public `visible` field, then force a
    // sync pass — exactly what the README promises will happen.
    layout = nullptr;   // the unique_ptr was moved into the window
    for (auto& w : app.windows) {
        if (!w->root) continue;
        detail::WalkDeep(w->root, [](Widget& cw) {
            cw.visible = false;
        });
        app.relayout(w->root);
        app.syncAll(*w);
        break;
    }

    // Inspect the native state of every child window.
    HWND top = nullptr;
    for (auto& w : app.windows) { top = w->hwnd; break; }

    int comboVisible = -1, ipVisible = -1, labelVisible = -1;
    for (HWND child = GetWindow(top, GW_CHILD); child;
         child = GetWindow(child, GW_HWNDNEXT)) {
        wchar_t cls[64]{};
        if (!GetClassNameW(child, cls, 64)) continue;
        if (wcscmp(cls, L"ComboBox") == 0) comboVisible = IsWindowVisible(child) ? 1 : 0;
        if (wcscmp(cls, L"Static") == 0 && ipVisible < 0) ipVisible = IsWindowVisible(child) ? 1 : 0;
        if (wcscmp(cls, L"Static") == 0 && ipVisible == 0) { /* keep first */ }
    }
    // The label is also a STATIC; distinguish by text.
    for (HWND child = GetWindow(top, GW_CHILD); child;
         child = GetWindow(child, GW_HWNDNEXT)) {
        wchar_t cls[64]{};
        if (!GetClassNameW(child, cls, 64)) continue;
        if (wcscmp(cls, L"Static") != 0) continue;
        wchar_t buf[128]{};
        GetWindowTextW(child, buf, 128);
        if (wcscmp(buf, L"visible label") == 0)
            labelVisible = IsWindowVisible(child) ? 1 : 0;
    }

    std::printf("combo visible=%d  ip visible=%d  label visible=%d\n",
                comboVisible, ipVisible, labelVisible);

    check(labelVisible == 0, "Label honours visible=false (reference)");
    check(comboVisible == 0, "ComboBox honours visible=false");
    check(ipVisible == 0, "IpAddress honours visible=false");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
