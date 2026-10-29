// Probe: a TabControl's page bodies must be measured against the SAME box
// they are arranged into.
//
// The TabControl's body rect is the tab control's own rect minus the
// kTabBody* insets. The measure pass measures the bodies against
// `available.w - insets` and `available.h - chrome`, while the arrange
// pass places them in `bounds_.w - insets` and `bounds_.h - insets`.
//
// Those agree only when the TabControl was given exactly the box it was
// offered. A parent stack offers its children "what is left after the
// children before them", so a TabControl inside a VStack is measured
// against one height and arranged into another — and a body that sizes
// itself relative to the box it is offered gets two different answers.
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

// A body that reports a fraction of the height it is offered, and records
// every height it was offered.
struct Fractional : Widget {
    mutable double offeredH = 0;
    mutable int    offers = 0;
    double frac = 0.5;
    const wchar_t* kind() const override { return L"Fractional"; }
    Size OnMeasure(Size avail) override {
        offeredH = avail.h;
        ++offers;
        prefW_ = 100; prefH_ = avail.h * frac;
        minW_ = prefW_; minH_ = prefH_;
        return { prefW_, prefH_ };
    }
};

} // namespace

int main() {
    // A TabControl whose body reports HALF the height it is offered.
    // If the measure and the arrange passes offer it the same box, the
    // body's laid-out height is exactly half the body rect's height.
    TabControl_ tc;
    tc.fixedWidth = 300;
    tc.fixedHeight = 200;

    auto body = std::make_unique<Fractional>();
    Fractional* raw = body.get();
    tc.tabs.push_back(TabPage{ L"one", std::move(body) });

    // The body rect the TabControl's own arrange produces:
    //   x = kTabBodyInsetL, y = kTabBodyInsetT
    //   w = bounds.w - kTabBodyInsetL - kTabBodyInsetR
    //   h = bounds.h - kTabBodyInsetT - kTabBodyInsetB
    const double bodyH = 200 - detail::kTabBodyInsetT - detail::kTabBodyInsetB;

    tc.OnMeasure({ 300, 200 });

    std::printf("body offered height %.1f (body rect height %.1f)\n",
                raw->offeredH, bodyH);
    check(std::fabs(raw->offeredH - bodyH) < 0.001,
          L"the TabControl measures its body against the body-rect height");

    // Now arrange it into the box the layout pass will actually give it.
    // A VStack that offers "what is left after the children before them"
    // is the case that used to disagree.
    VStack s;
    s.Add(std::make_unique<Label>(Label::Options{}));
    auto tcUp = std::make_unique<TabControl_>();
    TabControl_* rawTc = tcUp.get();
    {
        auto b2 = std::make_unique<Fractional>();
        Fractional* raw2 = b2.get();
        tcUp->tabs.push_back(TabPage{ L"one", std::move(b2) });
        s.Add(std::move(tcUp));

        s.OnMeasure({ 300, 400 });
        s.OnArrange(Rect{ 0, 0, 300, 400 });

        // The TabControl's own box after the stack arranged it.
        const double tcBodyH = rawTc->bounds_.h -
                               detail::kTabBodyInsetT - detail::kTabBodyInsetB;
        std::printf("in a VStack: tab bounds %.1fx%.1f, body rect h %.1f, offered h %.1f\n",
                    rawTc->bounds_.w, rawTc->bounds_.h, tcBodyH, raw2->offeredH);
        check(std::fabs(raw2->offeredH - tcBodyH) < 0.001,
              L"a TabControl inside a stack measures its body against the box it gets");
        (void)raw;
    }

    if (failures == 0) std::printf("probe_tab_body_measure: PASSED\n");
    else              std::printf("probe_tab_body_measure: %d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
