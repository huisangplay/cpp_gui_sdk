// Probe: the measure pass and the arrange pass must agree on the CONTENT
// box of every layout container.
//
// Every container has a padding. The children live in the box MINUS the
// padding. The measure pass used to offer the children the FULL offered
// box (padding included) while the arrange pass placed them in the
// content box — two different constraints, so a child that sizes itself
// relative to the box it is offered got two different answers, and the
// two passes described two different layouts.
//
// The tell-tale symptom is a child that reports a FRACTION of the width
// it is offered: it must report the same fraction of the content box in
// both passes.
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

// A child that reports a fraction of the width it is offered, and records
// every width it was offered.
struct Fractional : Widget {
    mutable double offeredW = 0;
    mutable int    offers = 0;
    double frac = 0.5;
    const wchar_t* kind() const override { return L"Fractional"; }
    Size OnMeasure(Size avail) override {
        offeredW = avail.w;
        ++offers;
        prefW_ = avail.w * frac;
        prefH_ = 20;
        minW_ = prefW_; minH_ = prefH_;
        return { prefW_, prefH_ };
    }
};

} // namespace

int main() {
    const double boxW = 200, boxH = 100;
    const double padL = 12, padR = 12, padT = 6, padB = 6;
    const double contentW = boxW - padL - padR;   // 176

    std::printf("box %.0fx%.0f, padding %.0f/%.0f/%.0f/%.0f -> content %.0f\n",
                boxW, boxH, padL, padR, padT, padB, contentW);

    // ── VStack ────────────────────────────────────────────────────────
    {
        VStack s;
        s.paddingLeft = padL; s.paddingRight = padR;
        s.paddingTop = padT;  s.paddingBottom = padB;
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        s.Add(std::move(c));

        s.OnMeasure({ boxW, boxH });
        s.OnArrange(Rect{ 0, 0, boxW, boxH });

        std::printf("VStack: offered %.1f (want %.1f), child w %.1f, x %.1f\n",
                    raw->offeredW, contentW, raw->bounds_.w, raw->bounds_.x);
        check(std::fabs(raw->offeredW - contentW) < 0.001,
              L"VStack measures its child against the CONTENT width");
        // The VStack's cross axis is horizontal and stretches by default,
        // so the child fills the content width — the width it was offered.
        check(std::fabs(raw->bounds_.w - contentW) < 0.001,
              L"VStack stretches its child to the CONTENT width");
        check(std::fabs(raw->bounds_.x - padL) < 0.001,
              L"VStack's child sits inside the left padding");
        check(std::fabs((raw->bounds_.x + raw->bounds_.w) - (boxW - padR)) < 0.001,
              L"VStack's child does not cross the right padding");
    }

    // ── HStack (no wrap) ──────────────────────────────────────────────
    {
        HStack s;
        s.paddingLeft = padL; s.paddingRight = padR;
        s.paddingTop = padT;  s.paddingBottom = padB;
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        s.Add(std::move(c));

        s.OnMeasure({ boxW, boxH });
        s.OnArrange(Rect{ 0, 0, boxW, boxH });

        std::printf("HStack: offered %.1f (want %.1f), child w %.1f, x %.1f\n",
                    raw->offeredW, contentW, raw->bounds_.w, raw->bounds_.x);
        check(std::fabs(raw->offeredW - contentW) < 0.001,
              L"HStack measures its child against the CONTENT width");
        // The HStack does NOT stretch by default — a child keeps the width
        // it measured, which is the fraction of the CONTENT box.
        check(std::fabs(raw->bounds_.w - contentW * raw->frac) < 0.001,
              L"HStack's child keeps the width it measured");
        check(raw->bounds_.x + raw->bounds_.w <= (boxW - padR) + 0.001,
              L"HStack's child does not cross the right padding");
    }

    // ── Grid ──────────────────────────────────────────────────────────
    {
        Grid g;
        g.paddingLeft = padL; g.paddingRight = padR;
        g.paddingTop = padT;  g.paddingBottom = padB;
        g.columns = { GridLength{ GridUnit::Auto, 0 } };
        g.rows    = { GridLength{ GridUnit::Auto, 0 } };
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        g.attach(*c, 0, 0);
        g.Add(std::move(c));

        g.OnMeasure({ boxW, boxH });
        g.OnArrange(Rect{ 0, 0, boxW, boxH });

        std::printf("Grid: offered %.1f (want %.1f), child w %.1f, x %.1f\n",
                    raw->offeredW, contentW, raw->bounds_.w, raw->bounds_.x);
        check(std::fabs(raw->offeredW - contentW) < 0.001,
              L"Grid measures its child against the CONTENT width");
        check(std::fabs(raw->bounds_.x - padL) < 0.001,
              L"Grid's child sits inside the left padding");
        check(std::fabs((raw->bounds_.x + raw->bounds_.w) - (boxW - padR)) < 0.001,
              L"Grid's child does not cross the right padding");
    }

    if (failures == 0) std::printf("probe_container_padding: PASSED\n");
    else              std::printf("probe_container_padding: %d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
