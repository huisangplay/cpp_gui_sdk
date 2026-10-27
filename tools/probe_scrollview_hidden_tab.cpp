// Probe: a ScrollView on a NON-SELECTED tab must stay hidden even when it
// syncs itself outside of the TabControl's OnAfterSync pass.
//
// ScrollView_::OnSync ends with `ApplyVisible(true)`, which is right for a
// standalone ScrollView: nothing else applies its `visible` flag.
//
// But when the ScrollView lives on a tab page, the ONLY thing that knows the
// page is hidden is TabControl_::ApplyBodyVisibility, which runs in
// OnAfterSync. Any ScrollView::OnSync *outside* that pass — scrollTo(),
// OnArrange-triggered sync, a direct OnSync from a scrollbar message —
// re-shows the viewport and the scrollbar, because OnSync calls
// ApplyVisible(true) with the widget's own `visible == true` and no knowledge
// of the tab state.
//
// Result: scrolling (or any other self-sync) on a hidden page makes that
// page's content and scrollbar pop up over the visible page.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-60s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
}

int main() {
    Application app;

    auto tc = std::make_unique<TabControl>();
    TabControl_* tcp = tc.get();

    // Tab 0 — selected, with a plain label.
    {
        TabPage p;
        p.title = L"First";
        p.body = std::make_unique<VStack>();
        p.body->Add(std::make_unique<Label>(Label::Options{ .text = L"visible page" }));
        tc->tabs.push_back(std::move(p));
    }

    // Tab 1 — NOT selected, holds the ScrollView.
    ScrollView_* svp = nullptr;
    {
        TabPage p;
        p.title = L"Second";
        auto sv = std::make_unique<ScrollView>();
        sv->body = std::make_unique<VStack>();
        for (int i = 0; i < 40; ++i)
            sv->body->Add(std::make_unique<Label>(Label::Options{ .text = L"row" }));
        svp = sv.get();
        p.body = std::move(sv);
        tc->tabs.push_back(std::move(p));
    }

    Window window;
    window.title = L"probe_scrollview_hidden_tab";
    window.size = { 600, 400 };
    window.content = std::move(tc);
    window.show(app);

    for (auto& w : app.windows) {
        if (!w->root) continue;
        app.relayout(w->root);
        app.syncAll(*w);
        break;
    }

    std::printf("selectedIndex=%d viewport=%p bar=%p\n",
                tcp->selectedIndex, (void*)svp->viewport, (void*)svp->bar);

    check(tcp->selectedIndex == 0, "the first tab is selected");
    check(svp->viewport != nullptr, "the hidden page's ScrollView exists");
    check(!IsWindowVisible(svp->viewport), "the hidden page's viewport starts hidden");

    // Now scroll the (hidden) ScrollView — the body is 40 rows tall, so this
    // is a legal scroll. scrollTo() -> OnSync() -> ApplyVisible(true).
    svp->scrollTo(0.0, 100.0);

    const bool vp = IsWindowVisible(svp->viewport) != 0;
    const bool bar = svp->bar ? (IsWindowVisible(svp->bar) != 0) : false;
    std::printf("after scrollTo on the hidden page: viewport visible=%d bar visible=%d\n",
                (int)vp, (int)bar);
    check(!vp, "scrolling a hidden page does not show its viewport");
    check(!bar, "scrolling a hidden page does not show its scrollbar");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
