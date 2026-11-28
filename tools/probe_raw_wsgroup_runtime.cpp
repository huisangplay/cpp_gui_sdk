// Raw Win32: is WS_GROUP honoured when it is changed at runtime?
//
// The SDK's radio model reads `Radio::groupStart` live, but the native
// control only ever gets WS_GROUP at creation. This probes the NATIVE
// side on its own, with no SDK involved.
//
// THE SCENARIO THE SDK ACTUALLY PRODUCES
//
// Radio::OnCreate gives the WS_GROUP bit to the MODEL's group start — and
// the first radio of an implicit group IS a group start (see
// Radio::IsGroupStart). So the SDK never creates a radio run whose first
// radio lacks the bit.
//
// Radio::OnSync then keeps the bit in step with the model:
//
//     detail::ApplyStyleBits(hwnd, WS_GROUP, isGroupStart ? WS_GROUP : 0);
//
// So when an application flips `B->groupStart = true` in an A, B, C run,
// the native side becomes:
//
//     A: keeps WS_GROUP   (A is still the start of the group {A})
//     B: gains WS_GROUP   (B is now the start of the group {B, C})
//     C: no WS_GROUP
//
// The probe reproduces exactly that transition and checks that Win32
// honours it.
//
// WHY THE FIRST RADIO HAS TO CARRY THE BIT
//
// An earlier version of this probe created A WITHOUT WS_GROUP and then
// only ADDED the bit to B. That configuration never occurs in the SDK, and
// it behaves differently: Win32 does not anchor the first group at a
// radio that lacks the bit, so A ends up in the group of the LAST
// WS_GROUP radio — and clicking B clears A. That is the very
// model/screen disagreement Radio::OnCreate exists to prevent (see the
// 16-pattern table in Radio::OnCreate).
//
// The check below therefore also asserts the CREATION state: the first
// radio of the run must carry the bit, or the whole comparison is
// meaningless.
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
static bool HasGroup(HWND h) {
    return (GetWindowLongW(h, GWL_STYLE) & WS_GROUP) != 0;
}
static void SetGroup(HWND h, bool on) {
    LONG st = GetWindowLongW(h, GWL_STYLE);
    if (on) st |= WS_GROUP; else st &= ~WS_GROUP;
    SetWindowLongW(h, GWL_STYLE, st);
    SetWindowPos(h, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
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

    // ── The creation state the SDK produces ────────────────────────────
    //
    // The group's start carries the bit. The first radio of an implicit
    // group IS a group start, so A carries it.
    SetGroup(a, true);

    std::printf("before: a.group=%d b.group=%d c.group=%d\n",
        (int)HasGroup(a), (int)HasGroup(b), (int)HasGroup(c));
    check(HasGroup(a) && !HasGroup(b) && !HasGroup(c),
          "the creation state has the bit on the group's start only");

    // ── The runtime transition the SDK performs ───────────────────────
    //
    // B becomes a group start: it gains the bit. A KEEPS it — it is still
    // the start of the group {A}.
    SetGroup(b, true);

    std::printf("after:  a.group=%d b.group=%d c.group=%d\n",
        (int)HasGroup(a), (int)HasGroup(b), (int)HasGroup(c));

    check(HasGroup(a) && HasGroup(b) && !HasGroup(c),
          "the flip gives B the bit and leaves A's alone");

    // ── Click A, then B ───────────────────────────────────────────────
    //
    // A and B are now in DIFFERENT native groups, so clicking B must NOT
    // uncheck A.
    SendMessageW(a, BM_CLICK, 0, 0);
    SendMessageW(b, BM_CLICK, 0, 0);

    std::printf("after clicks: a=%d b=%d c=%d\n",
        (int)IsChecked(a), (int)IsChecked(b), (int)IsChecked(c));

    check(IsChecked(a), "A is still checked after B was clicked (runtime WS_GROUP works)");
    check(IsChecked(b), "B is checked");
    check(!IsChecked(c), "C shares B's group and stays unchecked");

    DestroyWindow(parent);
    std::printf("\n%s (%d failure(s))\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
