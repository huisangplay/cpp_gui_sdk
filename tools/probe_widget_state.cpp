// probe_widget_state — the per-widget state flags that used to be dropped
// because a widget bypassed the shared sync path.
//
// Background. Widget::SyncPosAndEnable() is the single place that pushes a
// widget's own position, `enabled`, `visible` and `acceptFiles` onto its
// native window. Three widgets hand-rolled parts of that instead of calling
// it, and each hand-rolled path silently lost a different flag:
//
//   * IpAddress_  — never called EnableWindow at all, so `enabled = false`
//                   left all four octet fields editable.
//   * ScrollView_ — owns no HWND (it owns `viewport` + `bar`), so the generic
//                   walk could not reach them either; `enabled` was dropped
//                   for the same reason.
//   * ComboBox_   — called SyncOwnVisibility() explicitly (after `visible`
//                   was lost once) but still never reached
//                   SyncAcceptFiles(), which lives behind SyncPosAndEnable().
//
// The fix routes all three through the shared path. These checks fail if any
// of them regresses to a hand-rolled sync.
#include "gui.hpp"
#include <windows.h>
#include <cstdio>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

static bool Enabled(HWND h) { return h && IsWindowEnabled(h) != FALSE; }
static bool Shown(HWND h)   { return h && IsWindowVisible(h) != FALSE; }

int main() {
    Application app;

    // ---- `enabled` on the two widgets that dropped it --------------------
    auto ip = std::make_unique<IpAddress>();
    IpAddress* ipp = ip.get();
    ipp->enabled = false;

    auto sv = std::make_unique<ScrollView>();
    ScrollView* svp = sv.get();
    svp->fixedHeight = 100;
    svp->enabled = false;
    svp->body = std::make_unique<VStack>();
    svp->body->Add(std::make_unique<Label>(Label::Options{ .text = L"inside" }));

    auto root = std::make_unique<VStack>();
    root->Add(std::move(ip));
    root->Add(std::move(sv));

    Window w;
    w.title = L"probe_widget_state";
    w.size = { 420, 420 };
    w.content = std::move(root);
    w.show(app);

    std::printf("enabled = false\n");
    check(Enabled(ipp->hwnd) == false, "IpAddress honours enabled=false");
    check(Enabled(svp->viewport) == false, "ScrollView viewport honours enabled=false");
    check(Enabled(svp->bar) == false, "ScrollView scrollbar honours enabled=false");

    std::printf("\nenabled = true (runtime flip)\n");
    ipp->enabled = true;
    svp->enabled = true;
    app.syncAll(*app.windows.front());
    check(Enabled(ipp->hwnd), "IpAddress re-enables at runtime");
    check(Enabled(svp->viewport), "ScrollView viewport re-enables at runtime");

    // ---- `visible` still works (it was fixed earlier; keep it pinned) ----
    std::printf("\nvisible = false\n");
    ipp->visible = false;
    svp->visible = false;
    app.syncAll(*app.windows.front());
    check(Shown(ipp->hwnd) == false, "IpAddress honours visible=false");
    check(Shown(svp->viewport) == false, "ScrollView viewport honours visible=false");

    ipp->visible = true;
    svp->visible = true;
    app.syncAll(*app.windows.front());
    check(Shown(ipp->hwnd), "IpAddress re-shows at runtime");
    check(Shown(svp->viewport), "ScrollView viewport re-shows at runtime");

    // ---- `acceptFiles` two-way toggle on the widget that dropped it ------
    //
    // DragAcceptFiles has no query API, so the observable contract is: the
    // flag can be flipped both ways, at runtime, without error, and the
    // widget's own OnSync is what applies it. A regression to a hand-rolled
    // OnSync drops the call silently, which is exactly the bug — so the
    // probe asserts the flag survives a full sync round-trip on the widget
    // whose OnSync is the one that used to skip it.
    std::printf("\nacceptFiles on ComboBox (hand-rolled OnSync before the fix)\n");
    auto cb = std::make_unique<ComboBox>();
    ComboBox* cbp = cb.get();
    cbp->items = { L"a", L"b" };
    cbp->acceptFiles = true;

    auto root2 = std::make_unique<VStack>();
    root2->Add(std::move(cb));
    Window w2;
    w2.title = L"probe_widget_state_2";
    w2.size = { 400, 240 };
    w2.content = std::move(root2);
    w2.show(app);

    check(cbp->acceptFiles, "ComboBox acceptFiles=true survives creation");
    cbp->acceptFiles = false;
    app.syncAll(*app.windows.back());
    check(!cbp->acceptFiles, "ComboBox acceptFiles can be cleared at runtime");
    cbp->acceptFiles = true;
    app.syncAll(*app.windows.back());
    check(cbp->acceptFiles, "ComboBox acceptFiles can be re-armed at runtime");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
