// probe_statusbar_parts — status-bar part boundaries must be converted to
// physical pixels by rounding the CUMULATIVE DIP edge, not by rounding each
// part's width and adding them up.
//
// SB_SETPARTS takes n+1 RIGHT EDGES in physical pixels. The declared widths are
// DIPs, so the edges are inherently cumulative. There are two ways to get them:
//
//   A. edge += lround(width_i * s)          <- rounds each part independently
//   B. edge  = DipToPx(sum(width_0..i))     <- rounds only the boundary
//
// A and B agree at 100% DPI because every product is already integral. Above
// 100% they diverge, and A's error is MONOTONE: each part's rounding residue is
// carried into every subsequent boundary. By the right-most part the drift is
// the sum of all the residues, so a bar with four 100-DIP parts at 150% ends up
// a pixel or two narrower per boundary than the layout said — the last part
// visibly shrinks and the text starts colliding with its separator.
//
// B is the same rule the rest of the SDK uses for layout (see detail::ToPx),
// so A also makes the status bar the one place that disagrees with the geometry
// its own parent handed it.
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

// Scheme A: what Statusbar_::SyncParts does today.
static std::vector<int> EdgesPerPartRounding(const std::vector<double>& widths,
                                            double s) {
    std::vector<int> pp;
    int edge = 0;
    for (double w : widths) edge += (int)std::lround(w * s);
    pp.push_back(edge);
    return pp;
}

// Scheme B: accumulate in DIPs, convert the boundary once. This is the rule
// Statusbar_::SyncParts now follows.
static std::vector<int> EdgesCumulativeRounding(const std::vector<double>& widths,
                                                double s) {
    // DipToPx reads the ambient scale, so the comparison has to run inside a
    // scope that sets it — otherwise this is measuring two different monitors.
    detail::DpiScaleScope scope(s);
    std::vector<int> pp;
    double edgeDip = 0.0;
    for (double w : widths) {
        edgeDip += w;
        pp.push_back(detail::DipToPx(edgeDip));
    }
    return pp;
}

// Depth-first search for the first widget of a given concrete type.
template <typename T>
static T* FindFirst(Widget& w) {
    if (auto* hit = dynamic_cast<T*>(&w)) return hit;
    for (auto& c : w.children) {
        if (!c) continue;
        if (auto* hit = FindFirst<T>(*c)) return hit;
    }
    return nullptr;
}

