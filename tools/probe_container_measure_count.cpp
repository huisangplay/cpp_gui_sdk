// How many times is a container body actually measured per layout pass?
//
// GroupBox_::OnArrange, TabControl via layoutRoot, and (before this change)
// Pager_::OnArrange all arrange their body. layoutRoot ALSO runs a container
// body pass over every body-owning container. Where both fire, the body is
// measured and arranged twice per frame.
//
// That is wasteful but not necessarily wrong — the two passes use the same
// rect. The distinguishing test is whether the SECOND pass produces different
// geometry than the first, i.e. whether the duplication can ever disagree.
//
// This probe counts measurements per body, so the duplication is visible, and
// checks that the final geometry is the one the container's client area implies.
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

// A body that records how often it is measured and arranged.
struct CountingBody : Widget {
    int measures = 0;
    int arranges = 0;
    const wchar_t* kind() const override { return L"CountingBody"; }
    Size OnMeasure(Size avail) override {
        ++measures;
        prefW_ = 40; prefH_ = 30;
        minW_ = prefW_; minH_ = prefH_;
        (void)avail;
        return { prefW_, prefH_ };
    }
    void OnArrange(Rect f) override { ++arranges; bounds_ = f; }
    void OnCreate(HWND, HINSTANCE) override {}
    void OnSync() override {}
};

int main() {
    Application app;

    std::printf("how often a GroupBox body is measured per layout pass\n");
    {
        auto gb = std::make_unique<GroupBox_>();
        gb->title = L"g";
        gb->fixedWidth = 240;
        gb->fixedHeight = 180;
        GroupBox_* rawGb = gb.get();
        auto body = std::make_unique<CountingBody>();
        CountingBody* rawBody = body.get();
        gb->body = std::move(body);

        auto root = std::make_unique<VStack>();
        root->Add(std::move(gb));

        Window w;
        w.title = L"gb"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);

        rawBody->measures = 0;
        rawBody->arranges = 0;
        app.layoutRoot(*app.windows.back());

        std::printf("    (one layoutRoot: %d measures, %d arranges)\n",
                    rawBody->measures, rawBody->arranges);
        check(rawBody->arranges > 0, "the body was arranged at least once");
        // The body rect must be the GroupBox's client area minus the shared
        // chrome constants — from whichever pass won.
        const double wantW = rawGb->bounds_.w - 2 * detail::kGroupBoxSideInset;
        const double wantH = rawGb->bounds_.h - detail::kGroupBoxChrome;
        std::printf("    (bounds %.1fx%.1f, body %.1fx%.1f, want %.1fx%.1f)\n",
                    rawGb->bounds_.w, rawGb->bounds_.h,
                    rawBody->bounds_.w, rawBody->bounds_.h, wantW, wantH);
        check(std::fabs(rawBody->bounds_.w - wantW) < 0.001 &&
              std::fabs(rawBody->bounds_.h - wantH) < 0.001,
              "the body fills the GroupBox client area minus chrome");
        check(std::fabs(rawBody->bounds_.x - detail::kGroupBoxSideInset) < 0.001 &&
              std::fabs(rawBody->bounds_.y - detail::kGroupBoxChromeTop) < 0.001,
              "the body sits at the shared inset origin");
    }

    std::printf("\nthe Pager body is arranged exactly once (single authority)\n");
    {
        auto pg = std::make_unique<Pager>();
        pg->fixedWidth = 200;
        pg->fixedHeight = 120;
        Pager_* rawPg = pg.get();
        auto body = std::make_unique<CountingBody>();
        CountingBody* rawBody = body.get();
        pg->content = std::move(body);

        auto root = std::make_unique<VStack>();
        root->Add(std::move(pg));

        Window w;
        w.title = L"pg"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);

        rawBody->measures = 0;
        rawBody->arranges = 0;
        app.layoutRoot(*app.windows.back());

        std::printf("    (one layoutRoot: %d measures, %d arranges)\n",
                    rawBody->measures, rawBody->arranges);
        check(rawBody->arranges == 1,
              "the Pager content is arranged exactly once per pass");
        check(rawBody->measures == 1,
              "and measured exactly once per pass");
        check(std::fabs(rawBody->bounds_.w - rawPg->bounds_.w) < 0.001 &&
              std::fabs(rawBody->bounds_.h - rawPg->bounds_.h) < 0.001,
              "it still fills the Pager");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
