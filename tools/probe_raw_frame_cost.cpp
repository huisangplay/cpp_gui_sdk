// Raw Win32: how expensive is SWP_FRAMECHANGED, really?
//
// This is the measurement behind DESIGN.md §16.39 — the note that says
// the style-bit helpers are split into a BEHAVIOUR variant (no
// SWP_FRAMECHANGED) and an APPEARANCE variant (with it), because the
// flag costs 10-14x a plain style write.
//
// The measurement is a tight loop: the style bit is toggled off and on
// again, so every iteration does real work (the SDK's own guard would
// skip a no-op, but here the change is always real).
//
// The numbers quoted in DESIGN.md come from this probe.
//
//   BUTTON    302 us/op  with SWP_FRAMECHANGED   23 us/op without
//   STATIC    279 us/op  with                    23 us/op without
//   EDIT      304 us/op  with                    28 us/op without
//   LISTVIEW  370 us/op  with                    22 us/op without
//   TREEVIEW  764 us/op  with                   365 us/op without
#include <windows.h>
#include <commctrl.h>
#include <cstdio>
#include <chrono>

static void setStyle(HWND h, DWORD mask, DWORD value, bool frame) {
    LONG_PTR st = GetWindowLongPtrW(h, GWL_STYLE);
    st = (st & ~mask) | (value & mask);
    SetWindowLongPtrW(h, GWL_STYLE, st);
    if (frame) {
        SetWindowPos(h, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    } else {
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    }
}

template <class F>
static void bench(const char* label, int iters, F&& fn) {
    const auto t0 = std::chrono::steady_clock::now();
    fn();
    const auto t1 = std::chrono::steady_clock::now();
    std::printf("  %-46s %8.3f us / op\n", label,
                std::chrono::duration<double, std::micro>(t1 - t0).count() / iters);
}

static void run(const char* name, const wchar_t* cls, DWORD mask, DWORD on, DWORD off) {
    HWND top = CreateWindowExW(0, L"STATIC", L"",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 500, 400,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    HWND c = CreateWindowExW(0, cls, L"",
        WS_CHILD | WS_VISIBLE, 20, 20, 200, 60,
        top, nullptr, GetModuleHandleW(nullptr), nullptr);

    constexpr int kIters = 20000;
    char buf[160];

    // Warm up.
    for (int i = 0; i < 100; ++i) setStyle(c, mask, off, true);

    std::snprintf(buf, sizeof buf, "%-10s with SWP_FRAMECHANGED", name);
    bench(buf, kIters, [&] {
        for (int i = 0; i < kIters; ++i) {
            setStyle(c, mask, off, true);
            setStyle(c, mask, on, true);
        }
    });

    std::snprintf(buf, sizeof buf, "%-10s without SWP_FRAMECHANGED", name);
    bench(buf, kIters, [&] {
        for (int i = 0; i < kIters; ++i) {
            setStyle(c, mask, off, false);
            setStyle(c, mask, on, false);
        }
    });

    DestroyWindow(top);
}

int main() {
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&icc);

    std::printf("=== cost of SWP_FRAMECHANGED (20000 style toggles each) ===\n\n");
    run("BUTTON", L"BUTTON", WS_TABSTOP, WS_TABSTOP, 0);
    run("STATIC", L"STATIC", SS_RIGHT, SS_RIGHT, SS_LEFT);
    run("EDIT", L"EDIT", ES_PASSWORD, ES_PASSWORD, 0);
    run("TREEVIEW", L"SysTreeView32", TVS_CHECKBOXES, TVS_CHECKBOXES, 0);
    run("LISTVIEW", L"SysListView32", LVS_EX_CHECKBOXES, 0, 0);
    return 0;
}
