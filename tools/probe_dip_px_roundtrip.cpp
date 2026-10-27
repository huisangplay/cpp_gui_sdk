// Does reading a band child's rect back and re-applying it keep the window
// still, or does the DIP<->pixel round trip drift by a pixel every sync?
//
// Rebar_::SyncBandChildBounds reads the rect the native rebar chose, converts it
// to DIPs, and stores it in bounds_. The sync walk then calls SetWindowPosDip,
// which converts DIPs back to pixels. If those two conversions do not invert
// each other exactly, the window moves a pixel every frame -- a visible shimmer,
// and a rect that never converges.
//
// The conversions are:
//
//     PxToDip(px)  = px / scale
//     ToPx rect    = round each EDGE back to pixels
//
// For a rect whose pixel edges came from the OS, round(px/scale * scale) must
// return px. That holds when round(x/scale*scale) == x, which is true for the
// integer px that came from rounding in the first place -- but only if the two
// use the SAME rounding. This probe checks convergence over many sync passes on
// real band children.
#include "gui.hpp"
#include <windows.h>
#include <cstdio>
#include <cmath>
#include <memory>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    Application app;

    std::printf("the DIP<->pixel conversions invert each other on OS-supplied rects\n");
    {
        // Every integer pixel the OS can hand back, at several scales.
        const double scales[] = { 1.0, 1.25, 1.5, 1.75, 2.0, 2.25, 3.0 };
        int drifted = 0, total = 0;
        for (double sc : scales) {
            detail::DpiScaleScope scope(sc);
            for (int px = 0; px < 4000; ++px) {
                // An OS rect edge: x = px, w = something. Round-trip the edges.
                const int x0 = px;
                const int x1 = px + 37;
                const double d0 = detail::PxToDip((double)x0);
                const double d1 = detail::PxToDip((double)x1);
                const detail::RectPx back = detail::ToPx(Rect{ d0, 0, d1 - d0, 10 });
                ++total;
                if (back.x != x0 || (back.x + back.w) != x1) {
                    if (drifted < 5)
                        std::printf("    drift at scale %.2f: px %d..%d -> dip %.3f..%.3f -> px %d..%d\n",
                                    sc, x0, x1, d0, d1, back.x, back.x + back.w);
                    ++drifted;
                }
            }
        }
        std::printf("    (%d of %d integer rects fail to round-trip)\n", drifted, total);
        check(drifted == 0,
              "an integer pixel rect converts to DIP and back to the same pixels");
    }

    std::printf("\na rebar band child stays still across repeated syncs\n");
    {
        // A rebar only accepts a band under comctl32 v6. Without the manifest
        // the process binds v5.x, RB_INSERTBAND returns -1, the rebar has no
        // band and therefore zero height — which is a build-configuration
        // limitation, not an SDK defect. Skip the band part there rather than
        // report a false failure; the conversion check above is the real test.
        auto rebar = std::make_unique<Rebar>();
        rebar->fixedWidth = 400;
        rebar->fixedHeight = 60;
        auto* lbl = new Label(Label::Options{ .text = L"band" });
        lbl->fixedWidth = 80;
        lbl->fixedHeight = 24;
        Rebar* rb = rebar.get();
        rebar->AddBand(std::unique_ptr<Widget>(lbl), L"Band");

        auto root = std::make_unique<VStack>();
        root->Add(std::move(rebar));

        Window w;
        w.title = L"rebar"; w.size = { 500, 200 }; w.content = std::move(root);
        w.show(app);
        app.layoutRoot(*app.windows.back());
        app.syncAll(*app.windows.back());

        if (rb->GetBandCount() == 0) {
            std::printf("    SKIPPED: no comctl32 v6 (RB_INSERTBAND was refused)\n");
        } else if (!lbl->hwnd) {
            check(false, "the band child got a native window");
        } else {
            RECT first{};
            ::GetWindowRect(lbl->hwnd, &first);
            int moved = 0;
            for (int i = 0; i < 6; ++i) {
                app.syncAll(*app.windows.back());
                RECT now{};
                ::GetWindowRect(lbl->hwnd, &now);
                if (now.left != first.left || now.top != first.top ||
                    now.right != first.right || now.bottom != first.bottom)
                    ++moved;
            }
            std::printf("    (band child screen rect %d,%d..%d,%d)\n",
                        (int)first.left, (int)first.top,
                        (int)first.right, (int)first.bottom);
            check(moved == 0, "the band child did not move across 6 sync passes");
        }
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
