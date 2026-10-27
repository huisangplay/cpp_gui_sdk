// Probe: the SDK must resolve the MONITOR's DPI, not the system DPI.
//
// detail::GetProcFn used GetModuleHandleW, which only finds a module that
// is ALREADY loaded. shcore.dll was not loaded (no symbol of it is
// referenced, so --as-needed dropped the import), so GetDpiForMonitor
// resolved to NULL and the SDK fell back to GetDeviceCaps(LOGPIXELSX) —
// which reports the SYSTEM dpi.
//
// The two differ whenever the primary monitor is not at 96 dpi, and the
// symptom the surrounding comments warn about at length is exactly this:
// every widget box is laid out at the system scale while the text is
// rendered at the monitor's scale, so labels get clipped.
//
// The probe compares:
//   * the dpi the SDK itself resolved (detail::gDpi)
//   * the dpi GetDpiForMonitor reports for the primary monitor
//
// and checks that the SDK's number is the MONITOR's.
#include "gui.hpp"
#include <windows.h>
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
    // The SDK's own resolution.
    const int sdkDpi = detail::gDpi();

    // The monitor's real dpi, resolved the same way the SDK does.
    HMONITOR mon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    UINT monX = 96, monY = 96;
    typedef UINT (WINAPI *GDFM)(HMONITOR, int, UINT*, UINT*);
    GDFM pGDFM = detail::GetProcFn<GDFM>(L"shcore.dll", "GetDpiForMonitor");
    check(pGDFM != nullptr, "GetDpiForMonitor resolves (shcore.dll is loaded)");
    if (pGDFM) {
        pGDFM(mon, 0 /*MDT_EFFECTIVE_DPI*/, &monX, &monY);
    }

    // And the system dpi, for reference.
    UINT sysX = 96;
    {
        HDC dc = GetDC(nullptr);
        sysX = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(nullptr, dc);
    }

    std::printf("  system dpi  = %u\n", sysX);
    std::printf("  monitor dpi = %u\n", monX);
    std::printf("  sdk dpi     = %d\n", sdkDpi);

    check((UINT)sdkDpi == monX,
          "the SDK resolves the MONITOR's dpi, not the system's");

    // The scale the whole layout engine runs on is set when a window is
    // shown (Window::showImpl), so it can only be checked AFTER a window
    // exists. Before that it is still the initial 1.0.
    {
        Application app;
        auto root = std::make_unique<VStack>();
        root->Add(std::make_unique<Label>(Label::Options{ .text = L"dpi" }));
        Window window;
        window.title = L"probe_dpi_source";
        window.size = { 300, 200 };
        window.content = std::move(root);
        window.show(app);

        check(std::abs(detail::g_dpiScale - (double)monX / 96.0) < 0.001,
              "g_dpiScale matches the monitor's dpi after a window is shown");
    }

    std::printf("\n%s\n", failures ? "DEFECTS PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
