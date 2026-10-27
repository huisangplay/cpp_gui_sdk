// probe_scrollview_gutter — the viewport and the scrollbar must tile the
// widget exactly, on the step the widget is CREATED and on every step after.
//
// ScrollView has no HWND of its own. Its two native windows are `viewport` and
// `bar`, and the invariant that makes scrolling usable is geometric: the
// viewport occupies the widget minus the gutter, and the bar occupies exactly
// that gutter. No overlap (otherwise the bar's arrows are unclickable because
// the viewport covers them) and no gap (otherwise the body's right-most pixels
// are clipped and a strip of the parent shows through).
//
// That invariant is asserted in TWO places:
//
//   * OnCreate  — builds both windows at the widget's size at creation time
//   * OnSync    — re-positions both on every later layout pass
//
// If those two disagree by a pixel, the control visibly jumps the first time it
// is synced after appearing. Both must therefore derive from the same rule. The
// failure mode this probes for is each site rounding its own numbers
// independently, which at fractional scales does not have to agree.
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

// The bar and viewport are private-ish members; reach them through the widget
// tree so the probe tests from outside like a user would.
struct ScrollParts { HWND viewport = nullptr; HWND bar = nullptr; };

static ScrollParts FindScrollParts(const Widget& root) {
    ScrollParts out;
    // WalkDeep is non-const-friendly; the SDK exposes a const overload only for
    // some helpers, so walk by hand.
    const auto* sv = dynamic_cast<const ScrollView_*>(&root);
    if (sv) { out.viewport = sv->viewport; out.bar = sv->bar; }
    for (auto& c : root.children) {
        if (!c) continue;
        ScrollParts inner = FindScrollParts(*c);
        if (!out.viewport && inner.viewport) out.viewport = inner.viewport;
        if (!out.bar && inner.bar) out.bar = inner.bar;
    }
    return out;
}

int main() {
    Application app;

    // The gutter is a fixed number of DIPs; the widget's width is chosen so
    // that (widget - gutter) has a fractional part that rounds differently from
    // the gutter itself at several scales.
    std::printf("viewport and bar tile the widget exactly (vertical)\n");

    auto sv = std::make_unique<ScrollView>();
    sv->horizontal = false;          // bar on the RIGHT
    sv->fixedWidth = 301;            // odd, so the split is fractional
    sv->fixedHeight = 220;
    auto body = std::make_unique<VStack>();
    body->Add(std::make_unique<Label>(Label::Options{ .text = L"row" }));
    sv->body = std::move(body);

    auto root = std::make_unique<VStack>();
    root->Add(std::move(sv));

    Window w;
    w.title = L"gutter"; w.size = { 500, 400 }; w.content = std::move(root);
    w.show(app);

    ScrollParts parts = FindScrollParts(*app.windows.back()->root);
    check(parts.viewport != nullptr, "the viewport window exists");
    check(parts.bar != nullptr, "the bar window exists");

    if (parts.viewport && parts.bar) {
        RECT vp{}, br{};
        ::GetWindowRect(parts.viewport, &vp);
        ::GetWindowRect(parts.bar, &br);
        std::printf("    (scale %.3f: viewport %ld..%ld, bar %ld..%ld)\n",
                    detail::Scale(),
                    (long)vp.left, (long)vp.right,
                    (long)br.left, (long)br.right);

        check(vp.right == br.left,
              "the bar starts exactly where the viewport ends (no gap/overlap)");
        check((br.right - br.left) > 0, "the bar has a positive width");
        check(vp.right > vp.left, "the viewport has a positive width");

        // And the pair must still tile after a sync. A layout pass that moved
        // them differently from creation would show up right here.
        const long beforeVp = vp.left, beforeBar = br.right;
        app.layoutRoot(*app.windows.back());
        app.syncAll(*app.windows.back());
        RECT vp2{}, br2{};
        ::GetWindowRect(parts.viewport, &vp2);
        ::GetWindowRect(parts.bar, &br2);
        std::printf("    (after sync:   viewport %ld..%ld, bar %ld..%ld)\n",
                    (long)vp2.left, (long)vp2.right,
                    (long)br2.left, (long)br2.right);
        check(vp2.right == br2.left,
              "the seam is still exact after a layout + sync pass");
        check(vp2.left == beforeVp && br2.right == beforeBar,
              "neither window moved during the sync (create and sync agree)");
    }

    std::printf("\nthe two construction paths agree at every scale\n");
    {
        // The probe above only proves it for THIS machine's DPI. The question
        // is whether the rule holds for every scale Windows uses, so drive the
        // conversion directly with the same arithmetic both sites perform.
        //
        // OnCreate builds the pair as:
        //     vw = lround((W - gutter) * s)      bar x = vw, w = lround(gutter * s)
        // OnSync builds it as:
        //     viewport rect = ToPx({x, y, W - gutter, H})     (edge rounding)
        //     bar rect      = ToPx({x + W - gutter, ...})     (edge rounding)
        //
        // Both must produce bar.left == viewport.right and identical widths.
        const double scales[] = { 1.0, 1.25, 1.5, 1.75, 2.0, 2.25, 2.5, 3.0 };
        const double gutter = 16.0;   // detail::kScrollBarWidth
        int createVsSync = 0, seam = 0, checked = 0;

        for (double sc : scales) {
            detail::DpiScaleScope scope(sc);
            for (double W = 280; W <= 340; W += 0.5) {
                // --- what OnCreate computes today -------------------------
                const int vwCreate =
                    (int)std::lround(std::max(1.0, W - gutter) * sc);
                const int bwCreate = (int)std::lround(gutter * sc);

                // --- what OnSync computes (edge rounding) -----------------
                const detail::RectPx vpSync =
                    detail::ToPx(Rect{ 0, 0, W - gutter, 100 });
                const detail::RectPx barSync =
                    detail::ToPx(Rect{ W - gutter, 0, gutter, 100 });

                ++checked;
                if (vwCreate != vpSync.w || bwCreate != barSync.w) ++createVsSync;
                // The pair must also be seamless in the sync scheme itself.
                if (vpSync.x + vpSync.w != barSync.x) ++seam;
            }
        }
        std::printf("    (%d cases across %zu scales: %d create/sync mismatches, %d seams)\n",
                    checked, sizeof(scales) / sizeof(scales[0]), createVsSync, seam);
        check(createVsSync == 0,
              "OnCreate and OnSync compute the same viewport/bar widths at every scale");
        check(seam == 0, "the edge-rounding scheme keeps the seam exact at every scale");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
