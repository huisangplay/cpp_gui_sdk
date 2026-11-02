// Regression probe: the hover bookkeeping survives a static teardown.
//
// THE BUG
//
// The mouse-hover bookkeeping lives in two maps:
//
//     inline std::unordered_map<HWND, bool>& HoverInsideMap() {
//         static std::unordered_map<HWND, bool> m;
//         return m;
//     }
//
// A function-local static with a non-trivial destructor is destroyed
// during the process's teardown, in REVERSE ORDER OF CONSTRUCTION.
//
// The teardown order therefore depended on WHEN the map happened to be
// first touched:
//
//   * A namespace-scope `static Application` is registered for
//     destruction during static initialization -- before main() runs.
//
//   * If the hover map was first touched LATER -- from main(), or from
//     the first mouse move -- it was constructed AFTER that
//     registration, and is therefore destroyed BEFORE it.
//
//   * `~Application` then destroys the windows, which runs WM_DESTROY,
//     which calls `unregisterHWND`, which calls `ForgetHoverState` --
//     which erases from the DESTROYED map.
//
// Measured with instrumentation (the ordering is the whole point):
//
//     [HoverInsideMap DESTROYED]
//     [ForgetHoverState] hwnd=0000000000d6084a
//
// So the erase ran on a freed bucket array. It does not always crash --
// the freed memory usually still holds the old contents -- but it is a
// genuine use-after-free.
//
// The fix keeps the maps on the HEAP, so nothing is registered for
// cleanup and no ordering rule can invalidate them.
//
// WHAT THIS PROBE CHECKS
//
//   1. An Application destroyed by a static destructor does not crash,
//      with the hover maps populated.
//   2. The hover bookkeeping still WORKS: an "inside" flag that is set
//      can still be read back, and forgetting a window clears it.
//
// The crash is checked in a CHILD PROCESS: a heap corruption takes the
// whole process down, so the parent cannot observe it any other way.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>
#include <string>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what.c_str());
    if (ok) ++g_pass; else ++g_fail;
}

// ── the child: the shape that used to use a destroyed map ───────────────
//
// The Application is a NAMESPACE-SCOPE static, so it is registered for
// destruction during static initialization. The hover maps are first
// touched in main(), which is AFTER that registration -- so the maps are
// destroyed BEFORE the Application.
static Label* g_label = nullptr;

struct GlobalHolder {
    Application app;
    std::unique_ptr<VStack> root;
    std::unique_ptr<Window> win;

    GlobalHolder() {
        root = std::make_unique<VStack>();
        auto lbl = std::make_unique<Label>(Label::Options{ .text = L"hello" });
        g_label = lbl.get();
        root->Add(std::move(lbl));
        win = std::make_unique<Window>();
        win->title = L"hover teardown";
        win->size = { 400, 300 };
        win->content = std::move(root);
        win->show(app);
        app.syncAll(*app.windows.front());
    }
};

static GlobalHolder g_holder;

static int RunChild() {
    // Touch the hover maps for the FIRST time here, so they are
    // constructed AFTER `g_holder` was registered for destruction.
    //
    // The first entry has to be the widget's own handle, because that is
    // the one `unregisterHWND` erases during the teardown.
    detail::MarkHoverInside(g_label->hwnd, true);
    detail::MarkHoverTrackingRequested(g_label->hwnd);

    // A lot of other entries, so the map's bucket array is a real heap
    // allocation rather than an empty inline container.
    for (int i = 1; i < 500; ++i) {
        detail::MarkHoverInside((HWND)(UINT_PTR)(0x10000 + i), true);
        detail::MarkHoverTrackingRequested((HWND)(UINT_PTR)(0x10000 + i));
    }

    std::printf("  (the child reached the end of main)\n");
    std::fflush(stdout);
    return 0;
}

// ── the parent ──────────────────────────────────────────────────────────
static void HoverBookkeepingStillWorks() {
    std::printf("the hover bookkeeping still works\n");

    const HWND fake = (HWND)(UINT_PTR)0xABCDEF;

    detail::MarkHoverInside(fake, true);
    check(detail::HoverInside(fake), "an 'inside' flag can be set and read back");

    detail::MarkHoverInside(fake, false);
    check(!detail::HoverInside(fake), "an 'inside' flag can be cleared");

    detail::MarkHoverTrackingRequested(fake);
    check(detail::HoverTrackingRequested(fake),
          "a tracking request can be set and read back");

    detail::ClearHoverTrackingRequested(fake);
    check(!detail::HoverTrackingRequested(fake),
          "a tracking request can be cleared");

    detail::ForgetHoverState(fake);
    check(!detail::HoverInside(fake),
          "forgetting a window clears its hover state");
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--child") {
        return RunChild();
    }

    std::printf("an Application destroyed by the static destructor\n");

    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);

    std::wstring cmd = L"\"";
    cmd += exePath;
    cmd += L"\" --child";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring childCmd = cmd;
    if (!CreateProcessW(nullptr, childCmd.data(), nullptr, nullptr, FALSE,
                        0, nullptr, nullptr, &si, &pi)) {
        check(false, "the child process could not be started");
    } else {
        WaitForSingleObject(pi.hProcess, 30000);
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        std::printf("    the child's exit code is %lu\n", (unsigned long)code);
        check(code == 0, "the child survived the static teardown");
    }

    HoverBookkeepingStillWorks();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
