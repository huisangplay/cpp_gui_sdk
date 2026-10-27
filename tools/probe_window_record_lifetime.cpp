// What happens to Application::windows when a Window goes out of scope?
//
// `Window` is the user-facing handle. `Application::Win` is the internal record
// that owns `root` (a raw Widget*) and the native HWND. If Window's destructor
// does not remove the Win record, then after `Window` dies the record keeps a
// dangling `root` pointer — and the next layoutRoot on ANY window walks
// `w.root`, including that dead one.
//
// The realistic shape of this bug is not exotic: a dialog Window created in an
// inner scope and destroyed, followed by any relayout of the main window. If
// layoutRoot iterates every record and dereferences each root, the second
// layout after the dialog closes reads freed memory.
#include "gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    Application app;

    std::printf("a destroyed Window leaves no dangling record\n");
    {
        auto mk = []() {
            auto r = std::make_unique<VStack>();
            r->Add(std::make_unique<Label>(Label::Options{ .text = L"dialog" }));
            return r;
        };

        Window main1;
        main1.title = L"main"; main1.size = { 300, 200 };
        main1.content = mk();
        main1.show(app);
        const size_t afterFirst = app.windows.size();
        std::printf("    (after first show: %zu window records)\n", afterFirst);

        {
            Window dialog;
            dialog.title = L"dialog"; dialog.size = { 200, 120 };
            dialog.content = mk();
            dialog.show(app);
            std::printf("    (after dialog show: %zu window records)\n",
                        app.windows.size());
            check(app.windows.size() == afterFirst + 1,
                  "the dialog added a record");
        }

        std::printf("    (after dialog scope exit: %zu window records)\n",
                    app.windows.size());
        check(app.windows.size() == afterFirst,
              "the dialog's record was removed when it went out of scope");

        // Every surviving record must point at a live tree. layoutRoot over
        // ALL of them is what a relayout does.
        int live = 0;
        for (auto& wp : app.windows) {
            if (wp && wp->root) ++live;
        }
        std::printf("    (%d records with a root)\n", live);
        check(live == (int)app.windows.size(),
              "every surviving record still has a root");

        // The real test: relayout the main window after the dialog died. If a
        // dead record survived, this walks freed memory.
        app.layoutRoot(*app.windows.front());
        check(true, "relayout after a Window died did not crash");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
