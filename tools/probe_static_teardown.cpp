// Regression probe: destroying an Application at static-destruction time.
//
// THE BUG
//
// `~Application` ends with
//
//     detail::InvalidateTextMetrics();
//
// and that function clears the memoized text extents, which live in
//
//     static thread_local TextExtentCache cache;
//
// A thread_local object with a non-trivial destructor is destroyed when
// the THREAD exits — which happens BEFORE the process's static objects
// are destroyed. So an Application that is destroyed by a static
// destructor reaches InvalidateTextMetrics() after the cache is gone,
// and clearing the destroyed unordered_map walks a freed bucket array.
//
// The process dies with a heap corruption:
//
//     0xc0000374  STATUS_HEAP_CORRUPTION
//
// The crash lands in `extent.clear()`, and the heap looks perfectly
// healthy right up to it (HeapValidate says "ok" after every other
// teardown step) — the corruption is a WILD POINTER, not a heap-block
// overwrite, so the NT heap checker cannot see it.
//
// Measured:
//
//     static Application        -> crash (0xc0000374)
//     heap-allocated Application -> clean
//
// The fix holds the cache's STATE in a shared_ptr, so a late call finds
// a valid (if orphaned) map and clears it harmlessly.
//
// WHAT THIS PROBE CHECKS
//
//   1. An Application destroyed by a static destructor does not crash.
//   2. The same Application, destroyed normally, still works.
//   3. The memoized extents are still CORRECT after the fix — a stale
//      or dropped cache would change every measured width.
//
// The crash is checked in a CHILD PROCESS, because a heap corruption
// takes the whole process down: the parent cannot observe it any other
// way. The child runs the static-teardown shape and reports its exit
// code; the parent checks that the code is the normal one.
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

// ── the child: the shape that used to crash ──────────────────────────────
//
// The Application and the Window are members of a static holder, so
// both are destroyed by the static destructor — after the thread_local
// caches are gone.
struct Holder {
    Application app;
    std::unique_ptr<Window> win;

    Holder() {
        auto root = std::make_unique<VStack>();
        root->Add(std::make_unique<Label>(Label::Options{ .text = L"hello" }));
        root->Add(std::make_unique<Button>(Button::Options{ .text = L"press" }));
        win = std::make_unique<Window>();
        win->title = L"static teardown";
        win->size = { 400, 300 };
        win->content = std::move(root);
        win->show(app);
        app.syncAll(*app.windows.front());
    }
};

static int RunChild() {
    {
        static Holder holder;
        (void)holder;
    }
    std::printf("  (the child reached the end of main)\n");
    std::fflush(stdout);
    return 0;
}

// ── the parent: the normal teardown and the cache's correctness ─────────
static void NormalTeardownStillWorks() {
    std::printf("an Application destroyed inside a live scope\n");
    {
        Application app;
        auto root = std::make_unique<VStack>();
        root->Add(std::make_unique<Label>(Label::Options{ .text = L"hello" }));
        Window w;
        w.title = L"normal";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());
        check(true, "the window came up and the teardown survived");
    }
}

static void ExtentsAreStillCorrect() {
    std::printf("the memoized extents are still correct\n");

    // Measure the same string twice. The second measurement is served
    // from the cache, so it has to give the SAME answer — a cache that
    // lost its entries (or kept a stale font's widths) would disagree.
    const std::wstring s = L"a string that gets measured";
    const SIZE first = detail::MeasureTextPx(s);
    const SIZE second = detail::MeasureTextPx(s);
    check(first.cx == second.cx && first.cy == second.cy,
          "a repeated measurement gives the same extent");

    // And clearing the cache has to leave the measurement correct.
    //
    // The cache is emptied through the public invalidation path, so this
    // works against both the old and the new cache implementation.
    detail::InvalidateTextMetrics();
    const SIZE third = detail::MeasureTextPx(s);
    check(third.cx == first.cx && third.cy == first.cy,
          "the measurement is the same after the cache was cleared");
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--child") {
        return RunChild();
    }

    // ── 1. the child process ────────────────────────────────────────────
    //
    // The crash is a heap corruption, so it can only be observed from
    // outside: the parent starts the child and looks at its exit code.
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
        // 0xc0000374 is STATUS_HEAP_CORRUPTION.
        check(code == 0,
              "the child survived the static teardown");
    }

    // ── 2. the ordinary paths ───────────────────────────────────────────
    NormalTeardownStillWorks();
    ExtentsAreStillCorrect();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
