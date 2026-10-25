// ============================================================================
//  06_scrolling — ScrollView, Scrollbar, and the events they emit.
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
            { L"Ready", 340.0 },
            { L"",      -1.0  },
        },
    });
    Statusbar* statusPtr = status.get();
    auto report = [statusPtr](const std::wstring& what) {
        statusPtr->SetPartText(0, what);
    };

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
    sv->fixedHeight = 200;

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

    // ---- Buttons that scroll the view programmatically ---------------------
    //
    // scrollTo() clamps the offset on every path, so a scroll request that
    // would go past the end simply stops at the end.
    auto svButtons = std::make_unique<HStack>();
    svButtons->spacing = 6;

    auto up = std::make_unique<Button>(Button::Options{ .text = L"Up 50" });
    up->onClick.connect([svPtr, report](const ClickEvent&) {
        svPtr->scrollBy(0, -50);
        report(Format(L"ScrollView scrolled to y = %d", (int)svPtr->scrollY()));
    });

    auto down = std::make_unique<Button>(Button::Options{ .text = L"Down 50" });
    down->onClick.connect([svPtr, report](const ClickEvent&) {
        svPtr->scrollBy(0, 50);
        report(Format(L"ScrollView scrolled to y = %d", (int)svPtr->scrollY()));
    });

    auto home = std::make_unique<Button>(Button::Options{ .text = L"Home" });
    home->onClick.connect([svPtr, report](const ClickEvent&) {
        svPtr->scrollTo(0, 0);
        report(L"ScrollView scrolled to the top");
    });

    auto end = std::make_unique<Button>(Button::Options{ .text = L"End" });
    end->onClick.connect([svPtr, report](const ClickEvent&) {
        svPtr->scrollTo(0, svPtr->maxScrollY());
        report(Format(L"ScrollView scrolled to the bottom (max y = %d)",
                      (int)svPtr->maxScrollY()));
    });

    svButtons->Add(std::move(up));
    svButtons->Add(std::move(down));
    svButtons->Add(std::move(home));
    svButtons->Add(std::move(end));
    root->Add(std::move(svButtons));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 2 — a standalone Scrollbar, driven by the same model
    // ══════════════════════════════════════════════════════════════════════
    //
    // A Scrollbar has no content of its own: the range IS the content
    // extent, `page` is how much of it is visible at a time, and `value` is
    // the current position. The SDK pushes all three together through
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
    // (`bind` wires both directions; the SDK suppresses the echo so the
    // two do not fight each other.)
    barPtr->onScroll.connect([&offset](const ScrollEvent& e) {
        offset.set(e.value);
    });

    // A SECOND bar, vertical, on the SAME model — the two can never
    // disagree because there is only one value.
    auto vbar = std::make_unique<Scrollbar>(Scrollbar::Options{
        .minValue = 0,
        .maxValue = 100,
        .value    = 0,
        .page     = 20,
        .vertical = true,
    });
    vbar->fixedHeight = 120;
    vbar->fixedWidth  = 20;
    vbar->bindValue = &offset;
    vbar->onScroll.connect([&offset](const ScrollEvent& e) {
        offset.set(e.value);
    });

    auto barRow = std::make_unique<HStack>();
    barRow->spacing = 12;
    barRow->Add(std::move(bar));
    barRow->Add(std::move(vbar));
    root->Add(std::move(barRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 3 — a horizontal ScrollView
    // ══════════════════════════════════════════════════════════════════════
    //
    // `horizontal` selects the scrolling AXIS, not which side the bar goes
    // on: a horizontal ScrollView scrolls left-to-right and puts its bar
    // at the BOTTOM of the widget.
    auto hsv = std::make_unique<ScrollView>();
    hsv->horizontal = true;
    hsv->fixedHeight = 60;

    auto hBody = std::make_unique<HStack>();
    hBody->spacing = 8;
    for (int i = 1; i <= 12; ++i) {
        hBody->Add(Button{ Button::Options{ .text = Format(L"wide item %d", i) } });
    }
    hsv->body = std::move(hBody);
    root->Add(std::move(hsv));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 4 — a nested ScrollView
    // ══════════════════════════════════════════════════════════════════════
    //
    // The wheel scrolls the INNERMOST ScrollView under the cursor. Point at
    // the inner box and only it moves; point at the outer one and only it
    // does.
    auto outer = std::make_unique<ScrollView>();
    outer->fixedHeight = 140;

    auto outerBody = std::make_unique<VStack>();
    outerBody->spacing = 4;
    outerBody->Add(Label{ Label::Options{ .text = L"outer scroll area" } });

    auto inner = std::make_unique<ScrollView>();
    inner->fixedHeight = 80;
    auto innerBody = std::make_unique<VStack>();
    innerBody->spacing = 1;
    for (int i = 1; i <= 15; ++i) {
        innerBody->Add(Label{ Label::Options{ .text = Format(L"inner %d", i) } });
    }
    inner->body = std::move(innerBody);
    outerBody->Add(std::move(inner));

    outerBody->Add(Label{ Label::Options{ .text = L"more outer content below the inner box" } });
    outer->body = std::move(outerBody);
    root->Add(std::move(outer));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"06 — Scrolling";
    window.size    = { 900, 700 };
    window.content = std::move(root);
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
