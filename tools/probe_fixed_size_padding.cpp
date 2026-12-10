// probe_fixed_size_padding — a container's children must be measured
// against the SAME content box they are arranged into, and that box has to
// be derived from the container's OWN size.
//
// Three defects are covered here, all of them the same shape: the measure
// pass and the arrange pass disagreed about the box.
//
//   1. THE PADDING WAS SUBTRACTED TWICE.
//
//          double availW = available.w;
//          if (fixedWidthDip() > 0) availW = fixedWidthDip() - paddingLeft - paddingRight;
//          ...
//          availW -= paddingLeft + paddingRight;     // <-- again
//
//      `fixedWidth` is the container's TOTAL size, so its content box is
//      `fixedWidth - padding`. The pinned-size branch already removed the
//      padding, and then the common code removed it again — so the
//      children were measured against a box that was 2x the padding
//      narrower than the one they were arranged into.
//
//      Measured: a VStack pinned to 200 wide with 10-DIP side padding
//      offered its child 160 DIPs, while the arrange pass gave it 180.
//
//   2. A PINNED-SIZE CONTAINER MEASURED ITS CHILDREN AGAINST THE OFFERED
//      SIZE, not its own.
//
//      A `Grid` pinned to 120 wide inside a 500-wide parent measured its
//      children against 500 DIPs and then arranged them in 120. The same
//      applied to `GroupBox` (body), `TabControl` (page bodies) and
//      `ScrollView` (viewport + measurement budget).
//
//   3. `VStack`'s PREFERRED WIDTH LOST ITS PADDING.
//
//      The padding was seeded as a FLOOR (`maxW = paddingLeft +
//      paddingRight`, then `maxW = max(childWidth)`) instead of being
//      ADDED back, so a VStack with a 50-DIP child and 10-DIP side
//      padding reported 50 DIPs wide instead of 70. A parent that sized
//      the stack to its preferred width then handed the content box only
//      30 DIPs, and the child was squeezed into a third of its natural
//      width.
//
// The tell-tale symptom in every case is a child that reports a FRACTION
// of the box it is offered: it must see the content box, not a
// doubly-shrunk or wrongly-sized one.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <cmath>
#include <memory>

using namespace gui;

namespace {

int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
    else     { std::printf("ok:   %s\n", what); }
}

// A child that reports a fraction of the box it is offered, and remembers
// every box it was offered.
struct Fractional : Widget {
    mutable double offeredW = 0;
    mutable double offeredH = 0;
    double fracW = 0.5;
    double fracH = 0.5;
    const wchar_t* kind() const override { return L"Fractional"; }
    Size OnMeasure(Size avail) override {
        offeredW = avail.w;
        offeredH = avail.h;
        prefW_ = avail.w * fracW;
        prefH_ = avail.h * fracH;
        minW_ = prefW_; minH_ = prefH_;
        return { prefW_, prefH_ };
    }
};

// A child with a FIXED preferred size, so the arithmetic is easy to
// reason about.
struct Fixed : Widget {
    double w = 50, h = 20;
    const wchar_t* kind() const override { return L"Fixed"; }
    Size OnMeasure(Size) override {
        prefW_ = w; prefH_ = h; minW_ = w; minH_ = h;
        return { w, h };
    }
};

void setPadding(VStack& s, double l, double t, double r, double b) {
    s.paddingLeft = l; s.paddingTop = t; s.paddingRight = r; s.paddingBottom = b;
}
void setPadding(HStack& s, double l, double t, double r, double b) {
    s.paddingLeft = l; s.paddingTop = t; s.paddingRight = r; s.paddingBottom = b;
}
void setPadding(Grid& s, double l, double t, double r, double b) {
    s.paddingLeft = l; s.paddingTop = t; s.paddingRight = r; s.paddingBottom = b;
}

} // namespace

