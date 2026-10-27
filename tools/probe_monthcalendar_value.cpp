// Contract probe: MonthCalendar must honour `value`.
//
// `value` is a documented field — it exists in Options (`.value`) and as a
// public widget field, exactly like DateTimePicker's, and
// SetSelection() writes it. But nothing ever pushes it into the native
// control:
//
//   * MonthCalendar_::OnCreate() applies `rangeMin`/`rangeMax` and then
//     stops. `value` is never sent, so `Options{ .value = someDate }` is a
//     no-op — the calendar opens on today instead of the requested month.
//
//   * MonthCalendar_::OnSync() only calls SyncPosAndEnable(). Assigning
//     `value` after construction therefore never reaches the control
//     either, and the model and the control drift apart — the drift
//     DESIGN.md §3.6 forbids for every two-sided control.
//
// SetSelection() works only because it happens to send MCM_SETCURSEL
// itself; the field it writes is otherwise write-only.
//
// The probe also checks the things that must keep working: SetSelection(),
// the range, and that a user change still emits onSelect exactly once.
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

bool SameDay(const SYSTEMTIME& a, const SYSTEMTIME& b) {
    return a.wYear == b.wYear && a.wMonth == b.wMonth && a.wDay == b.wDay;
}
} // namespace

int main() {
    Application app;

    const SYSTEMTIME want = MakeDate(2024, 6, 15);

    auto mc = std::make_unique<MonthCalendar>();
    mc->value = want;                 // the field under test
    MonthCalendar_* cal = mc.get();

    int emitted = 0;
    cal->onSelect.connect([&](const SelectEvent&) { ++emitted; });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(mc));

    Window window;
    window.title = L"probe_monthcalendar_value";
    window.size = { 400, 400 };
    window.content = std::move(root);
    window.show(app);

    if (!cal->hwnd) { std::printf("no month calendar\n"); return 1; }

    // ---- 1. `value` set BEFORE the control existed must be applied ------
    SYSTEMTIME from{}, to{};
    cal->GetSelection(from, to);
    check(SameDay(from, want),
          "value set before OnCreate selects that date");

    // ---- 2. `value` assigned AFTER construction must be applied ---------
    //
    // OnSync is the documented way a public field reaches the native
    // control ("`visible` is applied on the next sync pass", and the same
    // holds for every other model field).
    SYSTEMTIME later = MakeDate(2025, 2, 20);
    cal->value = later;
    app.syncAll(*app.windows.front());
    cal->GetSelection(from, to);
    check(SameDay(from, later),
          "value assigned after construction survives a sync pass");

    // ---- 3. SetSelection() must still work (it bypasses the field) ------
    SYSTEMTIME sel = MakeDate(2023, 9, 9);
    cal->SetSelection(sel);
    cal->GetSelection(from, to);
    check(SameDay(from, sel), "SetSelection() moves the native selection");

    // ---- 4. A sync pass must not emit onSelect --------------------------
    emitted = 0;
    app.syncAll(*app.windows.front());
    check(emitted == 0, "a sync pass does not emit onSelect");

    // ---- 5. A USER change must still emit exactly once ------------------
    const SYSTEMTIME userDay = MakeDate(2022, 4, 4);
    ::SendMessageW(cal->hwnd, MCM_SETCURSEL, 0, (LPARAM)&userDay);
    {
        NMSELCHANGE nmsc{};
        nmsc.nmhdr.hwndFrom = cal->hwnd;
        nmsc.nmhdr.code     = MCN_SELCHANGE;
        nmsc.stSelStart     = userDay;
        nmsc.stSelEnd       = userDay;
        ::SendMessageW(app.windows.front()->hwnd, WM_NOTIFY, 0, (LPARAM)&nmsc);
    }
    check(emitted == 1, "a user change emits onSelect exactly once");
    check(SameDay(cal->value, userDay), "a user change updates the model");

    std::printf("\n%s\n", failures ? "DEFECTS PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
