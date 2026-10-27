// probe_scrollview_lookup — scrollViewAtPoint must find the same ScrollView
// it always did, while scanning only ONE window instead of all of them.
//
// Background. The mouse wheel is routed to "the innermost ScrollView under
// the pointer", which Application::scrollViewAtPoint resolves. It used to walk
// EVERY window's entire widget tree, even though the answer can only live in
// the window that holds the pointer (or the focus). On a wheel notch that was
// wasted work, and worse the more windows a program had.
//
// The fix narrows to one window first:
//
//   * with a focus hwnd  -> the top-level window of that hwnd's ancestor chain
//   * with a screen point -> the root of WindowFromPoint()
//
// and only falls back to the full scan when the narrowing finds nothing.
//
// This probe pins that the narrowing changes PERFORMANCE only, never the
// answer. Every case is checked against the ground truth computed by a full
// independent search, and the two windows are built so that picking the WRONG
// window would be caught: each has its own ScrollView, at different depths.
#include "gui.hpp"
#include <cstdio>
#include <vector>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

// Ground truth, computed independently: every visible ScrollView in every
// window whose viewport contains the point (or whose chain contains focus),
// deepest wins. This is the ORIGINAL algorithm, spelled out here so the probe
// does not just call the code under test to validate itself.
static ScrollView* Truth(Application& app, int sx, int sy, HWND focus) {
    ScrollView* best = nullptr;
    int bestDepth = -1;
    for (auto& win : app.windows) {
        if (!win->root) continue;
        detail::WalkDeep(win->root, [&](Widget& w) {
            if (!w.visible) return;
            if (!w.kind() || wcscmp(w.kind(), L"ScrollView") != 0) return;
            auto& sv = static_cast<ScrollView&>(w);
            if (!sv.viewport) return;
            bool hit = false;
            if (focus) {
                for (HWND cur = focus; cur; cur = GetParent(cur)) {
                    if (cur == sv.viewport || cur == sv.bar) { hit = true; break; }
                }
            } else {
                POINT pt{ sx, sy };
                ScreenToClient(sv.viewport, &pt);
                RECT vr{}; GetClientRect(sv.viewport, &vr);
                hit = (pt.x >= vr.left && pt.x < vr.right &&
                       pt.y >= vr.top  && pt.y < vr.bottom);
            }
            if (!hit) return;
            int d = 0;
            for (HWND cur = GetParent(sv.viewport); cur && GetParent(cur); cur = GetParent(cur))
                ++d;
            if (d >= bestDepth) { bestDepth = d; best = &sv; }
        });
    }
    return best;
}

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
    Application app;

    // ── window A: a ScrollView with a known body widget ───────────────────
    auto svA = MakeScrollView(40);
    auto rootA = std::make_unique<VStack>();
    rootA->Add(std::make_unique<Label>(Label::Options{ .text = L"A top" }));
    rootA->Add(std::move(svA));

    // ── window B: a ScrollView, deeper, with a focusable body widget ──────
    auto svB = MakeScrollView(40);
    auto inner = std::make_unique<VStack>();
    inner->Add(std::make_unique<Label>(Label::Options{ .text = L"B body" }));
    svB->body = std::move(inner);
    auto rootB = std::make_unique<VStack>();
    rootB->Add(std::make_unique<Label>(Label::Options{ .text = L"B top" }));
    rootB->Add(std::move(svB));

    // Keep raw handles to the ScrollViews and to a body widget inside B.
    ScrollView* bsv = nullptr;
    {
        // Find the ScrollView we just moved into rootB.
        detail::WalkDeep(rootB.get(), [&](Widget& w) {
            if (w.kind() && wcscmp(w.kind(), L"ScrollView") == 0)
                bsv = static_cast<ScrollView*>(&w);
        });
    }

    Window a, b;
    a.title = L"scrollA"; a.size = { 380, 400 }; a.content = std::move(rootA);
    b.title = L"scrollB"; b.size = { 380, 400 }; b.content = std::move(rootB);
    a.show(app);
    // Offset B so the two windows do not overlap: a screen point then
    // resolves unambiguously to one window, which is what narrowing relies on.
    SetWindowPos(app.windows.back()->hwnd, nullptr, 500, 120, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    b.show(app);

    Application::Win* winA = app.windows.front().get();
    Application::Win* winB = app.windows.back().get();

    ScrollView* asv = nullptr;
    detail::WalkDeep(winA->root, [&](Widget& w) {
        if (w.kind() && wcscmp(w.kind(), L"ScrollView") == 0)
            asv = static_cast<ScrollView*>(&w);
    });

    std::printf("setup\n");
    check(asv && bsv && asv != bsv, "each window has its own ScrollView");
    check(winA->hwnd != winB->hwnd, "the two windows are distinct");

    // ── screen point inside A's viewport -> A's ScrollView ────────────────
    std::printf("\nscreen point narrows to the window under it\n");
    {
        RECT r{}; GetWindowRect(asv->viewport, &r);
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        ScrollView* got = app.scrollViewAtPoint(cx, cy);
        check(got == asv, "a point over A's viewport resolves to A's ScrollView");
        check(got == Truth(app, cx, cy, nullptr), "matches the full tree search");
    }

    // ── screen point inside B's viewport -> B's ScrollView ────────────────
    {
        RECT r{}; GetWindowRect(bsv->viewport, &r);
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        ScrollView* got = app.scrollViewAtPoint(cx, cy);
        check(got == bsv, "a point over B's viewport resolves to B's ScrollView");
        check(got == Truth(app, cx, cy, nullptr), "matches the full tree search");
    }

    // ── focus inside B's body -> B's ScrollView ──────────────────────────
    std::printf("\nfocus narrows to the window that owns the hwnd\n");
    {
        // A widget in B's body, parented to B's viewport.
        HWND focus = nullptr;
        detail::WalkDeep(bsv->body.get(), [&](Widget& w) {
            if (!focus && w.hwnd) focus = w.hwnd;
        });
        check(focus != nullptr, "found a focusable widget inside B's body");
        ScrollView* got = app.scrollViewAtPoint(0, 0, focus);
        check(got == bsv, "focus inside B's body resolves to B's ScrollView");
        check(got == Truth(app, 0, 0, focus), "matches the full tree search");
    }

    // ── focus in window A -> A's ScrollView, never B's ────────────────────
    {
        HWND focus = nullptr;
        detail::WalkDeep(asv->body.get(), [&](Widget& w) {
            if (!focus && w.hwnd) focus = w.hwnd;
        });
        ScrollView* got = app.scrollViewAtPoint(0, 0, focus);
        check(got == asv, "focus in A resolves to A, not to the deeper B tree");
        check(got == Truth(app, 0, 0, focus), "matches the full tree search");
    }

    // ── a point outside every window -> nullptr, same as before ───────────
    std::printf("\nnarrowing falls back rather than guessing\n");
    {
        ScrollView* got = app.scrollViewAtPoint(-4000, -4000);
        check(got == nullptr, "a point outside all windows resolves to nothing");
        check(got == Truth(app, -4000, -4000, nullptr), "matches the full search");
    }

    // ── a focus hwnd that is not ours -> falls back, still correct ────────
    {
        // A stock message-only window: not in any Application, so narrowing
        // cannot place it. The fallback must still answer from the trees.
        HWND stranger = CreateWindowExW(0, L"STATIC", L"x", WS_OVERLAPPED,
                                        0, 0, 10, 10, nullptr, nullptr,
                                        GetModuleHandleW(nullptr), nullptr);
        ScrollView* got = app.scrollViewAtPoint(0, 0, stranger);
        check(got == Truth(app, 0, 0, stranger),
              "a foreign focus hwnd falls back to the full scan");
        if (stranger) DestroyWindow(stranger);
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
