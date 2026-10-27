// probe_layout_rounding — DIP->pixel conversion must not open gaps or overlap
// between adjacent controls at fractional DPI scales.
//
// The DIP layout engine works in doubles; Win32 takes integer pixels. So every
// widget position goes through `lround(x * scale)` and every SIZE through
// `lround(w * scale)` — two INDEPENDENT roundings. The naive consequence is
// that a child's right edge (from its x and w) does not necessarily land on the
// same pixel as the next child's left edge, even though the layout put them
// exactly adjacent:
//
//     child A at DIP x=0.0, w=10.5   -> px 0 .. 0+13 (scale 1.25)
//     child B at DIP x=10.5, w=10.5  -> px 13 .. 13+13
//
// That case happens to work. The failure appears when the fractional parts
// round in opposite directions, and the cost is a 1px seam showing the parent's
// background between two controls that are supposed to touch — or a 1px
// overlap. At 125% / 150% / 175% (the common Windows laptop settings) it shows
// up on ordinary layouts.
//
// What the probe pins:
//
//   1. Adjacent controls placed by HStack/VStack with no spacing are either
//      exactly adjacent or overlap — never separated by a hole.
//   2. Every control lies inside its parent's client rectangle.
//   3. A control never has a negative or zero pixel size when the layout gave
//      it a positive DIP size.
//   4. Summing DIP sizes and converting once must agree with the per-widget
//      conversion, within 1px per boundary.
#include "gui.hpp"
#include <windows.h>
#include <cstdio>
#include <cmath>
#include <vector>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

// Screen (physical pixel) rect of a widget's native window.
static bool PixelRectOf(Widget& w, RECT& out) {
    if (!w.hwnd) return false;
    return ::GetWindowRect(w.hwnd, &out) != 0;
}

// Widths chosen so that at fractional scales their fractional parts differ:
// 10.5 * 1.25 = 13.125, 10.3 * 1.25 = 12.875, etc.
static const std::vector<double> kWidths = { 10.5, 10.3, 7.7, 13.9, 5.1, 21.5 };

int main() {
    Application app;

    // A single row of fixed-width, zero-spacing children. Whatever the DPI,
    // they must tile the row exactly.
    auto makeRow = []() {
        auto row = std::make_unique<HStack>();
        row->spacing = 0;                    // adjacent, no gap allowed
        for (double w : kWidths) {
            auto b = std::make_unique<Label>(Label::Options{ .text = L"x" });
            b->fixedWidth = (int)std::lround(std::ceil(w));  // whole DIPs
            b->fixedHeight = 20;
            row->Add(std::move(b));
        }
        return row;
    };

    auto row = makeRow();
    HStack* rawRow = row.get();
    Window w;
    w.title = L"rounding"; w.size = { 500, 200 }; w.content = std::move(row);
    w.show(app);

    Application::Win* win = app.windows.front().get();
    check(win->hwnd != nullptr, "window created");

    // Collect the child rects in physical pixels.
    std::vector<RECT> rects;
    for (auto& c : rawRow->children) {
        RECT r{};
        if (PixelRectOf(*c, r)) rects.push_back(r);
    }
    check(rects.size() == kWidths.size(), "every child has a native window");

    std::printf("\nadjacent children with zero spacing tile the row\n");
    int gaps = 0, overlaps = 0;
    for (size_t i = 0; i + 1 < rects.size(); ++i) {
        const int prevRight = rects[i].right;
        const int nextLeft  = rects[i + 1].left;
        if (nextLeft > prevRight) ++gaps;
        if (nextLeft < prevRight) ++overlaps;
    }
    std::printf("    (gaps=%d overlaps=%d over %zu boundaries at scale %.3f)\n",
                gaps, overlaps, rects.size() - 1, detail::Scale());
    check(gaps == 0,
          "no 1px seam opens between children the layout placed adjacent");
    check(overlaps == 0,
          "and no child overlaps the next one either");

    std::printf("\nchildren stay inside the parent's client area\n");
    {
        RECT client{};
        ::GetClientRect(win->hwnd, &client);
        POINT origin{ client.left, client.top };
        ::ClientToScreen(win->hwnd, &origin);
        RECT clientScreen{ origin.x, origin.y,
                           origin.x + (client.right - client.left),
                           origin.y + (client.bottom - client.top) };
        int outside = 0;
        for (auto& r : rects) {
            if (r.left < clientScreen.left || r.top < clientScreen.top ||
                r.right > clientScreen.right || r.bottom > clientScreen.bottom)
                ++outside;
        }
        check(outside == 0, "no child paints outside the window's client area");
    }

    std::printf("\npositive DIP size implies positive pixel size\n");
    {
        int degenerate = 0;
        for (auto& r : rects)
            if ((r.right - r.left) <= 0 || (r.bottom - r.top) <= 0) ++degenerate;
        check(degenerate == 0, "no child was created with a zero pixel extent");
    }

    std::printf("\nrounding each widget agrees with rounding the total\n");
    {
        // The row's own DIP width must equal the sum of the children's DIP
        // widths; converting the total once and comparing with the children's
        // own conversions is the "no accumulated drift" property.
        double sumDip = 0;
        for (double bw : kWidths) sumDip += std::ceil(bw);
        const int totalPx = detail::DipToPx(sumDip);
        const int actualPx = rects.empty() ? 0 : rects.back().right - rects.front().left;
        // One rounding per boundary is allowed; drift beyond that is a bug.
        check(std::abs(actualPx - totalPx) <= (int)rects.size(),
              "the rendered row width matches the summed DIP width");
    }

    std::printf("\nthe conversion holds at every scale, not just this machine's\n");
    {
        // Drive the scale directly instead of relying on the monitor: the
        // conversion is a pure function of (rect, scale), so the property can
        // be checked exhaustively over the scales Windows actually uses.
        //
        // 96/120/144/168/192/216 DPI are 100/125/150/175/200/225%, i.e. the
        // whole range of ordinary laptop and desktop settings.
        const double scales[] = { 1.0, 1.25, 1.5, 1.75, 2.0, 2.25, 2.5, 3.0 };
        int badSeams = 0, badSizes = 0, checkedBoundaries = 0;

        for (double sc : scales) {
            detail::DpiScaleScope scope(sc);
            // A run of adjacent, fractional-width rectangles — exactly the
            // shape a stack of controls produces.
            double x = 0;
            int prevRight = -1;
            for (int i = 0; i < 40; ++i) {
                // Deterministic fractional widths: .5, .3, .7, .9, .1 cycling.
                const double frac[] = { 0.5, 0.3, 0.7, 0.9, 0.1 };
                const double wDip = 3.0 + frac[i % 5];
                const detail::RectPx p = detail::ToPx(Rect{ x, 0, wDip, 10 });
                if (p.w < 1) ++badSizes;
                if (prevRight >= 0) {
                    ++checkedBoundaries;
                    if (p.x != prevRight) ++badSeams;
                }
                prevRight = p.x + p.w;
                x += wDip;
            }
        }
        std::printf("    (%d adjacent boundaries across %zu scales)\n",
                    checkedBoundaries, sizeof(scales) / sizeof(scales[0]));
        check(badSeams == 0,
              "every scaled boundary lands exactly on the previous right edge");
        check(badSizes == 0, "no widget collapses to zero pixels at any scale");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
