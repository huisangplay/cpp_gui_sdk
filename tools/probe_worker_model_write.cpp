// Probe: writing a BOUND MODEL from a worker thread.
//
// WHY
//
// `postToUi` exists so that a worker thread does not touch a widget
// directly. But a BOUND MODEL is a third thing: setting it fires the
// widget's watcher closure, which calls the widget's setter -- which
// calls SendMessageW on the widget's HWND.
//
// The widget's HWND belongs to the UI thread. A cross-thread SendMessage
// is MARSHALLED by Windows: the sender BLOCKS until the receiving thread
// pumps the message.
//
// So the two threads have to be running at the same time. If the UI
// thread is WAITING for the worker (the `join()` below -- which is
// exactly what "start a job and wait for it" looks like), the worker is
// waiting for the UI thread and the UI thread is waiting for the worker.
//
// That is a deadlock.
//
// The probe runs BOTH shapes and reports which one hangs:
//
//   A. join() first, then pump  -- the worker sets the model while the
//      UI thread waits for it.
//   B. pump while the worker runs -- the worker sets the model while the
//      UI thread keeps pumping.
//
// It also checks the SPLIT that the first layer introduces:
//
//   * the VALUE is set immediately, on the worker's thread -- so the
//     worker sees its own write right away;
//   * the PUSH into the widget happens on the UI thread -- so no
//     cross-thread SendMessage is ever issued.
#include "gui.hpp"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <thread>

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

// Build a window with a progress bar bound to `value`.
struct Fixture {
    Application app;
    Observable<int> value{ 0 };
    Progress* bar = nullptr;
    // The Window must OUTLIVE the fixture's constructor: `show()` hands the
    // native window to the Application, and a destroyed Window takes its
    // HWND with it -- which would leave the bar with no HWND at all.
    Window win;

    Fixture() {
        auto root = std::make_unique<VStack>();
        auto pb = std::make_unique<Progress>(Progress::Options{
            .minValue = 0, .maxValue = 100 });
        bar = pb.get();
        root->Add(std::move(pb));

        win.title = L"probe";
        win.size = { 400, 200 };
        win.content = std::move(root);
        win.show(app);
        bar->bind(&value);
        Pump(120);
    }

    int NativePos() const {
        return bar->hwnd ? (int)::SendMessageW(bar->hwnd, PBM_GETPOS, 0, 0) : -1;
    }
};

// ── Shape A: the UI thread JOINS the worker ──────────────────────────────
//
// This is what "start the job, then wait for it" looks like. It is also
// what a caller does when the job is started from a button handler and
// the handler then waits for the result.
//
// The worker is given a WATCHDOG: it sets the model from a SECOND
// thread, so a deadlock shows up as "the worker never finished" rather
// than as a hung process.
bool RunJoinShape() {
    Fixture fx;
    std::printf("--- shape A: the UI thread joins the worker ---\n");
    std::printf("model before = %d, bar before = %d\n",
                fx.value.get(), fx.bar->value);

    std::atomic<bool> finished{ false };
    std::atomic<bool> modelSet{ false };

    std::thread worker([&] {
        // The model write is what reaches the widget.
        fx.value.set(42);
        modelSet.store(true);
        finished.store(true);
    });

    // Wait for the worker, but not forever -- a deadlock must be
    // REPORTED, not hang the probe suite.
    const auto start = GetTickCount64();
    while (!finished.load() && GetTickCount64() - start < 2000) {
        Sleep(10);
    }
    const bool hung = !finished.load();
    if (hung) {
        std::printf("  the worker NEVER finished -> DEADLOCK\n");
        // The worker is stuck in a cross-thread SendMessage. Detach it
        // rather than joining it, so the probe can finish.
        worker.detach();
        return false;
    }
    worker.join();
    std::printf("  the worker finished\n");
    // The VALUE was set immediately, on the worker's thread -- so it is
    // already there, without any pumping.
    std::printf("  model set = %s, model = %d\n",
                modelSet.load() ? "yes" : "no", fx.value.get());
    if (fx.value.get() != 42) {
        std::printf("  the model does not hold the worker's value\n");
        return false;
    }
    // The WIDGET has not been pushed yet -- the push is queued for the
    // UI thread, and this thread IS the UI thread but it has not pumped.
    Pump(150);
    std::printf("  after pumping: widget = %d, native = %d\n",
                fx.bar->value, fx.NativePos());
    return fx.bar->value == 42 && fx.NativePos() == 42;
}

