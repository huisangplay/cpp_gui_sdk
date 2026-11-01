// Benchmark: how long does an IDEMPOTENT layout+sync pass take?
//
// The numbers quoted in DESIGN.md §16.40 come from this probe.
//
// The measurement is the interesting one: a layout pass over a tree that
// did NOT change. That is the case that dominates a real application —
// the tree is re-laid-out on every resize, every model change, every
// DPI change, and the overwhelming majority of the controls in it did not
// move.
//
// The probe measures the WHOLE pass (layout + sync) through the SDK's own
// public entry points, so it measures what an application actually pays.
//
// The baseline is printed too: the same pass with the caches bypassed is
// not measurable from outside the SDK, so the probe reports the ABSOLUTE
// per-widget cost and compares it against the cost of the individual
// native calls it replaces (measured separately by
// `probe_raw_frame_cost`).

#include "../gui.hpp"

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <string>

using namespace gui;

static void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        ::Sleep(10);
    }
}

// The cost of the individual native calls the caches replace.
static void benchRaw() {
    // A no-op SetWindowPos — the cost the position cache avoids.
    HWND top = ::CreateWindowExW(0, L"STATIC", L"",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 500, 400,
        nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    HWND c = ::CreateWindowExW(0, L"BUTTON", L"",
        WS_CHILD | WS_VISIBLE, 20, 20, 200, 60,
        top, nullptr, ::GetModuleHandleW(nullptr), nullptr);

    constexpr int kIters = 20000;
    {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kIters; ++i) {
            ::SetWindowPos(c, nullptr, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        const auto t1 = std::chrono::steady_clock::now();
        std::printf("  a no-op SetWindowPos              %8.3f us\n",
            std::chrono::duration<double, std::micro>(t1 - t0).count() / kIters);
    }
    {
        // The invalidate + synchronous repaint pair — the cost the
        // conditional repaint avoids.
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 2000; ++i) {
            ::InvalidateRect(c, nullptr, TRUE);
            ::UpdateWindow(c);
        }
        const auto t1 = std::chrono::steady_clock::now();
        std::printf("  InvalidateRect(TRUE)+UpdateWindow  %8.3f us\n",
            std::chrono::duration<double, std::micro>(t1 - t0).count() / 2000);
    }
    ::DestroyWindow(top);
}

int main() {
    Application app;
    Window win;
    win.title = L"probe_sync_bench";
    win.size = { 900, 700 };

    auto root = std::make_unique<VStack>();
    VStack* rootPtr = root.get();

    // A representative mix: the four caption-style widgets (the ones with
    // the conditional repaint) plus the fields.
    for (int i = 0; i < 4; ++i) {
        root->Add(std::unique_ptr<Radio>(new Radio(Radio::Options{ .text = L"radio" })));
        root->Add(std::unique_ptr<Checkbox>(new Checkbox(Checkbox::Options{ .text = L"check" })));
        root->Add(std::unique_ptr<Label>(new Label(Label::Options{ .text = L"label" })));
        root->Add(std::unique_ptr<Button>(new Button(Button::Options{ .text = L"button" })));
        root->Add(std::unique_ptr<Edit>(new Edit(Edit::Options{ .text = L"edit" })));
    }

    win.content = std::move(root);
    win.show(app);
    Pump(800);

    // Count the widgets.
    int count = 0;
    detail::WalkDeep(rootPtr, [&](Widget&) { ++count; });

    std::printf("=== raw native costs ===\n\n");
    benchRaw();

    std::printf("\n=== an idempotent layout+sync pass (%d widgets) ===\n\n",
                count);

    // Warm up.
    for (int i = 0; i < 50; ++i) {
        app.RequestLayout(rootPtr);
        app.RequestSync(rootPtr);
    }
    Pump(200);

    constexpr int kIters = 200;
    {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kIters; ++i) {
            app.RequestLayout(rootPtr);
            app.RequestSync(rootPtr);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
        std::printf("  the whole pass                    %8.3f us\n", us / kIters);
        std::printf("  per widget                       %8.3f us\n",
                    us / kIters / (double)count);
    }

    // The layout pass alone, for reference.
    {
        constexpr int kLayout = 200;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kLayout; ++i) app.RequestLayout(rootPtr);
        const auto t1 = std::chrono::steady_clock::now();
        std::printf("  the layout pass alone             %8.3f us\n",
            std::chrono::duration<double, std::micro>(t1 - t0).count() / kLayout);
    }

    // The sync pass alone, for reference.
    {
        constexpr int kSync = 200;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kSync; ++i) app.RequestSync(rootPtr);
        const auto t1 = std::chrono::steady_clock::now();
        std::printf("  the sync pass alone               %8.3f us\n",
            std::chrono::duration<double, std::micro>(t1 - t0).count() / kSync);
    }

    std::printf("\n(no pass criteria — this probe only measures)\n");
    return 0;
}
