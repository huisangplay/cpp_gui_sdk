// Probe: the mouse wheel must scroll the way a browser scrolls.
//
// The Win32 sign convention is easy to get backwards, so the probe states
// it explicitly and then checks the SDK against it:
//
//   WM_MOUSEWHEEL, delta > 0  ==  rolled AWAY from the user (wheel UP).
//   WM_MOUSEWHEEL, delta < 0  ==  rolled TOWARD the user (wheel DOWN).
//
// A browser (and every Windows control) scrolls like this:
//
//   * wheel UP   -> go towards the TOP of the document -> offset DECREASES
//   * wheel DOWN -> reveal content BELOW the fold    -> offset INCREASES
//
// The SDK had it inverted: it added the delta straight onto the offset, so
// wheel-up scrolled DOWN the document and wheel-down jumped back to the
// top. Users read that as "the wheel is the wrong way round".
//
// The horizontal axis (WM_MOUSEHWHEEL) is separate and is NOT the mirror
// of the vertical one: a positive delta is a tilt to the RIGHT and
// naturally scrolls RIGHT (offset increases).
//
// The probe drives the real messages at the top-level window, because the
// sign handling lives in the wndproc — calling scrollBy() directly would
// test nothing.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-62s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// Post a wheel message at the centre of `target` so the SDK's hit-test
// resolves the ScrollView under the pointer.
void SendWheel(HWND top, HWND target, int delta, bool horizontal) {
    RECT r{};
    ::GetWindowRect(target, &r);
    POINT c{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    const UINT msg = horizontal ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL;
    ::SendMessageW(top, msg, MAKEWPARAM(0, (WORD)delta), MAKELPARAM(c.x, c.y));
}
} // namespace

int main() {
    Application app;

    // ── a vertical ScrollView with a body far taller than the viewport ──
    auto sv = std::make_unique<ScrollView>();
    sv->fixedHeight = 200;
    sv->fixedWidth  = 400;
    auto body = std::make_unique<VStack>();
    for (int i = 0; i < 60; ++i)
        body->Add(std::make_unique<Label>(Label::Options{ .text = L"row" }));
    sv->body = std::move(body);
    ScrollView* vertical = sv.get();

    // ── a horizontal ScrollView with a body far wider than the viewport ─
    auto hsv = std::make_unique<ScrollView>();
    hsv->horizontal = true;
    hsv->fixedHeight = 60;
    hsv->fixedWidth  = 400;
    auto hbody = std::make_unique<HStack>();
    for (int i = 0; i < 20; ++i)
        hbody->Add(std::make_unique<Button>(
            Button::Options{ .text = L"item" }));
    hsv->body = std::move(hbody);
    ScrollView* horizontalSv = hsv.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::move(sv));
    root->Add(std::move(hsv));

    Window window;
    window.title   = L"probe_wheel_direction";
    window.size    = { 700, 600 };
    window.content = std::move(root);
    window.show(app);

    HWND top = nullptr;
    for (auto& w : app.windows) {
        top = w->hwnd;
        app.relayout(w->root);
        app.syncAll(*w);
        break;
    }
    if (!top) { std::printf("no top-level window\n"); return 1; }

    // A ScrollView has no hwnd of its own — `viewport` is the STATIC that
    // sits under the pointer.
    HWND vTarget = vertical->viewport;
    HWND hTarget = horizontalSv->viewport;
    if (!vTarget || !hTarget) { std::printf("no viewport\n"); return 1; }

    // ---- 0. Preconditions: both must actually be able to scroll ---------
    // Without this the checks below would pass or fail for the wrong
    // reason: a ScrollView whose content fits cannot move at all.
    check(vertical->maxScrollY() > 0, "the vertical ScrollView CAN scroll");
    check(horizontalSv->maxScrollX() > 0, "the horizontal ScrollView CAN scroll");

    // ---- 1. Wheel UP (delta > 0) must move towards the TOP --------------
    vertical->scrollTo(0, 100);
    int before = (int)std::lround(vertical->scrollY());
    SendWheel(top, vTarget, WHEEL_DELTA, false);
    int after = (int)std::lround(vertical->scrollY());
    std::printf("  wheel UP   (delta>0): y %d -> %d\n", before, after);
    check(after < before, "wheel UP scrolls towards the TOP (offset shrinks)");

    // ---- 2. Wheel DOWN (delta < 0) must reveal content BELOW ------------
    vertical->scrollTo(0, 100);
    before = (int)std::lround(vertical->scrollY());
    SendWheel(top, vTarget, -WHEEL_DELTA, false);
    after = (int)std::lround(vertical->scrollY());
    std::printf("  wheel DOWN (delta<0): y %d -> %d\n", before, after);
    check(after > before, "wheel DOWN reveals content BELOW (offset grows)");

    // ---- 3. Symmetric: one notch each way moves the same amount ---------
    vertical->scrollTo(0, 100);
    SendWheel(top, vTarget, WHEEL_DELTA, false);
    const int up = (int)std::lround(vertical->scrollY());
    vertical->scrollTo(0, 100);
    SendWheel(top, vTarget, -WHEEL_DELTA, false);
    const int down = (int)std::lround(vertical->scrollY());
    std::printf("  up -> %d, down -> %d\n", up, down);
    check(100 - up == down - 100,
          "one notch up and one notch down move by the same amount");

    // ---- 4. A vertical wheel must not move the horizontal ScrollView ----
    const int hBefore = (int)std::lround(horizontalSv->scrollX());
    SendWheel(top, vTarget, WHEEL_DELTA, false);
    check(horizontalSv->scrollX() == hBefore,
          "a vertical wheel leaves the horizontal ScrollView alone");

    // ---- 5. Sideways wheel RIGHT (delta > 0) scrolls RIGHT --------------
    horizontalSv->scrollTo(0, 0);
    before = (int)std::lround(horizontalSv->scrollX());
    SendWheel(top, hTarget, WHEEL_DELTA, true);
    after = (int)std::lround(horizontalSv->scrollX());
    std::printf("  wheel RIGHT (delta>0): x %d -> %d\n", before, after);
    check(after > before, "a sideways wheel RIGHT scrolls RIGHT");

    // ---- 6. Sideways wheel LEFT (delta < 0) scrolls LEFT ----------------
    horizontalSv->scrollTo(100, 0);
    before = (int)std::lround(horizontalSv->scrollX());
    SendWheel(top, hTarget, -WHEEL_DELTA, true);
    after = (int)std::lround(horizontalSv->scrollX());
    std::printf("  wheel LEFT  (delta<0): x %d -> %d\n", before, after);
    check(after < before, "a sideways wheel LEFT scrolls LEFT");

    // ---- 7. The vertical wheel must NOT be inverted by the fix ----------
    // A regression that negated the wrong axis would still pass 1 and 2 if
    // both were flipped together; this pins the absolute direction once
    // more with a fresh full-range scroll.
    vertical->scrollTo(0, 0);
    SendWheel(top, vTarget, -WHEEL_DELTA, false);
    check(vertical->scrollY() > 0,
          "from the very top, wheel DOWN moves into the document");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}