int main() {
    Application app;
    const double padL = 10, padR = 10, padT = 5, padB = 5;

    // ── 1. the padding is subtracted exactly once ─────────────────────
    {
        VStack s;
        setPadding(s, padL, padT, padR, padB);
        s.fixedWidth = 200;          // the container's TOTAL width
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        s.Add(std::move(c));

        s.OnMeasure({ 500, 400 });
        s.OnArrange(Rect{ 0, 0, 200, 400 });

        const double want = 200 - padL - padR;   // 180
        std::printf("VStack pinned width: offered %.1f (want %.1f)\n",
                    raw->offeredW, want);
        check(std::fabs(raw->offeredW - want) < 0.001,
              "VStack measures its child against the pinned content width");
    }
    {
        HStack s;
        setPadding(s, padL, padT, padR, padB);
        s.fixedWidth = 200;
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        s.Add(std::move(c));

        s.OnMeasure({ 500, 400 });
        s.OnArrange(Rect{ 0, 0, 200, 400 });

        const double want = 200 - padL - padR;
        std::printf("HStack pinned width: offered %.1f (want %.1f)\n",
                    raw->offeredW, want);
        check(std::fabs(raw->offeredW - want) < 0.001,
              "HStack measures its child against the pinned content width");
    }
    {
        VStack s;
        setPadding(s, padL, padT, padR, padB);
        s.fixedHeight = 100;         // the container's TOTAL height
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        s.Add(std::move(c));

        s.OnMeasure({ 500, 400 });
        s.OnArrange(Rect{ 0, 0, 500, 100 });

        const double want = 100 - padT - padB;   // 90
        std::printf("VStack pinned height: offered %.1f (want %.1f)\n",
                    raw->offeredH, want);
        check(std::fabs(raw->offeredH - want) < 0.001,
              "VStack measures its child against the pinned content height");
    }
    {
        HStack s;
        setPadding(s, padL, padT, padR, padB);
        s.fixedWidth = 200;
        s.fixedHeight = 100;
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        s.Add(std::move(c));

        s.OnMeasure({ 500, 400 });
        s.OnArrange(Rect{ 0, 0, 200, 100 });

        std::printf("HStack pinned both: offered %.1fx%.1f (want %.1fx%.1f)\n",
                    raw->offeredW, raw->offeredH,
                    200 - padL - padR, 100 - padT - padB);
        check(std::fabs(raw->offeredW - (200 - padL - padR)) < 0.001 &&
              std::fabs(raw->offeredH - (100 - padT - padB)) < 0.001,
              "HStack measures its child against the pinned content box");
    }

    // ── 2. a pinned container measures against ITS OWN size ───────────
    {
        Grid g;
        setPadding(g, padL, padT, padR, padB);
        g.columns = { GridLength{ GridUnit::Auto, 0 } };
        g.rows    = { GridLength{ GridUnit::Auto, 0 } };
        g.fixedWidth = 120;         // the grid's TOTAL width
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        g.attach(*c, 0, 0);
        g.Add(std::move(c));

        g.OnMeasure({ 500, 400 });
        g.OnArrange(Rect{ 0, 0, 120, 400 });

        const double want = 120 - padL - padR;   // 100
        std::printf("Grid pinned width: offered %.1f (want %.1f)\n",
                    raw->offeredW, want);
        check(std::fabs(raw->offeredW - want) < 0.001,
              "Grid measures its child against the pinned content width");
    }
    {
        GroupBox_ gb;
        gb.fixedWidth = 300;
        gb.fixedHeight = 200;
        auto b = std::make_unique<Fractional>();
        Fractional* raw = b.get();
        gb.body = std::move(b);

        gb.OnMeasure({ 500, 400 });
        gb.OnArrange(Rect{ 0, 0, 300, 200 });

        const double wantW = 300 - 2 * detail::kGroupBoxSideInset;
        const double wantH = 200 - detail::kGroupBoxChrome;
        std::printf("GroupBox pinned: body offered %.1fx%.1f (want %.1fx%.1f)\n",
                    raw->offeredW, raw->offeredH, wantW, wantH);
        check(std::fabs(raw->offeredW - wantW) < 0.001 &&
              std::fabs(raw->offeredH - wantH) < 0.001,
              "GroupBox measures its body against the pinned body box");
    }
    {
        TabControl_ tc;
        tc.fixedWidth = 300;
        tc.fixedHeight = 200;
        auto b = std::make_unique<Fractional>();
        Fractional* raw = b.get();
        tc.tabs.push_back(TabPage{ L"one", std::move(b) });

        tc.OnMeasure({ 500, 400 });

        const double wantW = 300 - detail::kTabBodyInsetL - detail::kTabBodyInsetR;
        const double wantH = 200 - detail::kTabBodyInsetT - detail::kTabBodyInsetB;
        std::printf("TabControl pinned: body offered %.1fx%.1f (want %.1fx%.1f)\n",
                    raw->offeredW, raw->offeredH, wantW, wantH);
        check(std::fabs(raw->offeredW - wantW) < 0.001 &&
              std::fabs(raw->offeredH - wantH) < 0.001,
              "TabControl measures its page body against the pinned body box");
    }
    {
        ScrollView sv;
        sv.fixedWidth = 300;
        sv.fixedHeight = 200;
        auto b = std::make_unique<Fractional>();
        Fractional* raw = b.get();
        sv.body = std::move(b);

        sv.OnMeasure({ 500, 400 });
        sv.OnArrange(Rect{ 0, 0, 300, 200 });

        // The viewport is the widget minus the scrollbar gutter.
        const double want = 300 - ScrollView::kScrollBarWidth;
        std::printf("ScrollView pinned: body offered %.1f (viewport %.1f)\n",
                    raw->offeredW, want);
        check(std::fabs(raw->offeredW - want) < 0.001,
              "ScrollView measures its body against the pinned viewport width");
    }
    {
        // A pinned TabControl must not be CLAMPED to whatever the parent
        // offered — `fixedWidth` means "exactly this size".
        TabControl_ tc;
        tc.fixedWidth = 300;
        tc.fixedHeight = 200;
        const Size sz = tc.OnMeasure({ 100, 100 });
        std::printf("TabControl pinned 300x200 offered 100x100 -> pref %.1fx%.1f\n",
                    sz.w, sz.h);
        check(std::fabs(sz.w - 300) < 0.001 && std::fabs(sz.h - 200) < 0.001,
              "a pinned TabControl is not clamped to the offered size");
    }

    // ── 3. the preferred width includes the padding ───────────────────
    double vstackPrefW = 0;
    {
        VStack s;
        setPadding(s, padL, padT, padR, padB);
        auto c = std::make_unique<Fixed>();
        Fixed* raw = c.get();
        s.Add(std::move(c));

        const Size sz = s.OnMeasure({ 500, 500 });
        vstackPrefW = sz.w;
        std::printf("VStack pref = %.1f (child %.0f + padding %.0f = %.0f)\n",
                    sz.w, raw->w, padL + padR, raw->w + padL + padR);
        check(std::fabs(sz.w - (raw->w + padL + padR)) < 0.001,
              "VStack's preferred width includes its padding");

        // Arranging the stack at its OWN preferred width must leave the
        // child its full natural width.
        s.OnArrange(Rect{ 0, 0, sz.w, sz.h });
        std::printf("  child laid out at x=%.1f w=%.1f (content box %.1f)\n",
                    raw->bounds_.x, raw->bounds_.w, sz.w - padL - padR);
        check(std::fabs(raw->bounds_.w - raw->w) < 0.001,
              "a VStack sized to its preferred width gives the child its full width");
        check(std::fabs(raw->bounds_.x - padL) < 0.001,
              "the child sits inside the left padding");
    }
    {
        // The HStack and the Grid already added the padding back — the
        // VStack must agree with them.
        HStack hs;
        setPadding(hs, padL, padT, padR, padB);
        auto c1 = std::make_unique<Fixed>();
        Fixed* rawH = c1.get();
        hs.Add(std::move(c1));
        const Size hsz = hs.OnMeasure({ 500, 500 });

        Grid g;
        setPadding(g, padL, padT, padR, padB);
        g.columns = { GridLength{ GridUnit::Auto, 0 } };
        g.rows    = { GridLength{ GridUnit::Auto, 0 } };
        auto c2 = std::make_unique<Fixed>();
        Fixed* rawG = c2.get();
        g.attach(*c2, 0, 0);
        g.Add(std::move(c2));
        const Size gsz = g.OnMeasure({ 500, 500 });

        std::printf("VStack pref %.1f, HStack pref %.1f, Grid pref %.1f\n",
                    vstackPrefW, hsz.w, gsz.w);
        check(std::fabs(vstackPrefW - hsz.w) < 0.001,
              "VStack and HStack report the same preferred width");
        check(std::fabs(rawH->w + padL + padR - hsz.w) < 0.001,
              "HStack's preferred width includes its padding");
        check(std::fabs(rawG->w + padL + padR - gsz.w) < 0.001 ||
              gsz.w > rawG->w + padL + padR,
              "the Grid's preferred width accounts for its padding");
    }

    // ── 4. the wrap-mode HStack uses the CONTENT height ───────────────
    {
        HStack s;
        s.wrap = true;
        setPadding(s, 0, padT, 0, padB);
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        s.Add(std::move(c));

        s.OnMeasure({ 500, 100 });
        const double want = 100 - padT - padB;   // 90
        std::printf("HStack wrap: child offered height %.1f (want %.1f)\n",
                    raw->offeredH, want);
        check(std::fabs(raw->offeredH - want) < 0.001,
              "a wrap-mode HStack measures its child against the content height");

        // The no-wrap branch has to agree with it.
        HStack ns;
        setPadding(ns, 0, padT, 0, padB);
        auto c2 = std::make_unique<Fractional>();
        Fractional* raw2 = c2.get();
        ns.Add(std::move(c2));
        ns.OnMeasure({ 500, 100 });
        std::printf("HStack no-wrap: child offered height %.1f\n", raw2->offeredH);
        check(std::fabs(raw->offeredH - raw2->offeredH) < 0.001,
              "the wrap and no-wrap branches offer the same height");
    }

    // Cross-axis alignment must use the width actually assigned, not
    // offset a stretched box by the child's smaller preferred width.
    for (Align alignment : { Align::Stretch, Align::Left, Align::Center, Align::Right }) {
        for (double pinned : { 0.0, 40.0, 300.0 }) {
            VStack s;
            s.align = alignment;
            setPadding(s, 10, 0, 20, 0);
            auto c = std::make_unique<Fixed>();
            Fixed* raw = c.get();
            raw->fixedWidth = pinned;
            s.Add(std::move(c));
            s.OnMeasure({ 200, 100 });
            s.OnArrange({ 7, 0, 200, 100 });
            const double expectedW = pinned > 0 ? std::min(170.0, pinned)
                : (alignment == Align::Stretch ? 170.0 : raw->w);
            const double slack = 170.0 - expectedW;
            const double expectedX = 17.0 + (alignment == Align::Center ? slack / 2
                : alignment == Align::Right ? slack : 0);
            check(std::fabs(raw->bounds_.w - expectedW) < 0.001 &&
                  std::fabs(raw->bounds_.x - expectedX) < 0.001,
                  "VStack alignment uses its assigned child width, including clamped pins");
        }
    }

    for (double childH : { 0.0, 4.0, 20.0 }) {
        HStack s;
        setPadding(s, 0, 7, 0, 11);
        auto c = std::make_unique<Fixed>();
        Fixed* raw = c.get();
        raw->h = childH;
        s.Add(std::move(c));
        const Size sz = s.OnMeasure({ 200, 200 });
        check(std::fabs(sz.h - (childH + 18)) < 0.001 &&
              std::fabs(s.minH_ - sz.h) < 0.001,
              "HStack adds vertical padding to preferred and minimum content height");
        s.OnArrange({ 0, 0, sz.w, sz.h });
        check(std::fabs(raw->bounds_.h - childH) < 0.001,
              "HStack arranged at preferred height preserves child height");
    }

    // A horizontal scroll view constrains its body's height to the viewport,
    // and its preferred total height must include the bottom gutter.
    {
        ScrollView sv;
        sv.horizontal = true;
        auto b = std::make_unique<Fractional>();
        Fractional* raw = b.get();
        sv.body = std::move(b);
        const Size sz = sv.OnMeasure({ 200, 100 });
        check(std::fabs(raw->offeredH - 84) < 0.001,
              "horizontal ScrollView measures its body against viewport height");
        check(std::fabs(sz.h - 58) < 0.001,
              "horizontal ScrollView reports body height plus gutter");
        raw->fracH = 2;
        const Size overflow = sv.OnMeasure({ 200, 100 });
        check(std::fabs(overflow.h - 100) < 0.001,
              "overflowing horizontal ScrollView retains the full offered height including gutter");
    }

    // ── 5. end to end, in a real window ───────────────────────────────
    {
        auto root = std::make_unique<VStack>();
        auto g = std::make_unique<Grid>();
        setPadding(*g, padL, padT, padR, padB);
        g->columns = { GridLength{ GridUnit::Auto, 0 } };
        g->rows    = { GridLength{ GridUnit::Auto, 0 } };
        g->fixedWidth = 120;
        auto c = std::make_unique<Fractional>();
        Fractional* raw = c.get();
        g->attach(*c, 0, 0);
        g->Add(std::move(c));
        Grid* rawG = g.get();
        root->Add(std::move(g));

        Window w; w.title = L"pin"; w.size = { 500, 400 }; w.content = std::move(root);
        w.show(app);

        const double contentW = rawG->bounds_.w - padL - padR;
        std::printf("in a window: grid %.1f wide, content box %.1f, child offered %.1f\n",
                    rawG->bounds_.w, contentW, raw->offeredW);
        check(std::fabs(raw->offeredW - contentW) < 0.001,
              "a pinned Grid measures its child against the box it really gets");
        check(std::fabs(raw->bounds_.w - contentW) < 0.001,
              "the child is laid out at the width it was measured against");
    }

    if (failures == 0) std::printf("probe_fixed_size_padding: PASSED\n");
    else              std::printf("probe_fixed_size_padding: %d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
