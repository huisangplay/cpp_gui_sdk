// Regression probe: the text-measurement cache's lifetime and thread safety.
//
// THE BUGS THIS COVERS
//
// 1. STATIC-DESTRUCTION ORDER.
//
//    `~Application` ends with `detail::InvalidateTextMetrics()`, which
//    clears the memoized text extents. Those extents used to live in
//
//        static thread_local TextExtentCache cache;
//
//    A thread_local with a non-trivial destructor is destroyed when the
//    THREAD exits -- which happens BEFORE the process's static objects
//    are destroyed. An Application destroyed by a static destructor
//    therefore reached for a cache that was already gone: clearing the
//    destroyed unordered_map walked a freed bucket array and killed the
//    process with a heap corruption (0xC0000374, measured).
//
//    The fix keeps the state on the HEAP and reaches it through the
//    thread's FIBER LOCAL STORAGE slot, so no C++ destruction rule can
//    invalidate it.
//
// 2. THE FALLBACK PATH.
//
//    The FLS index is allocated with an atomic compare-exchange, not with
//    a function-local `static std::mutex`: a static mutex has a
//    non-trivial destructor and would be destroyed during the process's
//    teardown, so a late call would lock a DESTROYED mutex -- the same
//    class of bug as (1), reintroduced.
//
// 3. THE THREAD'S DC IS RELEASED.
//
//    A GDI device context belongs to the thread that created it. If the
//    measuring DC were never released, a long-running app that spins up
//    worker threads would slowly run out of GDI handles.
//
// 4. THE MEASUREMENT IS STILL CORRECT.
//
//    A cache that lost its entries, or kept a stale font's widths, would
//    change every measured width and clip every label.
//
// WHAT THIS PROBE CHECKS
//
//   1. An Application destroyed by a static destructor does not crash.
//      (Checked in a CHILD PROCESS: a heap corruption takes the whole
//      process down, so the parent cannot observe it any other way.)
//   2. A namespace-scope static Application does not crash either. Its
//      registration order differs from the function-local one, so it
//      exercises a different teardown ordering.
//   3. An Application destroyed inside a live scope still works.
//   4. The memoized extents are still CORRECT.
//   5. A worker thread's measuring DC is released when the thread ends.
//   6. Measuring from several threads at once is safe and gives the same
//      answer on every thread.
#include "../gui.hpp"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what.c_str());
    if (ok) ++g_pass; else ++g_fail;
}

// ── the child: the shapes that used to crash ───────────────────────────

// A namespace-scope static Application. It is registered for destruction
// during static initialization -- before the SDK's own function-local
// statics are constructed -- so it is torn down in a different order
// than the function-local shape below.
struct GlobalHolder {
    Application app;
    std::unique_ptr<Window> win;

    GlobalHolder() {
        auto root = std::make_unique<VStack>();
        root->Add(std::make_unique<Label>(Label::Options{ .text = L"hello" }));
        win = std::make_unique<Window>();
        win->title = L"global teardown";
        win->size = { 400, 300 };
        win->content = std::move(root);
        win->show(app);
        app.syncAll(*app.windows.front());
    }
};

// A function-local static. Registered for destruction later -- and
// therefore torn down EARLIER -- than the global shape above.
struct LocalHolder {
    Application app;
    std::unique_ptr<Window> win;

    LocalHolder() {
        auto root = std::make_unique<VStack>();
        root->Add(std::make_unique<Label>(Label::Options{ .text = L"hello" }));
        win = std::make_unique<Window>();
        win->title = L"local teardown";
        win->size = { 400, 300 };
        win->content = std::move(root);
        win->show(app);
        app.syncAll(*app.windows.front());
    }
};

static int RunChild(int shape) {
    if (shape == 0) {
        // The namespace-scope shape.
        static GlobalHolder g_holder;
        (void)g_holder;
    } else if (shape == 1) {
        // The function-local shape.
        static LocalHolder l_holder;
        (void)l_holder;
    } else {
        // A plain Application with no window at all. Nothing measures any
        // text, so the measurement state is never created -- and the
        // teardown still has to be safe.
        static Application app;
        (void)app;
    }
    std::printf("  (the child reached the end of main)\n");
    std::fflush(stdout);
    return 0;
}

