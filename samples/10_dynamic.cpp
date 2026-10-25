// ============================================================================
//  10_dynamic — mutating the collections and the toolbar at runtime.
//
//  Purpose: exercise the model APIs that change a widget's CONTENT after
//  the window is already up.
//
//    * ComboBox  — AddItem / InsertItem / RemoveItem / Clear / FindString
//    * ListBox   — AddItem / RemoveItem / SelectRange / ClearSelection
//    * ListView  — AddRow / InsertRow / SetCell / RemoveRow / SortRows
//    * TreeView  — AddNode / RemoveNode / ExpandAll / CollapseAll
//    * TabControl— InsertTab / SetTabBody / RemoveTab / SetTabTitle
//    * Toolbar   — InsertButton / RemoveButton / EnableButton / HideButton
//    * Edit      — Find / selection / ReplaceSelection / undo
//
//  Every widget keeps a MODEL (the `items` / `rows` / `roots` / `tabs`
//  vector) next to the native control, and every mutating method updates
//  both. That is what makes "add a row" work without a full rebuild.
//
//  What to look for:
//    * the combo and the list box grow and shrink as you press the buttons
//    * the list view's rows can be edited and re-sorted
//    * the tree grows a branch, and the branch can be collapsed again
//    * a tab is added at runtime and becomes visible
//    * the toolbar gains a button, and the button works
// ============================================================================

