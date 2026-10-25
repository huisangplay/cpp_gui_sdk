// Functional probe: Signal::emit must survive a handler that mutates the
// signal's own handler list.
//
// A handler that connects or disconnects during dispatch changes
// `handlers.size()` while the loop is reading it. The old loop cached the
// size up front (`const size_t n = handlers.size()`), which is safe for
// the shrink case only because of the `i >= handlers.size()` guard.
//
// The dangerous direction is a handler that ADDS a new handler: the new
// one is not called for the current emit (the count was snapshotted), but
// the vector may reallocate while the loop holds no reference — the loop
// re-reads `handlers[i]` each time, so that is fine.
//
// The genuinely broken case is a handler that CONNECTS and then the loop
// calls the freshly-added handler in the same dispatch, because the
// snapshot count would have been computed before the add. That is
// unspecified and would surprise a caller, so the probe pins the behaviour
// down: a handler added during dispatch is NOT called for that dispatch.
//
// The probe also checks that a handler that DISCONNECTS everyone mid
// dispatch does not read past the end.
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
    // ── A handler that connects during dispatch ──────────────────────────
    {
        int outerCalls = 0;
        int innerCalls = 0;

        Signal<int> sig;
        sig.connect([&](const int&) {
            ++outerCalls;
            sig.connect([&](const int&) { ++innerCalls; });
        });

        sig.emit(1);
        check(outerCalls == 1, "the outer handler ran once");
        check(innerCalls == 0, "a handler added during dispatch is not called for it");

        // The next emit runs both.
        sig.emit(2);
        check(outerCalls == 2, "the outer handler ran again");
        check(innerCalls == 1, "the added handler runs on the next dispatch");
    }

    // ── A handler that disconnects everything mid dispatch ──────────────
    {
        int calls = 0;
        Signal<int> sig;
        sig.connect([&](const int&) { ++calls; });
        sig.connect([&](const int&) {
            ++calls;
            sig.disconnect();          // clears the whole list
        });
        sig.connect([&](const int&) { ++calls; });

        sig.emit(1);
        // The third handler must NOT run: the list was cleared before the
        // loop reached it. And the loop must not read past the end.
        check(calls == 2, "disconnecting mid dispatch stops the later handlers");

        sig.emit(2);
        check(calls == 2, "the cleared signal stays quiet");
    }

    // ── A handler that disconnects ITSELF ────────────────────────────────
    {
        int calls = 0;
        Signal<int> sig;
        auto* slot = new int(0);      // keeps the capture alive & simple
        sig.connect([&](const int&) {
            ++calls;
            sig.disconnect();         // clears everything, including this one
        });
        sig.connect([&](const int&) { ++calls; });
        delete slot;

        sig.emit(1);
        check(calls == 1, "a self-disconnect stops the dispatch immediately");
    }

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
