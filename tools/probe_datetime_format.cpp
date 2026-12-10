// Contract probe: the DateTimePicker's format handling.
//
// Four independent defects live here, all on the same control:
//
//  1. DTS_TIMEFORMAT is wrong in MinGW's <commctrl.h>.
//
//     MinGW says
//         #define DTS_TIMEFORMAT 0x9
//     but the real Win32 value is 0x8 (DTS_UPDOWN is 0x1, so 0x9 is
//     "time format AND spin buttons"). Measured: a picker created with
//     0x09 grows an "msctls_updown32" spinner child, a picker created
//     with 0x08 does not. A time-only picker therefore gets spin
//     buttons nobody asked for.
//
//  2. Kind::DateTime shows ONLY the clock.
//
//     The SDK builds the style as
//         DTS_SHORTDATEFORMAT | DTS_TIMEFORMAT
//     but DTS_SHORTDATEFORMAT is 0x0, so that is just "time format" —
//     and "time format" means "hide the date". Win32 has no built-in
//     "date and time" format; the only way to show both is a CUSTOM
//     format string.
//
//  3. Flipping `longFormat` or `kind_` after construction does nothing.
//
//     The format bits are creation-time (SysDateTimePick32 re-asserts
//     its own style on WM_STYLECHANGED), and OnSync only forces a
//     rebuild for the BEHAVIOUR bits. DTM_SETFORMAT cannot switch
//     between short and long date either — it only takes a custom
//     format string. So both fields look live but are not.
//
//  4. A time-only value cannot be set at all.
//
//     The SDK's "no value" marker is a zeroed SYSTEMTIME (wYear == 0),
//     and SetValue() turns that into GDT_NONE — but a TIME value has
//     no date, so wYear == 0. So SetValue({hour=9,minute=30}) clears
//     the control instead of setting the clock. Win32 agrees that a
//     dateless SYSTEMTIME is not a value: DTM_SETSYSTEMTIME with one
//     FAILS and the control keeps its old value.
//
// The probe pins down all four through the SDK's own surface.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// The style bits the control actually carries.
//
//   DTS_UPDOWN  0x01
//   DTS_SHOWNONE 0x02
//   DTS_LONGDATEFORMAT 0x04
//   DTS_TIMEFORMAT 0x08   (the REAL Win32 value)
//   DTS_SHORTDATEFORMAT 0x00
//   DTS_SHORTDATECENTURYFORMAT 0x0C
//   DTS_RIGHTALIGN 0x20
constexpr DWORD kUPDOWN   = 0x01;
constexpr DWORD kSHOWNONE = 0x02;
constexpr DWORD kLONG     = 0x04;
constexpr DWORD kTIME     = 0x08;
constexpr DWORD kCENTURY  = 0x0C;

DWORD FormatBits(HWND h) { return (::GetWindowLongW(h, GWL_STYLE) & 0x3F); }

// Does the picker own a spin-button child?
bool HasSpinner(HWND h) {
    for (HWND c = ::GetWindow(h, GW_CHILD); c; c = ::GetWindow(c, GW_HWNDNEXT)) {
        wchar_t cls[64] = {};
        ::GetClassNameW(c, cls, 64);
        if (wcscmp(cls, L"msctls_updown32") == 0) return true;
    }
    return false;
}

// The text the picker displays.
std::wstring Displayed(HWND h) {
    wchar_t buf[256] = {};
    ::GetWindowTextW(h, buf, 256);
    return std::wstring(buf);
}

SYSTEMTIME MakeDate(WORD y, WORD m, WORD d) {
    SYSTEMTIME st{};
    st.wYear = y; st.wMonth = m; st.wDay = d;
    return st;
}
} // namespace

