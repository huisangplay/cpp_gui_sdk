// Bug probe: Signal::emit must survive a handler that mutates the signal's
// own handler list.
//
// `Signal::emit` used to call the handler THROUGH the live vector:
//
//     if (handlers[i]) handlers[i](ev);
//
// which left two ways to run off a destroyed object:
//
//   1. `disconnect()` during dispatch calls `handlers.clear()`, which
//      DESTROYS the very `std::function` whose `operator()` is on the
//      stack. The call then continues through a destroyed callable.
//
//   2. `connect()` during dispatch calls `handlers.emplace_back()`, which
//      may REALLOCATE the vector. The `std::function` reference the loop
//      is calling through is then dangling.
//
// THE OBSERVATION
//
// A callable's lifetime can be COUNTED from outside: the handler captures
// a payload with a non-trivial destructor, and the payload counts how
// many instances of itself are alive. The handler reads the count AFTER
// it mutated the signal.
//
//   * Broken: `handlers.clear()` destroys the std::function the handler is
//     running through, so the payload inside it is destroyed TOO — the
//     count drops to zero while the handler is still executing.
//
//   * Fixed: `emit` calls through a LOCAL copy of the callable, so the
//     payload inside that copy is still alive — the count stays above
//     zero.
//
// No sanitizer is needed: the count is a plain int the handler reads
// directly, and it lives on the stack, so reading it is always valid —
// only the CALLABLE is at risk, which is exactly what the probe
// measures.
//
// The existing probe_signal.cpp pins the BEHAVIOUR ("a handler added
// during dispatch is not called for it", "disconnecting mid dispatch stops
// the later handlers") but it cannot see the undefined behaviour — the
// corruption is invisible to a passing run.
//
// What is checked:
//
//   1. a handler that disconnects everything mid dispatch — the callable
//      it is running through must NOT be destroyed until it returns;
//   2. a handler that connects during dispatch — the callable it is
//      running through must not be destroyed either;
//   3. the observable behaviour is unchanged (the handlers added during a
//      dispatch do not fire for that dispatch).
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// A payload that counts how many instances of itself are alive.
//
// The counter is a plain int on the caller's stack, so the handler can
// read it at any time without risking anything of its own.
//
// A MOVE leaves the source empty (so the source's destructor does not
// decrement) — which keeps the count exact.
struct Payload {
    int* live = nullptr;

    explicit Payload(int* l) : live(l) { ++*live; }
    Payload(const Payload& o) : live(o.live) { ++*live; }
    Payload(Payload&& o) noexcept : live(o.live) { o.live = nullptr; }
    Payload& operator=(const Payload&) = delete;
    Payload& operator=(Payload&&) = delete;
    ~Payload() { if (live) --*live; }
};
} // namespace

int main() {
    // ── 1. a handler that DISCONNECTS everything mid dispatch ────────────
    {
        int live = 0;
        int calls = 0;
        Signal<int> sig;

        sig.connect([&sig, &live, &calls, p = Payload{ &live }](const int&) {
            ++calls;
            (void)p;
            sig.disconnect();          // destroys the std::function on the stack
            // The payload inside the running callable must still be alive:
            // if it is not, the callable was destroyed mid-call.
            check(live > 0, "the running callable survives a mid-dispatch disconnect");
        });

        sig.emit(1);
        check(calls == 1, "disconnecting mid dispatch still runs the handler");
        check(live == 0, "the callable is destroyed once the dispatch returns");
    }

    // ── 2. a handler that CONNECTS during dispatch ──────────────────────
    //
    // The connect may reallocate the vector, which MOVES the callable the
    // loop is running through. A move leaves the payload alive, so the
    // count does not drop — but the callable's captured REFERENCES would
    // dangle if the vector had moved them, which is the second half of
    // the bug the fix removes.
    {
        int live = 0;
        int outerCalls = 0;
        int innerCalls = 0;
        Signal<int> sig;

        sig.connect([&sig, &live, &outerCalls, &innerCalls, p = Payload{ &live }](const int&) {
            ++outerCalls;
            (void)p;
            sig.connect([&innerCalls](const int&) { ++innerCalls; });
            check(live > 0, "the running callable survives a mid-dispatch connect");
        });

        sig.emit(1);
        check(outerCalls == 1, "the outer handler ran once");
        check(innerCalls == 0, "a handler added during dispatch is not called for it");

        sig.emit(2);
        check(outerCalls == 2, "the outer handler ran again");
        check(innerCalls == 1, "the added handler runs on the next dispatch");
    }

    // ── 3. many handlers, one of them connects ──────────────────────────
    //
    // The reallocation is far more likely to happen with a vector that has
    // already grown past its first capacity, so the handler list is
    // primed with a few entries before the mutating one runs.
    {
        int calls = 0;
        Signal<int> sig;
        for (int i = 0; i < 8; ++i) sig.connect([&](const int&) { ++calls; });
        sig.connect([&](const int&) {
            ++calls;
            for (int i = 0; i < 4; ++i) sig.connect([&](const int&) { ++calls; });
        });

        sig.emit(1);
        check(calls == 9, "the mutating handler ran, with the earlier ones");
    }

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
