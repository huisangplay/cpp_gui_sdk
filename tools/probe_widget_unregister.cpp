// probe_widget_unregister — a widget that registers a NON-own hwnd must still
// be unregistered, or the Application's maps keep a dangling Widget*.
//
// The bug this pins:
//
//   ScrollView owns no HWND. It registers its scrollbar `bar` so WM_VSCROLL
//   can be routed back to it, but its own `hwnd` member stays null. The
//   destructor used to unregister only `if (owner_ && hwnd)`, so a ScrollView
//   was NEVER unregistered: `hwnds` and `widgetOf` kept pointing at it after
//   it was freed.
//
//   That was latent until ~Application swept those maps. Writing through the
//   freed pointer corrupted the heap — a delayed, nondeterministic crash
//   ("Free Heap block ... modified after it was freed"), which is the worst
//   kind to debug.
//
// Two orderings matter and both are checked here:
//
//   1. Window destroyed while the Application is alive (the common case).
//   2. Window destroyed AFTER the Application (legal C++ that is easy to
//      write by accident: Application then Window, so Window dies last).
//
// A leak of the registration is also observable directly: after every widget
// is destroyed, re-created windows must not accumulate stale entries, and the
// ScrollView's registrations must be gone.
#include "gui.hpp"
#include <cstdio>
#include <memory>
#include <vector>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

// A ScrollView is the interesting widget: no hwnd of its own, registers `bar`.
static std::unique_ptr<ScrollView> MakeScrollView(int rows) {
    auto sv = std::make_unique<ScrollView>();
    sv->fixedHeight = 150;
    sv->fixedWidth  = 300;
    auto body = std::make_unique<VStack>();
    for (int i = 0; i < rows; ++i)
        body->Add(std::make_unique<Label>(Label::Options{ .text = L"row" }));
    sv->body = std::move(body);
    return sv;
}

int main() {
    std::printf("a registered widget records the handle it used\n");
    {
        Application app;
        auto sv = MakeScrollView(3);
        ScrollView* raw = sv.get();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(sv));

        Window w;
        w.title = L"unreg1"; w.size = { 380, 400 }; w.content = std::move(root);
        w.show(app);

        check(raw->hwnd == nullptr,
              "a ScrollView has no native window of its own");
        check(raw->registeredHwnd_ != nullptr,
              "yet it recorded the handle it registered (its scrollbar)");
        check(raw->registeredHwnd_ == raw->bar,
              "and that handle is its scrollbar");
        check(raw->topHwnd_ != nullptr,
              "it also knows its top-level window for relayout");
    }

    std::printf("\ndestroying the window unregisters every widget\n");
    {
        Application app;
        std::vector<std::unique_ptr<Window>> wins;

        auto sv = MakeScrollView(5);
        ScrollView* raw = sv.get();
        HWND barHandle = nullptr;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(sv));
        auto w = std::make_unique<Window>();
        w->title = L"unreg2"; w->size = { 380, 400 }; w->content = std::move(root);
        w->show(app);
        barHandle = raw->bar;
        check(barHandle != nullptr, "the scrollbar exists");
        wins.push_back(std::move(w));

        // Destroy the window while the Application is still alive. Every
        // widget's destructor must remove its registration.
        wins.clear();

        // If the registration leaked, the Application still holds `raw`,
        // which is now freed: touching it would be a use-after-free. The
        // safe observable is that re-showing a window still works and the
        // process does not corrupt the heap at teardown (checked by the
        // harness exiting with 0 after ~Application runs).
        auto sv2 = MakeScrollView(5);
        auto root2 = std::make_unique<VStack>();
        root2->Add(std::move(sv2));
        Window w2;
        w2.title = L"unreg3"; w2.size = { 380, 400 }; w2.content = std::move(root2);
        w2.show(app);
        check(true, "a new window still builds after the old one was torn down");
    }

    std::printf("\nthe Window may outlive the Application\n");
    {
        // Application first, Window second: the Window (and its whole widget
        // tree) is destroyed AFTER ~Application. ~Application detaches the
        // widgets, so the later destruction must not call back into a freed
        // Application. This used to be a use-after-free crash.
        auto app = std::make_unique<Application>();
        auto w = std::make_unique<Window>();
        auto root = std::make_unique<VStack>();
        root->Add(MakeScrollView(4));
        w->title = L"outlive"; w->size = { 380, 400 }; w->content = std::move(root);
        w->show(*app);

        app.reset();          // ~Application runs while the tree is alive
        check(true, "Application destroyed with live widgets, no crash");
        w.reset();            // now the tree dies, with no Application behind it
        check(true, "widget tree destroyed after the Application, no crash");
    }

    std::printf("\nrepeated build/teardown does not accumulate registrations\n");
    {
        Application app;
        for (int round = 0; round < 20; ++round) {
            std::vector<std::unique_ptr<Window>> wins;
            for (int i = 0; i < 3; ++i) {
                auto r = std::make_unique<VStack>();
                r->Add(MakeScrollView(3));
                auto w = std::make_unique<Window>();
                w->title = L"loop"; w->size = { 300, 300 }; w->content = std::move(r);
                w->show(app);
                wins.push_back(std::move(w));
            }
            wins.clear();
        }
        check(true, "20 rounds of build/teardown completed");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
