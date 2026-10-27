// Probe: does the sync walk collapse a Rebar band child?
//
// A Rebar band child is positioned by the native rebar (RB_INSERTBAND with
// RBBIM_CHILD). But the child is also a Widget, and the sync pass reaches it
// through Rebar::bands -> WalkDeepSync -> OnSync -> SyncPosAndEnable ->
// SetWindowPosDip(hwnd, bounds_).
//
// Nothing ever WROTE the band child's bounds_: layoutRoot hands body tasks to
// GroupBox / TabControl / Pager but NOT to Rebar, and Rebar_::OnArrange only
// stores the rebar's own rect. So the child's bounds_ stayed {0,0,0,0} and
// every sync pass moved it to (0,0) at 1x1 px, on top of the rectangle the
// native rebar had laid out. Measured before the fix: the Label in the band
// was 2x2 while the native band reported 865x32 for it.
//
// NOTE: a rebar only accepts a band under comctl32 v6. This probe therefore
// SKIPS (exit 0) when the process bound v5.81 — see the comment in main().
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-56s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
RECT clientRect(HWND h) {
    RECT r{};
    if (h) GetWindowRect(h, &r);
    return r;
}
}

int main() {
    Application app;

    auto rebar = std::make_unique<Rebar>();
    rebar->fixedHeight = 64;

    auto* bandLabel = new Label(Label::Options{ .text = L"a label inside a band" });
    {
        RebarBand band;
        band.title = L"Info";
        band.child = std::unique_ptr<Label>(bandLabel);
        band.minWidth = 160;
        band.minHeight = 32;
        band.initialCx = 220;
        rebar->bands.push_back(std::move(band));
    }
    Rebar* rb = rebar.get();

    Window window;
    window.title = L"probe_rebar_band";
    window.size = { 700, 420 };
    window.content = std::move(rebar);
    window.show(app);

    for (auto& w : app.windows) {
        if (!w->root) continue;
        app.relayout(w->root);
        app.syncAll(*w);
        break;
    }

    HWND child = bandLabel->hwnd;
    check(child != nullptr, "the band child has a native window");

    // A rebar only accepts a band under comctl32 v6. Without an application
    // manifest the process binds v5.81, RB_INSERTBAND returns 0 and the band
    // count stays 0 — which is a BUILD configuration issue, not an SDK
    // defect, so report it as a skip rather than a failure. (Measured: v5.81
    // rejects every band, including a minimal RBBIM_SIZE-only one.)
    if (rb->GetBandCount() == 0) {
        std::printf("SKIPPED: no comctl32 v6 (RB_INSERTBAND was refused)\n");
        std::printf("\nlink the v6 manifest to exercise this probe\n");
        return 0;
    }
    check(true, "the native rebar accepted the band");

    // Ask the rebar where it actually put the child.
    REBARBANDINFOW got{}; got.cbSize = sizeof(got);
    got.fMask = RBBIM_CHILD;
    ::SendMessageW(rb->hwnd, RB_GETBANDINFO, 0, (LPARAM)&got);

    RECT r = clientRect(child);
    RECT rr{};
    ::GetClientRect(rb->hwnd, &rr);
    std::printf("rebar client = %ldx%ld  bounds_ = %.1fx%.1f\n",
                rr.right - rr.left, rr.bottom - rr.top, rb->bounds_.w, rb->bounds_.h);
    std::printf("band child win32 = %ldx%ld   bounds_ = %.1fx%.1f   band child hwnd matches = %d\n",
                r.right - r.left, r.bottom - r.top,
                bandLabel->bounds_.w, bandLabel->bounds_.h,
                got.hwndChild == child ? 1 : 0);

    check(bandLabel->bounds_.w > 0.0, "the band child was arranged (bounds_.w > 0)");
    check(r.right - r.left > 20, "the band child keeps a usable native width");
    check(r.bottom - r.top > 5, "the band child keeps a usable native height");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
