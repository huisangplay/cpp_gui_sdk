// Functional probe: Observable's copy and move semantics.
//
// `Observable` holds a `std::shared_ptr<WatcherMap>` that every watcher
// registers in. The default copy constructor would make two Observables
// SHARE one watcher table, and the destructor then became a landmine:
//
//     ~Observable() {
//         shared_->orphaned = true;
//         shared_->slots.clear();   // <- the SHARED table is emptied
//         shared_->alive.clear();
//     }
//
// So destroying the original silently orphaned the copy: the copy kept its
// value but stopped notifying.
//
// Worse, if any copy was still alive, the table survived with its vectors
// EMPTIED, and a `Binding`'s unbind then wrote `alive[id]` into an empty
// vector — a heap write out of bounds.
//
// The fixed semantics:
//
//   * A COPY gets a fresh, empty watcher table. The watchers stay with the
//     Observable they were registered on. Destroying one Observable can
//     never affect another.
//   * A MOVE carries the watcher table along with the value, so a model
//     that is moved still notifies the widgets bound to it.
//
// The probe checks all of that.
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
    // ── Copy: independent tables ─────────────────────────────────────────
    {
        Observable<int> original{ 1 };
        int seen = -1;
        original.connect([&](const int& v) { seen = v; });

        Observable<int> copy = original;

        // The copy carries the VALUE...
        check(copy.get() == 1, "the copy carries the value");

        // ...but not the watchers. The original's watcher stays with the
        // original.
        copy.set(5);
        check(seen == -1, "the copy does not fire the original's watchers");

        // The original still notifies its own watcher.
        original.set(9);
        check(seen == 9, "the original still notifies after the copy");

        // The copy is still usable and still has its own (empty) table.
        copy.set(11);
        check(copy.get() == 11, "the copy is independently usable");
        check(seen == 9, "the copy still does not fire the original's watcher");
    }

    // ── Copy: destroying the original must not orphan the copy ───────────
    {
        Observable<int> original{ 1 };
        Observable<int> copy = original;

        int seen = -1;
        // A watcher registered against the COPY.
        copy.connect([&](const int& v) { seen = v; });

        {
            Observable<int> scoped = original;    // another copy
            scoped.set(3);
        }                                        // scoped dies

        copy.set(42);
        check(seen == 42, "the copy still notifies after a sibling died");
    }

    // ── Move: the watcher table travels with the value ───────────────────
    {
        Observable<int> original{ 1 };
        int seen = -1;
        original.connect([&](const int& v) { seen = v; });

        Observable<int> moved = std::move(original);

        moved.set(77);
        check(seen == 77, "a moved observable still notifies its watchers");

        // The moved-from observable must stay usable (not a null
        // shared_ptr dereference).
        int seen2 = -1;
        original.connect([&](const int& v) { seen2 = v; });
        original.set(88);
        check(seen2 == 88, "the moved-from observable is still usable");
    }

    // ── Assignment ───────────────────────────────────────────────────────
    {
        Observable<int> a{ 1 };
        int seen = -1;
        a.connect([&](const int& v) { seen = v; });

        Observable<int> b{ 2 };
        b = a;                                  // copy-assign
        check(b.get() == 1, "copy-assignment carries the value");

        a.set(3);
        check(seen == 3, "the assigned-from observable still notifies");

        // Move-assignment follows std::vector semantics: the destination
        // takes over the source's VALUE and its watcher table. The
        // destination's own old watchers go away with the old table.
        Observable<int> c{ 4 };
        int seenC = -1;
        c.connect([&](const int& v) { seenC = v; });

        c = std::move(a);                       // move-assign
        check(c.get() == 3, "move-assignment carries the value");

        c.set(5);
        check(seen == 5, "move-assignment carries the watchers too");

        // The destination's OLD watchers are gone with the old table — they
        // were replaced, not merged. Merging would be unsafe: the source's
        // Bindings address slots by index in the source's table, so a
        // merged slot could never be unbound correctly.
        check(seenC == -1, "the destination's replaced watchers stopped firing");
    }

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
