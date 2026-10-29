// Regression: MonthCalendar_ rangeMin/rangeMax must not be write-only.
#include "../gui.hpp"
#include <cstdio>
using namespace gui;

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

static SYSTEMTIME D(WORD y, WORD m, WORD d) {
    SYSTEMTIME st{}; st.wYear = y; st.wMonth = m; st.wDay = d; return st;
}

int main() {
    Application app;
    const SYSTEMTIME mn = D(2026, 1, 1);
    const SYSTEMTIME mx = D(2026, 3, 31);

    auto mc = std::make_unique<MonthCalendar_>();
    auto root = std::make_unique<VStack>();
    root->Add(std::move(mc));
    Window w; w.title = L"cal"; w.size = { 400, 300 }; w.content = std::move(root);
    w.show(app);
    auto* cal = dynamic_cast<MonthCalendar_*>(app.windows.back()->root->children[0].get());

    // Direct field assignment must reach the control.
    cal->rangeMin = mn;
    cal->rangeMax = mx;
    app.syncAll(*app.windows.back());

    SYSTEMTIME back[2] = {};
    DWORD r = (DWORD)::SendMessageW(cal->hwnd, MCM_GETRANGE, 0, (LPARAM)back);
    check((r & GDTR_MIN) && (r & GDTR_MAX),
          "direct rangeMin/rangeMax assignment reaches the control");
    check(back[0].wYear == 2026 && back[0].wMonth == 1 && back[0].wDay == 1 &&
          back[1].wYear == 2026 && back[1].wMonth == 3 && back[1].wDay == 31,
          "the control enforces exactly the requested bounds");

    // A second sync pass must not disturb the range.
    app.syncAll(*app.windows.back());
    SYSTEMTIME back2[2] = {};
    DWORD r2 = (DWORD)::SendMessageW(cal->hwnd, MCM_GETRANGE, 0, (LPARAM)back2);
    check(r2 == r && back2[0].wDay == 1 && back2[1].wDay == 31,
          "a second sync pass keeps the range");

    // SetRange() must still work.
    const SYSTEMTIME mn2 = D(2027, 2, 1);
    const SYSTEMTIME mx2 = D(2027, 4, 30);
    cal->SetRange(mn2, mx2);
    SYSTEMTIME back3[2] = {};
    ::SendMessageW(cal->hwnd, MCM_GETRANGE, 0, (LPARAM)back3);
    check(back3[0].wYear == 2027 && back3[1].wYear == 2027,
          "SetRange() still moves the bounds");

    // And a sync pass must not undo it.
    app.syncAll(*app.windows.back());
    SYSTEMTIME back4[2] = {};
    ::SendMessageW(cal->hwnd, MCM_GETRANGE, 0, (LPARAM)back4);
    check(back4[0].wYear == 2027 && back4[1].wYear == 2027,
          "a sync pass does not undo SetRange()");

    // A one-sided range must clear the other end.
    cal->SetRange(mn, SYSTEMTIME{});
    SYSTEMTIME back5[2] = {};
    DWORD r5 = (DWORD)::SendMessageW(cal->hwnd, MCM_GETRANGE, 0, (LPARAM)back5);
    check((r5 & GDTR_MIN) && !(r5 & GDTR_MAX),
          "SetRange(min, {}) keeps the minimum and clears the maximum");
    check(back5[0].wYear == 2026 && back5[0].wMonth == 1,
          "the kept minimum is the requested one");

    // Clearing both ends must clear the whole range.
    cal->SetRange(SYSTEMTIME{}, SYSTEMTIME{});
    SYSTEMTIME back6[2] = {};
    DWORD r6 = (DWORD)::SendMessageW(cal->hwnd, MCM_GETRANGE, 0, (LPARAM)back6);
    check(r6 == 0, "SetRange({}, {}) clears the range entirely");

    // And a sync pass must not re-apply the old range.
    app.syncAll(*app.windows.back());
    SYSTEMTIME back7[2] = {};
    DWORD r7 = (DWORD)::SendMessageW(cal->hwnd, MCM_GETRANGE, 0, (LPARAM)back7);
    check(r7 == 0, "a sync pass does not resurrect a cleared range");

    std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED",
                failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
