// ============================================================================
//  03_views — the composite views: ListView, TreeView, TabControl, RichEdit.
//
//  Purpose: exercise the widgets that manage their own content model
//  (columns, nodes, pages, formatted runs) rather than just rendering text.
//
//  What to look for:
//    * the ListView's third column is flexible: resize the window and it
//      grows to absorb the leftover width, while the first two columns keep
//      their declared widths
//    * the TreeView expands and collapses, and its checkboxes toggle
//    * switching tabs swaps the body; only the active body is visible
//    * the RichEdit renders the bold and italic runs
//    * double-clicking a ListView row reports the row AND the column
//    * renaming a row in place (slow double click) updates the model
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
            { L"Ready", 420.0 },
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
    //  The ListView
    // ══════════════════════════════════════════════════════════════════════
    //
    // A column's width is decided by three optional properties:
    //   * `width`    — the base width in DIPs (the minimum for a flexible
    //                  column)
    //   * `weight`   — > 0 makes the column FLEXIBLE: it takes a share of
    //                  the space left over after the fixed and auto columns
    //                  have been served, in proportion to the weights
    //   * `minWidth` — an additional lower bound for a flexible column
    //   * `autoSize` — the column is as wide as its widest cell
    //
    // The third column below has weight=1 and no fixed width, so it absorbs
    // the leftover width when the window is resized.
    auto listView = std::make_unique<ListView>(ListView::Options{
        .columns = {
            { L"Name",      160 },
            { L"Qty",        60, Align::Right },
            { L"Comment",    0, Align::Left, /*weight=*/1.0 },
        },
        .items = {
            { { L"Widget",  L"12", L"the usual suspect" } },
            { { L"Gadget",  L"3",  L"rarely asked about" } },
            { { L"Doohickey", L"0", L"nobody stocks these" } },
            { { L"Sprocket", L"47", L"a quantity in demand" } },
        },
        .checkboxes = false,
        .editable   = true,     // allow renaming a row in place
    });
    listView->fixedHeight = 150;
    ListView* listPtr = listView.get();

    // The row tooltip is a PROVIDER, not a Signal: the control asks the
    // application for a string, so the answer has to travel back.
    listPtr->infoTip = [](int row, int subIndex) -> std::wstring {
        if (row < 0) return L"";
        if (subIndex < 0) return Format(L"Row %d — hover a cell for its column", row);
        return Format(L"Column %d of row %d", subIndex, row);
    };

    listPtr->onItemSelect.connect([report](const SelectEvent& e) {
        report(Format(L"ListView: row %d selected", e.index));
    });
    listPtr->onDoubleClick.connect([report](const SelectEvent& e) {
        report(Format(L"ListView: double-click row %d, column %d", e.index, e.subIndex));
    });
    listPtr->onLabelEdit.connect([report, listPtr](const SelectEvent& e) {
        if (e.index >= 0 && e.index < (int)listPtr->items.size())
            report(L"ListView: renamed to \"" + listPtr->items[e.index].cells[0] + L"\"");
    });

    // Two buttons that operate on the model.
    auto listButtons = std::make_unique<HStack>();
    listButtons->spacing = 8;

    auto addRow = std::make_unique<Button>(Button::Options{ .text = L"Add row" });
    addRow->onClick.connect([listPtr, report](const ClickEvent&) {
        ListViewRow r;
        r.cells = { Format(L"Item %d", (int)listPtr->items.size() + 1), L"0", L"added at runtime" };
        listPtr->AddRow(r);
        report(L"ListView: row appended");
    });

    auto removeRow = std::make_unique<Button>(Button::Options{ .text = L"Remove selected" });
    removeRow->onClick.connect([listPtr, report](const ClickEvent&) {
        int i = listPtr->GetSelectedIndex();
        if (i < 0) { report(L"ListView: nothing selected"); return; }
        listPtr->RemoveRow(i);
        report(Format(L"ListView: row %d removed", i));
    });

    listButtons->Add(std::move(addRow));
    listButtons->Add(std::move(removeRow));
    root->Add(std::move(listView));
    root->Add(std::move(listButtons));

    // ══════════════════════════════════════════════════════════════════════
    //  The TreeView
    // ══════════════════════════════════════════════════════════════════════
    auto treeView = std::make_unique<TreeView>(TreeView::Options{
        .roots = {
            TreeNode{ L"Documents", false, -1, {
                TreeNode{ L"report.docx" },
                TreeNode{ L"notes.txt" },
            }},
            TreeNode{ L"Pictures", false, -1, {
                TreeNode{ L"holiday.png" },
                TreeNode{ L"avatar.png" },
            }},
            TreeNode{ L"Archive" },
        },
        .checkboxes = true,
        .editable   = true,     // allow renaming a node in place
    });
    treeView->fixedHeight = 150;
    treeView->fixedWidth  = 300;
    TreeView* treePtr = treeView.get();

    treePtr->onSelect.connect([report](const SelectEvent& e) {
        report(Format(L"TreeView: node %d selected", e.index));
    });
    treePtr->onLabelEditEnd.connect([report, treePtr](const SelectEvent& e) {
        if (e.index >= 0)
            report(L"TreeView: renamed to \"" + treePtr->GetNodeText(e.index) + L"\"");
    });

    root->Add(std::move(treeView));

    // ══════════════════════════════════════════════════════════════════════
    //  The TabControl
    // ══════════════════════════════════════════════════════════════════════
    //
    // Each tab owns a body widget tree. The bodies are created by the
    // TabControl itself and parented to it, so they are CLIPPED by it and
    // only the selected page is visible.
    auto tabs = std::make_unique<TabControl>();
    tabs->fixedHeight = 180;

    // -- Page 1: a plain body ----------------------------------------------
    {
        TabPage page;
        page.title = L"First";
        auto body = std::make_unique<VStack>();
        body->spacing = 6;
        body->Add(Label{ Label::Options{ .text = L"This is the first tab's body." } });
        body->Add(Button{ Button::Options{ .text = L"A button inside a tab" } });
        page.body = std::move(body);
        tabs->tabs.push_back(std::move(page));
    }
    // -- Page 2: a body with a nested GroupBox -----------------------------
    {
        TabPage page;
        page.title = L"Second";
        auto body = std::make_unique<VStack>();
        body->spacing = 6;
        auto group = std::make_unique<GroupBox>(GroupBox::Options{ .title = L"Nested group" });
        auto groupBody = std::make_unique<HStack>();
        groupBody->spacing = 8;
        groupBody->Add(Label{ Label::Options{ .text = L"Groups nest inside tabs." } });
        groupBody->Add(Button{ Button::Options{ .text = L"Click" } });
        group->body = std::move(groupBody);
        body->Add(std::move(group));
        page.body = std::move(body);
        tabs->tabs.push_back(std::move(page));
    }
    // -- Page 3: a body added at RUNTIME ------------------------------------
    //
    // InsertTab() adds a page whose body is assigned afterwards. The body
    // is created when the tab is shown, so it has to be in place before the
    // tab becomes visible.
    {
        TabPage page;
        page.title = L"Third";
        auto body = std::make_unique<VStack>();
        body->spacing = 6;
        body->Add(Label{ Label::Options{ .text = L"Third page, built the same way." } });
        page.body = std::move(body);
        tabs->tabs.push_back(std::move(page));
    }

    TabControl* tabsPtr = tabs.get();
    tabsPtr->onSelect.connect([report](const SelectEvent& e) {
        report(Format(L"TabControl: page %d selected", e.index));
    });
    root->Add(std::move(tabs));

    // ══════════════════════════════════════════════════════════════════════
    //  The RichEdit
    // ══════════════════════════════════════════════════════════════════════
    //
    // A RichEdit carries FORMATTING RUNS alongside its text: each run
  // describes a [start, end) range and the attributes to apply to it.
  // The runs are applied by the SDK in the sync pass, once the control has
  // a real size.
    const std::wstring richText =
        L"RichEdit renders formatted runs. "
        L"This part is bold. "
        L"This part is italic. "
        L"This part is underlined. "
        L"Back to plain.";

    auto rich = std::make_unique<RichEdit>(RichEdit::Options{
        .text     = richText,
        .readOnly = false,
        .runs = {
            // "This part is bold. " starts after the first sentence.
            // Every field is spelled out: a designated initializer leaves
            // the remaining members default-initialised, and the SDK is
            // built with -Wextra, which reports that as a warning.
            { .start = 24, .end = 42, .bold = true, .italic = false,
              .underline = false, .fontName = L"", .fontSize = 0 },
            { .start = 43, .end = 62, .bold = false, .italic = true,
              .underline = false, .fontName = L"", .fontSize = 0 },
            { .start = 63, .end = 85, .bold = false, .italic = false,
              .underline = true, .fontName = L"", .fontSize = 0 },
        },
    });
    rich->fixedHeight = 110;
    RichEdit* richPtr = rich.get();

    richPtr->onReady.connect([report](const ChangeEvent&) {
        report(L"RichEdit: ready (runs applied)");
    });
    richPtr->onChange.connect([report](const ChangeEvent&) {
        report(L"RichEdit: text changed");
    });

    root->Add(std::move(rich));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"03 — Views";
    window.size    = { 880, 700 };
    window.minWidth  = 520;
    window.minHeight = 420;
    window.content = std::move(root);
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
