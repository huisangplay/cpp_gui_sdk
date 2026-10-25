// ============================================================================
//  04_menu_events — a full menu bar, every kind of event, and the widgets
//  that produce them.
//
//  Purpose: exercise the event layer end to end. A MenuBar drives a command
//  by ID; the other widgets drive theirs by HWND. Both paths land in the
//  same place — a signal the sample is listening to — and the status bar is
//  where you can see which one fired.
//
//  What to look for:
//    * the File / Edit / View / Help menus open, and the items in them do
//      what their caption says
//    * the "recent files" submenu is populated at runtime and shows the
//      entry you picked
//    * clicking any button, checkbox, radio, combo entry, list row, tree
//      node or tab updates the status bar
//    * the toolbar buttons and the menu items report the SAME action, so
//      the two routes are interchangeable
//    * the "toggle" menu item checks and unchecks itself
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
            { L"Ready", 320.0 },
            { L"",      -1.0  },
        },
    });
    Statusbar* statusPtr = status.get();

    // A tiny helper so every handler below can report the same way.
    auto report = [statusPtr](const std::wstring& what) {
        statusPtr->SetPartText(0, what);
    };

    // ── Menu bar ──────────────────────────────────────────────────────────
    //
    // A MenuBar turns into a real HMENU. Each item's `onClick` fires when
    // the item is chosen, and the SDK routes the command back to the item
    // by its ID (5000 + menuIndex * 100 + itemIndex).
    //
    // The "recent files" submenu is filled in AFTER construction, which is
    // the interesting part: the native menu is rebuilt from the model
    // every time the model changes, so the submenu you see is always the
    // model you have.
    auto menu = std::make_unique<MenuBar>();
    MenuBar* menuPtr = menu.get();

    {
        MenuEntry& file = menu->menus.emplace_back();
        file.text = L"File";

        MenuItem& newItem  = file.items.emplace_back();
        newItem.text = L"New";
        newItem.onClick.connect([report](const ClickEvent&) { report(L"Menu: File > New"); });

        MenuItem& openItem = file.items.emplace_back();
        openItem.text = L"Open...";
        openItem.onClick.connect([report](const ClickEvent&) { report(L"Menu: File > Open..."); });

        // ── A SUBMENU ──────────────────────────────────────────────────────
        // A MenuItem can carry its own items; they become a nested popup.
        //
        // The INDEX of the item is kept, not a reference: every
        // `emplace_back` below can reallocate the vector, which would
        // leave a reference dangling. An index stays valid.
        const int recentIdx = (int)file.items.size();
        MenuItem& recent = file.items.emplace_back();
        recent.text = L"Recent files";

        MenuItem& sep1 = file.items.emplace_back();
        sep1.text = L"-";                       // "-" is rendered as a separator

        MenuItem& exitItem = file.items.emplace_back();
        exitItem.text = L"Exit";
        exitItem.onClick.connect([&app](const ClickEvent&) { app.Quit(0); });

        MenuItem& clearItem = file.items.emplace_back();
        clearItem.text = L"Clear recent";
        clearItem.onClick.connect([report, menuPtr, &file, recentIdx](const ClickEvent&) {
            file.items[recentIdx].subItems.clear();
            // The native menu is a projection of the model, so the model
            // change has to be followed by a rebuild. `Rebuild()` is what
            // puts the new (empty) submenu on screen.
            menuPtr->Rebuild();
            report(L"Recent list cleared");
        });
        // ── Populate the submenu AFTER construction ───────────────────────
        //
        // The "recent files" list is not known when the menu is written —
        // it depends on what the user opened earlier. So the model is
        // filled in afterwards and the native menu is REBUILT from it.
        //
        // `Rebuild()` is what makes this work: the native HMENU is a
        // projection of the model, so a model change has to be followed by
        // a rebuild, otherwise the popup would still show the old list.
        auto& recentItem = file.items[recentIdx];
        recentItem.subItems.push_back(MenuItem{ L"(no files yet)" });
        recentItem.subItems.back().onClick.connect(
            [report](const ClickEvent&) { report(L"Recent: (no files yet)"); });
    }

    {
        MenuEntry& edit = menu->menus.emplace_back();
        edit.text = L"Edit";

        MenuItem& cut = edit.items.emplace_back();
        cut.text = L"Cut";
        cut.onClick.connect([report](const ClickEvent&) { report(L"Menu: Edit > Cut"); });

        MenuItem& copy = edit.items.emplace_back();
        copy.text = L"Copy";
        copy.onClick.connect([report](const ClickEvent&) { report(L"Menu: Edit > Copy"); });

        MenuItem& paste = edit.items.emplace_back();
        paste.text = L"Paste";
        paste.onClick.connect([report](const ClickEvent&) { report(L"Menu: Edit > Paste"); });

        // A CHECKABLE menu item. Choosing it toggles the check mark, and
        // the native menu is rebuilt so the mark follows the model.
        MenuItem& wrap = edit.items.emplace_back();
        wrap.text = L"Word wrap";
        wrap.checkable = true;
        wrap.checked = true;
        wrap.onClick.connect([report](const ClickEvent&) { report(L"Menu: Edit > Word wrap"); });
    }

    {
        MenuEntry& view = menu->menus.emplace_back();
        view.text = L"View";

        MenuItem& statusbar = view.items.emplace_back();
        statusbar.text = L"Status bar";
        statusbar.onClick.connect([report](const ClickEvent&) { report(L"Menu: View > Status bar"); });

        MenuItem& toolbar = view.items.emplace_back();
        toolbar.text = L"Toolbar";
        toolbar.onClick.connect([report](const ClickEvent&) { report(L"Menu: View > Toolbar"); });
    }

    {
        MenuEntry& help = menu->menus.emplace_back();
        help.text = L"Help";

        MenuItem& about = help.items.emplace_back();
        about.text = L"About this sample";
        about.onClick.connect([report](const ClickEvent&) {
            report(L"Menu: Help > About");
            MessageBoxW(nullptr, L"04_menu_events\n\nA menu bar, a toolbar, and "
                                L"every event the SDK emits.",
                        L"About", MB_OK | MB_ICONINFORMATION);
        });
    }

    // ── Toolbar ───────────────────────────────────────────────────────────
    // The toolbar's buttons report the SAME action as the menu items, so
    // you can see that the two routes are interchangeable.
    auto toolbar = std::make_unique<Toolbar>(Toolbar::Options{
        .buttons = {
            { .icon = StockIcon::None, .text = L"New",  .onClick = {} },
            { .icon = StockIcon::None, .text = L"Open", .onClick = {} },
            { .icon = StockIcon::Print, .text = L"Print",.onClick = {} },
        },
        .textRightOfIcon = true,
    });
    Toolbar* toolbarPtr = toolbar.get();

    toolbarPtr->buttons[0].onClick.connect([report](const ClickEvent&) { report(L"Toolbar: New"); });
    toolbarPtr->buttons[1].onClick.connect([report](const ClickEvent&) { report(L"Toolbar: Open"); });
    toolbarPtr->buttons[2].onClick.connect([report](const ClickEvent&) { report(L"Toolbar: Print"); });

    // ── Root layout ───────────────────────────────────────────────────────
    auto root = std::make_unique<VStack>();
    root->spacing     = 8;
    root->paddingLeft = root->paddingRight = 10;
    root->paddingTop  = root->paddingBottom = 10;

    // ---- Row 1: the events that come from a click -------------------------
    auto buttons = std::make_unique<HStack>();
    buttons->spacing = 8;

    auto b1 = std::make_unique<Button>(Button::Options{ .text = L"Click me" });
    Button* b1Ptr = b1.get();
    b1Ptr->onClick.connect([report](const ClickEvent& e) {
        report(Format(L"Button clicked at (%d, %d)", (int)e.screenPos.x, (int)e.screenPos.y));
    });

    auto b2 = std::make_unique<Button>(Button::Options{
        .common = { .tooltip = L"A tooltip that shows up after a moment" },
        .text   = L"Hover me",
        .primary = true,
    });
    Button* b2Ptr = b2.get();
    b2Ptr->onClick.connect([report](const ClickEvent&) { report(L"Hover me clicked"); });

    auto b3 = std::make_unique<Button>(Button::Options{ .text = L"Disabled" });
    b3->enabled = false;

    buttons->Add(std::move(b1));
    buttons->Add(std::move(b2));
    buttons->Add(std::move(b3));
    root->Add(std::move(buttons));

    // ---- Row 2: checkbox / radio / tristate -------------------------------
    auto flags = std::make_unique<HStack>();
    flags->spacing = 12;

    auto check = std::make_unique<Checkbox>(Checkbox::Options{ .text = L"Enabled" });
    Checkbox* checkPtr = check.get();
    checkPtr->onChange.connect([report, checkPtr](const ChangeEvent&) {
        report(Format(L"Checkbox = %s", checkPtr->checked ? L"on" : L"off"));
    });

    auto tri = std::make_unique<Checkbox>(Checkbox::Options{
        .text = L"Tri-state", .triState = true, .checkState = 2,
    });
    tri->onChange.connect([report](const ChangeEvent&) { report(L"Tri-state changed"); });

    auto radio1 = std::make_unique<Radio>(Radio::Options{
        .text = L"One", .checked = true, .groupStart = true,
    });
    Radio* radio1Ptr = radio1.get();
    radio1Ptr->onChange.connect([report](const ChangeEvent&) { report(L"Radio: One"); });

    auto radio2 = std::make_unique<Radio>(Radio::Options{ .text = L"Two" });
    radio2->onChange.connect([report](const ChangeEvent&) { report(L"Radio: Two"); });

    flags->Add(std::move(check));
    flags->Add(std::move(tri));
    flags->Add(std::move(radio1));
    flags->Add(std::move(radio2));
    root->Add(std::move(flags));

    // ---- Row 3: text input, combo, list -----------------------------------
    auto inputs = std::make_unique<HStack>();
    inputs->spacing = 8;

    auto edit = std::make_unique<Edit>(Edit::Options{
        .placeholder = L"type, then press Enter",
        .maxChars    = 40,
    });
    Edit* editPtr = edit.get();
    editPtr->onChange.connect([report](const ChangeEvent&) { report(L"Edit changed"); });

    auto combo = std::make_unique<ComboBox>(ComboBox::Options{
        .items = { L"Red", L"Green", L"Blue" },
        .selectedIndex = 0,
    });
    ComboBox* comboPtr = combo.get();
    comboPtr->onSelect.connect([report, comboPtr](const SelectEvent& e) {
        if (e.index >= 0 && e.index < (int)comboPtr->items.size())
            report(L"Combo: " + comboPtr->items[e.index]);
    });

    auto list = std::make_unique<ListBox>(ListBox::Options{
        .items = { L"First", L"Second", L"Third" },
    });
    list->fixedWidth = 140;
    ListBox* listPtr = list.get();
    listPtr->onSelect.connect([report, listPtr](const SelectEvent& e) {
        if (e.index >= 0 && e.index < (int)listPtr->items.size())
            report(L"ListBox: " + listPtr->items[e.index]);
    });

    inputs->Add(std::move(edit));
    inputs->Add(std::move(combo));
    inputs->Add(std::move(list));
    root->Add(std::move(inputs));

    // ---- Row 4: a tree, so the tree events are covered too ----------------
    auto tree = std::make_unique<TreeView>(TreeView::Options{
        .roots = {
            TreeNode{ L"root", false, -1, {
                TreeNode{ L"child 1" },
                TreeNode{ L"child 2" },
            }},
            TreeNode{ L"sibling" },
        },
    });
    tree->setFlexGrowY(1.0);
    TreeView* treePtr = tree.get();
    treePtr->Expand(treePtr->GetRoot());
    treePtr->onSelect.connect([report, treePtr](const SelectEvent& e) {
        report(L"Tree: " + treePtr->GetNodeText(e.index));
    });

    auto treeRow = std::make_unique<HStack>();
    treeRow->spacing = 8;
    treeRow->Add(std::move(tree));

    auto treeSide = std::make_unique<VStack>();
    treeSide->spacing = 6;
    treeSide->Add(Label{ Label::Options{ .text = L"Tree events:" } });
    auto treeNote = std::make_unique<Label>(Label::Options{ .text = L"(select a node)" });
    Label* treeNotePtr = treeNote.get();
    treeSide->Add(std::move(treeNote));
    treeRow->Add(std::move(treeSide));
    root->Add(std::move(treeRow));

    treePtr->onSelect.connect([treeNotePtr](const SelectEvent& e) {
        treeNotePtr->SetText(L"index = " + std::to_wstring(e.index));
    });

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"04 — Menu & Events";
    window.size    = { 900, 640 };
    window.content = std::move(root);
    window.extras.push_back(std::move(menu));
    window.extras.push_back(std::move(toolbar));
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
