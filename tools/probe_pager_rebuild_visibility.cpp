// Does a rebuilt widget keep its own visibility state?
//
// The SDK recreates a control's native window when the STYLE has to
// change — the Sys* family (SysDateTimePick32, SysMonthCal32, the
// pager) re-asserts its own style on WM_STYLECHANGED, so a runtime
// style rewrite is silently undone and the control has to be created
// again.
//
// The rebuild path resets the caches that describe the OLD native
// window: the position cache (a new window sits at (0,0)) and the
// own-visibility cache (a new window starts VISIBLE).
//
// The PAGER is the interesting case, because its content is a SEPARATE
// subtree of widgets that are parented to the pager's own window. When
// the pager is rebuilt, that whole subtree's native windows die with it
// and are recreated — so THEIR caches have to be reset too.
//
// The question this probe answers: after a rebuild, is a content widget
// that the application HIDDEN still hidden?
//
// If the rebuild forgets to reset the visibility cache of the content
// subtree, the recreated window comes back VISIBLE — the hidden widget
// reappears.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

static bool Shown(HWND h) {
    if (!h) return false;
    return (::GetWindowLongW(h, GWL_STYLE) & WS_VISIBLE) != 0;
}

int main() {
    Application app;

    // ── the pager's content keeps its visibility across a rebuild ───────
    {
        auto pg = std::make_unique<Pager>();
        pg->horizontal = false;
        pg->fixedWidth = 200;
        pg->fixedHeight = 100;

        auto inner = std::make_unique<Label>();
        inner->text = L"hidden content";
        inner->visible = false;          // the application hides it
        Label* innerPtr = inner.get();

        pg->content = std::make_unique<VStack>();
        pg->content->Add(std::move(inner));

        Pager* pgPtr = pg.get();

        auto root = std::make_unique<VStack>();
        root->Add(std::move(pg));

        Window w;
        w.title = L"pager_rebuild";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());

        std::printf("the pager's content keeps its visibility across a rebuild\n");
        check(!Shown(innerPtr->hwnd),
              "the hidden content starts out hidden");

        // Flip the pager's orientation. That changes WS_PGS_HORZ, which
        // the pager control re-asserts on WM_STYLECHANGED — so the SDK
        // has to rebuild it.
        pgPtr->horizontal = true;
        app.syncAll(*app.windows.front());

        // The pager's window must be a NEW one.
        check(pgPtr->hwnd != nullptr, "the pager still has a window");
        check(!Shown(innerPtr->hwnd),
              "the hidden content is STILL hidden after the rebuild");
    }

    // ── the same for a widget that is VISIBLE ───────────────────────────
    {
        auto pg = std::make_unique<Pager>();
        pg->horizontal = false;
        pg->fixedWidth = 200;
        pg->fixedHeight = 100;

        auto inner = std::make_unique<Label>();
        inner->text = L"visible content";
        Label* innerPtr = inner.get();

        pg->content = std::make_unique<VStack>();
        pg->content->Add(std::move(inner));

        Pager* pgPtr = pg.get();

        auto root = std::make_unique<VStack>();
        root->Add(std::move(pg));

        Window w;
        w.title = L"pager_rebuild_visible";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());

        std::printf("the visible content survives a rebuild\n");
        check(Shown(innerPtr->hwnd), "the visible content starts out visible");

        pgPtr->horizontal = true;
        app.syncAll(*app.windows.front());

        check(Shown(innerPtr->hwnd),
              "the visible content is still visible after the rebuild");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
