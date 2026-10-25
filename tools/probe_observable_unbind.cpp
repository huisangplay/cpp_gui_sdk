// Functional probe: a Binding must not write out of bounds when the
// Observable it watches is DESTROYED while a COPY of it is still alive.
//
// The watcher table lives in a `std::shared_ptr<WatcherMap>` that every
// copy of an Observable SHARES. `Widget::watch` keeps only a `weak_ptr`
// to that table.
//
// When the Observable that registered the watcher is destroyed, it CLEARS
// the table:
//
//     ~Observable() {
//         shared_->orphaned = true;
//         shared_->slots.clear();   // <- now size 0
//         shared_->alive.clear();   // <- now size 0
//     }
//
// Normally that also drops the last `shared_ptr`, so the table object dies
// and a later `weak.lock()` returns null — the unbind is a harmless
// no-op.
//
// But if ANY copy of the Observable is still alive, the table survives with
// its vectors EMPTIED. The Binding's destructor then runs:
//
//     b.unbind = [weak, id] {
//         if (auto sp = weak.lock()) {   // <- succeeds: table still alive
//             sp->alive[id] = false;     // <- index into an EMPTY vector
//             sp->slots[id] = nullptr;   // <- and again
//         }
//     };
//
// `id` is now out of bounds. That is a heap write past the end of two
// vectors — silent corruption in a release build, an abort under
// _GLIBCXX_ASSERTIONS.
//
// The probe is built with -D_GLIBCXX_ASSERTIONS so the out-of-bounds
// access aborts loudly instead of silently corrupting the heap.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-52s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    auto obs = std::make_unique<Observable<int>>(1);

    // A copy keeps the watcher table alive after `obs` is destroyed.
    auto copy = std::make_unique<Observable<int>>(*obs);

    // The widget watches the original.
    auto lbl = std::make_unique<Label>();
    lbl->watch(obs.get(), [](const int& v) { (void)v; });
    check(true, "the watcher was registered");

    // The original dies. The table survives (the copy holds it) but its
    // vectors are emptied.
    obs.reset();
    check(true, "the original observable died, the table survived");

    // Now the widget dies. Its Binding's unbind writes into the emptied
    // vectors. With _GLIBCXX_ASSERTIONS this aborts.
    lbl.reset();

    check(true, "the widget died after the observable, no crash");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
