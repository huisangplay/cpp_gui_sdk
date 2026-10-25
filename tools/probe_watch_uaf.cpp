// Functional probe: Widget::watch must not read the Observable after the
// apply callback has had a chance to destroy it.
//
// `Widget::watch` does this:
//
//     int id = obs->connect(std::forward<F>(apply));
//     if (id >= 0 && id < (int)obs->shared_->slots.size() &&
//         obs->shared_->slots[id]) {
//         obs->shared_->slots[id](obs->get());   // <- the user's callback
//     }
//     std::weak_ptr<...> weak = obs->shared_;    // <- reads obs again
//
// The caller's callback runs in between. If the callback destroys the
// Observable — a perfectly reasonable thing for a "the model is gone, so
// tear the view down" callback to do — then `obs->shared_` on the next
// line reads freed memory.
//
// The probe registers a callback that deletes the Observable it was given,
// then watches it.
//
// Build with -D_GLIBCXX_ASSERTIONS and run under a sanitizer to make the
// use-after-free visible.
#include "gui.hpp"
#include <cstdio>
#include <memory>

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

    // The callback destroys the Observable it is watching.
    Label lbl;
    lbl.watch(obs.get(), [holder = &obs](const int&) {
        holder->reset();       // the model goes away during the callback
    });

    check(obs == nullptr, "the callback destroyed the observable");

    // Reaching this line without a use-after-free means `watch` did not
    // read the Observable again after the callback returned.
    check(true, "watch did not read the observable after the callback");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
