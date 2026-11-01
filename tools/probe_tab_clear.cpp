// Bug-hunt probe #7: the tab control's "no selection" state survives a
// rebuild.
//
// DESIGN.md §3.6 says `SetSelectedIndex(-1)` CLEARS the selection:
// no tab is selected and no body is shown. That is a real state, not
// an error — an application uses it to hide the tab strip's contents
// until there is something to show.
//
// But the strip-rebuild path in `TabControl_::OnSync` does:
//
//     if (selectedIndex >= (int)tabs.size()) selectedIndex = (int)tabs.size() - 1;
//     if (selectedIndex < 0) selectedIndex = 0;
//
// The second line forces -1 back to 0 — so a tab control that was
// deliberately cleared springs back to the first tab the moment its
// titles change (a rebuild is triggered by a title change, and by
// several other model changes).
//
// The questions:
//
//   AC. A cleared tab control stays cleared across a title change.
//   AD. A cleared tab control stays cleared when a tab is added.
//   AE. A cleared tab control shows NO body.
//   AF. An ordinary selection is not disturbed by a rebuild.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-72s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
}

// Count the visible child windows of the tab control — the bodies are
// its children, the strip is not.
int VisibleBodyCount(HWND tabHwnd) {
    int n = 0;
    for (HWND ch = GetWindow(tabHwnd, GW_CHILD); ch;
         ch = GetWindow(ch, GW_HWNDNEXT)) {
        if (IsWindowVisible(ch)) ++n;
    }
    return n;
}
} // namespace

int main() {
    Application app;

    std::printf("=== AC. a cleared tab control stays cleared across a title change ===\n");
    {
        Window window;
        window.title = L"tabs";
        window.size = { 500, 400 };
        auto root = std::make_unique<VStack>();

        TabControl_* tc = new TabControl_(TabControl_::Options{});
        tc->tabs.push_back(TabPage{ .title = L"one" });
        tc->tabs.push_back(TabPage{ .title = L"two" });
        root->Add(std::unique_ptr<TabControl_>(tc));
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        // The application clears the selection.
        tc->SetSelectedIndex(-1);
        Pump(200);
        check(tc->selectedIndex == -1, "the selection starts cleared");

        // The model changes and forces a strip rebuild.
        tc->tabs[0].title = L"ONE";
        app.relayout(tc);
        Pump(300);

        std::printf("  selectedIndex=%d\n", tc->selectedIndex);
        check(tc->selectedIndex == -1,
              "the selection is still cleared after the rebuild");
    }

    std::printf("\n=== AD. a cleared tab control stays cleared when a tab is added ===\n");
    {
        Window window;
        window.title = L"tabs2";
        window.size = { 500, 400 };
        auto root = std::make_unique<VStack>();

        TabControl_* tc = new TabControl_(TabControl_::Options{});
        tc->tabs.push_back(TabPage{ .title = L"one" });
        root->Add(std::unique_ptr<TabControl_>(tc));
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        tc->SetSelectedIndex(-1);
        Pump(200);
        check(tc->selectedIndex == -1, "the selection starts cleared");

        tc->tabs.push_back(TabPage{ .title = L"two" });
        app.relayout(tc);
        Pump(300);

        std::printf("  selectedIndex=%d\n", tc->selectedIndex);
        check(tc->selectedIndex == -1,
              "the selection is still cleared after adding a tab");
    }

    std::printf("\n=== AE. a cleared tab control shows no body ===\n");
    {
        Window window;
        window.title = L"tabs3";
        window.size = { 500, 400 };
        auto root = std::make_unique<VStack>();

        TabControl_* tc = new TabControl_(TabControl_::Options{});
        tc->tabs.push_back(TabPage{ .title = L"one" });
        tc->tabs[0].body = std::make_unique<VStack>();
        tc->tabs[0].body->Add(std::make_unique<Label>(Label::Options{ .text = L"body one" }));
        tc->tabs.push_back(TabPage{ .title = L"two" });
        tc->tabs[1].body = std::make_unique<VStack>();
        tc->tabs[1].body->Add(std::make_unique<Label>(Label::Options{ .text = L"body two" }));
        root->Add(std::unique_ptr<TabControl_>(tc));
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        // Select the second tab — one body is visible.
        tc->SetSelectedIndex(1);
        Pump(200);
        const int withSel = VisibleBodyCount(tc->hwnd);
        std::printf("  visible bodies with a selection: %d\n", withSel);

        // Clear it — no body should be visible.
        tc->SetSelectedIndex(-1);
        Pump(200);
        const int cleared = VisibleBodyCount(tc->hwnd);
        std::printf("  visible bodies when cleared: %d\n", cleared);
        check(cleared == 0, "a cleared tab control shows no body");
        check(withSel >= 1, "a selected tab control shows a body");
    }

    std::printf("\n=== AF. an ordinary selection survives a rebuild ===\n");
    {
        Window window;
        window.title = L"tabs4";
        window.size = { 500, 400 };
        auto root = std::make_unique<VStack>();

        TabControl_* tc = new TabControl_(TabControl_::Options{});
        tc->tabs.push_back(TabPage{ .title = L"one" });
        tc->tabs.push_back(TabPage{ .title = L"two" });
        root->Add(std::unique_ptr<TabControl_>(tc));
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        tc->SetSelectedIndex(1);
        Pump(200);
        check(tc->selectedIndex == 1, "the selection is on the second tab");

        tc->tabs[0].title = L"ONE";
        app.relayout(tc);
        Pump(300);
        std::printf("  selectedIndex=%d\n", tc->selectedIndex);
        check(tc->selectedIndex == 1, "the selection survived the rebuild");
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
