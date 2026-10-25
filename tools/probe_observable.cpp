// Regression probe: destroying an Observable from inside its own notify()
// must not read freed memory.
//
// Before the fix, notify() read `shared_->alive[i]` after a handler had
// released the Observable's WatcherMap, which is a use-after-free.
#include "gui.hpp"
#include <cstdio>
#include <memory>

namespace {
struct Model {
    gui::Observable<int> obs{ 1 };
    int fired = 0;
};
} // namespace

int main() {
    auto m = std::make_unique<Model>();
    Model* raw = m.get();
    std::unique_ptr<Model>* holder = &m;

    // The watcher releases the Model (and with it the Observable) while
    // notify() is still running.
    raw->obs.connect([holder](const int&) {
        holder->reset();      // releases the WatcherMap mid-notify
    });

    // This must not touch the released WatcherMap.
    raw->obs.set(2);

    // A second observable must still work afterwards.
    gui::Observable<int> ok{ 7 };
    int seen = 0;
    ok.connect([&seen](const int& v) { seen = v; });
    ok.set(9);

    std::printf("seen=%d (expected 9)\n", seen);
    std::printf("no crash\n");
    return 0;
}
