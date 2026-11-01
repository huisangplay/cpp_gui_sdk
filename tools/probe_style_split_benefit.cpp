// Probe: what does the style-bit split actually SAVE?
//
// `detail::ApplyStyleBits` was split:
//
//   * ApplyStyleBits      — BEHAVIOUR bits, no SWP_FRAMECHANGED
//   * ApplyStyleBitsFrame — APPEARANCE bits, with SWP_FRAMECHANGED
//
// SWP_FRAMECHANGED costs 10-14x a plain style write (measured on raw
// Win32 — see tools/probe_raw_frame_cost.cpp). So the split saves that
// premium on every behaviour-bit change.
//
// This probe measures it at the SDK level: it toggles a behaviour bit and
// an appearance bit on a live control and times the sync.
//
// The comparison is against the OLD behaviour (both bits paying the
// premium), computed from the raw numbers the SDK now uses.
#include "gui.hpp"
#include <cstdio>
#include <chrono>

using namespace gui;

namespace {
void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
}
} // namespace

int main() {
    Application app;
    constexpr int kIters = 3000;

    // ---- a BEHAVIOUR bit: ES_NUMBER on an Edit ----
    {
        Window window;
        window.title = L"behaviour";
        window.size = { 500, 300 };
        auto root = std::make_unique<VStack>();
        VStack* rootPtr = root.get();
        auto* e = new Edit(Edit::Options{});
        root->Add(std::unique_ptr<Edit>(e));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kIters; ++i) {
            e->number = (i % 2) == 0;
            app.RequestSync(rootPtr);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
        std::printf("  ES_NUMBER toggled %d times : %8.2f us / change\n", kIters, us / kIters);
    }

    // ---- an APPEARANCE bit: ES_PASSWORD on an Edit ----
    {
        Window window;
        window.title = L"appearance";
        window.size = { 500, 300 };
        auto root = std::make_unique<VStack>();
        VStack* rootPtr = root.get();
        auto* e = new Edit(Edit::Options{});
        root->Add(std::unique_ptr<Edit>(e));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kIters; ++i) {
            e->password = (i % 2) == 0;
            app.RequestSync(rootPtr);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
        std::printf("  ES_PASSWORD toggled %d times: %8.2f us / change\n", kIters, us / kIters);
    }

    return 0;
}
