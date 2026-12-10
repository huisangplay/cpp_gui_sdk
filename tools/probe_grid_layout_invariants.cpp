// probe_grid_layout_invariants — a resolved grid must satisfy a handful of
// geometric invariants that a user can actually see.
//
// The grid sizer distributes a content box among Fixed, Percent, Auto and
// Fill (Star) tracks. Several things can go wrong in that distribution, and
// each of them shows up as a visible defect:
//
//   * the tracks plus the gaps must not exceed the box they were given —
//     otherwise the last column is painted past the right edge of the grid
//   * a child must land inside the cell it was attached to — otherwise it
//     overlaps its neighbour
//   * the children must not overlap each other — the cell resolver is
//     supposed to move a colliding child to the first free cell
//   * a Fixed track must get exactly the width it was declared with, as
//     long as the other tracks do not need that space
//
// The Percent case is the interesting one: a set of Percent tracks that
// sums past 100% has to be scaled back down, and the scaling must keep the
// tracks inside the box rather than letting them overflow.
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

static bool Overlaps(const RECT& a, const RECT& b) {
    return a.left < b.right && b.left < a.right &&
           a.top < b.bottom && b.top < a.bottom;
}

int main() {
    Application app;

    std::printf("row content is reserved before weighted Fill expansion\n");
    {
        const std::vector<GridLength> cols = { { GridUnit::Fixed, 100 } };
        const std::vector<GridLength> rows = {
            { GridUnit::Fixed, 40 }, { GridUnit::Percent, 25 },
            { GridUnit::Auto, 0 }, { GridUnit::Fill, 1 }, { GridUnit::Fill, 3 }
        };
        const std::vector<std::vector<double>> cm(1, std::vector<double>(5, 0));
        const std::vector<std::vector<double>> rm = { { 0 }, { 0 }, { 30 }, { 20 }, { 10 } };
        // 440 total - 40 gaps - 40 fixed - 60 content = 300;
        // Percent gets 75, leaving 225 for weighted Fill expansion.
        const auto sz = detail::GridSizer::Resolve(cols, rows, cm, rm, 100, 440, 0, 10);
        const double expected[] = { 40, 75, 30, 76.25, 178.75 };
        for (size_t i = 0; i < rows.size(); ++i)
            check(std::fabs(sz.rowH[i] - expected[i]) < 0.001,
                  "mixed row tracks preserve fixed/percent/content sizes and consume remaining height");

        const auto onlyFill = detail::GridSizer::Resolve(cols,
            { { GridUnit::Fill, 1 }, { GridUnit::Fill, 1 } },
            { { 0, 0 } }, { { 20 }, { 60 } }, 100, 200, 0, 0);
        check(std::fabs(onlyFill.rowH[0] - 80) < 0.001 &&
              std::fabs(onlyFill.rowH[1] - 120) < 0.001,
              "Fill distributes free height after reserving unequal content baselines");
    }

    std::printf("tracks plus gaps stay inside the grid's box\n");
    {
        // Two fixed columns and one fill column in a 400-DIP grid with an
        // 8-DIP gap. The tracks must sum to 400 - 8 = 392.
        auto grid = std::make_unique<Grid>();
        grid->columns = { { GridUnit::Fixed, 100 },
                           { GridUnit::Fixed, 120 },
                           { GridUnit::Fill, 1 } };
        grid->rows    = { { GridUnit::Fixed, 30 } };
        grid->spacingX = 8;
        grid->spacingY = 0;
        grid->AddCell<Label>(0, 0);
        grid->AddCell<Label>(1, 0);
        grid->AddCell<Label>(2, 0);

        auto root = std::make_unique<VStack>();
        root->Add(std::move(grid));

        Window w;
        w.title = L"grid"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);

        // Read the three labels' real positions.
        std::vector<RECT> rects;
        std::function<void(Widget&)> walk = [&](Widget& cw) {
            if (auto* l = dynamic_cast<Label*>(&cw))
                if (l->hwnd) { RECT r{}; ::GetWindowRect(l->hwnd, &r); rects.push_back(r); }
            for (auto& c : cw.children) if (c) walk(*c);
        };
        walk(*app.windows.back()->root);
        check(rects.size() == 3, "all three labels have windows");
        if (rects.size() == 3) {
            const double gap = 8.0 * detail::Scale();
            const double total = (rects[0].right - rects[0].left)
                               + (rects[1].right - rects[1].left)
                               + (rects[2].right - rects[2].left)
                               + 2 * gap;
            std::printf("    (track widths %d, %d, %d; total %.0f px incl. gaps)\n",
                        (int)(rects[0].right - rects[0].left),
                        (int)(rects[1].right - rects[1].left),
                        (int)(rects[2].right - rects[2].left),
                        total);
            const double boxW = 500.0 * detail::Scale();
            check(total <= boxW + 1.0, "the tracks and gaps fit inside the box");
            check(std::abs((rects[1].left - rects[0].right) - gap) < 1.5,
                  "the gap between column 0 and 1 is the declared 8 DIPs");
            check(std::abs((rects[2].left - rects[1].right) - gap) < 1.5,
                  "the gap between column 1 and 2 is the declared 8 DIPs");
        }
    }

    std::printf("\npercent tracks that over-subscribe are scaled back in\n");
    {
        auto grid = std::make_unique<Grid>();
        grid->columns = { { GridUnit::Percent, 80 }, { GridUnit::Percent, 80 } };
        grid->rows    = { { GridUnit::Fixed, 20 } };
        grid->AddCell<Label>(0, 0);
        grid->AddCell<Label>(1, 0);

        auto root = std::make_unique<VStack>();
        root->Add(std::move(grid));

        Window w;
        w.title = L"pct"; w.size = { 400, 200 }; w.content = std::move(root);
        w.show(app);

        std::vector<RECT> rects;
        std::function<void(Widget&)> walk = [&](Widget& cw) {
            if (auto* l = dynamic_cast<Label*>(&cw))
                if (l->hwnd) { RECT r{}; ::GetWindowRect(l->hwnd, &r); rects.push_back(r); }
            for (auto& c : cw.children) if (c) walk(*c);
        };
        walk(*app.windows.back()->root);
        if (rects.size() == 2) {
            const double boxW = 400.0 * detail::Scale();
            const double right = (double)rects[1].right;
            const double left  = (double)rects[0].left;
            std::printf("    (columns span %d..%d px, box is %.0f px)\n",
                        (int)left, (int)right, boxW);
            check(right - left <= boxW + 1.0,
                  "80% + 80% does not overflow the box");
            check(rects[0].right <= rects[1].left + 1,
                  "the two columns do not overlap");
        } else {
            check(false, "both labels have windows");
        }
    }

    std::printf("\nchildren attached to the same cell do not overlap\n");
    {
        // Two labels attached to the SAME cell: the resolver is documented to
        // move the second one to the first free cell, so they must not be
        // drawn on top of each other.
        auto grid = std::make_unique<Grid>();
        grid->columns = { { GridUnit::Fill, 1 }, { GridUnit::Fill, 1 } };
        grid->rows    = { { GridUnit::Fill, 1 } };
        grid->AddCell<Label>(0, 0);
        grid->AddCell<Label>(0, 0);

        auto root = std::make_unique<VStack>();
        root->Add(std::move(grid));

        Window w;
        w.title = L"collide"; w.size = { 400, 200 }; w.content = std::move(root);
        w.show(app);

        std::vector<RECT> rects;
        std::function<void(Widget&)> walk = [&](Widget& cw) {
            if (auto* l = dynamic_cast<Label*>(&cw))
                if (l->hwnd) { RECT r{}; ::GetWindowRect(l->hwnd, &r); rects.push_back(r); }
            for (auto& c : cw.children) if (c) walk(*c);
        };
        walk(*app.windows.back()->root);
        if (rects.size() == 2) {
            std::printf("    (rects %d,%d..%d,%d and %d,%d..%d,%d)\n",
                        (int)rects[0].left, (int)rects[0].top,
                        (int)rects[0].right, (int)rects[0].bottom,
                        (int)rects[1].left, (int)rects[1].top,
                        (int)rects[1].right, (int)rects[1].bottom);
            check(!Overlaps(rects[0], rects[1]),
                  "the two colliding children were separated");
        } else {
            check(false, "both labels have windows");
        }
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
