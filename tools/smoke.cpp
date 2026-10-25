// tools/smoke.cpp — launch a sample, let it settle, and report whether it
// is still alive and whether its window exists.
//
// Usage: smoke.exe <app.exe> [wait_ms]
//
// This catches the failure that matters most for a GUI sample: the app
// dies during the first layout pass. A crash there shows up as the
// process being gone and no window.
#include <windows.h>
#include <cstdio>
#include <cwchar>

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::fwprintf(stderr, L"usage: smoke <app.exe> [wait_ms]\n");
        return 2;
    }
    int waitMs = (argc > 2) ? _wtoi(argv[2]) : 1500;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(argv[1], nullptr, nullptr, nullptr, FALSE, 0, nullptr,
                        nullptr, &si, &pi)) {
        std::fwprintf(stderr, L"CreateProcess failed: %lu\n", GetLastError());
        return 1;
    }

    HWND hwnd = nullptr;
    for (int i = 0; i < 100 && !hwnd; ++i) {
        Sleep(50);
        hwnd = FindWindowW(L"GuiSdkWindow", nullptr);
    }
    Sleep(waitMs);

    DWORD code = 0;
    BOOL exited = GetExitCodeProcess(pi.hProcess, &code);
    std::fwprintf(stderr, L"hwnd=%p exited=%d code=%lu alive=%d\n",
                  (void*)hwnd, exited, code, WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT);

    // Enumerate the child windows of the top-level window, so a sample
    // that silently lost its controls is visible here.
    if (hwnd) {
        int n = 0;
        struct Ctx { int count; } ctx{ 0 };
        EnumChildWindows(hwnd, [](HWND c, LPARAM p) -> BOOL {
            ((Ctx*)p)->count++;
            return TRUE;
        }, (LPARAM)&ctx);
        n = ctx.count;
        std::fwprintf(stderr, L"child windows = %d\n", n);
    }

    PostMessageW(hwnd, WM_CLOSE, 0, 0);
    WaitForSingleObject(pi.hProcess, 2000);
    if (WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT)
        TerminateProcess(pi.hProcess, 0);
    return 0;
}
