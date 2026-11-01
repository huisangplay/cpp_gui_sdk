// Bug probe: the accelerator's command id must fit in 16 bits.
//
// Application::Accelerator::cmd is a `UINT` (32 bits), and
// DispatchAccelerator() sends it as a WM_COMMAND — whose wParam carries
// the id in the LOWORD, so 16 bits is what the dispatcher can see.
//
// The NATIVE table is an array of ACCEL structures, and ACCEL::cmd is a
// WORD. So `a.cmd = (WORD)accelerators[i].cmd;` used to silently drop
// the high bits.
//
// The question this answers: what happens when a caller uses a command
// id above 0xFFFF?
//
//   * The old code truncated it, so the native table held a DIFFERENT
//     id — 0x10001 became 1. A truncated id does not just fail to
//     match: it lands somewhere ELSE in the dispatch space, so Ctrl+D
//     would dispatch whatever command owns id 1.
//
// The fix refuses the accelerator instead of truncating it: the key then
// does nothing, which is a visible and harmless failure rather than a
// silent mis-dispatch. The SDK's own id spaces (MenuBar 5000+,
// Toolbar 3000+, StatusBar 100-200) are all below 0xFFFF, so this only
// bites a caller who picks a larger id — but the model says `UINT`, so
// that is a supported use.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-64s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    Application app;

    // Two accelerators whose ids differ ONLY in the high bits.
    Application::Accelerator small;
    small.vkey  = 'S';
    small.flags = FCONTROL;
    small.cmd   = 0x1001;          // fits in 16 bits

    Application::Accelerator large;
    large.vkey  = 'D';
    large.flags = FCONTROL;
    large.cmd   = 0x10001;         // 65537 — one past the 16-bit range

    app.accelerators = { small, large };
    app.RebuildAccelerators();

    // Read the native table back and look at the ids it holds.
    // CopyAcceleratorTable is the only way to read a HACCEL's contents.
    std::vector<ACCEL> table(8);
    // The MinGW `CopyAcceleratorTable` macro is an __MINGW_NAME_AW wrapper,
    // which mis-expands behind a `::` scope qualifier — so the explicit
    // W-suffixed entry point is called directly.
    const int n = CopyAcceleratorTableW(app.accelTable_, table.data(), 8);
    std::printf("native table holds %d entries\n", n);
    for (int i = 0; i < n; ++i) {
        std::printf("  entry %d: key=%d flags=%02x cmd=%u\n",
                    i, (int)table[i].key, (unsigned)table[i].fVirt,
                    (unsigned)table[i].cmd);
    }

    check(n == 1, "the out-of-range accelerator is SKIPPED, not truncated");
    if (n >= 1) {
        // The entry for 'S' must still carry the id the caller asked for.
        const UINT got = table[0].cmd;
        std::printf("  the 'S' accelerator's id in the native table: %u "
                    "(the model says %u)\n", got, small.cmd);
        check(got == small.cmd,
              "the in-range accelerator keeps its exact command id");
    }
    // And the skipped one must NOT have landed somewhere else in the
    // dispatch space — that is the failure that fires the WRONG command.
    for (int i = 0; i < n; ++i) {
        check(table[i].cmd != 1,
              "the skipped id did not land on another command's id");
    }

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
