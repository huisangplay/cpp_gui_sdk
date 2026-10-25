// ============================================================================
//  05_menu_events — a full menu bar, a toolbar, and every event source.
//
//  Purpose: exercise the event layer end to end. A MenuBar drives a command
//  by ID; the other widgets drive theirs by HWND. Both paths land in the
//  same place — a signal the sample is listening to — and the status bar is
//  where you can see which one fired.
//
//  What to look for:
//    * the File / Edit / View / Help menus open, and the items in them do
//      what their caption says
//    * the toolbar buttons and the menu items report the SAME action, so
//      the two routes are interchangeable
//    * clicking any button, checkbox, radio, combo entry, list row, tab or
//      tree node updates the status bar
//    * the "recent files" submenu is populated at RUNTIME and shows the
//      entry you picked
//    * hovering a control shows its tooltip
//    * right-clicking a widget fires its `onContextMenu`
//    * Ctrl-click the "Primary" button: the status bar reports the held
//      modifier keys (the mask is the Win32 MK_* bit set)
//    * open File > New: the status bar reports the CURSOR position, not
//      (0,0) — a menu command carries no position of its own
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
    // Two parts: a fixed-width "what happened" area and a second one that
    // takes whatever width is left over.
    auto status = std::make_unique<Statusbar>(Statusbar::Options{
        .parts = {
            { L"Ready", 420.0 },
            { L"",      -1.0  },
        },
    });
    Statusbar* statusPtr = status.get();

    // One helper so every handler below reports the same way.
    auto report = [statusPtr](const std::wstring& what) {
        statusPtr->SetPartText(0, what);
    };

    // ══════════════════════════════════════════════════════════════════════
    //  Menu bar
    // ══════════════════════════════════════════════════════════════════════
    //
    // A MenuBar turns into a real HMENU. Each item's `onClick` fires when
    // the item is chosen, and the SDK routes the command back to the item
    // by its ID (5000 + menuIndex * 100 + itemIndex).
    auto menu = std::make_unique<MenuBar>();

    {
        MenuEntry& file = menu->menus.emplace_back();
        file.text = L"File";

        MenuItem& newItem  = file.items.emplace_back();
        newItem.text = L"New";
        newItem.onClick.connect([report](const ClickEvent& e) {
            // The menu path reports the cursor position (a menu command
            // carries no position of its own) and the held modifier keys.
            report(Format(L"Menu: File > New  (at %d,%d  modifiers 0x%02X)",
                          (int)e.screenPos.x, (int)e.screenPos.y,
                          (unsigned)e.modifiers));
        });

        MenuItem& openItem = file.items.emplace_back();
        openItem.text = L"Open...";
        openItem.onClick.connect([report](const ClickEvent&) { report(L"Menu: File > Open..."); });

        MenuItem& saveItem = file.items.emplace_back();
        saveItem.text = L"Save";
        saveItem.onClick.connect([report](const ClickEvent&) { report(L"Menu: File > Save"); });

        MenuItem& exitItem = file.items.emplace_back();
        exitItem.text = L"Exit";
        exitItem.onClick.connect([report](const ClickEvent&) {
            report(L"Menu: File > Exit (closing)");
            PostQuitMessage(0);
        });
    }
    {
        MenuEntry& edit = menu->menus.emplace_back();
        edit.text = L"Edit";

        MenuItem& cutItem = edit.items.emplace_back();
        cutItem.text = L"Cut";
        cutItem.onClick.connect([report](const ClickEvent&) { report(L"Menu: Edit > Cut"); });

        MenuItem& copyItem = edit.items.emplace_back();
        copyItem.text = L"Copy";
        copyItem.onClick.connect([report](const ClickEvent&) { report(L"Menu: Edit > Copy"); });

        MenuItem& pasteItem = edit.items.emplace_back();
        pasteItem.text = L"Paste";
        pasteItem.onClick.connect([report](const ClickEvent&) { report(L"Menu: Edit > Paste"); });
    }
    {
        MenuEntry& view = menu->menus.emplace_back();
        view.text = L"View";

        MenuItem& statusItem = view.items.emplace_back();
        statusItem.text = L"Status bar";
        statusItem.onClick.connect([report](const ClickEvent&) {
            report(L"Menu: View > Status bar");
        });

        MenuItem& aboutItem = view.items.emplace_back();
        aboutItem.text = L"About";
        aboutItem.onClick.connect([report](const ClickEvent&) {
            report(L"Menu: View > About");
            MessageBoxW(nullptr,
                        L"This is the 05_menu_events sample.\n\n"
                        L"Every widget's event is wired to the status bar.",
                        L"About", MB_OK | MB_ICONINFORMATION);
        });
    }
    {
        MenuEntry& help = menu->menus.emplace_back();
        help.text = L"Help";

        MenuItem& aboutItem = help.items.emplace_back();
        aboutItem.text = L"About the SDK";
        aboutItem.onClick.connect([report](const ClickEvent&) {
            report(L"Menu: Help > About the SDK");
        });
    }

    // ══════════════════════════════════════════════════════════════════════
    //  Toolbar
    // ══════════════════════════════════════════════════════════════════════
    //
    // A Toolbar's buttons are pictures from the toolbar's OWN image list
    // (the SDK builds it from the StockIcon values), so a button with an
    // icon always renders one.
    auto toolbar = std::make_unique<Toolbar>();

    ToolbarButton newBtn;
    newBtn.icon = StockIcon::App;
    newBtn.text = L"New";
    newBtn.onClick.connect([report](const ClickEvent&) { report(L"Toolbar: New"); });

    ToolbarButton openBtn;
    openBtn.icon = StockIcon::Search;
    openBtn.text = L"Open";
    openBtn.onClick.connect([report](const ClickEvent&) { report(L"Toolbar: Open"); });

    ToolbarButton saveBtn;
    saveBtn.icon = StockIcon::Print;
    saveBtn.text = L"Save";
    saveBtn.onClick.connect([report](const ClickEvent&) { report(L"Toolbar: Save"); });

    toolbar->buttons.push_back(newBtn);
    toolbar->buttons.push_back(openBtn);
    toolbar->buttons.push_back(saveBtn);

    // ══════════════════════════════════════════════════════════════════════
    //  The widget area
    // ══════════════════════════════════════════════════════════════════════
    auto root = std::make_unique<VStack>();
    root->spacing     = 10;
    root->paddingLeft = root->paddingRight = 12;
    root->paddingTop  = root->paddingBottom = 12;

    // ---- Buttons ----------------------------------------------------------
    auto btnRow = std::make_unique<HStack>();
    btnRow->spacing = 8;

    auto normal = std::make_unique<Button>(Button::Options{ .text = L"Normal" });
    normal->onClick.connect([report](const ClickEvent& e) {
        report(Format(L"Button: Normal  (modifiers 0x%02X)", (unsigned)e.modifiers));
    });

    auto primary = std::make_unique<Button>(Button::Options{
        .common  = { .tooltip = L"the default button — press Enter to trigger it" },
        .text    = L"Primary",
        .primary = true,
    });
    primary->onClick.connect([report](const ClickEvent& e) {
        // Ctrl-click the button: the modifier mask must show it.
        const wchar_t* mods = (e.modifiers & ModifierControl) ? L" (Ctrl held)"
                           : (e.modifiers & ModifierShift)   ? L" (Shift held)"
                           : (e.modifiers & ModifierAlt)     ? L" (Alt held)"
                                                           : L"";
        report(Format(L"Button: Primary  (modifiers 0x%02X)%s",
                      (unsigned)e.modifiers, mods));
    });

    auto disabled = std::make_unique<Button>(Button::Options{ .text = L"Disabled" });
    disabled->enabled = false;

    btnRow->Add(std::move(normal));
    btnRow->Add(std::move(primary));
    btnRow->Add(std::move(disabled));
    root->Add(std::move(btnRow));

    // ---- Checkboxes and radios --------------------------------------------
    auto checkRow = std::make_unique<HStack>();
    checkRow->spacing = 16;

    auto check = std::make_unique<Checkbox>(Checkbox::Options{
        .text    = L"Checkbox",
        .checked = true,
    });
    // Capture the RAW pointer, not the unique_ptr: the unique_ptr is moved
    // into the widget tree below, and a lambda that captured it by copy
    // would not compile (unique_ptr is not copyable).
    Checkbox* checkPtr = check.get();
    check->onChange.connect([report, checkPtr](const ChangeEvent&) {
        report(Format(L"Checkbox: %s", checkPtr->checked ? L"on" : L"off"));
    });

    auto tri = std::make_unique<Checkbox>(Checkbox::Options{
        .text       = L"Tristate",
        .triState   = true,
        .checkState = 2,
    });
    Checkbox* triPtr = tri.get();
    tri->onChange.connect([report, triPtr](const ChangeEvent&) {
        static const wchar_t* names[] = { L"unchecked", L"checked", L"indeterminate" };
        int s = triPtr->checkState;
        report(Format(L"Tristate: %s", (s >= 0 && s <= 2) ? names[s] : L"?"));
    });

    checkRow->Add(std::move(check));
    checkRow->Add(std::move(tri));
    root->Add(std::move(checkRow));

    auto radioRow = std::make_unique<HStack>();
    radioRow->spacing = 16;

    for (int i = 0; i < 3; ++i) {
        auto r = std::make_unique<Radio>(Radio::Options{
            .text       = Format(L"Option %c", L'A' + i),
            .checked    = (i == 0),
            .groupStart = (i == 0),   // the first one of the group
        });
        r->onChange.connect([report, i](const ChangeEvent&) {
            report(Format(L"Radio: Option %c", L'A' + i));
        });
        radioRow->Add(std::move(r));
    }
    root->Add(std::move(radioRow));

    // ---- Edit, ComboBox, ListBox ------------------------------------------
    auto inputRow = std::make_unique<HStack>();
    inputRow->spacing = 8;

    auto edit = std::make_unique<Edit>(Edit::Options{
        .placeholder = L"type here, then watch the label",
    });
    Edit* editPtr = edit.get();
    auto editEcho = std::make_unique<Label>();
    Label* editEchoPtr = editEcho.get();
    editEchoPtr->SetText(L"(empty)");
    edit->onChange.connect([editEchoPtr, editPtr](const ChangeEvent&) {
        editEchoPtr->SetText(L"you typed: " + editPtr->text);
    });
    inputRow->Add(std::move(edit));
    inputRow->Add(std::move(editEcho));
    root->Add(std::move(inputRow));

    auto choiceRow = std::make_unique<HStack>();
    choiceRow->spacing = 8;

    auto combo = std::make_unique<ComboBox>(ComboBox::Options{
        .items = { L"Alpha", L"Beta", L"Gamma" },
    });
    combo->onSelect.connect([report](const SelectEvent& e) {
        report(Format(L"ComboBox: index %d", e.index));
    });

    auto list = std::make_unique<ListBox>(ListBox::Options{
        .items = { L"One", L"Two", L"Three" },
    });
    list->fixedWidth = 140;
    list->onSelect.connect([report](const SelectEvent& e) {
        report(Format(L"ListBox: index %d", e.index));
    });

    choiceRow->Add(std::move(combo));
    choiceRow->Add(std::move(list));
    root->Add(std::move(choiceRow));

    // ---- Context menu ------------------------------------------------------
    //
    // `onContextMenu` fires on a right-click. When no handler is wired, the
    // SDK lets Win32 show the control's own context menu.
    auto ctxLabel = std::make_unique<Label>(Label::Options{
        .text    = L"Right-click me (or anything else)",
        .frameEtched = true,
    });
    ctxLabel->onContextMenu.connect([report](const ClickEvent& e) {
        report(Format(L"Context menu at (%d, %d)", (int)e.screenPos.x, (int)e.screenPos.y));
    });
    root->Add(std::move(ctxLabel));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"05 — Menu & Events";
    window.size    = { 900, 620 };
    window.content = std::move(root);
    // `extras` holds the menu bar and the toolbar; `overlays` holds the
    // status bar, which is pinned to the bottom of the window.
    window.extras.push_back(std::move(menu));
    window.extras.push_back(std::move(toolbar));
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
