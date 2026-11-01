// Raw Win32 check: is a MULTILINE edit a tab stop?
//
// The SDK's traversal walks the tab order with GetNextDlgTabItem(), and
// a multiline edit INSERTS a tab character when it has the focus. So
// the two rules can collide:
//
//   * if the multiline edit is a tab stop, the traversal LANDS on it,
//     and then Tab inside it inserts a character instead of moving on —
//     so the user is stuck forward-navigating;
//   * if it is not a tab stop, the traversal steps over it, and the field
//     is unreachable by keyboard.
//
// This probe measures what NATIVE Win32 does, so the SDK can decide
// which of the two to implement.
//
// The layout: a button, a multiline edit, and another button. The
// multiline edit's WS_TABSTOP bit is set in the first case and cleared
// in the second, and the tab order is walked in both.
#include <windows.h>
#include <cstdio>

static void walk(HWND top, HWND from, const char* label) {
    std::printf("%s\n   order:", label);
    HWND cur = from;
    for (int guard = 0; guard < 6; ++guard) {
        HWND next = ::GetNextDlgTabItem(top, cur, FALSE);
        if (!next || next == cur) break;
        wchar_t cap[32] = {};
        ::GetWindowTextW(next, cap, 32);
        std::printf(" %ls", cap);
        cur = next;
    }
    std::printf("\n");
}

static void scenario(const char* label, bool tabStop) {
    HWND top = ::CreateWindowExW(WS_EX_CONTROLPARENT, L"STATIC", L"", WS_OVERLAPPEDWINDOW,
                                  0, 0, 400, 300, nullptr, nullptr,
                                  ::GetModuleHandleW(nullptr), nullptr);
    HWND b1 = ::CreateWindowExW(0, L"BUTTON", L"first",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                 0, 0, 100, 24, top, nullptr,
                                 ::GetModuleHandleW(nullptr), nullptr);
    DWORD style = WS_CHILD | WS_VISIBLE | ES_MULTILINE;
    if (tabStop) style |= WS_TABSTOP;
    HWND ed = ::CreateWindowExW(0, L"EDIT", L"multi",
                                style, 0, 40, 150, 60, top, nullptr,
                                ::GetModuleHandleW(nullptr), nullptr);
    HWND b2 = ::CreateWindowExW(0, L"BUTTON", L"second",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                 0, 120, 100, 24, top, nullptr,
                                 ::GetModuleHandleW(nullptr), nullptr);
    std::printf("=== %s ===\n", label);
    walk(top, b1, "   tab order from the first button:");
    std::printf("   the multiline edit's WS_TABSTOP: %s\n\n",
                (::GetWindowLongW(ed, GWL_STYLE) & WS_TABSTOP) ? "set" : "clear");
    ::DestroyWindow(top);
}

int main() {
    scenario("the multiline edit IS a tab stop", true);
    scenario("the multiline edit is NOT a tab stop", false);
    return 0;
}