#include "gui.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>   // _wtoi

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
            { L"Ready", 520.0 },
            { L"",      -1.0  },
        },
    });
    Statusbar* statusPtr = status.get();
    auto report = [statusPtr](const std::wstring& what) {
        statusPtr->SetPartText(0, what);
    };

    // ── Root layout ───────────────────────────────────────────────────────
    auto root = std::make_unique<VStack>();
    root->spacing     = 8;
    root->paddingLeft = root->paddingRight = 10;
    root->paddingTop  = root->paddingBottom = 10;

    // ══════════════════════════════════════════════════════════════════════
    //  Part 1 — ComboBox
    // ══════════════════════════════════════════════════════════════════════
    auto comboRow = std::make_unique<HStack>();
    comboRow->spacing = 6;

    auto combo = std::make_unique<ComboBox>(ComboBox::Options{
        .items = { L"Alpha", L"Beta" },
    });
    ComboBox* comboPtr = combo.get();
    comboPtr->onSelect.connect([report, comboPtr](const SelectEvent& e) {
        report(Format(L"ComboBox: index %d of %d", e.index, comboPtr->GetItemCount()));
    });

    auto comboAdd = std::make_unique<Button>(Button::Options{ .text = L"Add item" });
    comboAdd->onClick.connect([comboPtr, report](const ClickEvent&) {
        comboPtr->AddItem(Format(L"Item %d", comboPtr->GetItemCount()));
        report(L"ComboBox: item appended");
    });

    auto comboRemove = std::make_unique<Button>(Button::Options{ .text = L"Remove last" });
    comboRemove->onClick.connect([comboPtr, report](const ClickEvent&) {
        int n = comboPtr->GetItemCount();
        if (n == 0) { report(L"ComboBox: already empty"); return; }
        comboPtr->RemoveItem(n - 1);
        report(L"ComboBox: last item removed");
    });

    auto comboClear = std::make_unique<Button>(Button::Options{ .text = L"Clear" });
    comboClear->onClick.connect([comboPtr, report](const ClickEvent&) {
        comboPtr->Clear();
        report(L"ComboBox: cleared");
    });

    comboRow->Add(std::move(combo));
    comboRow->Add(std::move(comboAdd));
    comboRow->Add(std::move(comboRemove));
    comboRow->Add(std::move(comboClear));
    root->Add(std::move(comboRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 2 — ListBox with multi-select
    // ══════════════════════════════════════════════════════════════════════
    auto listRow = std::make_unique<HStack>();
    listRow->spacing = 6;

    auto list = std::make_unique<ListBox>(ListBox::Options{
        .items        = { L"One", L"Two", L"Three", L"Four", L"Five" },
        .multiSelect  = true,
    });
    list->fixedWidth  = 160;
    list->fixedHeight = 110;
    ListBox* listPtr = list.get();
    listPtr->onSelect.connect([report, listPtr](const SelectEvent& e) {
        report(Format(L"ListBox: index %d (%d selected)",
                      e.index, listPtr->GetSelectedCount()));
    });

    auto listSelectRange = std::make_unique<Button>(Button::Options{ .text = L"Select 1..3" });
    listSelectRange->onClick.connect([listPtr, report](const ClickEvent&) {
        // SelectRange works on a multi-select list box.
        listPtr->SelectRange(1, 3, true);
        report(Format(L"ListBox: %d item(s) selected", listPtr->GetSelectedCount()));
    });

    auto listClearSel = std::make_unique<Button>(Button::Options{ .text = L"Clear selection" });
    listClearSel->onClick.connect([listPtr, report](const ClickEvent&) {
        // ClearSelection() clears the WHOLE selection.
        //
        // SelectRange(0, 0, false) would only have un-selected item 0 —
        // LB_SELITEMRANGE works on a range, it is not a "clear all"
        // operation.
        listPtr->ClearSelection();
        report(L"ListBox: selection cleared");
    });

    listRow->Add(std::move(list));
    listRow->Add(std::move(listSelectRange));
    listRow->Add(std::move(listClearSel));
    root->Add(std::move(listRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 3 — ListView
    // ══════════════════════════════════════════════════════════════════════
    auto lv = std::make_unique<ListView>(ListView::Options{
        .columns = {
            { L"Name",   160 },
            { L"Qty",     60, Align::Right },
            { L"Note",     0, Align::Left, /*weight=*/1.0 },
        },
        .items = {
            { { L"Widget",  L"12", L"the usual suspect" } },
            { { L"Gadget",  L"3",  L"rarely asked about" } },
        },
    });
    lv->fixedHeight = 130;
    ListView* lvPtr = lv.get();
    lvPtr->onItemSelect.connect([report](const SelectEvent& e) {
        report(Format(L"ListView: row %d selected", e.index));
    });

    auto lvAdd = std::make_unique<Button>(Button::Options{ .text = L"Add row" });
    lvAdd->onClick.connect([lvPtr, report](const ClickEvent&) {
        ListViewRow r;
        r.cells = { Format(L"Item %d", lvPtr->GetItemCount() + 1),
                    L"0",
                    L"added at runtime" };
        lvPtr->AddRow(r);
        report(L"ListView: row appended");
    });

    auto lvEdit = std::make_unique<Button>(Button::Options{ .text = L"Edit the selected cell" });
    lvEdit->onClick.connect([lvPtr, report](const ClickEvent&) {
        int i = lvPtr->GetSelectedIndex();
        if (i < 0) { report(L"ListView: nothing selected"); return; }
        // SetCell updates the model AND the native control.
        lvPtr->SetCell(i, 2, L"edited at runtime");
        report(Format(L"ListView: row %d, column 2 edited", i));
    });

    auto lvRemove = std::make_unique<Button>(Button::Options{ .text = L"Remove the selected row" });
    lvRemove->onClick.connect([lvPtr, report](const ClickEvent&) {
        int i = lvPtr->GetSelectedIndex();
        if (i < 0) { report(L"ListView: nothing selected"); return; }
        lvPtr->RemoveRow(i);
        report(Format(L"ListView: row %d removed", i));
    });

    // Sort by the "Qty" column (index 1). SortRows() sorts the MODEL and
    // the native rows together — a plain LVM_SORTITEMSEX would reorder
    // only the native rows and leave the model behind, so a later
    // SetCell / RemoveRow would hit the wrong row.
    static bool qtyAscending = true;
    auto lvSort = std::make_unique<Button>(Button::Options{ .text = L"Sort by Qty" });
    lvSort->onClick.connect([lvPtr, report](const ClickEvent&) {
        qtyAscending = !qtyAscending;
        lvPtr->SortRows(1, qtyAscending, [](const ListViewRow& a, const ListViewRow& b) {
            // The Qty column holds numbers as text — "12" vs "3" would
            // sort as text and put "12" before "3", so compare as numbers.
            int qa = (a.cells.size() > 1) ? _wtoi(a.cells[1].c_str()) : 0;
            int qb = (b.cells.size() > 1) ? _wtoi(b.cells[1].c_str()) : 0;
            return (qa < qb) ? -1 : (qa > qb) ? 1 : 0;
        });
        report(Format(L"ListView: sorted by Qty (%s)", qtyAscending ? L"asc" : L"desc"));
    });

    auto lvRow = std::make_unique<HStack>();
    lvRow->spacing = 6;
    lvRow->Add(std::move(lv));
    lvRow->Add(std::move(lvAdd));
    lvRow->Add(std::move(lvEdit));
    lvRow->Add(std::move(lvRemove));
    lvRow->Add(std::move(lvSort));
    root->Add(std::move(lvRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 4 — TreeView
    // ══════════════════════════════════════════════════════════════════════
    auto tree = std::make_unique<TreeView>(TreeView::Options{
        .roots = {
            // `expanded = true`: the tree shows its structure at a glance,
            // and there is something to collapse.
            TreeNode{ L"Documents", false, -1, {
                TreeNode{ L"report.docx" },
                TreeNode{ L"notes.txt" },
            }, true },
            TreeNode{ L"Archive" },
        },
    });
    tree->fixedWidth  = 260;
    tree->fixedHeight = 130;
    TreeView* treePtr = tree.get();
    treePtr->onSelect.connect([report](const SelectEvent& e) {
        report(Format(L"TreeView: node %d selected", e.index));
    });

    auto treeAdd = std::make_unique<Button>(Button::Options{ .text = L"Add a root node" });
    treeAdd->onClick.connect([treePtr, report](const ClickEvent&) {
        TreeNode n;
        n.text = Format(L"New %d", (int)treePtr->roots.size() + 1);
        // AddNode updates the native tree AND the model, so the two never
        // drift apart.
        treePtr->AddNode(n, TVI_ROOT);
        report(L"TreeView: root node added");
    });

    auto treeCollapse = std::make_unique<Button>(Button::Options{ .text = L"Collapse all" });
    treeCollapse->onClick.connect([treePtr, report](const ClickEvent&) {
        // Collapse every node, at every depth.
        //
        // The previous hand-rolled loop started at GetChild(GetRoot()),
        // which walks the CHILDREN of the first root — so it collapsed
        // nodes that were never visible (the "Documents" node starts
        // collapsed) and left the roots themselves expanded.
        treePtr->CollapseAll();
        report(L"TreeView: collapsed");
    });

    auto treeExpand = std::make_unique<Button>(Button::Options{ .text = L"Expand all" });
    treeExpand->onClick.connect([treePtr, report](const ClickEvent&) {
        treePtr->ExpandAll();
        report(L"TreeView: expanded");
    });

    auto treeRow = std::make_unique<HStack>();
    treeRow->spacing = 6;
    treeRow->Add(std::move(tree));
    treeRow->Add(std::move(treeAdd));
    treeRow->Add(std::move(treeCollapse));
    treeRow->Add(std::move(treeExpand));
    root->Add(std::move(treeRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 5 — TabControl
    // ══════════════════════════════════════════════════════════════════════
    auto tabs = std::make_unique<TabControl>();
    tabs->fixedHeight = 140;
    {
        TabPage page;
        page.title = L"Static";
        auto body = std::make_unique<VStack>();
        body->spacing = 4;
        body->Add(Label{ Label::Options{ .text = L"This tab was declared up front." } });
        page.body = std::move(body);
        tabs->tabs.push_back(std::move(page));
    }
    TabControl* tabsPtr = tabs.get();
    tabsPtr->onSelect.connect([report](const SelectEvent& e) {
        report(Format(L"TabControl: page %d selected", e.index));
    });

    auto tabAdd = std::make_unique<Button>(Button::Options{ .text = L"Add a tab" });
    tabAdd->onClick.connect([tabsPtr, report](const ClickEvent&) {
        // InsertTab creates the native tab AND selects it.
        int i = tabsPtr->InsertTab((int)tabsPtr->tabs.size(), L"Runtime");
        // The body has to be handed to SetTabBody — assigning
        // `page.body` directly would leave the body's widgets without
        // native windows, so the page would stay blank.
        auto body = std::make_unique<VStack>();
        body->spacing = 4;
        body->Add(Label{ Label::Options{ .text = L"A tab added at runtime." } });
        body->Add(Button{ Button::Options{ .text = L"Button on a runtime tab" } });
        tabsPtr->SetTabBody(i, std::move(body));
        report(L"TabControl: a tab was added");
    });

    auto tabRow = std::make_unique<HStack>();
    tabRow->spacing = 6;
    tabRow->Add(std::move(tabs));
    tabRow->Add(std::move(tabAdd));
    root->Add(std::move(tabRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 6 — Toolbar
    // ══════════════════════════════════════════════════════════════════════
    //
    // A toolbar's command ids are 3000 + the button's POSITION, so
    // inserting a button in the middle shifts every following id. The SDK
    // rebuilds the native buttons whenever the model changes, so the ids
    // and the model always agree.
    auto toolbar = std::make_unique<Toolbar>();
    ToolbarButton openBtn;
    openBtn.icon = StockIcon::App;
    openBtn.text = L"Open";
    openBtn.onClick.connect([report](const ClickEvent&) { report(L"Toolbar: Open"); });
    toolbar->buttons.push_back(openBtn);

    ToolbarButton printBtn;
    printBtn.icon = StockIcon::Print;
    printBtn.text = L"Print";
    printBtn.onClick.connect([report](const ClickEvent&) { report(L"Toolbar: Print"); });
    toolbar->buttons.push_back(printBtn);

    Toolbar* toolbarPtr = toolbar.get();

    auto tbAdd = std::make_unique<Button>(Button::Options{ .text = L"Add a toolbar button" });
    tbAdd->onClick.connect([toolbarPtr, report](const ClickEvent&) {
        ToolbarButton b;
        b.icon = StockIcon::Copy;
        b.text = L"Copy";
        b.onClick.connect([report](const ClickEvent&) { report(L"Toolbar: Copy"); });
        toolbarPtr->InsertButton((int)toolbarPtr->buttons.size(), b);
        report(Format(L"Toolbar: %d button(s)", (int)toolbarPtr->buttons.size()));
    });

    auto tbHide = std::make_unique<Button>(Button::Options{ .text = L"Hide the last button" });
    tbHide->onClick.connect([toolbarPtr, report](const ClickEvent&) {
        int n = (int)toolbarPtr->buttons.size();
        if (n == 0) { report(L"Toolbar: no buttons"); return; }
        toolbarPtr->RemoveButton(n - 1);
        report(Format(L"Toolbar: %d button(s)", (int)toolbarPtr->buttons.size()));
    });

    auto tbRow = std::make_unique<HStack>();
    tbRow->spacing = 8;
    tbRow->Add(std::move(toolbar));
    tbRow->Add(std::move(tbAdd));
    tbRow->Add(std::move(tbHide));
    root->Add(std::move(tbRow));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"10 — Dynamic content";
    window.size    = { 980, 800 };
    window.minWidth  = 660;
    window.minHeight = 560;
    window.content = std::move(root);
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
