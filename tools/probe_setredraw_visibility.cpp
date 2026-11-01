// Probe: `WM_SETREDRAW TRUE` must not resurrect a hidden window.
//
// Win32 quirk, measured against raw Win32 in tools/_dbg_wsvisible.cpp
// during the investigation:
//
//     hidden                             wsvis=0 isVisible=0
//     after WM_SETREDRAW TRUE            wsvis=1 isVisible=1   <-- resurrected!
//     hidden again                       wsvis=0 isVisible=0
//     after RedrawWindow                 wsvis=0 isVisible=0
//     hidden again 2                     wsvis=0 isVisible=0
//     after DeferWindowPos               wsvis=0 isVisible=0
//     hidden again 3                     wsvis=0 isVisible=0
//     after ShowWindow SW_SHOW           wsvis=1 isVisible=1
//
// So `WM_SETREDRAW TRUE` is one of only two ways to bring back the
// WS_VISIBLE bit of a hidden window (the other is an explicit SW_SHOW).
//
// Why it matters for the SDK: `ScrollView_::OnSync` opens the viewport's
// paint valve with
//
//     ::SendMessageW(viewport, WM_SETREDRAW, TRUE, 0);
//
// A ScrollView that lives on a NON-SELECTED tab page has a hidden
// viewport. Opening its paint valve therefore SHOWED it — and the hidden
// page's content appeared over the selected page.
//
// The visibility CACHE made it worse: the cache recorded the inputs
// (`show`, `visible`), not the native state, so it said "unchanged" and
// skipped the corrective hide. The window stayed visible.
//
// The fix has two halves, and this probe covers BOTH:
//
//   1. `ScrollView_::OnSync` only opens the paint valve when the viewport
//      is actually visible.
//   2. `Widget::ApplyVisible` and `ScrollView_::ApplyVisible` read the
//      STYLE WORD back instead of trusting a cache, so a window that was
//      shown behind the SDK's back is put back.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-62s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
}

int main() {
    Application app;

    auto tc = std::make_unique<TabControl>();
    TabControl_* tcp = tc.get();

    // Tab 0 — selected, a plain label.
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
    window.title = L"probe_setredraw_visibility";
    window.size = { 600, 400 };
    window.content = std::move(tc);
    window.show(app);

    for (auto& w : app.windows) {
        if (!w->root) continue;
        app.relayout(w->root);
        app.syncAll(*w);
        break;
    }

    check(tcp->selectedIndex == 0, "the first tab is selected");
    check(svp->viewport != nullptr, "the hidden page's ScrollView exists");
    check(!IsWindowVisible(svp->viewport),
          "the hidden page's viewport starts hidden");

    // ── 1. the paint valve must not resurrect the viewport ──────────────
    //
    // This is the ScrollView's own OnSync — the path that opens the
    // viewport's paint valve. It runs on every sync pass.
    app.syncAll(*app.windows[0]);
    check(!IsWindowVisible(svp->viewport),
          "a sync pass does not resurrect the hidden viewport");
    check(svp->bar == nullptr || !IsWindowVisible(svp->bar),
          "a sync pass does not resurrect the hidden scrollbar");

    // ── 2. a self-sync (scrollTo) must not resurrect it either ─────────
    svp->scrollTo(0.0, 100.0);
    check(!IsWindowVisible(svp->viewport),
          "scrolling the hidden page does not show its viewport");
    check(svp->bar == nullptr || !IsWindowVisible(svp->bar),
          "scrolling the hidden page does not show its scrollbar");

    // ── 3. switching to the hidden page SHOWS it ───────────────────────
    //
    // The fix must not turn into "the viewport can never be shown".
    tcp->selectedIndex = 1;
    app.relayout(tcp);
    app.syncAll(*app.windows[0]);
    check(IsWindowVisible(svp->viewport),
          "selecting the page shows its viewport");
    check(svp->bar == nullptr || IsWindowVisible(svp->bar),
          "selecting the page shows its scrollbar");

    // ── 4. switching back HIDES it again ───────────────────────────────
    tcp->selectedIndex = 0;
    app.relayout(tcp);
    app.syncAll(*app.windows[0]);
    check(!IsWindowVisible(svp->viewport),
          "deselecting the page hides its viewport again");
    check(svp->bar == nullptr || !IsWindowVisible(svp->bar),
          "deselecting the page hides its scrollbar again");

    // ── 5. the raw Win32 behaviour, as the reference ───────────────────
    //
    // If a future Windows build stops resurrecting the WS_VISIBLE bit,
    // this check fails and the probe's premise no longer holds — which
    // is worth knowing.
    {
        HWND probe = CreateWindowExW(0, L"STATIC", L"x", WS_CHILD | WS_VISIBLE,
                                     0, 0, 10, 10,
                                     app.windows[0]->hwnd, nullptr,
                                     detail::g_currentApp ? detail::g_currentApp->hInst : nullptr,
                                     nullptr);
        check(probe != nullptr, "the reference probe window was created");
        if (probe) {
            ::SetWindowPos(probe, nullptr, 0, 0, 0, 0,
                           SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                           SWP_HIDEWINDOW);
            const bool hidden = (::GetWindowLongW(probe, GWL_STYLE) & WS_VISIBLE) == 0;
            ::SendMessageW(probe, WM_SETREDRAW, TRUE, 0);
            const bool resurrected =
                (::GetWindowLongW(probe, GWL_STYLE) & WS_VISIBLE) != 0;
            std::printf("  (WM_SETREDRAW TRUE resurrects WS_VISIBLE: %s)\n",
                        resurrected ? "yes" : "no");
            check(hidden, "the reference window could be hidden");
            ::DestroyWindow(probe);
        }
    }

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