// ── Shape B: the UI thread keeps pumping ────────────────────────────────
//
// The worker sets the model while the UI thread stays in its message
// loop -- which is the shape `postToUi` exists for.
bool RunPumpShape() {
    Fixture fx;
    std::printf("--- shape B: the UI thread keeps pumping ---\n");
    std::printf("model before = %d, bar before = %d\n",
                fx.value.get(), fx.bar->value);

    std::atomic<bool> finished{ false };
    std::thread worker([&] {
        fx.value.set(42);
        finished.store(true);
    });

    const auto start = GetTickCount64();
    while (!finished.load() && GetTickCount64() - start < 2000) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
    if (!finished.load()) {
        std::printf("  the worker NEVER finished -> DEADLOCK\n");
        worker.detach();
        return false;
    }
    worker.join();
    Pump(150);
    std::printf("  the worker finished\n");
    std::printf("  model = %d, widget = %d, native = %d\n",
                fx.value.get(), fx.bar->value, fx.NativePos());
    return fx.bar->value == 42 && fx.NativePos() == 42;
}

// ── Shape C: many worker writes, none of them deadlocking ──────────────
//
// The single-write shape can hide a bug that only shows up under load:
// a worker that writes the model in a loop while the UI thread waits for
// it. Every one of those writes has to complete.
bool RunBurstShape() {
    Fixture fx;
    std::printf("--- shape C: the worker writes the model in a loop ---\n");

    constexpr int kWrites = 500;
    std::atomic<int> done{ 0 };

    std::thread worker([&] {
        for (int i = 0; i < kWrites; ++i) {
            fx.value.set(i);
            done.fetch_add(1);
        }
    });

    const auto start = GetTickCount64();
    while (done.load() < kWrites && GetTickCount64() - start < 5000) {
        Sleep(5);
    }
    if (done.load() < kWrites) {
        std::printf("  only %d of %d writes finished -> DEADLOCK\n",
                    done.load(), kWrites);
        worker.detach();
        return false;
    }
    worker.join();
    Pump(200);
    std::printf("  all %d writes finished; model = %d, widget = %d, native = %d\n",
                kWrites, fx.value.get(), fx.bar->value, fx.NativePos());
    // The bar's range is 0..100, so the LAST write is clamped — and the
    // clamped value is written back into the model, which is the SDK's
    // rule for a bound widget: the model owns the value, and the widget
    // says what the value really is.
    //
    // What matters here is that all the writes COMPLETED — a deadlock
    // would show up as "the worker never finished" — and that the widget
    // and the native control agree.
    return fx.bar->value == 100 && fx.NativePos() == 100;
}

// ── Shape D: the value is readable immediately on the worker ───────────
//
// The split the first layer introduces: the VALUE lands at once, so a
// worker can read back what it just wrote without waiting for the UI
// thread.
bool RunImmediateReadShape() {
    Fixture fx;
    std::printf("--- shape D: the worker reads its own write back ---\n");

    std::atomic<int> readBack{ -1 };
    std::thread worker([&] {
        fx.value.set(7);
        readBack.store(fx.value.get());
    });
    worker.join();
    std::printf("  the worker read back %d\n", readBack.load());
    return readBack.load() == 7;
}

} // namespace

int main() {
    int failures = 0;

    const bool joinOk = RunJoinShape();
    std::printf("  %s\n", joinOk
        ? "a worker-thread model write works while the UI thread joins"
        : "a worker-thread model write DEADLOCKS against a join");
    if (!joinOk) ++failures;

    const bool pumpOk = RunPumpShape();
    std::printf("  %s\n", pumpOk
        ? "a worker-thread model write works while the UI thread pumps"
        : "a worker-thread model write does NOT work even while pumping");
    if (!pumpOk) ++failures;

    const bool burstOk = RunBurstShape();
    std::printf("  %s\n", burstOk
        ? "a burst of worker-thread model writes completes"
        : "a burst of worker-thread model writes DEADLOCKS");
    if (!burstOk) ++failures;

    const bool readOk = RunImmediateReadShape();
    std::printf("  %s\n", readOk
        ? "the worker sees its own model write immediately"
        : "the worker does NOT see its own model write immediately");
    if (!readOk) ++failures;

    std::printf("\n%s (%d failure(s))\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
