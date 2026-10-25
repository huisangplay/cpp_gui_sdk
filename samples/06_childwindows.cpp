// ============================================================================
//  06_childwindows — nested containers, each with its own native window.
//
//  Purpose: exercise the container hierarchy. Every SDK container that owns
//  a native window hosts its children INSIDE itself, and this sample puts
//  them inside each other:
//
//    Window
//     └── VStack
//          ├── GroupBox        (a BUTTON-class window)
//          │    └── VStack     (children live in the GroupBox's window)
//          │         ├── Edit
//          │         └── GroupBox   (a GroupBox inside a GroupBox)
//          │              └── Button
//          ├── TabControl      (a SysTabControl32 window)
//          │    └── page body (children live in the TabControl's window)
//          ├── ScrollView      (no window of its own: viewport + scrollbar)
//          │    └── body       (children live in the viewport)
//          └── Grid
//
//  What to look for:
//    * a button inside a GroupBox inside a GroupBox still receives its
//      click — the click is forwarded up the parent chain
//    * the tab body is clipped by the TabControl, and only the selected
//      page is visible
//    * the ScrollView's body is clipped by its viewport and scrolls
//    * the Grid's cells line up, and a cell can span several columns
//    * adding a widget at runtime puts it in the right window, in the
//      right place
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

    auto status = std::make_unique<Statusbar>(Statusbar::Options{
        .parts = {
            { L"Ready", 320.0 },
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
    //  Part 1 — GroupBox, and a GroupBox nested inside a GroupBox
    // ══════════════════════════════════════════════════════════════════════
    auto outer = std::make_unique<GroupBox>(GroupBox::Options{
        .title = L"Outer group box",
    });

    auto outerBody = std::make_unique<VStack>();
    outerBody->spacing = 6;

    // A row of two fields.
    auto fieldRow = std::make_unique<HStack>();
    fieldRow->spacing = 8;
    fieldRow->Add(Label{ Label::Options{ .text = L"Name:" } });

    auto nameEdit = std::make_unique<Edit>(Edit::Options{
        .text        = L"inside a group box",
        .placeholder = L"still works",
    });
    Edit* nameEditPtr = nameEdit.get();
    nameEditPtr->onChange.connect([report](const ChangeEvent&) {
        report(L"Edit inside the group box changed");
    });
    fieldRow->Add(std::move(nameEdit));
    outerBody->Add(std::move(fieldRow));

    // A GroupBox INSIDE a GroupBox. The inner one is a child of the
    // outer's own native window, so it is clipped by it and it hosts its
    // own body in its own window.
    auto inner = std::make_unique<GroupBox>(GroupBox::Options{
        .title = L"Inner group box (nested)",
    });

    auto innerBody = std::make_unique<HStack>();
    innerBody->spacing = 8;
    innerBody->Add(Label{ Label::Options{ .text = L"Click me:" } });

    auto innerBtn = std::make_unique<Button>(Button::Options{
        .text = L"Deep button",
    });
    Button* innerBtnPtr = innerBtn.get();
    innerBtnPtr->onClick.connect([report](const ClickEvent&) {
        // If the click did not reach the handler, the SDK's forwarding
        // through the nested containers is broken.
        report(L"Deep button clicked (2 levels of nesting)");
    });
    innerBody->Add(std::move(innerBtn));

    inner->body = std::move(innerBody);
    outerBody->Add(std::move(inner));

    outer->body = std::move(outerBody);
    root->Add(std::move(outer));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 2 — TabControl, whose page body lives in the tab's own window
    // ══════════════════════════════════════════════════════════════════════
    auto tabs = std::make_unique<TabControl>(TabControl::Options{
        .selectedIndex = 0,
    });
    TabControl* tabsPtr = tabs.get();

    // --- Page 1: a small form --------------------------------------------
    {
        auto body = std::make_unique<VStack>();
        body->spacing = 6;
        body->Add(Label{ Label::Options{ .text = L"First tab — a form inside the tab window." } });

        auto row = std::make_unique<HStack>();
        row->spacing = 8;
        row->Add(Label{ Label::Options{ .text = L"Value:" } });

        auto edit = std::make_unique<Edit>(Edit::Options{ .text = L"42" });
        Edit* editPtr = edit.get();
        editPtr->onChange.connect([report](const ChangeEvent&) {
            report(L"Tab 1 edit changed");
        });
        row->Add(std::move(edit));

        auto btn = std::make_unique<Button>(Button::Options{ .text = L"Tab button" });
        btn->onClick.connect([report](const ClickEvent&) { report(L"Tab 1 button"); });
        row->Add(std::move(btn));

        body->Add(std::move(row));
        tabs->tabs.push_back(TabPage{ L"Form", std::move(body) });
    }

    // --- Page 2: a ScrollView inside a tab page --------------------------
    //
    // Two containers that each own a window, one inside the other. The
    // scroll view's body is clipped by its viewport, and the whole thing
    // is clipped by the tab's page.
    {
        auto body = std::make_unique<VStack>();
        body->spacing = 6;
        body->Add(Label{ Label::Options{ .text = L"Second tab — a ScrollView in a tab page." } });

        auto sv = std::make_unique<ScrollView>();
        sv->fixedHeight = 140;

        auto svBody = std::make_unique<VStack>();
        svBody->spacing = 2;
        for (int i = 1; i <= 20; ++i) {
            svBody->Add(Label{
                Label::Options{ .text = Format(L"Tab 2, scrollable row %d", i) }
            });
        }
        sv->body = std::move(svBody);
        body->Add(std::move(sv));

        tabs->tabs.push_back(TabPage{ L"Nested scroll", std::move(body) });
    }

    // --- Page 3: a tree ---------------------------------------------------
    {
        auto body = std::make_unique<VStack>();
        body->spacing = 6;

        auto tree = std::make_unique<TreeView>(TreeView::Options{
            .roots = {
                TreeNode{ L"folder", false, -1, {
                    TreeNode{ L"a.txt" },
                    TreeNode{ L"b.txt" },
                }},
                TreeNode{ L"readme.md" },
            },
        });
        TreeView* treePtr = tree.get();
        treePtr->Expand(treePtr->GetRoot());
        treePtr->onSelect.connect([report, treePtr](const SelectEvent& e) {
            report(L"Tree: " + treePtr->GetNodeText(e.index));
        });
        body->Add(std::move(tree));
        tabs->tabs.push_back(TabPage{ L"Tree", std::move(body) });
    }

    tabsPtr->onSelect.connect([report](const SelectEvent& e) {
        report(Format(L"Tab %d selected", e.index));
    });

    root->Add(std::move(tabs));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 3 — a Grid with cells of different spans
    // ══════════════════════════════════════════════════════════════════════
    auto grid = std::make_unique<Grid>(Grid::Options{
        .columns = {
            { .unit = GridUnit::Fixed, .value = 120 },
            { .unit = GridUnit::Fill,  .value = 1   },
            { .unit = GridUnit::Fixed, .value = 120 },
        },
        .rows = {
            { .unit = GridUnit::Auto },
            { .unit = GridUnit::Auto },
        },
        .spacingX   = 6,
        .spacingY   = 6,
    });

    grid->AddCell(Label{ Label::Options{ .text = L"Left" } },     0, 0);
    grid->AddCell(Label{ Label::Options{ .text = L"Middle" } },   1, 0);
    grid->AddCell(Label{ Label::Options{ .text = L"Right" } },    2, 0);

    // The second row's middle cell spans TWO columns.
    grid->AddCell(Label{ Label::Options{ .text = L"Spans two columns" } }, 1, 1, /*colSpan=*/2);
    grid->AddCell(Button{ Button::Options{ .text = L"Bottom-left" } },     0, 1);

    root->Add(std::move(grid));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 4 — adding a widget at runtime
    // ══════════════════════════════════════════════════════════════════════
    //
    // A widget added to a container that is already on screen never went
    // through the creation pass, so the SDK has to create its native
    // window on the spot — parented to the right window, and then run a
    // layout pass so it is measured, arranged and positioned.
    auto runtimeBox = std::make_unique<GroupBox>(GroupBox::Options{
        .title = L"Group box that gains a child at runtime",
    });
    auto runtimeBody = std::make_unique<VStack>();
    runtimeBody->spacing = 6;
    runtimeBody->Add(Label{ Label::Options{ .text = L"(this box is empty for now)" } });
    runtimeBox->body = std::move(runtimeBody);
    GroupBox* runtimeBoxPtr = runtimeBox.get();
    root->Add(std::move(runtimeBox));

    auto addBtn = std::make_unique<Button>(Button::Options{
        .text = L"Add a button to the group box above",
    });
    addBtn->onClick.connect([runtimeBoxPtr, report](const ClickEvent&) {
        // The new button is created inside the GroupBox's OWN window and
        // laid out immediately — it appears at once, inside the frame.
        auto* b = new Button(Button::Options{ .text = L"Runtime button" });
        b->onClick.connect([report](const ClickEvent&) {
            report(L"Runtime button clicked");
        });
        runtimeBoxPtr->body->Add(std::unique_ptr<Widget>(b));
        report(L"Added a button at runtime");
    });
    root->Add(std::move(addBtn));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"06 — Child Windows";
    window.size    = { 960, 760 };
    window.content = std::move(root);
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
