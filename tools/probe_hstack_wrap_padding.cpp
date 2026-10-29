// Probe: HStack wrap mode — the measure pass and the arrange pass must
// break the rows at the SAME places.
//
// The measure pass breaks rows at `availW` (= the width the stack was
// OFFERED), while the arrange pass places them in `final.w - padding`.
// Those are different numbers whenever the stack has padding, so the
// measure pass can pack one more child onto a row than the arrange pass
// has room for — the row then overflows the padded box.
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

// A child that reports a FIXED preferred width, so the wrap arithmetic is
// easy to reason about.
struct Fixed : Widget {
    double w = 50, h = 20;
    const wchar_t* kind() const override { return L"Fixed"; }
    Size OnMeasure(Size) override {
        prefW_ = w; prefH_ = h; minW_ = w; minH_ = h;
        return { w, h };
    }
};

} // namespace

int main() {
    // The stack is 200 DIPs wide with 10 DIPs of padding on each side, so
    // the CONTENT box is 180 DIPs wide. Children are 50 DIPs wide, so
    // exactly three fit (150 <= 180); a fourth does not (200 > 180).
    //
    // The bug: the measure pass breaks at 200 (the full offered width), so
    // it packs FOUR children onto one row (4*50 = 200 <= 200). The arrange
    // pass only has 180 DIPs, so that row overflows by 20 DIPs and the last
    // child is laid out outside the padded content box.
    HStack row;
    row.wrap = true;
    row.paddingLeft = 10;
    row.paddingRight = 10;
    row.paddingTop = 0;
    row.paddingBottom = 0;

    std::vector<Fixed*> made;
    for (int i = 0; i < 4; ++i) {
        auto f = std::make_unique<Fixed>();
        f->w = 50; f->h = 20;
        made.push_back(f.get());
        row.Add(std::move(f));
    }

    row.OnMeasure({ 200, 100 });
    row.OnArrange(Rect{ 0, 0, 200, 100 });

    // The content box the children live in.
    const double contentRight = 200 - row.paddingRight;

    double maxRight = 0;
    for (Fixed* f : made) maxRight = std::max(maxRight, f->bounds_.x + f->bounds_.w);

    std::printf("content box: x=%.1f .. %.1f (width %.1f)\n",
                row.paddingLeft, contentRight, contentRight - row.paddingLeft);
    std::printf("last child right edge: %.1f\n", maxRight);

    check(maxRight <= contentRight + 0.01,
          L"wrap rows fit inside the PADDED content box (measure/arrange agree)");

    // The measure pass must also report a height that accounts for the
    // rows it actually produced: two rows of 20 DIPs = 40 DIPs.
    std::printf("measured prefH_ = %.1f\n", row.prefH_);
    check(row.prefH_ >= 40.0 - 0.01,
          L"measured height covers BOTH rows the children need");

    if (failures == 0) std::printf("probe_hstack_wrap_padding: PASSED\n");
    else              std::printf("probe_hstack_wrap_padding: %d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
