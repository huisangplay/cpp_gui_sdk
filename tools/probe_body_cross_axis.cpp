// Probe: a container's body must be measured against the box it is
// ARRANGED into — even when the container is nested in a layout stack.
//
// The container's own OnMeasure runs BEFORE the container has been
// arranged, so the box it knows about is the box the parent OFFERED. On
// the cross axis that is not the box the container ends up with: a VStack
// stretches its children to the stack's full content width, but measures
// them against the offered width.
//
// A GroupBox inside a VStack was therefore measured against a 484-DIP body
// box and then arranged into a 284-DIP one. A body that sizes itself
// relative to the box it is offered (one that reports a fraction of the
// height, one that wraps) got two different answers, and the layout the
// GroupBox measured was not the layout it displayed.
//
// The fix: the body-task pass in Application::layoutRoot re-measures the
// body against the FINAL rect before arranging it into that rect.
//
// This probe checks the invariant for both container types, nested in a
// VStack (the cross-axis stretch) and pinned (the pinned-size case).
#include "../gui.hpp"
#include <cstdio>
#include <cmath>
#include <memory>

using namespace gui;

namespace {

int failures = 0;
void check(bool ok, const wchar_t* what) {
    if (!ok) { std::printf("FAIL: %ls\n", what); ++failures; }
    else     { std::printf("ok:   %ls\n", what); }
}

// A body that reports a fraction of the box it is offered, and records
// the LAST box it was offered.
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
    // ── 1. a GroupBox inside a VStack ─────────────────────────────────
    {
        VStack s;
        s.Add(std::make_unique<Label>(Label::Options{}));

        auto gb = std::make_unique<GroupBox_>();
        GroupBox_* rawGb = gb.get();
        gb->title = L"g";
        auto b = std::make_unique<Fractional>();
        Fractional* raw = b.get();
        gb->body = std::move(b);
        s.Add(std::move(gb));

        s.OnMeasure({ 300, 400 });
        s.OnArrange(Rect{ 0, 0, 300, 400 });

        const double bodyW = rawGb->bounds_.w - 2 * detail::kGroupBoxSideInset;
        const double bodyH = rawGb->bounds_.h - detail::kGroupBoxChrome;
        std::printf("GroupBox in a stack: bounds %.1fx%.1f, body box %.1fx%.1f, offered %.1fx%.1f\n",
                    rawGb->bounds_.w, rawGb->bounds_.h, bodyW, bodyH,
                    raw->offeredW, raw->offeredH);
        check(std::fabs(raw->offeredW - bodyW) < 0.001,
              L"a GroupBox in a stack measures its body against the body box");
        check(std::fabs(raw->offeredH - bodyH) < 0.001,
              L"a GroupBox in a stack measures its body against the body box height");
    }

    // ── 2. a TabControl inside a VStack ───────────────────────────────
    {
        VStack s;
        s.Add(std::make_unique<Label>(Label::Options{}));

        auto tc = std::make_unique<TabControl_>();
        TabControl_* rawTc = tc.get();
        auto b = std::make_unique<Fractional>();
        Fractional* raw = b.get();
        tc->tabs.push_back(TabPage{ L"one", std::move(b) });
        s.Add(std::move(tc));

        s.OnMeasure({ 300, 400 });
        s.OnArrange(Rect{ 0, 0, 300, 400 });

        const double bodyW = rawTc->bounds_.w - detail::kTabBodyInsetL - detail::kTabBodyInsetR;
        const double bodyH = rawTc->bounds_.h - detail::kTabBodyInsetT - detail::kTabBodyInsetB;
        std::printf("TabControl in a stack: bounds %.1fx%.1f, body box %.1fx%.1f, offered %.1fx%.1f\n",
                    rawTc->bounds_.w, rawTc->bounds_.h, bodyW, bodyH,
                    raw->offeredW, raw->offeredH);
        check(std::fabs(raw->offeredW - bodyW) < 0.001,
              L"a TabControl in a stack measures its body against the body box");
        check(std::fabs(raw->offeredH - bodyH) < 0.001,
              L"a TabControl in a stack measures its body against the body box height");
    }

    // ── 3. a PINNED GroupBox inside a VStack ──────────────────────────
    // The pinned size is the container's TOTAL size, so the body box is
    // the pinned size minus the chrome — regardless of what the parent
    // offered.
    {
        VStack s;
        s.Add(std::make_unique<Label>(Label::Options{}));

        auto gb = std::make_unique<GroupBox_>();
        GroupBox_* rawGb = gb.get();
        gb->title = L"g";
        gb->fixedWidth = 200;
        gb->fixedHeight = 150;
        auto b = std::make_unique<Fractional>();
        Fractional* raw = b.get();
        gb->body = std::move(b);
        s.Add(std::move(gb));

        s.OnMeasure({ 300, 400 });
        s.OnArrange(Rect{ 0, 0, 300, 400 });

        const double bodyW = rawGb->bounds_.w - 2 * detail::kGroupBoxSideInset;
        const double bodyH = rawGb->bounds_.h - detail::kGroupBoxChrome;
        std::printf("pinned GroupBox: bounds %.1fx%.1f, body box %.1fx%.1f, offered %.1fx%.1f\n",
                    rawGb->bounds_.w, rawGb->bounds_.h, bodyW, bodyH,
                    raw->offeredW, raw->offeredH);
        check(std::fabs(raw->offeredW - bodyW) < 0.001,
              L"a pinned GroupBox measures its body against the pinned body box");
        check(std::fabs(raw->offeredH - bodyH) < 0.001,
              L"a pinned GroupBox measures its body against the pinned body box height");
    }

    // ── 4. the body is ARRANGED into the box it was measured against ──
    {
        VStack s;
        s.Add(std::make_unique<Label>(Label::Options{}));

        auto gb = std::make_unique<GroupBox_>();
        gb->title = L"g";
        auto b = std::make_unique<Fractional>();
        Fractional* raw = b.get();
        gb->body = std::move(b);
        s.Add(std::move(gb));

        s.OnMeasure({ 300, 400 });
        s.OnArrange(Rect{ 0, 0, 300, 400 });

        std::printf("body bounds %.1fx%.1f, offered %.1fx%.1f\n",
                    raw->bounds_.w, raw->bounds_.h, raw->offeredW, raw->offeredH);
        check(std::fabs(raw->bounds_.w - raw->offeredW) < 0.001 &&
              std::fabs(raw->bounds_.h - raw->offeredH) < 0.001,
              L"the body is arranged into the box it was measured against");
    }

    if (failures == 0) std::printf("probe_body_cross_axis: PASSED\n");
    else              std::printf("probe_body_cross_axis: %d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