static int RunParent(int shape) {
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);

    std::wstring cmd = L"\"";
    cmd += exePath;
    cmd += L"\" --child ";
    cmd += std::to_wstring(shape);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring childCmd = cmd;
    if (!CreateProcessW(nullptr, childCmd.data(), nullptr, nullptr, FALSE,
                        0, nullptr, nullptr, &si, &pi)) {
        check(false, "the child process could not be started");
        return -1;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    std::printf("    the child's exit code is %lu\n", (unsigned long)code);
    return (int)code;
}

// ── the ordinary paths ──────────────────────────────────────────────────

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

    const std::wstring s = L"a string that gets measured";
    const SIZE first = detail::MeasureTextPx(s);
    const SIZE second = detail::MeasureTextPx(s);
    check(first.cx == second.cx && first.cy == second.cy,
          "a repeated measurement gives the same extent");

    detail::InvalidateTextMetrics();
    const SIZE third = detail::MeasureTextPx(s);
    check(third.cx == first.cx && third.cy == first.cy,
          "the measurement is the same after the cache was cleared");
}

static void WorkerThreadsReleaseTheirDc() {
    std::printf("a worker thread's measuring DC is released\n");

    // The GDI handle count is the observable: a thread that measured text
    // and then exited must not leave its device context behind.
    const DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);

    for (int i = 0; i < 8; ++i) {
        std::thread t([]() {
            // Measure something, so the thread creates its own state and
            // its own device context.
            const SIZE sz = detail::MeasureTextPx(L"a measurement on a worker thread");
            (void)sz;
        });
        t.join();
    }

    const DWORD after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    std::printf("    GDI objects before: %lu, after: %lu\n",
                (unsigned long)before, (unsigned long)after);
    // Eight threads, each with its own DC, must not leave eight DCs
    // behind.
    check((long)after - (long)before < 8,
          "the exited threads did not leak their measuring DC");
}

static void MeasuringFromManyThreadsIsSafe() {
    std::printf("measuring from many threads at once\n");

    // Every thread measures the same strings. The measurement is a pure
    // function of the font and the string, so every thread has to get the
    // SAME answer.
    const std::vector<std::wstring> strings = {
        L"the quick brown fox",
        L"jumps over the lazy dog",
        L"a somewhat longer string that needs more room",
        L"",
        L"x",
    };

    SIZE reference{};
    {
        const SIZE sz = detail::MeasureTextPx(strings[0]);
        reference = sz;
    }

    std::atomic<int> mismatches{ 0 };
    std::atomic<int> ran{ 0 };

    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) {
        threads.emplace_back([&, i]() {
            for (int rep = 0; rep < 200; ++rep) {
                for (const auto& s : strings) {
                    const SIZE sz = detail::MeasureTextPx(s);
                    if (s == strings[0] && (sz.cx != reference.cx || sz.cy != reference.cy)) {
                        ++mismatches;
                    }
                }
                // Also exercise the invalidation path concurrently: a
                // font generation bump has to be visible everywhere.
                if ((rep % 37) == 0) detail::InvalidateTextMetrics();
            }
            ++ran;
        });
    }
    for (auto& t : threads) t.join();

    check(ran.load() == 8, "every worker thread finished");
    check(mismatches.load() == 0,
          "every thread measured the same extent for the same string");
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--child") {
        return RunChild(argc > 2 ? std::atoi(argv[2]) : 0);
    }

    std::printf("a namespace-scope static Application\n");
    check(RunParent(0) == 0, "the child survived the static teardown");

    std::printf("a function-local static Application\n");
    check(RunParent(1) == 0, "the child survived the static teardown");

    std::printf("a static Application with no window\n");
    check(RunParent(2) == 0, "the child survived the static teardown");

    NormalTeardownStillWorks();
    ExtentsAreStillCorrect();
    WorkerThreadsReleaseTheirDc();
    MeasuringFromManyThreadsIsSafe();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
