// Raw Win32: is WS_GROUP honoured when it is changed at runtime?
//
// The SDK's radio model reads `Radio::groupStart` live, but the native
// control only ever gets WS_GROUP at creation. This probes the NATIVE
// side on its own, with no SDK involved:
//
//   1. create three radio buttons, NONE with WS_GROUP;
//   2. add WS_GROUP to the MIDDLE one at runtime
//      (SetWindowLong + SWP_FRAMECHANGED);
//   3. click the first one;
//   4. click the middle one;
//   5. read back both.
//
// If the middle one is a separate group natively, clicking it must NOT
// uncheck the first — and then a style rewrite is enough for the SDK.
//
// If the first is still unchecked, WS_GROUP is a CREATION-TIME property
// and the SDK has to rebuild the radio buttons.
#include <windows.h>
#include <cstdio>

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%-70s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

static bool IsChecked(HWND h) {
    return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

int main() {
    // Register the BUTTON class is not needed — it is a built-in.
    HWND parent = CreateWindowExW(0, L"STATIC", L"parent",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 400, 300, nullptr, nullptr,
        GetModuleHandleW(nullptr), nullptr);
    if (!parent) { std::printf("no parent\n"); return 1; }

    auto makeRadio = [&](int y) -> HWND {
        return CreateWindowExW(0, L"BUTTON", L"radio",
            WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
            10, y, 100, 20, parent, nullptr,
            GetModuleHandleW(nullptr), nullptr);
    };

    HWND a = makeRadio(10);
    HWND b = makeRadio(40);
    HWND c = makeRadio(70);

    std::printf("before: a.group=%d b.group=%d c.group=%d\n",
        (int)((GetWindowLongW(a, GWL_STYLE) & WS_GROUP) != 0),
        (int)((GetWindowLongW(b, GWL_STYLE) & WS_GROUP) != 0),
        (int)((GetWindowLongW(c, GWL_STYLE) & WS_GROUP) != 0));

    // Split B into its own group, at runtime.
    LONG st = GetWindowLongW(b, GWL_STYLE);
    SetWindowLongW(b, GWL_STYLE, st | WS_GROUP);
    SetWindowPos(b, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);

    std::printf("after:  a.group=%d b.group=%d c.group=%d\n",
        (int)((GetWindowLongW(a, GWL_STYLE) & WS_GROUP) != 0),
        (int)((GetWindowLongW(b, GWL_STYLE) & WS_GROUP) != 0),
        (int)((GetWindowLongW(c, GWL_STYLE) & WS_GROUP) != 0));

    // Click A, then B.
    SendMessageW(a, BM_CLICK, 0, 0);
    SendMessageW(b, BM_CLICK, 0, 0);

    std::printf("after clicks: a=%d b=%d c=%d\n",
        (int)IsChecked(a), (int)IsChecked(b), (int)IsChecked(c));

    // B is its own group now, so clicking B must NOT uncheck A.
    check(IsChecked(a), "A is still checked after B was clicked (runtime WS_GROUP works)");
    check(IsChecked(b), "B is checked");

    DestroyWindow(parent);
    std::printf("\n%s (%d failure(s))\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
