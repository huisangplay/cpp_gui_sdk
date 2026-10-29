// Is a widget measured ONCE per layout pass — and do the two passes agree?
//
// The SDK's layout has two phases: Measure (the container asks each child
// how big it wants to be) and Arrange (the container gives each child its
// final rect).
//
// VStack::OnMeasure measures every child. VStack::OnArrange ALSO
// measured every child — because the arrange pass needs the child's size
// to compute the shrink budget.
//
// The problem is not only the wasted work: the two passes hand the child
// DIFFERENT available sizes.
//
//   OnMeasure:  childAvail = { availW, availH - totalFixedH }
//   OnArrange:  childAvail = { innerW, remaining }
//
// `remaining` is the FULL height, `availH - totalFixedH` is the height
// left AFTER the children that came before. So a child is measured twice
// against two different constraints — and a widget whose size depends on
// the available height (one that wraps, one that reports a percentage of
// what it is offered) can get two DIFFERENT answers.
//
// The second answer wins, because the arrange pass is the one that
// positions the child. But the FIRST answer is what the stack used to
// compute its own preferred height — so the stack's own preferred size
// can disagree with the size its children actually got.
//
// The fix: the measure pass CACHES the child sizes and the arrange pass
// reuses them — the same "one resolution, read by both passes" contract
// the Grid already uses for its cell resolution and its track sizing.
//
// So the tests are:
//   1. each child is measured EXACTLY ONCE per layout pass;
//   2. the size the stack laid the child out at is the size the measure
//      pass computed (not a second, different answer);
//   3. the cache is discarded when the child list changes — a child added
//      at runtime must be measured and laid out, not answered from a
//      stale cache.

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
    // The available height each measure pass was offered.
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

    std::printf("a stack with two fractional children\n");
    {
        auto root = std::make_unique<VStack>();
        auto a = std::make_unique<FractionalWidget>();
        auto b = std::make_unique<FractionalWidget>();
        FractionalWidget* ra = a.get();
        FractionalWidget* rb = b.get();
        root->Add(std::move(a), std::move(b));

        Window w; w.title = L"frac"; w.size = { 400, 400 }; w.content = std::move(root);
        w.show(app);

        ra->measures = 0; rb->measures = 0;
        ra->offered.clear(); rb->offered.clear();
        app.layoutRoot(*app.windows.back());

        std::printf("    a: measured %d times, offered heights:", ra->measures);
        for (double h : ra->offered) std::printf(" %.1f", h);
        std::printf("\n    b: measured %d times, offered heights:", rb->measures);
        for (double h : rb->offered) std::printf(" %.1f", h);
        std::printf("\n");

        check(ra->measures == 1,
              "the first child is measured ONCE per layout pass");
        check(rb->measures == 1,
              "the second child is measured ONCE per layout pass");

        // The size the stack laid the child out at must be the size the
        // measure pass computed. Before the fix the arrange pass measured
        // the child a second time, against the FULL remaining height, and
        // used THAT answer — so the child was laid out at a height the
        // stack's own preferred size never accounted for.
        //
        // child 1 was measured against `availH - totalFixedH`, i.e. the
        // height left after child 0 took its half. So the height it was
        // laid out at must be exactly half of what it was offered.
        if (!ra->offered.empty() && !rb->offered.empty()) {
            const double wantA = ra->offered[0] * ra->fraction;
            const double wantB = rb->offered[0] * rb->fraction;
            std::printf("    a: laid out at %.1f, measure pass said %.1f\n",
                        ra->bounds_.h, wantA);
            std::printf("    b: laid out at %.1f, measure pass said %.1f\n",
                        rb->bounds_.h, wantB);
            check(std::fabs(ra->bounds_.h - wantA) < 0.001,
                  "the first child is laid out at the size the measure pass computed");
            check(std::fabs(rb->bounds_.h - wantB) < 0.001,
                  "the second child is laid out at the size the measure pass computed");
        }
    }

    std::printf("\nan HStack measures its children once too\n");
    {
        auto root = std::make_unique<HStack>();
        auto a = std::make_unique<FractionalWidget>();
        auto b = std::make_unique<FractionalWidget>();
        FractionalWidget* ra = a.get();
        FractionalWidget* rb = b.get();
        root->Add(std::move(a), std::move(b));

        Window w; w.title = L"frach"; w.size = { 400, 400 }; w.content = std::move(root);
        w.show(app);

        ra->measures = 0; rb->measures = 0;
        ra->offered.clear(); rb->offered.clear();
        app.layoutRoot(*app.windows.back());

        std::printf("    a: measured %d times, offered heights:", ra->measures);
        for (double h : ra->offered) std::printf(" %.1f", h);
        std::printf("\n    b: measured %d times, offered heights:", rb->measures);
        for (double h : rb->offered) std::printf(" %.1f", h);
        std::printf("\n");

        check(ra->measures == 1, "the HStack child is measured ONCE per layout pass");
        check(rb->measures == 1, "every HStack child is measured ONCE per layout pass");
    }

    std::printf("\nthe cache is discarded when a child is added at runtime\n");
    {
        auto root = std::make_unique<VStack>();
        auto a = std::make_unique<FractionalWidget>();
        FractionalWidget* ra = a.get();
        root->Add(std::move(a));
        // The root is moved into the window below, so keep a raw pointer.
        VStack* rootp = root.get();

        Window w; w.title = L"add"; w.size = { 400, 400 }; w.content = std::move(root);
        w.show(app);

        ra->measures = 0; ra->offered.clear();
        app.layoutRoot(*app.windows.back());
        check(ra->measures == 1, "the first layout measured the child once");

        // Add a second child at runtime. The cache still describes the OLD
        // child list, so it must not be reused — the new child has to be
        // measured, and the old one too (the shrink budget needs both).
        auto b = std::make_unique<FractionalWidget>();
        FractionalWidget* rb = b.get();
        rootp->Add(std::move(b));

        ra->measures = 0; rb->measures = 0;
        ra->offered.clear(); rb->offered.clear();
        app.layoutRoot(*app.windows.back());

        std::printf("    a: measured %d times, b: measured %d times\n",
                    ra->measures, rb->measures);
        check(rb->measures >= 1,
              "the child added at runtime was measured (not answered from a stale cache)");
        check(ra->measures >= 1,
              "the existing child was re-measured after the child list changed");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
