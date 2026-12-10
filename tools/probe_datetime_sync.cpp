// Contract probe: DateTimePicker's model <-> control sync.
//
// Two defects, both instances of rules the SDK already applies elsewhere:
//
//  1. Clear() sent GDT_NONE to the control but left `value` holding the old
//     date. OnSync re-pushes `value` whenever `value.wYear` is non-zero, so
//     the very next sync pass wrote the old date straight back — a cleared
//     picker re-populated itself. SetValue() got this right (it stores a
//     zeroed SYSTEMTIME, whose wYear is 0); Clear() did not.
//
//  2. OnSync only ever pushed in the VALID direction. Assigning the public
//     `value` field as a zeroed SYSTEMTIME ("no date") could never reach the
//     control: the guard `if (value.wYear)` is exactly the field that was
//     just zeroed. So the model said "empty" and the control kept showing the
//     old date, which is the drift DESIGN.md §3.6 forbids for every
//     two-sided control.
//
// Both are checked here, plus the things that must keep working: SetValue(),
// a directly-assigned `value`, a genuine user change (which MUST emit), and
// the fact that a sync pass must NOT emit.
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

    auto dt = std::make_unique<DateTimePicker>();
    dt->value = MakeDate(2024, 6, 15);
    // DTS_SHOWNONE is what makes the GDT_NONE state reachable at all — see
    // Clear() below. Without it the control cannot represent "no date".
    dt->showNone = true;
    DateTimePicker* picker = dt.get();

    int emitted = 0;
    picker->onChange.connect([&](const ChangeEvent&) { ++emitted; });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(dt));

    Window window;
    window.title = L"probe_datetime_sync";
    window.size = { 400, 300 };
    window.content = std::move(root);
    window.show(app);

    if (!picker->hwnd) { std::printf("no datetime control\n"); return 1; }

    // ---- 1. A sync pass must not emit onChange --------------------------
    emitted = 0;
    app.syncAll(*app.windows.front());
    check(emitted == 0, "a sync pass does not emit onChange");

    // Several passes, because the first one may only differ from OnCreate.
    emitted = 0;
    for (int i = 0; i < 3; ++i) app.syncAll(*app.windows.front());
    check(emitted == 0, "repeated sync passes do not emit onChange");

    // Empty custom format must restore the native locale/default format,
    // not blank the control as an empty DTM_SETFORMAT string would.
    picker->SetFormat(L"yyyy-MM-dd");
    picker->SetFormat(L"");
    wchar_t displayed[128]{};
    ::GetWindowTextW(picker->hwnd, displayed, 128);
    check(displayed[0] != 0, "empty SetFormat restores a visible default date");

    // ---- 2. Clear() must survive the next sync pass ---------------------
    picker->Clear();
    check(picker->IsNull(), "Clear() makes the control report GDT_NONE");

    app.syncAll(*app.windows.front());
    check(picker->IsNull(), "the cleared state survives a sync pass");

    // ---- 2b. Assigning `value` directly must reach the control ----------
    //
    // `value` is a public field, so assigning it is a documented way to set
    // the date — and a zeroed SYSTEMTIME is the documented way to clear it.
    // The old OnSync guard (`if (value.wYear)`) tested exactly the field the
    // caller had just zeroed, so the clear could never reach the control.
    picker->value = SYSTEMTIME{};      // "no date"
    app.syncAll(*app.windows.front());
    check(picker->IsNull(),
          "a directly-assigned empty value clears the control");

    // The valid direction has to work the same way.
    picker->value = MakeDate(2023, 11, 7);
    app.syncAll(*app.windows.front());
    SYSTEMTIME fromDirect{};
    bool dOk = picker->GetValue(fromDirect);
    check(dOk && fromDirect.wYear == 2023 && fromDirect.wMonth == 11,
          "a directly-assigned date reaches the control");

    // ---- 3. SetValue() must still take effect ---------------------------
    SYSTEMTIME d2 = MakeDate(2025, 1, 2);
    picker->SetValue(d2);
    check(!picker->IsNull(), "SetValue() leaves the control in GDT_VALID");

    SYSTEMTIME got{};
    bool valid = picker->GetValue(got);
    check(valid && got.wYear == 2025 && got.wMonth == 1 && got.wDay == 2,
          "SetValue() sets the date the control reports");

    app.syncAll(*app.windows.front());
    SYSTEMTIME after{};
    bool stillValid = picker->GetValue(after);
    check(stillValid && after.wYear == 2025 && after.wMonth == 1,
          "SetValue()'s date survives a sync pass");

    // ---- 4. A USER change must still emit -------------------------------
    // DTM_SETSYSTEMTIME is documented as NOT sending DTN_DATETIMECHANGE (it
    // is the programmatic path), so the user's notification is fabricated
    // here: the control's value is set, then the exact notification the
    // control would send is delivered to the top-level window. That is the
    // same shape the other probes use for user-driven notifications.
    emitted = 0;
    SYSTEMTIME d3 = MakeDate(2026, 3, 4);
    ::SendMessageW(picker->hwnd, DTM_SETSYSTEMTIME, GDT_VALID, (LPARAM)&d3);
    {
        NMDATETIMECHANGE nme{};
        nme.nmhdr.hwndFrom = picker->hwnd;
        nme.nmhdr.code     = DTN_DATETIMECHANGE;
        nme.dwFlags        = GDT_VALID;
        nme.st             = d3;
        ::SendMessageW(app.windows.front()->hwnd, WM_NOTIFY, 0, (LPARAM)&nme);
    }
    check(emitted == 1, "a user change emits onChange exactly once");
    check(picker->value.wYear == 2026 && picker->value.wMonth == 3,
          "a user change updates the model's value");

    // ---- 5. A control WITHOUT DTS_SHOWNONE cannot be cleared ------------
    //
    // Without the style there is no empty state, so a clear request is
    // unsatisfiable. The model must not claim "empty" while the control
    // shows a date — that is permanent drift, and it would make OnSync
    // re-issue the doomed write on every pass. The model is kept in step
    // with what the control actually holds.
    auto dt2 = std::make_unique<DateTimePicker>();
    dt2->value = MakeDate(2024, 6, 15);
    DateTimePicker* plain = dt2.get();
    auto root2 = std::make_unique<VStack>();
    root2->Add(std::move(dt2));

    Window window2;
    window2.title = L"probe_datetime_sync2";
    window2.size = { 400, 300 };
    window2.content = std::move(root2);
    window2.show(app);

    if (!plain->hwnd) { std::printf("no second datetime control\n"); return 1; }
    plain->Clear();
    check(!plain->IsNull(),
          "a style-less picker still shows a date after Clear()");
    check(plain->value.wYear == 2024,
          "the model keeps agreeing with the control it cannot clear");

    app.syncAll(*app.windows.back());
    check(!plain->IsNull(), "the style-less picker is stable across syncs");

    std::printf("\n%s\n", failures ? "DEFECTS PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
