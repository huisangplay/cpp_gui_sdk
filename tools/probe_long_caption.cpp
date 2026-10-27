// Probe: the caption comparison must CONVERGE for a long caption.
//
// Button, Label, Checkbox and Radio compare their model's text with the
// window's current caption before writing it back, using a fixed
// 512-wchar buffer:
//
//     wchar_t buf[512]{};
//     GetWindowTextW(hwnd, buf, 512);
//     if (text != buf) SetWindowTextW(hwnd, text.c_str());
//
// GetWindowTextW TRUNCATES: it copies at most 512 characters INCLUDING the
// terminator. So for a caption longer than 511 characters, `buf` holds only
// the first 511 — `text != buf` is ALWAYS true, and the SDK rewrites the
// caption on every single sync pass.
//
// The rewrite is not free: SetWindowTextW invalidates the OLD caption's ink
// rectangle, which is exactly the hole-in-the-middle problem the SDK's own
// comment says it works to avoid. It also means the "did it change?" check
// never converges, so a long-caption button repaints on every resize, every
// DPI change, every layout pass.
//
// The probe counts the WM_SETTEXT messages the control receives: once for
// the initial write, and NOT again for the sync passes.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

int g_setTextCount = 0;

// A subclass that counts WM_SETTEXT on the button's window. The SDK's own
// notify forwarder uses SetWindowSubclass too, and subclass procedures run
// in reverse installation order, so this one sees the message first.
LRESULT CALLBACK CountSetTextProc(HWND h, UINT m, WPARAM w, LPARAM l,
                                  UINT_PTR /*id*/, DWORD_PTR /*ref*/) {
    if (m == WM_SETTEXT) ++g_setTextCount;
    return DefSubclassProc(h, m, w, l);
}
} // namespace

int main() {
    Application app;

    // A caption comfortably longer than the 512-wchar compare buffer.
    const std::wstring caption(800, L'x');

    auto btn = std::make_unique<Button>(Button::Options{ .text = caption });
    Button* b = btn.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::move(btn));

    Window window;
    window.title = L"probe_long_caption";
    window.size = { 900, 400 };
    window.content = std::move(root);
    window.show(app);

    if (!b->hwnd) { std::printf("no button\n"); return 1; }

    // Read the caption back with a buffer that is big enough, so the
    // truncation is not on the READ side.
    std::wstring shown(1200, L'\0');
    const int n = ::GetWindowTextW(b->hwnd, &shown[0], (int)shown.size());
    shown.resize((size_t)(n < 0 ? 0 : n));
    std::printf("  caption length in the model = %d\n", (int)caption.size());
    std::printf("  caption length in the window = %d\n", (int)shown.size());
    check(shown == caption, "the window shows the WHOLE caption");

    // The comparison buffer the SDK used to use:
    wchar_t small[512]{};
    const int copied = ::GetWindowTextW(b->hwnd, small, 512);
    std::printf("  GetWindowTextW into a 512 buffer copied %d chars\n", copied);
    check(copied == 511, "the old 512-wchar compare buffer truncates a long caption");

    // ---- the actual convergence check ----------------------------------
    SetWindowSubclass(b->hwnd, CountSetTextProc, 0xC0FFEE01, 0);
    g_setTextCount = 0;

    app.syncAll(*app.windows.front());
    app.syncAll(*app.windows.front());
    app.syncAll(*app.windows.front());

    std::printf("  WM_SETTEXT messages during 3 sync passes = %d\n", g_setTextCount);
    check(g_setTextCount == 0,
          "a sync pass does NOT rewrite an unchanged long caption");

    // A caption that really changed must still be written.
    b->text = L"y";
    app.syncAll(*app.windows.front());
    std::printf("  WM_SETTEXT after changing the caption = %d\n", g_setTextCount);
    check(g_setTextCount == 1, "a changed caption IS written");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