int main() {
    std::printf("part edges: per-part rounding vs cumulative rounding\n");

    // ── the real control ────────────────────────────────────────────────
    // The arithmetic above shows the two schemes disagree; this part proves
    // which one the StatusBar actually sends, by asking the native control
    // what boundaries it ended up with.
    std::printf("\nthe live control's boundaries (SB_GETPARTS)\n");
    {
        Application app;
        auto sb = std::make_unique<Statusbar>();
        // Fractional widths: the case per-part rounding gets wrong.
        sb->parts.push_back(StatusbarPart{ L"one",   72.5 });
        sb->parts.push_back(StatusbarPart{ L"two",   88.5 });
        sb->parts.push_back(StatusbarPart{ L"three", 64.5 });
        sb->parts.push_back(StatusbarPart{ L"four",  96.5 });
        sb->parts.push_back(StatusbarPart{ L"five",  55.5 });

        auto root = std::make_unique<VStack>();
        root->Add(std::move(sb));

        Window w;
        w.title = L"parts"; w.size = { 600, 300 }; w.content = std::move(root);
        w.show(app);

        auto* bar = FindFirst<Statusbar_>(*app.windows.back()->root);
        check(bar != nullptr, "a status bar was created");
        check(bar && bar->hwnd != nullptr, "the status bar has an HWND");

        if (bar && bar->hwnd) {
            const int expected = 5;
            int got = (int)::SendMessageW(bar->hwnd, SB_GETPARTS, 0, 0);
            check(got == expected, "the control reports five parts");

            std::vector<int> edges((size_t)got + 1, 0);
            const int filled = (int)::SendMessageW(
                bar->hwnd, SB_GETPARTS, (WPARAM)got, (LPARAM)edges.data());
            check(filled == got, "SB_GETPARTS filled every boundary");

            // SB_GETPARTS fills one edge per part — the trailing -1 sentinel is
            // NOT reported back, because it is only an input convention for
            // "the last part takes the rest".
            //
            // The boundary after part four is the cumulative DIP total of the
            // first four widths: 72.5+88.5+64.5+96.5 = 322. It must NOT be the
            // sum of four independently rounded widths.
            const int wantCumulative = detail::DipToPx(322.0);
            const int wantSummed = EdgesPerPartRounding(
                { 72.5, 88.5, 64.5, 96.5 }, detail::Scale()).back();
            std::printf("    (scale %.2f: boundary 4 is %d, cumulative wants %d, "
                        "per-part would give %d)\n",
                        detail::Scale(), edges[3], wantCumulative, wantSummed);
            check(edges[3] == wantCumulative,
                  "the fourth boundary equals DipToPx of the cumulative DIP edge");

            // Boundaries must be strictly increasing, or a part is zero-width.
            bool increasing = true;
            for (size_t i = 1; i < (size_t)filled; ++i)
                if (edges[i] <= edges[i - 1]) increasing = false;
            check(increasing, "every boundary is strictly right of the previous one");
            // The last reported boundary is the cumulative edge of the last
            // part that HAS a declared width. Only a trailing part with no
            // width produces the -1 "takes the rest" sentinel, and that one
            // is not reported back by SB_GETPARTS.
            const int lastBoundary = detail::DipToPx(377.5);
            check(edges[(size_t)filled - 1] == lastBoundary,
                  "the last reported boundary is the cumulative edge of all parts");
        }
    }

    const std::vector<double> widths = { 100, 100, 100, 100 };
    const double scales[] = { 1.0, 1.25, 1.5, 1.75, 2.0, 2.25 };

    int worstDrift = 0;
    double worstScale = 0.0;
    for (double s : scales) {
        const std::vector<int> a = EdgesPerPartRounding(widths, s);
        const std::vector<int> b = EdgesCumulativeRounding(widths, s);
        const int drift = b.back() - a.back();
        std::printf("    scale %.2f: per-part ends at %d, cumulative at %d (drift %+d)\n",
                    s, a.back(), b.back(), drift);
        if (std::abs(drift) > std::abs(worstDrift)) { worstDrift = drift; worstScale = s; }
    }

    check(worstDrift == 0,
          "per-part rounding agrees with the declared total at every scale");

    if (worstDrift != 0) {
        std::printf("    -> worst drift %+d px at scale %.2f\n", worstDrift, worstScale);
    }

    // The integral widths above are the easy case: every product is already a
    // whole pixel, so both schemes land on the same numbers and the bug hides.
    // Real status bars pack content-measured parts, and those carry fractions.
    // This is where per-part rounding starts accumulating.
    //
    // The check here is that the CUMULATIVE scheme stays correct — it may differ
    // from the per-part sum, and it should, because the per-part sum is wrong.
    // What it must never do is drift away from the declared total.
    std::printf("\nfractional part widths (the realistic case)\n");
    {
        const std::vector<double> frac = { 72.5, 88.5, 64.5, 96.5, 55.5 };
        double total = 0.0;
        for (double w : frac) total += w;

        int worstCumulative = 0;
        int worstPerPart = 0;
        for (double s : scales) {
            const std::vector<int> a = EdgesPerPartRounding(frac, s);
            const std::vector<int> b = EdgesCumulativeRounding(frac, s);
            std::printf("    scale %.2f: per-part ends at %d, cumulative at %d (drift %+d)\n",
                        s, a.back(), b.back(), a.back() - b.back());
            // The cumulative boundary must be the correctly rounded total.
            const int exact = (int)std::lround(total * s);
            worstCumulative = std::max(worstCumulative, std::abs(b.back() - exact));
            worstPerPart = std::max(worstPerPart, std::abs(a.back() - exact));
        }
        std::printf("    (max error vs the exact total: cumulative %d px, per-part %d px)\n",
                    worstCumulative, worstPerPart);
        check(worstCumulative <= 0,
              "the cumulative scheme lands exactly on the declared total at every scale");
        check(worstPerPart > 0,
              "per-part rounding demonstrably drifts (this is the bug being prevented)");
    }

    // The last boundary must also equal the layout's idea of the same edge:
    // after four 100-DIP parts, the boundary belongs exactly where ToPx puts
    // 400 DIPs. That is the invariant a user notices, because the bar is laid
    // out by the same rule as everything next to it.
    std::printf("\nthe last boundary agrees with detail::ToPx\n");
    int disagree = 0;
    for (double s : scales) {
        detail::DpiScaleScope scope(s);
        const int viaToPx = detail::ToPx(Rect{ 0, 0, 400, 20 }).w;
        const int viaPerPart = EdgesPerPartRounding(widths, s).back();
        if (viaToPx != viaPerPart) {
            std::printf("    scale %.2f: ToPx says %d, per-part says %d\n",
                        s, viaToPx, viaPerPart);
            ++disagree;
        }
    }
    check(disagree == 0,
          "a 400-DIP run of parts ends where ToPx(400 DIP) ends, at every scale");

    // A part boundary that lands on a fraction must not be allowed to make the
    // neighbouring part zero-width: at 125% a 1-DIP part is 1.25 px and rounding
    // each one separately is what produces empty parts on narrow bars.
    std::printf("\nnarrow parts never collapse to zero width\n");
    {
        const std::vector<double> thin = { 1, 1, 1, 1, 1, 1, 1, 1 };
        int collapsed = 0;
        for (double s : scales) {
            const std::vector<int> b = EdgesCumulativeRounding(thin, s);
            int prev = 0;
            for (int e : b) {
                if (e - prev < 1) ++collapsed;
                prev = e;
            }
        }
        check(collapsed == 0, "eight 1-DIP parts each keep at least one pixel");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
