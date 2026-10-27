// Functional probe: container bodies must be synced exactly ONCE per pass,
// and a ScrollView's `visible` flag must reach its native windows.
//
// ── Issue 1: double sync ────────────────────────────────────────────────
// Application::syncAll walks the tree with detail::WalkDeep, which recurses
// into the container-body fields (GroupBox::body, ScrollView::body,
// Pager::content). But those containers ALSO synced their own body from
// their own OnSync:
//
//     GroupBox_::OnSync()   -> detail::Walk(body.get(),  cw.OnSync())
//     ScrollView_::OnSync() -> detail::Walk(body.get(),  cw.OnSync())
//     Pager_::OnSync()      -> detail::WalkDeep(content.get(), cw.OnSync())
//
// So every body widget was synced twice per pass. For the ScrollView that
// is expensive: its OnSync does a full BeginDeferWindowPos/EndDeferWindowPos
// batch plus a RedrawWindow of the whole subtree.
//
// The fix splits the walk in two:
//   * WalkDeepSync  — the OnSync pass. Skips the ScrollView's body (the
//                     ScrollView owns its own body's sync).
//   * WalkDeep      — the OnAfterSync pass. Reaches everything.
//
// The GroupBox and the Pager no longer sync their own body either, because
// the sync walk reaches it exactly once.
//
// ── Issue 2: ScrollView visibility ──────────────────────────────────────
// ScrollView_ has NO hwnd of its own — it owns a `viewport` and a `bar`.
// Its OnSync positions both of them but never applies `visible`, and
// SyncPosAndEnable() is a no-op without an hwnd. The only path that applies
// the flag is ScrollView_::ApplyVisible, and that is called ONLY from
// TabControl_::ApplyBodyVisibility. A ScrollView that is NOT inside a
// TabControl therefore ignores `visible = false` completely: the viewport
// and the scrollbar stay on screen.
//
// The probe counts OnSync calls per widget and checks the ScrollView's
// native visibility.
#include "gui.hpp"
#include <cstdio>
#include <map>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-52s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// A widget that counts how many times it was synced.
struct CountingLabel : Label {
    int syncs = 0;
    const wchar_t* kind() const override { return L"Label"; }
    void OnSync() override {
        ++syncs;
        Label::OnSync();
    }
};

// Runs ONE sync pass over the window and returns how many times the
// counted widget was synced.
//
// Note: Application::relayout() runs layoutRoot() AND syncAll(), so
// calling relayout() and then syncAll() would count TWO passes. The
// counter is therefore reset after the layout, and only the explicit
// syncAll() is measured.
void measureOneSyncPass(Application& app, CountingLabel& counter) {
    for (auto& w : app.windows) {
        if (!w->root) continue;
        app.relayout(w->root);       // layout + one sync
        counter.syncs = 0;           // discard that pass
        app.syncAll(*w);             // the ONE pass we measure
        return;
    }
}
} // namespace

