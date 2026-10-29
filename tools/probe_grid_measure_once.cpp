// Does the Grid measure its children ONCE per layout pass — and do the two
// passes agree?
//
// The Grid had the same defect family the stacks had, and one extra.
//
// 1. DOUBLE MEASURE. Grid::OnArrange called OnMeasure({final.w, final.h})
//    and used what came back. But the measure pass measured the children
//    against the box the grid was OFFERED, while the arrange pass
//    re-measured them against the box the grid was ACTUALLY given —
//    different numbers whenever the grid is nested in a stack (the stack
//    offers its children the height left after the children before them).
//    So a child that sizes itself relative to its box got two different
//    answers, and the two passes described two different grids.
//
// 2. TWO DIFFERENT MINIMUMS. The measure pass seeded the sizer from the
//    child's measured PREFERRED size; the arrange pass seeded it from the
//    child's declared MINIMUM (`minW_` / `minH_`). For a stack child —
//    whose `minH_` is deliberately 0 so it can be squeezed — that minimum
//    is 0, so the arrange pass sized the track for ZERO content and the
//    child came out 0 pixels tall.
//
// So the tests are:
//   1. each child is measured EXACTLY ONCE per layout pass;
//   2. the child is laid out at the size the measure pass computed —
//      never 0;
//   3. a grid nested in a stack agrees with a grid that is not.

#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <cmath>
#include <memory>
#include <vector>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

// A widget whose preferred height is a FRACTION of the available height.
//
// This is the shape of a widget that scales with its box — and it makes
// the two measurement passes disagree, because they are offered
// different heights.
struct FractionalWidget : Widget {
    int measures = 0;
    double fraction = 0.5;
    std::vector<double> offered;
    const wchar_t* kind() const override { return L"FractionalWidget"; }
    Size OnMeasure(Size avail) override {
        ++measures;
        offered.push_back(avail.h);
        prefW_ = 40;
        prefH_ = avail.h * fraction;
        minW_ = prefW_; minH_ = 0;
        return { prefW_, prefH_ };
    }
    void OnArrange(Rect f) override { bounds_ = f; }
    void OnCreate(HWND, HINSTANCE) override {}
    void OnSync() override {}
};

int main() {
    Application app;

    std::printf("a grid measures its child once\n");
    {
        auto root = std::make_unique<Grid>();
        auto a = std::make_unique<FractionalWidget>();
        FractionalWidget* ra = a.get();
        root->AddCell(std::move(a), 0, 0);

        Window w; w.title = L"grid"; w.size = { 400, 400 }; w.content = std::move(root);
        w.show(app);

        ra->measures = 0; ra->offered.clear();
        app.layoutRoot(*app.windows.back());

        std::printf("    measured %d times, offered heights:", ra->measures);
        for (double h : ra->offered) std::printf(" %.1f", h);
        std::printf("\n");
        check(ra->measures == 1,
              "the grid child is measured ONCE per layout pass");
    }

    std::printf("\na grid nested in a stack measures its child once too\n");
    {
        auto root = std::make_unique<VStack>();
        // A fixed-height sibling, so the grid is offered less height than
        // the window has — the case where the two passes used to disagree.
        auto sib = std::make_unique<FractionalWidget>();
        sib->fixedHeight = 100;
        root->Add(std::move(sib));

        auto grid = std::make_unique<Grid>();
        auto a = std::make_unique<FractionalWidget>();
        FractionalWidget* ra = a.get();
        grid->AddCell(std::move(a), 0, 0);
        root->Add(std::move(grid));

        Window w; w.title = L"grid2"; w.size = { 400, 400 }; w.content = std::move(root);
        w.show(app);

        ra->measures = 0; ra->offered.clear();
        app.layoutRoot(*app.windows.back());

        std::printf("    measured %d times, offered heights:", ra->measures);
        for (double h : ra->offered) std::printf(" %.1f", h);
        std::printf("\n    laid out at height %.1f\n", ra->bounds_.h);
        check(ra->measures == 1,
              "the nested grid child is measured ONCE per layout pass");
        check(ra->bounds_.h > 0,
              "the nested grid child is NOT laid out at zero height");
        if (!ra->offered.empty()) {
            const double want = ra->offered[0] * ra->fraction;
            std::printf("    (the measure pass said %.1f)\n", want);
            check(std::fabs(ra->bounds_.h - want) < 0.001,
                  "it is laid out at the size the measure pass computed");
        }
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
