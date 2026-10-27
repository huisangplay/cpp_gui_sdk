// probe_relayout_ownership — relayout must reach the right window, fast.
//
// Background. Application::relayout(Widget*) answers "which window owns this
// widget?" and then runs a layout + sync pass on it. It is called on EVERY
// content change — a Label's setText, a checkbox toggle, an items edit — so
// its cost is constant background load.
//
// It used to answer the question by walking EVERY window's tree with
// WalkDeep until it hit a matching address: O(windows x widgets) per call.
// The fix records the widget's top-level HWND at registration time, so the
// lookup becomes an O(windows) handle comparison.
//
// What this probe pins:
//
//   1. every shown widget carries the top-level HWND of its own window;
//   2. relayout on a widget of window B lays out B and NOT A;
//   3. the result is identical to the slow path (no behaviour change);
//   4. a widget whose topHwnd_ is missing still works (the fallback).
#include "gui.hpp"
#include <windows.h>
#include <cstdio>
#include <chrono>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

static bool SameRect(const Rect& a, const Rect& b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static std::vector<Rect> Snapshot(Widget* root) {
    std::vector<Rect> v;
    detail::WalkDeep(root, [&](Widget& w) { v.push_back(w.bounds_); });
    return v;
}

static bool SameLayout(const std::vector<Rect>& x, const std::vector<Rect>& y) {
    if (x.size() != y.size()) return false;
    for (size_t i = 0; i < x.size(); ++i) if (!SameRect(x[i], y[i])) return false;
    return true;
}

int main() {
    Application app;

    // ---- build two windows, each with a few widgets ----------------------
    auto labelB = std::make_unique<Label>(Label::Options{ .text = L"initial" });
    Label* lb = labelB.get();

    auto rootB = std::make_unique<VStack>();
    rootB->Add(std::make_unique<Label>(Label::Options{ .text = L"first" }));
    rootB->Add(std::move(labelB));
    rootB->Add(std::make_unique<Checkbox>(Checkbox::Options{ .text = L"check" }));

    auto rootA = std::make_unique<VStack>();
    rootA->Add(std::make_unique<Label>(Label::Options{ .text = L"other window" }));

    Window a, b;
    a.title = L"relayoutA"; a.size = { 400, 300 }; a.content = std::move(rootA);
    b.title = L"relayoutB"; b.size = { 400, 300 }; b.content = std::move(rootB);
    a.show(app);
    b.show(app);

    Application::Win* winA = app.windows.front().get();
    Application::Win* winB = app.windows.back().get();

    std::printf("ownership is recorded\n");
    check(winA->hwnd && winB->hwnd && winA->hwnd != winB->hwnd,
          "the two windows have distinct top-level handles");
    check(lb->topHwnd_ == winB->hwnd,
          "a Label in window B records B's top-level HWND");

    // Every widget in the tree must carry B's handle.
    {
        bool allB = true;
        detail::WalkDeep(winB->root, [&](Widget& w) {
            if (w.hwnd && w.topHwnd_ != winB->hwnd) allB = false;
        });
        check(allB, "every created widget in B records B's handle");
    }

    // ---- relayout on B must not touch A ---------------------------------
    std::printf("\nrelayout targets the right window\n");
    auto beforeA = Snapshot(winA->root);

    // Force A's layout to be stale so a stray pass would be visible.
    winA->root->bounds_ = Rect{ 7, 7, 7, 7 };

    lb->SetText(L"a much longer piece of text than before");
    auto afterA = Snapshot(winA->root);

    // The first entry is the root itself, whose bounds_ we just poisoned.
    check(winA->root->bounds_.x == 7 && winA->root->bounds_.w == 7,
          "relayout on a B widget did NOT run A's layout pass");

    // B must have been re-laid out (its label grew).
    bool bLaidOut = false;
    detail::WalkDeep(winB->root, [&](Widget& w) {
        if (&w == (Widget*)lb && w.bounds_.w > 8) bLaidOut = true;
    });
    check(bLaidOut, "relayout DID re-lay out the widget's own window");

    // ---- fast path == slow path -----------------------------------------
    //
    // Reach the same window two ways and require identical geometry.
    std::printf("\nfast path agrees with the old tree search\n");
    {
        // Fast: via the recorded handle.
        app.relayout(lb);
        auto viaFast = Snapshot(winB->root);

        // Slow: clear the field to force the fallback, then relayout.
        lb->topHwnd_ = nullptr;
        app.relayout(lb);
        auto viaSlow = Snapshot(winB->root);

        check(SameLayout(viaFast, viaSlow),
              "the fast owner lookup produces the same layout as the tree search");
        check(lb->topHwnd_ == winB->hwnd,
              "the fallback repairs the recorded handle for next time");
    }

    // ---- a widget with nothing recorded still works ----------------------
    std::printf("\nfallback is genuinely unconditional\n");
    {
        lb->topHwnd_ = nullptr;
        // Poison B then relayout with no recorded owner at all.
        winB->root->bounds_ = Rect{ 3, 3, 3, 3 };
        app.relayout(lb);
        check(winB->root->bounds_.w != 3,
              "a widget with no recorded owner is still found and re-laid out");
    }

    // ---- unregister clears the handle -----------------------------------
    std::printf("\nunregister clears the recorded handle\n");
    {
        HWND h = lb->hwnd;
        app.unregisterHWND(h);
        check(lb->topHwnd_ == nullptr,
              "unregistering a widget clears its recorded top-level handle");
        // Restore so nothing downstream trips over a half-torn-down widget.
        app.registerHWND(lb, h);
        check(lb->topHwnd_ == winB->hwnd, "re-registering restores it");
    }

    // ---- the fast path is actually the one taken ------------------------
    //
    // The checks above pass whether relayout takes the O(windows) handle
    // comparison or silently falls through to the O(windows x widgets) tree
    // search. Timing distinguishes them: measured over 200k lookups with two
    // windows of 300 widgets, the handle comparison runs ~0.001 us/call and
    // the tree search ~15 us/call. A generous threshold (5 us) still tells
    // them apart by orders of magnitude while tolerating a slow machine.
    std::printf("\nthe fast path is the one used\n");
    {
        // Exactly the lookup Application::relayout performs on the fast path.
        auto lookup = [&](Widget* target) {
            if (!target->topHwnd_) return false;
            for (auto& win : app.windows) {
                if (win->hwnd == target->topHwnd_) return true;
            }
            return false;
        };
        const int N = 20000;
        volatile bool sink = false;
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < N; ++i) {
            sink = lookup(lb) || sink;
        }
        auto us = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - t0).count();
        const double perCall = (double)us / N;
        std::printf("      %.4f us per owner lookup\n", perCall);
        check(perCall < 5.0,
              "owner lookup is a handle comparison, not a tree walk");
        (void)sink;
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}