int main() {
    Application app;

    // =====================================================================
    // 1. A time-only picker must not grow a spinner.
    // =====================================================================
    {
        auto t = std::make_unique<DateTimePicker>();
        t->kind_ = DateTimePicker::Kind::Time;
        DateTimePicker* p = t.get();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(t));
        Window w;
        w.title = L"probe_datetime_format";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        const DWORD bits = FormatBits(p->hwnd);
        std::printf("   time picker style bits: 0x%02lX\n", (unsigned long)bits);
        check((bits & kTIME) != 0, "the time picker carries DTS_TIMEFORMAT");
        check((bits & kUPDOWN) == 0,
              "the time picker does NOT carry DTS_UPDOWN");
        check(!HasSpinner(p->hwnd),
              "the time picker has no spin-button child");
    }

    // =====================================================================
    // 2. A date-and-time picker must show BOTH.
    // =====================================================================
    {
        auto dt = std::make_unique<DateTimePicker>();
        dt->kind_ = DateTimePicker::Kind::DateTime;
        dt->value = MakeDate(2024, 6, 15);
        dt->value.wHour = 13;
        dt->value.wMinute = 45;
        DateTimePicker* p = dt.get();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(dt));
        Window w;
        w.title = L"probe_datetime_format2";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        const std::wstring shown = Displayed(p->hwnd);
        std::printf("   date+time picker shows: \"%ls\"\n", shown.c_str());
        check(shown.find(L"2024") != std::wstring::npos,
              "the date+time picker displays the DATE");
        check(shown.find(L"13") != std::wstring::npos,
              "the date+time picker displays the TIME");
    }

    // =====================================================================
    // 3. Flipping the format fields after construction must take effect.
    // =====================================================================
    {
        auto d = std::make_unique<DateTimePicker>();
        d->kind_ = DateTimePicker::Kind::Date;
        d->longFormat = true;
        d->value = MakeDate(2024, 6, 15);
        DateTimePicker* p = d.get();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(d));
        Window w;
        w.title = L"probe_datetime_format3";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        const DWORD longBits = FormatBits(p->hwnd);
        std::printf("   long-date bits: 0x%02lX\n", (unsigned long)longBits);
        check((longBits & kLONG) != 0, "created with DTS_LONGDATEFORMAT");

        p->longFormat = false;
        app.syncAll(*app.windows.back());
        const DWORD shortBits = FormatBits(p->hwnd);
        std::printf("   short-date bits: 0x%02lX\n", (unsigned long)shortBits);
        check((shortBits & kLONG) == 0,
              "flipping longFormat switches to DTS_SHORTDATEFORMAT");

        p->kind_ = DateTimePicker::Kind::Time;
        app.syncAll(*app.windows.back());
        const DWORD timeBits = FormatBits(p->hwnd);
        std::printf("   time bits: 0x%02lX\n", (unsigned long)timeBits);
        check((timeBits & kTIME) != 0,
              "flipping kind_ to Time switches to DTS_TIMEFORMAT");

        // And the CLOCK must survive the rebuild. The DATE part is
        // expected to change — a time-only control shows no date, and
        // Win32 fills TODAY's date in — but the clock is what the user
        // sees.
        SYSTEMTIME got{};
        p->GetValue(got);
        check(got.wHour == 0 && got.wMinute == 0,
              "the clock survives the format rebuild");
    }

    // =====================================================================
    // 4. A time-only value must be settable.
    // =====================================================================
    {
        auto t = std::make_unique<DateTimePicker>();
        t->kind_ = DateTimePicker::Kind::Time;
        DateTimePicker* p = t.get();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(t));
        Window w;
        w.title = L"probe_datetime_format4";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        SYSTEMTIME justTime{};
        justTime.wHour = 9;
        justTime.wMinute = 30;
        p->SetValue(justTime);

        SYSTEMTIME after{};
        p->GetValue(after);
        std::printf("   after SetValue(09:30): hour=%u minute=%u\n",
                    (unsigned)after.wHour, (unsigned)after.wMinute);
        check(after.wHour == 9 && after.wMinute == 30,
              "a time-only value reaches the time-only control");
    }
    // =====================================================================
    // 5. A bound time-only model must keep the time.
    // =====================================================================
    {
        Observable<std::wstring> model{L"09:30"};
        auto t = std::make_unique<DateTimePicker>();
        t->kind_ = DateTimePicker::Kind::Time;
        t->bind(&model);
        DateTimePicker* p = t.get();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(t));
        Window w;
        w.title = L"probe_datetime_format5";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        std::printf("   model text after binding: \"%ls\"\n", model.get().c_str());
        SYSTEMTIME got{};
        p->GetValue(got);
        check(got.wHour == 9 && got.wMinute == 30,
              "the bound time reaches the time-only control");
        check(model.get().find(L"09:30") != std::wstring::npos,
              "the model still holds the time");
    }

    std::printf("\n%s\n", failures ? "DEFECTS PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
