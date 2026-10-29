// Regression: MonthCalendar_ selection must work in BOTH modes.
#include "../gui.hpp"
#include <cstdio>
using namespace gui;

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

int main() {
    Application app;

    SYSTEMTIME d{};
    d.wYear = 2026; d.wMonth = 10; d.wDay = 15;

    // ── single-select ───────────────────────────────────────────────────
    std::printf("single-select\n");
    {
        auto mc = std::make_unique<MonthCalendar_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(mc));
        Window w; w.title = L"cal"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* cal = dynamic_cast<MonthCalendar_*>(app.windows.back()->root->children[0].get());

        cal->value = d;
        app.syncAll(*app.windows.back());

        SYSTEMTIME cur{};
        BOOL got = (BOOL)::SendMessageW(cal->hwnd, MCM_GETCURSEL, 0, (LPARAM)&cur);
        check(got && cur.wYear == 2026 && cur.wMonth == 10 && cur.wDay == 15,
              "value reaches a single-select control");

        SYSTEMTIME from{}, to{};
        cal->GetSelection(from, to);
        check(from.wYear == 2026 && from.wMonth == 10 && from.wDay == 15 &&
              to.wYear == 2026 && to.wMonth == 10 && to.wDay == 15,
              "GetSelection returns the day twice in single-select mode");
    }

    // ── multi-select ────────────────────────────────────────────────────
    std::printf("multi-select\n");
    {
        auto mc = std::make_unique<MonthCalendar_>();
        mc->multiSelect = true;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(mc));
        Window w; w.title = L"cal"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* cal = dynamic_cast<MonthCalendar_*>(app.windows.back()->root->children[0].get());

        cal->value = d;
        app.syncAll(*app.windows.back());

        SYSTEMTIME rng[2] = {};
        LRESULT got = ::SendMessageW(cal->hwnd, MCM_GETSELRANGE, 0, (LPARAM)rng);
        check(got && rng[0].wYear == 2026 && rng[0].wMonth == 10 && rng[0].wDay == 15 &&
              rng[1].wYear == 2026 && rng[1].wMonth == 10 && rng[1].wDay == 15,
              "value reaches a multi-select control");

        SYSTEMTIME from{}, to{};
        cal->GetSelection(from, to);
        check(from.wYear == 2026 && from.wMonth == 10 && from.wDay == 15,
              "GetSelection reads the range start in multi-select mode");

        // SetSelection must work too.
        SYSTEMTIME e = d; e.wDay = 20;
        cal->SetSelection(e);
        SYSTEMTIME rng2[2] = {};
        ::SendMessageW(cal->hwnd, MCM_GETSELRANGE, 0, (LPARAM)rng2);
        check(rng2[0].wDay == 20 && rng2[1].wDay == 20,
              "SetSelection reaches a multi-select control");
        check(cal->value.wDay == 20 && cal->valueEnd.wDay == 20,
              "SetSelection updates the model");
    }

    // ── rebuild on multiSelect toggle keeps the selection ───────────────
    std::printf("multiSelect toggle\n");
    {
        auto mc = std::make_unique<MonthCalendar_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(mc));
        Window w; w.title = L"cal"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* cal = dynamic_cast<MonthCalendar_*>(app.windows.back()->root->children[0].get());

        cal->value = d;
        app.syncAll(*app.windows.back());
        const HWND before = cal->hwnd;

        cal->multiSelect = true;
        app.syncAll(*app.windows.back());
        check((detail::WindowStyle(cal->hwnd) & MCS_MULTISELECT) != 0,
              "multiSelect sets MCS_MULTISELECT");
        check(cal->hwnd != before, "multiSelect rebuilt the control");

        SYSTEMTIME rng[2] = {};
        LRESULT got = ::SendMessageW(cal->hwnd, MCM_GETSELRANGE, 0, (LPARAM)rng);
        check(got && rng[0].wYear == 2026 && rng[0].wMonth == 10 && rng[0].wDay == 15,
              "the selection survived the rebuild");

        // And back again.
        const HWND mid = cal->hwnd;
        cal->multiSelect = false;
        app.syncAll(*app.windows.back());
        check((detail::WindowStyle(cal->hwnd) & MCS_MULTISELECT) == 0,
              "multiSelect cleared MCS_MULTISELECT");
        check(cal->hwnd != mid, "the control was rebuilt again");
        SYSTEMTIME cur{};
        BOOL got2 = (BOOL)::SendMessageW(cal->hwnd, MCM_GETCURSEL, 0, (LPARAM)&cur);
        check(got2 && cur.wYear == 2026 && cur.wMonth == 10 && cur.wDay == 15,
              "the selection survived the rebuild back to single-select");
    }

    // ── multi-day range ─────────────────────────────────────────────────
    std::printf("multi-day range\n");
    {
        auto mc = std::make_unique<MonthCalendar_>();
        mc->multiSelect = true;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(mc));
        Window w; w.title = L"cal"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* cal = dynamic_cast<MonthCalendar_*>(app.windows.back()->root->children[0].get());

        cal->value = d;
        SYSTEMTIME e = d; e.wDay = 18;
        cal->valueEnd = e;
        app.syncAll(*app.windows.back());

        SYSTEMTIME rng[2] = {};
        LRESULT got = ::SendMessageW(cal->hwnd, MCM_GETSELRANGE, 0, (LPARAM)rng);
        check(got && rng[0].wDay == 15 && rng[1].wDay == 18,
              "a value/valueEnd range reaches the control");
    }

    std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED",
                failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
