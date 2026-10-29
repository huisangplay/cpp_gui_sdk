// Probe: a container's body must be measured against the SAME box it is
// arranged into.
//
// The GroupBox adds a caption strip and side insets around its body. The
// measure pass used to offer the body the FULL width, while the arrange
// pass placed it in the inset box — two different constraints.
//
// The tell-tale symptom: a body that reports a FRACTION of the width it
// is offered must end up laid out at that fraction of the BODY box.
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

// A body that reports a fraction of the box it is offered.
struct Fractional : Widget {
    mutable double offeredW = 0;
    mutable double offeredH = 0;
    double frac = 0.5;
    const wchar_t* kind() const override { return L"Fractional"; }
    Size OnMeasure(Size avail) override {
        offeredW = avail.w;
        offeredH = avail.h;
        prefW_ = avail.w * frac; prefH_ = avail.h * frac;
        minW_ = prefW_; minH_ = prefH_;
        return { prefW_, prefH_ };
    }
};

} // namespace

int main() {
    const double boxW = 300, boxH = 200;
    const double bodyW = boxW - 2 * detail::kGroupBoxSideInset;
    const double bodyH = boxH - detail::kGroupBoxChrome;

    {
        GroupBox_ gb;
        gb.fixedWidth = (int)boxW;
        gb.fixedHeight = (int)boxH;
        auto b = std::make_unique<Fractional>();
        Fractional* raw = b.get();
        gb.body = std::move(b);

        gb.OnMeasure({ boxW, boxH });
        gb.OnArrange(Rect{ 0, 0, boxW, boxH });

        std::printf("GroupBox: offered %.1fx%.1f (body box %.1fx%.1f)\n",
                    raw->offeredW, raw->offeredH, bodyW, bodyH);
        check(std::fabs(raw->offeredW - bodyW) < 0.001,
              L"the GroupBox measures its body against the BODY width");
        check(std::fabs(raw->offeredH - bodyH) < 0.001,
              L"the GroupBox measures its body against the BODY height");

        // The body is arranged into the BODY box — the same box it was
        // measured against. (A container that stretches its content
        // overrides the content's own preferred size; that is the VStack's
        // rule too, and the important invariant is that the box offered
        // and the box used are the SAME one.)
        check(std::fabs(raw->bounds_.w - bodyW) < 0.001,
              L"the body is arranged into the box it was measured against");
        check(std::fabs(raw->bounds_.h - bodyH) < 0.001,
              L"the body's height matches the box it was measured against");
        check(std::fabs(raw->bounds_.x - detail::kGroupBoxSideInset) < 0.001 &&
              std::fabs(raw->bounds_.y - detail::kGroupBoxChromeTop) < 0.001,
              L"the body sits at the shared inset origin");
    }

    // The GroupBox's own preferred size must account for the chrome it
    // adds — otherwise a parent sizes the GroupBox too small and the body
    // is squeezed.
    {
        GroupBox_ gb;
        gb.fixedWidth = 0;
        gb.fixedHeight = 0;
        auto b = std::make_unique<Fractional>();
        Fractional* raw = b.get();
        b->frac = 1.0;   // the body fills the box it is offered
        gb.body = std::move(b);

        const Size sz = gb.OnMeasure({ 300, 200 });
        std::printf("GroupBox pref: %.1fx%.1f (body %.1fx%.1f)\n",
                    sz.w, sz.h, raw->prefW_, raw->prefH_);
        check(std::fabs(sz.w - (bodyW + 2 * detail::kGroupBoxSideInset)) < 0.001,
              L"the GroupBox's preferred width includes the side insets");
        check(std::fabs(sz.h - (bodyH + detail::kGroupBoxChrome)) < 0.001,
              L"the GroupBox's preferred height includes the vertical chrome");
    }

    if (failures == 0) std::printf("probe_groupbox_body_measure: PASSED\n");
    else              std::printf("probe_groupbox_body_measure: %d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
