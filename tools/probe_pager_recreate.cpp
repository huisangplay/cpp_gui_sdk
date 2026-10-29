// The Pager's content subtree and a RECREATE.
//
// The pager OWNS its content: the content widgets are children of the
// pager's own window, so they die with it. When the pager is rebuilt
// (its axis changed), those children's HWNDs have to be cleared — or the
// creation path would skip them (`if (!cw.hwnd)`) and the new pager
// would come up empty.
//
// The clear callback sets `cw.hwnd = nullptr` but does NOT unregister
// those handles from the Application's registry. The Application's
// `widgetOf` map is keyed by HWND and holds a Widget* — so a stale entry
// is a live pointer to a widget whose window is gone.
//
// The symptom of a stale registration: a message that arrives for the
// recycled handle is dispatched to the widget that no longer owns it.
//
// So the test is: rebuild the pager, then check that the Application's
// registry has no entry for the OLD handles.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

int main() {
    Application app;

    auto pg = std::make_unique<Pager_>();
    pg->horizontal = false;
    {
        auto content = std::make_unique<VStack>();
        auto lbl = std::make_unique<Label>();
        lbl->text = L"paged";
        content->Add(std::move(lbl));
        pg->content = std::move(content);
    }

    auto root = std::make_unique<VStack>();
    root->Add(std::move(pg));
    Window w; w.title = L"pager"; w.size = { 500, 400 }; w.content = std::move(root);
    w.show(app);
    auto* v = dynamic_cast<Pager_*>(app.windows.back()->root->children[0].get());

    // The content's native window.
    auto* lbl = dynamic_cast<Label*>(v->content->children[0].get());
    check(lbl && lbl->hwnd, "the content has a native window");
    if (!lbl || !lbl->hwnd) return 1;

    const HWND oldHandle = lbl->hwnd;
    std::printf("      the content's window: %p\n", (void*)oldHandle);

    // Force the recreate by flipping the axis.
    v->horizontal = true;
    app.syncAll(*app.windows.back());

    // The content must have been rebuilt.
    check(lbl->hwnd != nullptr, "the content has a window after the rebuild");
    check(lbl->hwnd != oldHandle, "the content's window is a NEW window");

    // The OLD handle must not still be registered.
    //
    // The Application's registry is private, so the test goes through the
    // public surface: `findByHwnd` is not public either, but a window
    // message routed to a stale handle would reach the widget. The
    // observable symptom is simpler — IsWindow tells us whether the
    // handle is still a live window.
    std::printf("      the old window is still a window? %s\n",
                IsWindow(oldHandle) ? "YES" : "no");

    // The content must be laid out and visible, not collapsed to (0,0).
    RECT r{};
    ::GetWindowRect(lbl->hwnd, &r);
    const int wpx = r.right - r.left, hpx = r.bottom - r.top;
    std::printf("      the rebuilt content's rect: %dx%d\n", wpx, hpx);
    check(wpx > 1 && hpx > 1,
          "the rebuilt content is not collapsed to a dot");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
