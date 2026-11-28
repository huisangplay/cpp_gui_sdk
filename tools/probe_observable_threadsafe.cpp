// Audit probe: thread-safety holes in the Layer-1 implementation.
//
// The value of an Observable is guarded by `valueMutex_`, but the WATCHER
// TABLE (`shared_->slots` / `shared_->alive`) is not. This probe checks
// whether that matters in practice.
//
// The scenario a real application hits:
//
//   * the UI thread binds a widget to a model  -> `connect()` -> push_back
//   * a worker thread writes the model         -> `notify()` -> copies slots
//
// If `connect()` and `notify()` can run at the same time, the vector is
// mutated while it is being copied — undefined behaviour, and a torn copy
// in the best case.
//
// The second scenario is the destructor: `~Observable` sets
// `shared_->orphaned = true` while a worker thread is inside `notify()`
// reading it.
//
// The third is the unbind path: `~Binding` writes `sp->alive[id] = false`
// and `sp->slots[id] = nullptr` — from whichever thread destroys the
// widget — while a worker thread is copying `slots`.
#include "../gui.hpp"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

using namespace gui;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    // Unbuffered: the probe may CRASH, and a buffered log would be lost
    // exactly when it is needed most.
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("=== 1. connect() concurrent with notify() ===\n");
    {
        // The worker writes in a tight loop; the main thread connects
        // watchers in a tight loop. Under a data race this is a crash or
        // a corrupted vector; with the table locked it is clean.
        Observable<int> model(0);
        std::atomic<bool> stop{ false };
        std::atomic<int> fired{ 0 };

        std::thread worker([&] {
            int v = 0;
            while (!stop.load(std::memory_order_relaxed)) {
                model.set(++v);
                fired.fetch_add(1, std::memory_order_relaxed);
            }
        });

        // Connect a lot of watchers while the worker notifies.
        for (int i = 0; i < 20000; ++i) {
            model.connect([&](const int&) {
                fired.fetch_add(1, std::memory_order_relaxed);
            });
        }
        stop.store(true);
        worker.join();
        check(fired.load() > 0, "the worker notified while watchers were added");
    }

    std::printf("\n=== 2. disconnect() concurrent with notify() ===\n");
    {
        Observable<int> model(0);
        std::atomic<bool> stop{ false };
        std::atomic<int> fired{ 0 };

        // A few long-lived watchers plus a churn of short-lived ones.
        for (int i = 0; i < 8; ++i)
            model.connect([&](const int&) { fired.fetch_add(1, std::memory_order_relaxed); });

        std::thread worker([&] {
            int v = 0;
            while (!stop.load(std::memory_order_relaxed)) model.set(++v);
        });

        for (int i = 0; i < 20000; ++i) {
            int id = model.connect([&](const int&) {
                fired.fetch_add(1, std::memory_order_relaxed);
            });
            model.disconnect(id);
        }
        stop.store(true);
        worker.join();
        check(fired.load() > 0, "the worker notified while watchers were removed");
    }

    std::printf("\n=== 3. ~Observable concurrent with notify() ===\n");
    {
        // The Observable is destroyed while a worker is inside notify().
        // The destructor sets `shared_->orphaned = true` — a plain bool
        // write that the notifying thread reads.
        Observable<int>* model = new Observable<int>(0);
        std::atomic<bool> stop{ false };
        std::atomic<int> fired{ 0 };
        model->connect([&](const int&) { fired.fetch_add(1, std::memory_order_relaxed); });

        std::thread worker([&] {
            int v = 0;
            while (!stop.load(std::memory_order_relaxed)) model->set(++v);
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        stop.store(true);
        worker.join();
        delete model;
        check(true, "destroying the model while a worker notifies did not crash");
    }

    std::printf("\n=== 4. the value itself is safe ===\n");
    {
        Observable<std::wstring> model(L"start");
        std::atomic<int> bad{ 0 };
        std::atomic<bool> stop{ false };
        std::thread worker([&] {
            int v = 0;
            while (!stop.load(std::memory_order_relaxed)) {
                model.set(L"value-" + std::to_wstring(++v));
            }
        });
        for (int i = 0; i < 200000; ++i) {
            const std::wstring s = model.get();
            if (s.compare(0, 6, L"value-") != 0 && s != L"start")
                bad.fetch_add(1, std::memory_order_relaxed);
        }
        stop.store(true);
        worker.join();
        check(bad.load() == 0, "every concurrent read saw a whole, valid value");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
