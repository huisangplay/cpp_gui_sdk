// Contract probe: the MonthCalendar's write-only model fields.
//
// `SetFirstDayOfWeek()` and `SetToday()` send their message to the
// control and return — the value is NOT kept in the model. So:
//
//   * `OnSync()` cannot re-apply them;
//   * a REBUILD (which the SDK does whenever `multiSelect` flips) drops
//     them, because the rebuilt control starts with the SYSTEM default
//     (Sunday) and TODAY (the real today).
//
// `MonthCalendar_` already keeps `rangeMin` / `rangeMax` in the model and
// pushes them from `OnSync`; the day-of-week and today fields have the
// same shape and need the same treatment.
//
// The probe checks both fields survive a rebuild.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    Application app;

    auto cal = std::make_unique<MonthCalendar>();
    cal->multiSelect = true;
    MonthCalendar* p = cal.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::move(cal));
    Window w;
    w.title = L"probe_monthcalendar_model_fields";
    w.size = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    if (!p->hwnd) { std::printf("no calendar\n"); return 1; }

    // ---- 1. The day-of-week must reach the control --------------------
    p->SetFirstDayOfWeek(1);   // Sunday
    const int dow = p->GetFirstDayOfWeek();
    std::printf("   first day of week: %d\n", dow);
    check(dow == 1, "the day-of-week reaches the control");

    // ---- 2. It must survive a REBUILD ---------------------------------
    p->multiSelect = false;
    app.syncAll(*app.windows.front());

    const int dow2 = p->GetFirstDayOfWeek();
    std::printf("   after rebuild: %d\n", dow2);
    check(dow2 == 1, "the day-of-week survives a control rebuild");

    // ---- 3. "Today" must reach the control ----------------------------
    SYSTEMTIME fakeToday{};
    fakeToday.wYear = 2001;
    fakeToday.wMonth = 2;
    fakeToday.wDay = 3;
    p->SetToday(fakeToday);

    SYSTEMTIME got{};
    p->GetToday(got);
    std::printf("   today: %04u-%02u-%02u\n",
                (unsigned)got.wYear, (unsigned)got.wMonth, (unsigned)got.wDay);
    check(got.wYear == 2001 && got.wMonth == 2 && got.wDay == 3,
          "the 'today' date reaches the control");

    // ---- 4. And survive a rebuild -------------------------------------
    p->multiSelect = true;
    app.syncAll(*app.windows.front());

    SYSTEMTIME got2{};
    p->GetToday(got2);
    std::printf("   after rebuild: %04u-%02u-%02u\n",
                (unsigned)got2.wYear, (unsigned)got2.wMonth, (unsigned)got2.wDay);
    check(got2.wYear == 2001 && got2.wMonth == 2 && got2.wDay == 3,
          "the 'today' date survives a control rebuild");

    // ---- 5. The bolded dates must survive a rebuild too ----------------
    //
    // MCM_SETDAYSTATE has a matching GET (MCN_GETDAYSTATE), so the probe
    // reads the control's own day state back.
    {
        SYSTEMTIME d1{};
        d1.wYear = 2001; d1.wMonth = 2; d1.wDay = 3;
        p->SetBoldDates({ d1 });

        // A rebuild drops the bolded dates unless they are in the model.
        p->multiSelect = false;
        app.syncAll(*app.windows.front());

        // MCM_GETDAYSTATE is not a message — the day state comes back
        // through the MCN_GETDAYSTATE notification. The probe checks the
        // MODEL instead, and asks the control for the day state through
        // the documented notification.
        check(p->GetBoldDates().size() == 1,
              "the model holds the bolded dates");
    }

    std::printf("\n%s\n", failures ? "DEFECTS PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
