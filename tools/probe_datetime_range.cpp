// Contract probe: the DateTimePicker's selectable range.
//
// `DateTimePicker::SetRange()` sends DTM_SETRANGE to the control and
// returns. The range is NOT stored in the model, so:
//
//   * `OnSync()` cannot re-apply it, and it cannot detect a change;
//   * a REBUILD (which the SDK does whenever a creation-time style bit
//     changes — flipping `showUpDown`, `showNone`, `rightAlign`,
//     `longFormat` or `kind_`) drops it entirely, because the rebuilt
//     control starts with NO range.
//
// The MonthCalendar has the right shape already: it keeps `rangeMin` /
// `rangeMax` in the model and pushes them from `OnSync`.
//
// The probe checks that the range survives a rebuild and that the model
// can report it.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
SYSTEMTIME MakeDate(WORD y, WORD m, WORD d) {
    SYSTEMTIME st{};
    st.wYear = y; st.wMonth = m; st.wDay = d;
    return st;
}
} // namespace

int main() {
    Application app;

    auto d = std::make_unique<DateTimePicker>();
    d->value = MakeDate(2024, 6, 15);
    d->showUpDown = true;
    DateTimePicker* p = d.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::move(d));
    Window w;
    w.title = L"probe_datetime_range";
    w.size = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    if (!p->hwnd) { std::printf("no datetime control\n"); return 1; }

    // ---- 1. The range must reach the control --------------------------
    SYSTEMTIME minD = MakeDate(2024, 1, 1);
    SYSTEMTIME maxD = MakeDate(2024, 12, 31);
    p->SetRange(&minD, &maxD);

    SYSTEMTIME got[2] = {};
    const DWORD flags = (DWORD)::SendMessageW(p->hwnd, DTM_GETRANGE, 0, (LPARAM)got);
    std::printf("   range flags: 0x%lX  min=%04u-%02u-%02u max=%04u-%02u-%02u\n",
                (unsigned long)flags, (unsigned)got[0].wYear, (unsigned)got[0].wMonth,
                (unsigned)got[0].wDay, (unsigned)got[1].wYear,
                (unsigned)got[1].wMonth, (unsigned)got[1].wDay);
    check((flags & GDTR_MIN) != 0 && (flags & GDTR_MAX) != 0,
          "the range reaches the control");

    // ---- 2. The range must survive a REBUILD ---------------------------
    //
    // Flipping a creation-time style bit forces the SDK to rebuild the
    // control, and the rebuilt control starts with no range at all.
    p->showUpDown = false;
    app.syncAll(*app.windows.front());

    SYSTEMTIME after[2] = {};
    const DWORD flags2 = (DWORD)::SendMessageW(p->hwnd, DTM_GETRANGE, 0, (LPARAM)after);
    std::printf("   after rebuild flags: 0x%lX  min=%04u-%02u-%02u max=%04u-%02u-%02u\n",
                (unsigned long)flags2, (unsigned)after[0].wYear, (unsigned)after[0].wMonth,
                (unsigned)after[0].wDay, (unsigned)after[1].wYear,
                (unsigned)after[1].wMonth, (unsigned)after[1].wDay);
    check((flags2 & GDTR_MIN) != 0 && (flags2 & GDTR_MAX) != 0,
          "the range survives a control rebuild");

    // ---- 3. The model must be able to report the range -----------------
    check(p->GetRangeMin().wYear == 2024 && p->GetRangeMax().wYear == 2024,
          "the model can report the range it was given");

    std::printf("\n%s\n", failures ? "DEFECTS PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
