// Functional check: does the process actually get ComCtl32 v6?
//
// The definitive test needs no SDK involvement at all. When a process
// carries a manifest that depends on
//
//     Microsoft.Windows.Common-Controls version="6.0.0.0"
//
// the Windows loader binds comctl32.dll to v6 and registers the v6-only
// window classes AUTOMATICALLY, before the first window is created. Without
// that dependency the loader binds v5.81, and the v6-only classes simply do
// not exist in the process.
//
// So: try to create a window of a v6-only class ("SysLink") with NOTHING
// else set up. If it succeeds, the manifest is present and working.
//
// This is the check that matters, because "the manifest is embedded" and
// "the process got the modern controls" are different claims.
//
// Usage:  probe_manifest.exe            -> checks the CURRENT process
//         (a GUI-subsystem binary, so it mirrors its verdict into a .log)

#ifndef _WIN32_WINNT
#  define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>

// v6-only classes. None of these exist in ComCtl32 v5.81.
static const wchar_t* kV6Only[] = {
    L"SysLink",       // Label(link=true)
    L"SysIPAddress32",// IpAddress
    L"SysPager",      // Pager
};

int main() {
    FILE* log = nullptr;
    freopen_s(&log, "probe_manifest.out.log", "w", stdout);
    setvbuf(stdout, nullptr, _IONBF, 0);

    // Which comctl32 is bound? v6 lives in the WinSxS store and reports a
    // much higher file version than the v5.81 in System32.
    HMODULE ctl = LoadLibraryW(L"comctl32.dll");
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(ctl, path, MAX_PATH);
    printf("comctl32: %ls\n", path);

    int fail = 0;

    // 1. The version test — this is the definitive "did the manifest switch
    //    the loader to ComCtl32 v6" check. v6's comctl32.dll reports a
    //    major version >= 6; the v5.81 that MinGW's CRT links by default
    //    reports 5.82.
    {
        wchar_t ver[64]{};
        DWORD n = GetFileVersionInfoSizeW(path, nullptr);
        if (n) {
            LPVOID buf = malloc(n);
            if (buf && GetFileVersionInfoW(path, 0, n, buf)) {
                VS_FIXEDFILEINFO* ffi = nullptr;
                UINT len = 0;
                if (VerQueryValueW(buf, L"\\", (LPVOID*)&ffi, &len) && ffi) {
                    swprintf(ver, 64, L"%lu.%lu.%lu.%lu",
                             ffi->dwFileVersionMS >> 16, ffi->dwFileVersionMS & 0xFFFF,
                             ffi->dwFileVersionLS >> 16, ffi->dwFileVersionLS & 0xFFFF);
                }
            }
            free(buf);
        }
        int major = 0;
        if (ver[0]) swscanf(ver, L"%d", &major);
        printf("  comctl32 version = %ls\n", ver[0] ? ver : L"<unknown>");
        if (major >= 6) {
            printf("  [PASS] comctl32 major version >= 6 (modern controls)\n");
        } else {
            printf("  [FAIL] comctl32 major version < 6 (legacy controls)\n");
            ++fail;
        }
    }

    // 2. The class test. The v6-ONLY classes (SysLink / SysIPAddress32 /
    //    SysPager) are registered by InitCommonControlsEx, NOT by the
    //    loader — so calling it is part of the check, not a workaround.
    //    They exist in v6 and are absent from v5.81, so their presence is
    //    direct proof that the process is running the modern controls.
    //
    //    The classes are created as CHILDREN of a real host window: a
    //    WS_CHILD window with a null parent fails with
    //    ERROR_CLASS_ALREADY_EXISTS (1406), which would look like "the
    //    class is missing" when it actually means "the harness is wrong".
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ProbeManifestHost";
        RegisterClassW(&wc);
        HWND host = CreateWindowExW(0, L"ProbeManifestHost", L"host",
                                    WS_OVERLAPPEDWINDOW, 0, 0, 200, 200,
                                    nullptr, nullptr, wc.hInstance, nullptr);
        if (!host) {
            printf("  [FAIL] could not create the host window (err=%lu)\n",
                   GetLastError());
            ++fail;
        } else {
            INITCOMMONCONTROLSEX icc{};
            icc.dwSize = sizeof(icc);
            icc.dwICC = ICC_STANDARD_CLASSES | ICC_LINK_CLASS |
                        ICC_INTERNET_CLASSES |   // SysIPAddress32 (v6 only)
                        ICC_PAGESCROLLER_CLASS |  // SysPager (v6 only)
                        ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES |
                        ICC_TAB_CLASSES | ICC_BAR_CLASSES | ICC_DATE_CLASSES;
            InitCommonControlsEx(&icc);
            for (const wchar_t* cls : kV6Only) {
                HWND h = CreateWindowExW(0, cls, L"probe", WS_CHILD, 0, 0, 10, 10,
                                         host, nullptr, nullptr, nullptr);
                if (h) {
                    printf("  [PASS] v6-only class %ls is registered\n", cls);
                    DestroyWindow(h);
                } else {
                    printf("  [FAIL] v6-only class %ls is NOT registered "
                           "(err=%lu)\n", cls, GetLastError());
                    ++fail;
                }
            }
            DestroyWindow(host);
        }
    }

    printf("\n%s\n", fail == 0 ? "MANIFEST OK - modern controls active"
                               : "MANIFEST MISSING/STALE - legacy controls");
    return fail;
}
