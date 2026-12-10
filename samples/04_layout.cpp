// ============================================================================
//  04_layout — the layout engine: stacks, Grid, flex, spacing, padding.
//
//  Purpose: exercise the layout rules, which are the part of the SDK with
//  the most "it should just work, but..." cases.
//
//  What to look for:
//    * the Grid's columns line up, and a cell can span several columns
//    * a `Fill` column absorbs the leftover width when the window resizes
//    * a `Percent` column tracks the window width as a percentage
//    * `flexGrow` is a RATIO: the wide row below gives the middle widget
//      twice the share of the leftover space that the outer ones get
//    * a widget with `fixedWidth` keeps its width inside a VStack instead
//      of being stretched to the stack's width
//    * the two containers on the right use different densities, and the
//      gaps visibly differ
//
//  UNITS
//  -----
//  Every size in this SDK is in user-DIPs (96-DPI units). The SDK converts
//  to physical pixels using the window's own DPI, so a `fixedWidth = 120`
//  is 120 logical pixels whatever the monitor's scale factor is.
//
//  Set `physicalSize = true` on a widget whose size should be read as raw
//  physical pixels instead (raster assets that must not be upscaled).
// ============================================================================

#include "gui.hpp"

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

    auto status = std::make_unique<Statusbar>(Statusbar::Options{
        .parts = {
            { L"Layout", 460.0 },
            { L"",      -1.0  },
        },
    });
    Statusbar* statusPtr = status.get();
    // The layout sample reports through the status bar, but the layout
    // itself is the subject here, so the report helper is only used by the
    // one interactive button below.
    auto report = [statusPtr](const std::wstring& what) {
        statusPtr->SetPartText(0, what);
    };

    // ── Root: two columns side by side ────────────────────────────────────
    auto root = std::make_unique<HStack>();
    root->spacing     = 10;
    root->paddingLeft = root->paddingRight = 10;
    root->paddingTop  = root->paddingBottom = 10;

    // ══════════════════════════════════════════════════════════════════════
    //  LEFT COLUMN — the Grid
    // ══════════════════════════════════════════════════════════════════════
    auto left = std::make_unique<VStack>();
    left->spacing = 10;
    // The left column takes a share of the leftover width. With the right
    // column pinned, the grid gets whatever is left.
    left->setFlexGrow(1.0);

    left->Add(Label{ Label::Options{ .text = L"Grid: columns are GridLength tracks" } });

    // A Grid's track unit decides how the track is sized:
    //
    //   Auto    — the content's natural size
    //   Fixed   — a fixed number of DIPs
    //   Fill    — a share of the leftover space (the value is the multiplier)
    //   Percent — a percentage of the grid's inner width
    auto grid = std::make_unique<Grid>(Grid::Options{
        .columns = {
            { .unit = GridUnit::Fixed,   .value = 120 },              // fixed 120 DIPs
            { .unit = GridUnit::Auto,    .value = 0    },              // fits the content
            { .unit = GridUnit::Fill,    .value = 2.0  },              // twice the share of a Fill(1)
            { .unit = GridUnit::Percent, .value = 25.0 },              // a quarter of the width
        },
        .rows = {
            { .unit = GridUnit::Auto,    .value = 0 },
            { .unit = GridUnit::Auto,    .value = 0 },
            { .unit = GridUnit::Auto,    .value = 0 },
        },
        .spacingX   = 6,
        .spacingY   = 6,
        .paddingLeft = 4,
        .paddingTop  = 4,
        .paddingRight = 4,
        .paddingBottom = 4,
    });

    // AddCell<W>(col, row, colSpan, rowSpan) adds the widget AND attaches
    // it to a cell in one step. The template form returns the child as a
    // `Widget&`, so to configure the child afterwards you keep your own
    // typed handle — or use the `AddCell(widget, ...)` overload, which
    // takes a pre-constructed widget.
    //
    // (The `Add` family always returns the CONTAINER, not the child:
    // `static_cast<Label&>(stack.Add(...))` would downcast the container
    // and corrupt it. `Grid::AddCell` is the exception — it really does
    // return the child.)
    //
    // The lambda captures the grid's RAW pointer: the unique_ptr is moved
    // into the tree below, and a lambda cannot capture a unique_ptr by
    // value (it is not copyable).
    Grid* gridPtr = grid.get();
    auto gridText = [gridPtr](const wchar_t* text, int col, int row,
                               int colSpan = 1, int rowSpan = 1) {
        gridPtr->AddCell(std::make_unique<Label>(Label::Options{ .text = text }),
                         col, row, colSpan, rowSpan);
    };

    gridText(L"Fixed(120)",   0, 0);
    gridText(L"Auto",         1, 0);
    gridText(L"Fill(2)",      2, 0);
    gridText(L"Percent(25)",  3, 0);

    // A cell can span several columns: attach it at (0,1) with a colSpan
    // of 2, so it covers the Fixed and the Auto track.
    gridText(L"spans 2 cols", 0, 1, 2, 1);
    grid->AddCell<Button>(2, 1);
    grid->AddCell<Button>(3, 1);

    gridText(L"row 3", 0, 2);
    gridText(L"row 3", 1, 2);
    gridText(L"row 3", 2, 2);
    gridText(L"row 3", 3, 2);

    // A button that reports which cell it lives in.
    auto cellBtn = std::make_unique<Button>(Button::Options{ .text = L"Report cell" });
    cellBtn->onClick.connect([report](const ClickEvent&) {
        report(L"Grid: the 'Report cell' button fired");
    });
    grid->AddCell(std::move(cellBtn), 0, 2, 2, 1);

    left->Add(std::move(grid));

    // ══════════════════════════════════════════════════════════════════════
    //  FLEX ROWS
    // ══════════════════════════════════════════════════════════════════════
    //
    // `flexGrow` is a RATIO, so the middle widget (weight 2) gets twice
    // the leftover space of the outer ones (weight 1 each).
    auto flexRow = std::make_unique<HStack>();
    flexRow->spacing = 6;

    auto fx1 = std::make_unique<Button>(Button::Options{ .text = L"flex 1" });
    fx1->setFlexGrow(1.0);
    auto fx2 = std::make_unique<Button>(Button::Options{ .text = L"flex 2 (double share)" });
    fx2->setFlexGrow(2.0);
    auto fx3 = std::make_unique<Button>(Button::Options{ .text = L"flex 1" });
    fx3->setFlexGrow(1.0);

    flexRow->Add(std::move(fx1));
    flexRow->Add(std::move(fx2));
    flexRow->Add(std::move(fx3));
    left->Add(std::move(flexRow));

    // A `fixedWidth` child is honoured in BOTH stack directions. A VStack
    // stretches its children across the width by default, but a child that
    // pinned its own width keeps it instead of being widened.
    auto pinned = std::make_unique<HStack>();
    pinned->spacing = 8;

    auto pinnedLabel = std::make_unique<Label>();
    pinnedLabel->SetText(L"pinned width (200 DIPs):");
    auto pinnedEdit = std::make_unique<Edit>(Edit::Options{
        .text = L"not stretched",
    });
    pinnedEdit->fixedWidth = 200;

    pinned->Add(std::move(pinnedLabel));
    pinned->Add(std::move(pinnedEdit));
    left->Add(std::move(pinned));

    // Vertical flex: the button takes the leftover HEIGHT.
    auto tall = std::make_unique<VStack>();
    tall->spacing = 6;
    tall->fixedHeight = 140;

    auto tallLabel = std::make_unique<Label>();
    tallLabel->SetText(L"flexGrowY = 1 (this button takes the leftover height)");
    tall->Add(std::move(tallLabel));

    auto tallButton = std::make_unique<Button>(Button::Options{ .text = L"I grow vertically" });
    tallButton->setFlexGrowY(1.0);
    tall->Add(std::move(tallButton));

    left->Add(std::move(tall));

    root->Add(std::move(left));

    // ══════════════════════════════════════════════════════════════════════
    //  RIGHT COLUMN — density, spacing, padding, wrapping
    // ══════════════════════════════════════════════════════════════════════
    auto right = std::make_unique<VStack>();
    right->spacing = 10;
    right->fixedWidth = 320;

    // ── Density ───────────────────────────────────────────────────────────
    //
    // `kInherit` (-1) means "use the application's density". An explicit
    // value — including 0 — always wins, so "no gap at all" is expressible.
    auto dense = std::make_unique<VStack>();
    dense->spacing = 0;                 // explicitly NO gap
    dense->paddingLeft = dense->paddingRight = 6;
    dense->paddingTop  = dense->paddingBottom = 6;

    for (int i = 1; i <= 4; ++i) {
        dense->Add(Label{ Label::Options{ .text = Format(L"no gap (%d)", i) } });
    }
    right->Add(std::move(dense));

    // A stack that INHERITS the density's spacing (8 DIPs at Comfortable).
    auto inherited = std::make_unique<VStack>();
    inherited->spacing = kInherit;
    inherited->paddingLeft = inherited->paddingRight = 6;
    inherited->paddingTop  = inherited->paddingBottom = 6;
    for (int i = 1; i <= 3; ++i) {
        inherited->Add(Label{ Label::Options{ .text = Format(L"inherited gap (%d)", i) } });
    }
    right->Add(std::move(inherited));

    // ── Flex-wrap ─────────────────────────────────────────────────────────
    //
    // An HStack with `wrap = true` breaks its children onto new lines when
    // they no longer fit. `wrapSpacing` is the gap between the lines.
    auto wrapLabel = std::make_unique<Label>();
    wrapLabel->SetText(L"HStack with wrap = true:");
    right->Add(std::move(wrapLabel));

    auto wrapping = std::make_unique<HStack>();
    wrapping->wrap = true;
    wrapping->wrapSpacing = 4;
    wrapping->spacing = 4;
    for (int i = 1; i <= 8; ++i) {
        wrapping->Add(Button{ Button::Options{ .text = Format(L"chip %d", i) } });
    }
    right->Add(std::move(wrapping));

    // ── physicalSize ──────────────────────────────────────────────────────
    //
    // A widget whose size is expressed in PHYSICAL pixels rather than DIPs.
    // The point of the flag is that the size does not scale with the
    // monitor's DPI.
    auto physLabel = std::make_unique<Label>();
    physLabel->SetText(L"physicalSize = true (64 physical px, not scaled):");
    right->Add(std::move(physLabel));

    auto phys = std::make_unique<Label>(Label::Options{
        .text    = L"64x64 px",
        .frameEtched = true,
    });
    phys->fixedWidth  = 64;
    phys->fixedHeight = 64;
    // The size is read as PHYSICAL pixels, so it does not scale with the
    // monitor's DPI.
    phys->physicalSize = true;
    right->Add(std::move(phys));

    root->Add(std::move(right));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"04 — Layout";
    window.size    = { 1000, 640 };
    window.minWidth  = 700;
    window.minHeight = 480;
    auto split = std::make_unique<Splitter>(Splitter::Options{.ratio = 0.75, .minFirst = 400, .minSecond = 120});
    auto help = std::make_unique<VStack>();
    help->Add(Label{Label::Options{.text = L"拖动分隔条调整宽度"}},
              Label{Label::Options{.text = L"Tab 聚焦后用方向键调整"}});
    split->Add(std::move(root), std::move(help));
    window.content = std::move(split);
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
