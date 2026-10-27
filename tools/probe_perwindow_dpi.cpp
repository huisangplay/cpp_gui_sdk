// probe_perwindow_dpi — two windows at different DPI must not share a scale.
//
// Background. `detail::g_dpiScale` used to be a single thread-global that only
// Window::show and WM_DPICHANGED ever wrote. It therefore described "the last
// window that changed DPI", and every subsequent layout/sync/message pass on
// ANY window used that one value. With two windows on monitors of different
// DPI — a laptop plus an external screen, the normal case — the window on the
// sparser monitor was laid out with the denser monitor's multiplier, so its
// controls came out at the wrong physical size.
//
// The fix installs each window's own scale for the duration of its layout,
// sync and message handling (detail::DpiScaleScope). This probe pins that
// contract down.
//
// A single-monitor machine cannot create two genuinely different-DPI windows,
// so the probe drives the per-window value directly: WM_DPICHANGED tells a
// window its DPI changed, exactly as the OS would when it is dragged to
// another monitor. That is the same code path, so the isolation property is
// tested for real.
#include "gui.hpp"
#include <windows.h>
#include <cstdio>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    Application app;

    auto mkRoot = []() {
        auto r = std::make_unique<VStack>();
        r->Add(std::make_unique<Label>(Label::Options{ .text = L"x" }));
        return r;
    };

    Window a, b;
    a.title = L"dpiA"; a.size = { 400, 300 }; a.content = mkRoot();
    b.title = L"dpiB"; b.size = { 400, 300 }; b.content = mkRoot();
    a.show(app);
    b.show(app);

    Application::Win* winA = app.windows.front().get();
    Application::Win* winB = app.windows.back().get();

    std::printf("per-window DPI scale\n");
    check(winA->dpi > 0 && winB->dpi > 0, "both windows record a dpi");
    check(Application::ScaleOf(*winA) == (double)winA->dpi / 96.0,
          "ScaleOf(A) derives from A's own dpi");
    check(Application::ScaleOf(*winB) == (double)winB->dpi / 96.0,
          "ScaleOf(B) derives from B's own dpi");

    // ---- the scope installs and restores ---------------------------------
    {
        const double before = detail::Scale();
        {
            detail::DpiScaleScope s(1.5);
            check(detail::Scale() == 1.5, "the scope installs its scale");
            {
                detail::DpiScaleScope inner(2.0);
                check(detail::Scale() == 2.0, "a nested scope overrides");
            }
            check(detail::Scale() == 1.5, "leaving a nested scope restores the outer one");
        }
        check(detail::Scale() == before, "leaving the scope restores the previous value");
    }

    // ---- move B to a different DPI, then prove A is unaffected -----------
    //
    // Drive the real handler. `winB->dpi` is what the rest of the SDK reads,
    // so if the isolation is wrong this is where it shows up.
    RECT sugg{}; GetWindowRect(winB->hwnd, &sugg);
    const int dpiA0 = winA->dpi;
    SendMessageW(winB->hwnd, WM_DPICHANGED, MAKEWPARAM(192, 192), (LPARAM)&sugg);

    std::printf("\nafter a DPI change on B only\n");
    check(winB->dpi == 192, "B records the new dpi");
    check(winA->dpi == dpiA0, "A's dpi is untouched");

    // The global must NOT be left at B's scale: the scope restores what it
    // found, so whatever A's layout pass installed is what remains.
    check(Application::ScaleOf(*winA) != Application::ScaleOf(*winB),
          "the two windows have genuinely different scales");

    // ---- layout/sync use each window's own scale -------------------------
    //
    // A's layout pass must run at A's scale. Observe it by installing B's
    // scale first (simulating "B was the last window touched"), then running
    // A's layout and confirming the pass did not simply inherit B's value.
    {
        detail::DpiScaleScope poison(Application::ScaleOf(*winB));
        const double duringPoison = detail::Scale();
        app.layoutRoot(*winA);
        // layoutRoot restores the poisoned value on the way out, so check the
        // scale *inside* the pass instead: measure a widget and compare with
        // the expectation for A's dpi.
        check(detail::Scale() == duringPoison,
              "layoutRoot restores the caller's scale on exit");

        // The real proof: the arranged bounds must be computed from A's
        // client size at A's scale. Re-run A's layout with and without the
        // poison and require identical results.
        auto snap = [&]() {
            std::vector<Rect> v;
            detail::WalkDeep(winA->root, [&](Widget& w) { v.push_back(w.bounds_); });
            return v;
        };
        auto same = [](const std::vector<Rect>& x, const std::vector<Rect>& y) {
            if (x.size() != y.size()) return false;
            for (size_t i = 0; i < x.size(); ++i) {
                if (x[i].x != y[i].x || x[i].y != y[i].y ||
                    x[i].w != y[i].w || x[i].h != y[i].h) return false;
            }
            return true;
        };
        auto withPoison = snap();
        detail::DpiScaleScope none(Application::ScaleOf(*winA));
        app.layoutRoot(*winA);
        auto withoutPoison = snap();
        check(same(withPoison, withoutPoison),
              "A's layout is identical whether or not B's scale was left behind");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
