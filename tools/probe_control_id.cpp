// probe_control_id — the owner-draw control-ID allocator must not hand out an
// ID that collides with the SDK's own WM_COMMAND ranges, even after the
// counter wraps.
//
// Background. Image is an SS_OWNERDRAW static, and Win32 delivers WM_DRAWITEM
// to the PARENT with the control's ID in wParam. CreateWindowDip passes
// hMenu = nullptr, which gives ID 0 — and 0 cannot identify anything, so every
// Image rendered blank. A plain counter from 0x8000 fixed that.
//
// A counter is only safe if it cannot collide with the ID ranges the SDK
// already dispatches on:
//
//     StatusBar  100-200
//     Toolbar    3000+
//     MenuBar    5000+
//     (Image)    0x8000+
//
// The counter is a plain `int` incremented forever, so an application that
// creates enough Images walks it past 0xFFFF. The ID reaches Win32 as
// `reinterpret_cast<HMENU>((INT_PTR)id)`, and WM_COMMAND/WM_DRAWITEM carry it
// in a WORD (wParam's LOWORD) — so past 0xFFFF the value the dispatcher sees is
// no longer the value that was allocated, and past INT_MAX the increment is
// undefined behaviour.
//
// This probe pins the two properties that matter:
//
//   1. Allocated IDs are unique and in range.
//   2. The allocator does not collide with the reserved low ranges, and does
//      not overflow, no matter how many widgets ask.
#include "gui.hpp"
#include <cstdio>
#include <set>
#include <limits>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    std::printf("the allocator hands out usable control ids\n");

    std::set<int> seen;
    int lowest = std::numeric_limits<int>::max();
    int highest = std::numeric_limits<int>::min();
    bool dup = false;

    for (int i = 0; i < 5000; ++i) {
        const int id = detail::NextControlId();
        if (!seen.insert(id).second) dup = true;
        if (id < lowest) lowest = id;
        if (id > highest) highest = id;
    }

    std::printf("    (5000 ids, range %d..%d)\n", lowest, highest);
    check(!dup, "no id is handed out twice");
    check(lowest > 0, "no id is zero or negative (0 means 'no id' to Win32)");
    check(highest <= 0xFFFF,
          "every id fits in the WORD that WM_COMMAND/WM_DRAWITEM carry");

    // The SDK dispatches WM_COMMAND on these ranges; an Image id inside one
    // would be indistinguishable from a StatusBar/Toolbar/MenuBar command.
    auto inReserved = [](int id) {
        return (id >= 100 && id <= 200) ||      // StatusBar
               (id >= 3000 && id < 5000) ||     // Toolbar
               (id >= 5000 && id < 0x8000);     // MenuBar
    };
    int reserved = 0;
    for (int id : seen) if (inReserved(id)) ++reserved;
    check(reserved == 0, "no id lands in a reserved WM_COMMAND range");

    std::printf("\nthe counter stays inside the usable window over time\n");
    {
        // Ask for far more than the 0x8000-wide window can hold in one go and
        // confirm the allocator still returns in-range, non-colliding values.
        // A raw incrementing counter fails here by walking past 0xFFFF.
        int outOfRange = 0;
        int collide = 0;
        for (int i = 0; i < 40000; ++i) {
            const int id = detail::NextControlId();
            if (id <= 0 || id > 0xFFFF) ++outOfRange;
            if (inReserved(id)) ++collide;
        }
        std::printf("    (40000 more ids: %d out of range, %d in reserved ranges)\n",
                    outOfRange, collide);
        check(outOfRange == 0, "ids stay in the 1..0xFFFF window indefinitely");
        check(collide == 0, "and never drift into a reserved range");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
