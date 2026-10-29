// Probe: the Pager's content must be measured against the box it is
// arranged into.
//
// The Pager's content is laid out by Application::layoutRoot's
// container-body pass, at the Pager's own rect. It has to be MEASURED
// against that same rect, or a content that sizes itself relative to the
// box it is offered gets two different answers.
#include "../gui.hpp"
#include <cstdio>
#include <vector>

using namespace gui;

namespace {

int failures = 0;
void check(bool ok, const wchar_t* what) {
    if (!ok) { std::printf("FAIL: %ls\n", what); ++failures; }
    else     { std::printf("ok:   %ls\n", what); }
}

// A content that reports a fraction of the width it is offered, and
// records every width it was offered.
struct Fractional : Widget {
    mutable double offeredW = 0;
    mutable int    offers = 0;
    double frac = 0.5;
    const wchar_t* kind() const override { return L"Fractional"; }
    Size OnMeasure(Size avail) override {
        offeredW = avail.w;
        ++offers;
        prefW_ = avail.w * frac; prefH_ = 20;
        minW_ = prefW_; minH_ = prefH_;
        return { prefW_, prefH_ };
    }
};

} // namespace

int main() {
    // A Pager at the top level of a window: layoutRoot measures it with the
    // full client width and arranges it at the same width.
    {
        Pager pg;
        pg.fixedWidth = 300;
        pg.fixedHeight = 120;
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        pg.content = std::move(c);

        pg.OnMeasure({ 300, 120 });
        pg.OnArrange(Rect{ 0, 0, 300, 120 });

        std::printf("top level: offered %.1f, pager bounds %.1f\n",
                    raw->offeredW, pg.bounds_.w);
        check(std::fabs(raw->offeredW - pg.bounds_.w) < 0.001,
              L"a top-level Pager measures its content against its own width");
    }

    // A Pager inside a VStack: the stack stretches the Pager to the full
    // content width, which may be WIDER than the width the Pager was
    // measured against. The content must be measured against the width the
    // Pager ends up with.
    {
        VStack s;
        s.Add(std::make_unique<Label>(Label::Options{}));

        auto pg = std::make_unique<Pager>();
        Pager_* rawPg = pg.get();
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        pg->content = std::move(c);
        s.Add(std::move(pg));

        s.OnMeasure({ 400, 300 });
        s.OnArrange(Rect{ 0, 0, 400, 300 });

        std::printf("in a VStack: offered %.1f, pager bounds %.1f\n",
                    raw->offeredW, rawPg->bounds_.w);
        check(std::fabs(raw->offeredW - rawPg->bounds_.w) < 0.001,
              L"a Pager inside a stack measures its content against its own width");
    }

    if (failures == 0) std::printf("probe_pager_content_measure: PASSED\n");
    else              std::printf("probe_pager_content_measure: %d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
