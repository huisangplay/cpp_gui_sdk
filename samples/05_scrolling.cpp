// ============================================================================
//  05_scrolling — ScrollView, Scrollbar, and the events they emit.
//
//  Purpose: exercise the two scrolling mechanisms the SDK offers, which are
//  deliberately different:
//
//    * a `ScrollView` is a CONTAINER — it owns a body, measures it, and
//      gives the user a scrollbar that appears only when the content
//      overflows;
//    * a `Scrollbar` is a plain CONTROL — it has a range, a page and a
//      position, and it is entirely up to the caller to give it something
//      to scroll.
//
//  What to look for:
//    * the vertical ScrollView scrolls with the wheel, with the arrows, and
//      with PageUp / PageDown / Home / End
//    * the scrollbar only appears once the content is taller than the
//      viewport, and its thumb length is proportional to the visible
//      fraction
//    * the standalone Scrollbar's thumb actually TRAVELS — it is not a
//      full-length, immovable thumb
//    * the label reports the current scroll position, and the two
//      scrollbars stay in sync with the model
//    * the horizontal ScrollView scrolls left to right, and its bar sits at
//      the BOTTOM of the widget
// ============================================================================

#include "gui.hpp"

#include <cstdarg>
#include <cstdio>

namespace {

std::wstring Format(const wchar_t* fmt, ...) {
    wchar_t buf[512]{};
    va_list args;
    va_start(args, fmt);
    vswprintf(buf, 512, fmt, args);
    va_end(args);
    return buf;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    using namespace gui;

    Application app{ ApplicationOptions{ .density = Density::Comfortable } };

    // ── Status bar ────────────────────────────────────────────────────────
    auto status = std::make_unique<Statusbar>(Statusbar::Options{
        .parts = {
            { L"Ready", 300.0 },
            { L"",      -1.0  },
        },
    });
    Statusbar* statusPtr = status.get();

    // ── The model ─────────────────────────────────────────────────────────
    // One Observable drives both scrollbars, so they can never disagree.
    Observable<int> offset{ 0 };

    // ── Root layout ───────────────────────────────────────────────────────
    auto root = std::make_unique<VStack>();
    root->spacing     = 8;
    root->paddingLeft = root->paddingRight = 10;
    root->paddingTop  = root->paddingBottom = 10;

    // ══════════════════════════════════════════════════════════════════════
    //  Part 1 — a vertical ScrollView with a tall body
    // ══════════════════════════════════════════════════════════════════════
    auto sv = std::make_unique<ScrollView>();
    sv->fixedHeight = 220;

    auto svBody = std::make_unique<VStack>();
    svBody->spacing = 2;
    for (int i = 1; i <= 40; ++i) {
        svBody->Add(Label{
            Label::Options{ .text = Format(L"ScrollView line %d", i) }
        });
    }
    sv->body = std::move(svBody);
    ScrollView* svPtr = sv.get();

    // The ScrollView reports its position through the same label that the
    // buttons update, so the user always sees where they are.
    auto posLabel = std::make_unique<Label>(Label::Options{ .text = L"offset = 0" });
    Label* posPtr = posLabel.get();
    posPtr->watch(&offset, [posPtr](const int& v) {
        posPtr->SetText(Format(L"offset = %d", v));
    });

    auto svRow = std::make_unique<HStack>();
    svRow->spacing = 8;
    svRow->Add(std::move(sv));
    svRow->Add(std::move(posLabel));
    root->Add(std::move(svRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 2 — a standalone Scrollbar, driven by the same model
    // ══════════════════════════════════════════════════════════════════════
    //
    // A Scrollbar has no content of its own: the range IS the content
    // extent, `page` is how much of it is visible, and `value` is the
    // current position. The SDK pushes all three together through
    // SBM_SETSCROLLINFO, because the Win32 scrollbar control cannot
    // express `nPage` any other way — and a bar with nPage == 0 draws a
    // thumb as long as the whole track, with no travel at all.
    auto bar = std::make_unique<Scrollbar>(Scrollbar::Options{
        .minValue = 0,
        .maxValue = 100,
        .value    = 0,
        .page     = 20,     // 20 of the 100 units are visible at a time
        .vertical = false,
    });
    bar->fixedWidth = 320;
    Scrollbar* barPtr = bar.get();

    // The bar writes back into the model...
    barPtr->bindValue = &offset;
    // ...and the model drives the bar.
    barPtr->bind(&offset);

    barPtr->onScroll.connect([statusPtr, barPtr](const ScrollEvent& e) {
        statusPtr->SetPartText(0, Format(L"Scrollbar: value=%d code=%d",
                                         e.value, e.code));
    });

    // Buttons that drive the bar programmatically. They go through the
    // model, so the bar, the label and the second bar all follow.
    auto barRow = std::make_unique<HStack>();
    barRow->spacing = 8;

    auto top = std::make_unique<Button>(Button::Options{ .text = L"|< Home" });
    top->onClick.connect([&offset](const ClickEvent&) { offset.set(0); });

    auto up = std::make_unique<Button>(Button::Options{ .text = L"< Up" });
    up->onClick.connect([&offset](const ClickEvent&) {
        offset.set(std::max(0, offset.get() - 10));
    });

    auto down = std::make_unique<Button>(Button::Options{ .text = L"Down >" });
    down->onClick.connect([&offset](const ClickEvent&) {
        offset.set(std::min(100, offset.get() + 10));
    });

    auto end = std::make_unique<Button>(Button::Options{ .text = L"End >|" });
    end->onClick.connect([&offset](const ClickEvent&) { offset.set(100); });

    barRow->Add(std::move(top));
    barRow->Add(std::move(up));
    barRow->Add(std::move(down));
    barRow->Add(std::move(end));
    barRow->Add(std::move(bar));
    root->Add(std::move(barRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 3 — a vertical Scrollbar, next to a label that follows it
    // ══════════════════════════════════════════════════════════════════════
    auto vbar = std::make_unique<Scrollbar>(Scrollbar::Options{
        .minValue = 0,
        .maxValue = 50,
        .value    = 25,
        .page     = 10,
        .vertical = true,
    });
    vbar->fixedHeight = 180;
    Scrollbar* vbarPtr = vbar.get();

    auto vLabel = std::make_unique<Label>(Label::Options{ .text = L"vertical = 25" });
    Label* vLabelPtr = vLabel.get();
    vbarPtr->onScroll.connect([vLabelPtr](const ScrollEvent& e) {
        vLabelPtr->SetText(Format(L"vertical = %d", e.value));
    });

    auto vRow = std::make_unique<HStack>();
    vRow->spacing = 8;
    vRow->Add(std::move(vbar));
    vRow->Add(std::move(vLabel));
    root->Add(std::move(vRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 4 — a horizontal ScrollView
    // ══════════════════════════════════════════════════════════════════════
    //
    // `horizontal` selects the scrolling AXIS, not which side the bar is
    // on: a horizontal ScrollView scrolls left-to-right and puts its bar
    // at the BOTTOM of the widget.
    auto hsv = std::make_unique<ScrollView>(ScrollView::Options{
        .horizontal = true,
    });
    hsv->fixedHeight = 60;

    auto hBody = std::make_unique<HStack>();
    hBody->spacing = 8;
    for (int i = 1; i <= 12; ++i) {
        hBody->Add(Button{ Button::Options{ .text = Format(L"Item %d", i) } });
    }
    hsv->body = std::move(hBody);
    root->Add(std::move(hsv));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 5 — buttons that scroll the ScrollView itself
    // ══════════════════════════════════════════════════════════════════════
    auto svBtns = std::make_unique<HStack>();
    svBtns->spacing = 8;

    auto svTop = std::make_unique<Button>(Button::Options{ .text = L"SV to top" });
    svTop->onClick.connect([svPtr, statusPtr](const ClickEvent&) {
        svPtr->scrollTo(0, 0);
        statusPtr->SetPartText(0, Format(L"ScrollView scrolled to y=0"));
    });

    auto svDown = std::make_unique<Button>(Button::Options{ .text = L"SV down 100" });
    svDown->onClick.connect([svPtr, statusPtr](const ClickEvent&) {
        svPtr->scrollBy(0, 100);
        statusPtr->SetPartText(0, Format(L"ScrollView y = %d", (int)svPtr->scrollY()));
    });

    auto svEnd = std::make_unique<Button>(Button::Options{ .text = L"SV to end" });
    svEnd->onClick.connect([svPtr, statusPtr](const ClickEvent&) {
        // scrollTo clamps to the reachable range, so asking for a huge
        // value lands on the very bottom.
        svPtr->scrollTo(0, 1e9);
        statusPtr->SetPartText(0, Format(L"ScrollView y = %d (max %d)",
                                         (int)svPtr->scrollY(),
                                         (int)svPtr->maxScrollY()));
    });

    svBtns->Add(std::move(svTop));
    svBtns->Add(std::move(svDown));
    svBtns->Add(std::move(svEnd));
    root->Add(std::move(svBtns));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"05 — Scrolling";
    window.size    = { 900, 700 };
    window.content = std::move(root);
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
