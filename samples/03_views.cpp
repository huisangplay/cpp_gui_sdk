// ============================================================================
//  03_views — ListView, TreeView, TabControl, RichEdit, Toolbar, ScrollView.
//
//  Purpose: exercise the composite views and the container mechanics.
//
//  What to look for:
//    * the ListView columns lay out sensibly — a fixed column, a right
//      aligned numeric column, and a flexible column that absorbs the
//      leftover width (resize the window and watch it grow)
//    * the TreeView expands, its checkboxes toggle, and selecting a node
//      reports it in the status bar
//    * the TabControl swaps its body per tab, and only the active body is
//      visible
//    * the RichEdit renders mixed bold/italic runs
//    * the ScrollView scrolls its long body without clipping the content
//    * the Toolbar buttons work and the status bar shows the last action
// ============================================================================

#include "gui.hpp"

#include <cstdarg>
#include <cstdio>
#include <string>

namespace {

std::wstring Format(const wchar_t* fmt, ...) {
    wchar_t buf[512]{};
    va_list args;
    va_start(args, fmt);
    vswprintf(buf, 512, fmt, args);
    va_end(args);
    return buf;
}

// Offset of `needle` inside `haystack`, or -1. Used to place the RichEdit
// character runs on the right text without hard-coded indices.
int OffsetOf(const std::wstring& haystack, const std::wstring& needle) {
    size_t p = haystack.find(needle);
    return p == std::wstring::npos ? -1 : (int)p;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    using namespace gui;

    Application app{ ApplicationOptions{ .density = Density::Comfortable } };

    // ── Toolbar (an "extra": pinned to the top of the window) ─────────────
    // The toolbar's stock icons come from the comctl32 standard bitmaps
    // (STD_*), so only the icons the SDK can map are usable here.
    auto toolbar = std::make_unique<Toolbar>(Toolbar::Options{
        .buttons = {
            { .icon = StockIcon::Info,    .text = L"Open",  .onClick = {} },
            { .icon = StockIcon::Warning, .text = L"Save",  .onClick = {} },
            { .icon = StockIcon::Print,   .text = L"Print", .onClick = {} },
        },
        .textRightOfIcon = true,
    });
    Toolbar* toolbarPtr = toolbar.get();

    // ── Status bar (an "overlay": pinned to the bottom) ───────────────────
    auto status = std::make_unique<Statusbar>(Statusbar::Options{
        .parts = {
            { L"Ready", 200.0 },
            { L"",      -1.0  },
        },
    });
    Statusbar* statusPtr = status.get();

    // ---- Toolbar wiring ----------------------------------------------------
    toolbarPtr->buttons[0].onClick.connect([statusPtr](const ClickEvent&) {
        statusPtr->SetPartText(0, L"Toolbar: Open");
    });
    toolbarPtr->buttons[1].onClick.connect([statusPtr](const ClickEvent&) {
        statusPtr->SetPartText(0, L"Toolbar: Save");
    });
    toolbarPtr->buttons[2].onClick.connect([statusPtr](const ClickEvent&) {
        statusPtr->SetPartText(0, L"Toolbar: Print");
    });

    // ── Root layout ───────────────────────────────────────────────────────
    auto root = std::make_unique<VStack>();
    root->spacing     = 8;
    root->paddingLeft = root->paddingRight = 4;
    root->paddingTop  = root->paddingBottom = 4;

    // ---- Tabs -------------------------------------------------------------
    auto tabs = std::make_unique<TabControl>();

    // --- Tab 1: ListView ---------------------------------------------------
    {
        auto body = std::make_unique<VStack>();
        body->spacing = 6;

        auto list = std::make_unique<ListView>(ListView::Options{
            .columns = {
                // A fixed-width column.
                { L"Item",    160, Align::Left  },
                // A narrow, right-aligned numeric column.
                { L"Qty",      60, Align::Right },
                // A flexible column: it takes a share of the leftover width
                // (weight 1.0) and never shrinks below minWidth.
                { L"Comment", 120, Align::Left, /*weight=*/1.0, /*minWidth=*/100 },
            },
            .items = {
                { { L"Widget",  L"12",  L"first row"  } },
                { { L"Gadget",  L"7",   L"second row" } },
                { { L"Doohick", L"99",  L"third row"  } },
                { { L"Thingam", L"3",   L"fourth row" } },
            },
            .checkboxes   = true,
            .selectedIndex = 0,
        });
        // Let the list take the leftover vertical space in the tab body.
        list->setFlexGrowY(1.0);
        ListView* listPtr = list.get();

        listPtr->onItemSelect.connect([statusPtr](const SelectEvent& e) {
            statusPtr->SetPartText(0, Format(L"ListView row %d selected", e.index));
        });

        body->Add(std::move(list));

        auto row = std::make_unique<HStack>();
        row->spacing = 6;
        auto add = std::make_unique<Button>(Button::Options{ .text = L"Add row" });
        add->onClick.connect([listPtr, statusPtr](const ClickEvent&) {
            listPtr->AddRow(ListViewRow{ { L"New", L"1", L"added at runtime" } });
            statusPtr->SetPartText(0, L"Added a row");
        });
        auto remove = std::make_unique<Button>(Button::Options{ .text = L"Remove row" });
        remove->onClick.connect([listPtr, statusPtr](const ClickEvent&) {
            int n = listPtr->GetItemCount();
            if (n > 0) listPtr->RemoveRow(n - 1);
            statusPtr->SetPartText(0, L"Removed a row");
        });
        row->Add(std::move(add));
        row->Add(std::move(remove));
        body->Add(std::move(row));

        tabs->tabs.push_back(TabPage{ L"ListView", std::move(body) });
    }

    // --- Tab 2: TreeView ---------------------------------------------------
    {
        auto body = std::make_unique<VStack>();
        body->spacing = 6;

        // The model is the source of truth: `children` is what makes a node
        // a PARENT, and the SDK mirrors that into the native tree (so the
        // expand/collapse arrows appear and the children are indented
        // under their parent).
        auto tree = std::make_unique<TreeView>(TreeView::Options{
            .roots = {
                TreeNode{ L"Documents", false, -1, {
                    TreeNode{ L"report.docx"  },
                    TreeNode{ L"budget.xlsx"  },
                    TreeNode{ L"2026", false, -1, {
                        TreeNode{ L"forecast.xlsx" },
                        TreeNode{ L"summary.docx"  },
                    }},
                }},
                TreeNode{ L"Pictures", false, -1, {
                    TreeNode{ L"holiday.png" },
                    TreeNode{ L"avatar.png"  },
                }},
                TreeNode{ L"Archive" },
            },
            .checkboxes = true,
        });
        tree->setFlexGrowY(1.0);
        TreeView* treePtr = tree.get();

        // Expand the roots so the hierarchy is visible right away. Without
        // this the tree shows three closed folders, and the user has to
        // guess that there is anything under them.
        treePtr->Expand(treePtr->GetRoot());

        // AddNode inserts into the model AND the widget in one step, so the
        // two can never drift apart. Passing a parent HTREEITEM nests the
        // new node under it.
        HTREEITEM pictures = treePtr->GetNextSiblingNode(treePtr->GetRoot());
        treePtr->AddNode(TreeNode{ L"new-note.txt" }, pictures);

        treePtr->onSelect.connect([statusPtr](const SelectEvent& e) {
            statusPtr->SetPartText(0, Format(L"TreeView selection index = %d", e.index));
        });

        body->Add(std::move(tree));

        auto row = std::make_unique<HStack>();
        row->spacing = 6;
        auto expand = std::make_unique<Button>(Button::Options{ .text = L"Expand all" });
        expand->onClick.connect([treePtr](const ClickEvent&) {
            for (HTREEITEM h = treePtr->GetRoot(); h; h = treePtr->GetNextSiblingNode(h))
                treePtr->Expand(h);
        });
        auto collapse = std::make_unique<Button>(Button::Options{ .text = L"Collapse all" });
        collapse->onClick.connect([treePtr](const ClickEvent&) {
            for (HTREEITEM h = treePtr->GetRoot(); h; h = treePtr->GetNextSiblingNode(h))
                treePtr->Collapse(h);
        });
        row->Add(std::move(expand));
        row->Add(std::move(collapse));
        body->Add(std::move(row));

        tabs->tabs.push_back(TabPage{ L"TreeView", std::move(body) });
    }

    // --- Tab 3: RichEdit + ScrollView -------------------------------------
    {
        auto body = std::make_unique<VStack>();
        body->spacing = 6;

        // The sample text, and the runs that format it. The run offsets are
        // derived from the text itself so they cannot drift.
        const std::wstring sample =
            L"Rich text sample.\n"
            L"This line is bold.\n"
            L"This line is italic.\n"
            L"This line is bold and italic.\n";

        auto edit = std::make_unique<RichEdit>(RichEdit::Options{
            .text = sample,
        });
        edit->setFlexGrowY(1.0);

        const int b = OffsetOf(sample, L"This line is bold.");
        const int i = OffsetOf(sample, L"This line is italic.");
        const int bi = OffsetOf(sample, L"This line is bold and italic.");

        RichEdit::CharRun runBold{};
        runBold.start = b;
        runBold.end   = b + (int)std::wstring(L"This line is bold.").size();
        runBold.bold  = true;

        RichEdit::CharRun runItalic{};
        runItalic.start = i;
        runItalic.end   = i + (int)std::wstring(L"This line is italic.").size();
        runItalic.italic = true;

        RichEdit::CharRun runBoth{};
        runBoth.start = bi;
        runBoth.end   = bi + (int)std::wstring(L"This line is bold and italic.").size();
        runBoth.bold    = true;
        runBoth.italic  = true;

        edit->runs = { runBold, runItalic, runBoth };
        body->Add(std::move(edit));

        // A ScrollView hosting a tall body — the content should scroll and
        // the scrollbar should only appear when it is needed.
        auto scroll = std::make_unique<ScrollView>();
        scroll->fixedHeight = 160;

        auto scrollBody = std::make_unique<VStack>();
        scrollBody->spacing = 4;
        for (int n = 1; n <= 20; ++n) {
            scrollBody->Add(Label{
                Label::Options{ .text = Format(L"Scrollable line %d", n) }
            });
        }
        scroll->body = std::move(scrollBody);
        body->Add(std::move(scroll));

        tabs->tabs.push_back(TabPage{ L"Rich text", std::move(body) });
    }

    root->Add(std::move(tabs));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"03 — Views";
    window.size    = { 960, 640 };
    window.content = std::move(root);
    window.extras.push_back(std::move(toolbar));
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
