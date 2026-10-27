// ============================================================================
//  09_appfeatures — the application-level features.
//
//  Purpose: exercise the options that belong to the APPLICATION rather than
//  to a single widget.
//
//    * ApplicationOptions — density, font, background colour, scroll-track
//      colour, visual styles, Per-Monitor-V2 DPI awareness
//    * Window options — resizable, maximised, RTL, icon, min/max size
//    * file drop from Explorer (acceptFiles / onDropFiles)
//    * tooltips
//    * hotkeys
//    * context menus
//
//  What to look for:
//    * the whole UI uses ONE font and ONE background colour, and no
//      control sits on a mismatched rectangle
//    * dragging a file from Explorer onto the drop target reports the path
//    * hovering the buttons shows their tooltips
//    * the window cannot be resized below the minimum size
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

    // ══════════════════════════════════════════════════════════════════════
    //  The Application
    // ══════════════════════════════════════════════════════════════════════
    //
    // Every field here is application-wide:
    //
    //   density       — the default gap / padding / control size
    //   font          — the face every widget renders with
    //   background    — the window surface colour. The SDK answers every
    //                   WM_CTLCOLOR* with this colour, so a label never
    //                   sits on a rectangle of a different colour.
    //   scrollTrackColor — the colour of a scroll bar's track (the band the
    //                   thumb travels along), so the thumb reads as a
    //                   slider ON a track instead of a stray grey rectangle.
    Application app{ ApplicationOptions{
        .font         = FontOptions{
            .family = L"Segoe UI",
            .sizePt = 9,
            .weight = FW_NORMAL,
            .italic = false,
            .antialias = true,
        },
        .density      = Density::Comfortable,
        .perMonitorDpi = true,
        .visualStyles  = true,
        .background     = RGB(250, 250, 250),
        .textColor      = RGB(20, 20, 20),
        .scrollTrackColor = RGB(235, 235, 235),
    } };

    // ── Status bar ────────────────────────────────────────────────────────
    auto status = std::make_unique<Statusbar>(Statusbar::Options{
        .parts = {
            { L"Ready", 500.0 },
            { L"",      -1.0  },
        },
    });
    Statusbar* statusPtr = status.get();
    auto report = [statusPtr](const std::wstring& what) {
        statusPtr->SetPartText(0, what);
    };

    // ── Root layout ───────────────────────────────────────────────────────
    auto root = std::make_unique<VStack>();
    root->spacing     = 10;
    root->paddingLeft = root->paddingRight = 14;
    root->paddingTop  = root->paddingBottom = 14;

    root->Add(Label{ Label::Options{
        .text = L"Application options: Comfortable density, Segoe UI 9pt, a single window background.",
    } });

    // ══════════════════════════════════════════════════════════════════════
    //  Part 1 — tooltips
    // ══════════════════════════════════════════════════════════════════════
    auto tipRow = std::make_unique<HStack>();
    tipRow->spacing = 8;

    auto tipBtn = std::make_unique<Button>(Button::Options{
        .common = { .tooltip = L"hover me — this is a tooltip" },
        .text   = L"A button with a tooltip",
    });
    tipBtn->onClick.connect([report](const ClickEvent&) {
        report(L"Tooltip button: clicked");
    });

    auto tipEdit = std::make_unique<Edit>(Edit::Options{
        .common = { .tooltip = L"and this one has a tooltip too" },
        .placeholder = L"hover me as well",
    });

    tipRow->Add(std::move(tipBtn));
    tipRow->Add(std::move(tipEdit));
    root->Add(std::move(tipRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 2 — file drop
    // ══════════════════════════════════════════════════════════════════════
    //
    // `acceptFiles` registers the widget as a Shell drop target, and
    // `onDropFiles` receives the dropped paths. Only file-system objects
    // are supported: this is the legacy Shell drag-drop, so it cannot
    // carry arbitrary payloads (a dragged text selection, a custom COM
    // data object, or anything that is not a file on disk).
    auto dropBox = std::make_unique<Edit>(Edit::Options{
        .common = {
            .tooltip     = L"drag a file from Explorer onto this field",
            .acceptFiles = true,
        },
        .placeholder = L"drop a file here",
        .readOnly    = true,
    });
    Edit* dropPtr = dropBox.get();

    dropPtr->onDropFiles.connect([dropPtr, report](const std::vector<std::wstring>& paths) {
        if (paths.empty()) { report(L"Drop: nothing"); return; }
        // Show the first path in the field and report the count.
        dropPtr->SetText(paths[0]);
        report(Format(L"Drop: %d file(s), first = %s",
                      (int)paths.size(), paths[0].c_str()));
    });
    root->Add(std::move(dropBox));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 3 — hotkey
    // ══════════════════════════════════════════════════════════════════════
    auto hotRow = std::make_unique<HStack>();
    hotRow->spacing = 8;

    hotRow->Add(Label{ Label::Options{ .text = L"Hotkey:" } });

    auto hotkey = std::make_unique<Hotkey>(Hotkey::Options{
        .modifiers = HOTKEYF_CONTROL,
        .vkey     = 'S',
    });
    Hotkey* hotPtr = hotkey.get();
    hotPtr->onChange.connect([hotPtr, report](const ChangeEvent&) {
        report(Format(L"Hotkey: modifiers=0x%02X vkey=0x%02X",
                      (unsigned)hotPtr->modifiers, (unsigned)hotPtr->vkey));
    });
    hotRow->Add(std::move(hotkey));
    root->Add(std::move(hotRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 4 — a context menu
    // ══════════════════════════════════════════════════════════════════════
    //
    // With no handler wired, the SDK lets Win32 show the control's own
    // context menu. With a handler, the SDK emits `onContextMenu` and the
    // application decides what to do.
    //
    // The ListBox below is the easy case: the stock LISTBOX forwards
    // WM_CONTEXTMENU to its parent by itself. The Edit that follows is
    // the interesting one — the stock EDIT class handles the message
    // itself (it shows the built-in spelling / clipboard menu), so
    // without the SDK's own forwarding the signal would never fire on a
    // text field.
    auto ctx = std::make_unique<ListBox>(ListBox::Options{
        .items = { L"Right-click me", L"and me" },
    });
    ctx->fixedWidth = 220;
    ctx->fixedHeight = 70;
    ctx->onContextMenu.connect([report](const ClickEvent& e) {
        report(Format(L"Context menu at screen (%d, %d)",
                      (int)e.screenPos.x, (int)e.screenPos.y));
    });
    root->Add(std::move(ctx));

    // A text field with a context-menu handler of its own.
    auto ctxEdit = std::make_unique<Edit>(Edit::Options{
        .common = { .tooltip = L"right-click me — this is a text field" },
        .placeholder = L"right-click this field",
    });
    ctxEdit->fixedWidth = 220;
    ctxEdit->onContextMenu.connect([report](const ClickEvent& e) {
        report(Format(L"Edit context menu at screen (%d, %d)",
                      (int)e.screenPos.x, (int)e.screenPos.y));
    });
    root->Add(std::move(ctxEdit));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"09 — Application features";
    window.size    = { 820, 520 };
    window.minWidth  = 520;
    window.minHeight = 380;
    window.content = std::move(root);
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