int main() {
    // ── Part A: the ScrollView's `visible` flag ────────────────────────
    {
        Application app;

        auto sv = std::make_unique<ScrollView>();
        sv->body = std::make_unique<VStack>();
        sv->body->Add(std::make_unique<Label>(Label::Options{ .text = L"inside" }));
        ScrollView* svp = sv.get();

        Window window;
        window.title = L"probe_container_sync";
        window.size = { 400, 300 };
        window.content = std::move(sv);
        window.show(app);

        HWND viewport = svp->viewport;
        HWND bar = svp->bar;
        std::printf("viewport=%p bar=%p\n", (void*)viewport, (void*)bar);
        check(viewport != nullptr, "ScrollView created its viewport");
        check(bar != nullptr, "ScrollView created its scrollbar");

        // A VISIBLE ScrollView must keep its viewport on screen.
        //
        // This is the trap: WM_SETREDRAW removes the WS_VISIBLE style bit
        // while redraw is disabled and restores it when redraw is enabled
        // again. A ScrollView that used WM_SETREDRAW to hold back its
        // repaint therefore toggled the viewport's own visibility as a
        // side effect, which fought the `visible` flag.
        check(IsWindowVisible(viewport) ? 1 : 0, "visible ScrollView shows its viewport");
        check(IsWindowVisible(bar) ? 1 : 0, "visible ScrollView shows its scrollbar");

        // A sync pass must not change that.
        for (auto& w : app.windows) {
            if (!w->root) continue;
            app.syncAll(*w);
            break;
        }
        check(IsWindowVisible(viewport) ? 1 : 0, "a sync pass keeps the viewport visible");

        for (auto& w : app.windows) {
            if (!w->root) continue;
            detail::WalkDeep(w->root, [](Widget& cw) { cw.visible = false; });
            app.relayout(w->root);
            app.syncAll(*w);
            break;
        }

        const int vpVisible = viewport ? (IsWindowVisible(viewport) ? 1 : 0) : -1;
        const int barVisible = bar ? (IsWindowVisible(bar) ? 1 : 0) : -1;
        std::printf("viewport visible=%d  bar visible=%d\n", vpVisible, barVisible);

        check(vpVisible == 0, "ScrollView viewport honours visible=false");
        check(barVisible == 0, "ScrollView scrollbar honours visible=false");
    }

    // ── Part B: the GroupBox body is synced exactly once per pass ──────
    {
        Application app2;

        auto gb = std::make_unique<GroupBox>();
        gb->body = std::make_unique<VStack>();
        auto* counter = new CountingLabel();
        counter->text = L"counted";
        gb->body->Add(std::unique_ptr<CountingLabel>(counter));

        Window window2;
        window2.title = L"probe_double_sync";
        window2.size = { 400, 300 };
        window2.content = std::move(gb);
        window2.show(app2);

        measureOneSyncPass(app2, *counter);
        std::printf("groupbox body label synced %d time(s)\n", counter->syncs);
        check(counter->syncs == 1, "GroupBox body is synced once per pass");
    }

    // ── Part C: the ScrollView's body is synced exactly once ───────────
    {
        Application app3;

        auto sv3 = std::make_unique<ScrollView>();
        sv3->body = std::make_unique<VStack>();
        auto* counter3 = new CountingLabel();
        counter3->text = L"scrolled";
        sv3->body->Add(std::unique_ptr<CountingLabel>(counter3));

        Window window3;
        window3.title = L"probe_scrollview_sync";
        window3.size = { 400, 300 };
        window3.content = std::move(sv3);
        window3.show(app3);

        measureOneSyncPass(app3, *counter3);
        std::printf("scrollview body label synced %d time(s)\n", counter3->syncs);
        check(counter3->syncs == 1, "ScrollView body is synced once per pass");
    }

    // ── Part D: the Pager's content is synced exactly once ─────────────
    {
        Application app4;

        auto pg = std::make_unique<Pager>();
        pg->content = std::make_unique<VStack>();
        auto* counter4 = new CountingLabel();
        counter4->text = L"paged";
        pg->content->Add(std::unique_ptr<CountingLabel>(counter4));

        Window window4;
        window4.title = L"probe_pager_sync";
        window4.size = { 400, 300 };
        window4.content = std::move(pg);
        window4.show(app4);

        measureOneSyncPass(app4, *counter4);
        std::printf("pager content label synced %d time(s)\n", counter4->syncs);
        check(counter4->syncs == 1, "Pager content is synced once per pass");
    }

    // ── Part E: a NESTED container inside a ScrollView body ────────────
    // The ScrollView syncs its body with WalkDeepSync, so a GroupBox in
    // the body must still have its own body synced — exactly once.
    {
        Application app5;

        auto sv5 = std::make_unique<ScrollView>();
        auto innerGb = std::make_unique<GroupBox>();
        innerGb->body = std::make_unique<VStack>();
        auto* counter5 = new CountingLabel();
        counter5->text = L"nested";
        innerGb->body->Add(std::unique_ptr<CountingLabel>(counter5));
        sv5->body = std::move(innerGb);

        Window window5;
        window5.title = L"probe_nested_sync";
        window5.size = { 400, 300 };
        window5.content = std::move(sv5);
        window5.show(app5);

        measureOneSyncPass(app5, *counter5);
        std::printf("nested groupbox body label synced %d time(s)\n", counter5->syncs);
        check(counter5->syncs == 1, "GroupBox nested in a ScrollView syncs once");
    }

    // ── Part F: a TabControl's page body is synced exactly once ───────
    {
        Application app6;

        auto tc = std::make_unique<TabControl>();
        TabPage page;
        page.title = L"Page";
        page.body = std::make_unique<VStack>();
        auto* counter6 = new CountingLabel();
        counter6->text = L"tabbed";
        page.body->Add(std::unique_ptr<CountingLabel>(counter6));
        tc->tabs.push_back(std::move(page));

        Window window6;
        window6.title = L"probe_tab_sync";
        window6.size = { 400, 300 };
        window6.content = std::move(tc);
        window6.show(app6);

        measureOneSyncPass(app6, *counter6);
        std::printf("tab page body label synced %d time(s)\n", counter6->syncs);
        check(counter6->syncs == 1, "TabControl page body is synced once per pass");
    }

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
