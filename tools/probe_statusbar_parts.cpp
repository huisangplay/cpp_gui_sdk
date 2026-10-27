// Functional probe: a Statusbar's part boundaries must follow the WINDOW,
// not the widget's own (never-arranged) bounds.
//
// layoutRoot() measures every overlay Statusbar but never calls its
// OnArrange, so `bounds_` stays at (0,0,0,0). Statusbar_::SyncParts()
// builds the SB_SETPARTS edge array from `bounds_.w`, which is therefore
// ZERO:
//
//   * a declared-width part still advances the running edge, so the parts
//     to its right are placed against a zero-width bar;
//   * an auto part falls into the `rest = wPx - edge` branch, gets a
//     negative `rest`, and is clamped up to 1 px.
//
// The native statusbar control does bottom-anchor itself (it resizes on
// WM_SIZE), which is why the BAR looks fine while its PARTS are laid out
// against a width that does not exist.
//
// The probe reads the real part rectangles back with SB_GETRECT and
// compares them against the client width.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    Application app;

    auto status = std::make_unique<Statusbar>(Statusbar::Options{});
    // Three parts: a fixed one, an AUTO one, and the last one (rest).
    status->parts.push_back({ L"left" });
    status->parts[0].width = 120;
    status->parts.push_back({ L"middle" });   // width -1 -> auto share
    status->parts.push_back({ L"right" });    // last -> rest of the bar
    Statusbar* bar = status.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::make_unique<Label>(Label::Options{ .text = L"body" }));

    Window window;
    window.title = L"probe_statusbar_parts";
    window.size = { 800, 500 };
    window.content = std::move(root);
    window.overlays.push_back(std::move(status));
    window.show(app);

    if (!bar->hwnd) { std::printf("no statusbar\n"); return 1; }

    RECT pr[3]{};
    for (int i = 0; i < 3; ++i)
        ::SendMessageW(bar->hwnd, SB_GETRECT, (WPARAM)i, (LPARAM)&pr[i]);

    const int w0 = pr[0].right - pr[0].left;
    const int w1 = pr[1].right - pr[1].left;
    const int w2 = pr[2].right - pr[2].left;
    std::printf("part widths = %d, %d, %d  (right edge = %ld)\n", w0, w1, w2, pr[2].right);
    for (int i = 0; i < 3; ++i)
        std::printf("  part %d rect = [%ld, %ld)\n", i, pr[i].left, pr[i].right);
    RECT brc{}; ::GetClientRect(bar->hwnd, &brc);
    std::printf("  bar client width = %ld\n", brc.right - brc.left);

    // Part 0 declares 120 DIPs, so it must be about 120 * scale wide.
    const int part0Want = gui::detail::DipToPx(120);
    check(std::abs(w0 - part0Want) <= 2, "declared-width part keeps its width");

    // The auto part must get a real share of what is left, not 1 px.
    check(w1 > part0Want, "auto part gets a real share of the bar, not 1 px");

    // The parts must together reach the right end of the bar. SB_GETRECT
    // reports each part inset by the control's 2px separators, so the sum
    // of the widths is a little short of the last part's right edge.
    check(pr[2].right > 0 && pr[2].right >= brc.right - brc.left - 40,
          "parts reach the right end of the bar");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
