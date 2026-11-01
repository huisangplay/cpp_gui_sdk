// probe_tab_selection_model — a tab control's BOUND selection has to
// follow the widget when the tab list changes.
//
// The bugs this guards against:
//
//   1. `TabControl_::RemoveTab` renumbers the later tabs, so the
//      selection index moves (from 2 to 1, say). The widget's
//      `selectedIndex` moved with it, but the bound model kept the OLD
//      index — so the model named a DIFFERENT tab than the widget
//      showed, and the next sync pass pushed the stale index back.
//
//        model=2  selectedIndex=2
//        remove tab 0
//        model=2  selectedIndex=1     <- before the fix
//
//   2. `TabControl_::InsertTab` moved the widget's selection to the new
//      tab, even when the bound model said "no tab is selected" (-1).
//      The model stayed at -1, so the widget and the model disagreed.
//
//        model=-1  selectedIndex=-1
//        insert a tab
//        model=-1  selectedIndex=1     <- before the fix
//
//   3. `TabControl_::ApplyPendingSelection` ignored a model of -1, so a
//      cleared model could never clear the widget.
//
// The checks below are on the MODEL and on the WIDGET together — a
// model-only check would pass even when the widget disagreed, and a
// widget-only check would pass even when the model drifted.
#include "gui.hpp"
#include <cstdio>
#include <memory>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    Application app;

    // ---------------------------------------------------------------
    std::printf("Removing a tab shifts the bound selection\n");
    {
        Observable<int> model(2);
        Window w; w.title = L"tab-remove"; w.size = { 400, 300 };
        auto root = std::make_unique<VStack>();
        auto* tc = new TabControl_(TabControl_::Options{});
        tc->tabs.push_back(TabPage{ .title = L"one" });
        tc->tabs.push_back(TabPage{ .title = L"two" });
        tc->tabs.push_back(TabPage{ .title = L"three" });
        root->Add(std::unique_ptr<TabControl_>(tc));
        w.content = std::move(root);
        w.show(app);

        tc->bind(&model);
        check(model.get() == 2 && tc->selectedIndex == 2,
              "the binding takes the model's current value");

        // Removing the FIRST tab shifts the selected tab (2) down to 1.
        tc->RemoveTab(0);
        std::printf("    (model=%d, selectedIndex=%d)\n", model.get(), tc->selectedIndex);
        check(tc->selectedIndex == 1, "the widget's selection moved down one slot");
        check(model.get() == 1, "the bound model followed the shift");

        // Removing the SELECTED tab hands over to the neighbour.
        tc->RemoveTab(1);
        std::printf("    (model=%d, selectedIndex=%d)\n", model.get(), tc->selectedIndex);
        check(tc->selectedIndex == 0, "the neighbour took over the selection");
        check(model.get() == 0, "the bound model followed the handover");
    }

    // ---------------------------------------------------------------
    std::printf("\nInserting a tab does not steal a cleared selection\n");
    {
        Observable<int> model(-1);
        Window w; w.title = L"tab-insert"; w.size = { 400, 300 };
        auto root = std::make_unique<VStack>();
        auto* tc = new TabControl_(TabControl_::Options{});
        tc->tabs.push_back(TabPage{ .title = L"one" });
        root->Add(std::unique_ptr<TabControl_>(tc));
        w.content = std::move(root);
        w.show(app);

        tc->bind(&model);
        tc->SetSelectedIndex(-1);
        check(model.get() == -1 && tc->selectedIndex == -1,
              "the selection starts cleared");

        tc->InsertTab(1, L"two");
        std::printf("    (model=%d, selectedIndex=%d)\n", model.get(), tc->selectedIndex);
        check(tc->selectedIndex == -1, "the widget is still cleared");
        check(model.get() == -1, "the model is still cleared");
    }

    // ---------------------------------------------------------------
    std::printf("\nA cleared model clears the widget\n");
    {
        Observable<int> model(0);
        Window w; w.title = L"tab-clear-model"; w.size = { 400, 300 };
        auto root = std::make_unique<VStack>();
        auto* tc = new TabControl_(TabControl_::Options{});
        tc->tabs.push_back(TabPage{ .title = L"one" });
        tc->tabs.push_back(TabPage{ .title = L"two" });
        root->Add(std::unique_ptr<TabControl_>(tc));
        w.content = std::move(root);
        w.show(app);

        tc->bind(&model);
        check(tc->selectedIndex == 0, "the widget starts on the first tab");

        // The model says "no tab is selected".
        model.set(-1);
        app.syncAll(*app.windows.back());
        std::printf("    (model=%d, selectedIndex=%d)\n", model.get(), tc->selectedIndex);
        check(tc->selectedIndex == -1, "the widget followed the cleared model");
    }

    // ---------------------------------------------------------------
    std::printf("\nAn out-of-range model index does not move the widget\n");
    {
        Observable<int> model(0);
        Window w; w.title = L"tab-pending"; w.size = { 400, 300 };
        auto root = std::make_unique<VStack>();
        auto* tc = new TabControl_(TabControl_::Options{});
        tc->tabs.push_back(TabPage{ .title = L"one" });
        root->Add(std::unique_ptr<TabControl_>(tc));
        w.content = std::move(root);
        w.show(app);

        tc->bind(&model);
        // The model names a tab that does not exist yet — the selection
        // has to be DEFERRED, not dropped.
        model.set(2);
        app.syncAll(*app.windows.back());
        check(tc->selectedIndex == 0,
              "an out-of-range model index leaves the widget alone");

        // The tab arrives — now the deferred selection applies.
        tc->InsertTab(1, L"two");
        tc->InsertTab(2, L"three");
        std::printf("    (model=%d, selectedIndex=%d)\n", model.get(), tc->selectedIndex);
        check(tc->selectedIndex == 2, "the deferred selection applied");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
