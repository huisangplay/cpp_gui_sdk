// Does a RECREATED widget keep everything the old one had?
//
// Three controls cannot be restyled after creation — they re-assert their
// own style on WM_STYLECHANGED — so the SDK destroys the old window and
// creates a new one (detail::RecreateWidget).
//
// A new native window starts from scratch, so everything the OLD window
// had has to be re-applied:
//
//   * the VALUE (a date, a selection range);
//   * the POSITION (the new window is created with `bounds_`, which is
//     the DIP rect — it has to land on the same pixels);
//   * the FONT (checked in probe_recreate_setup).
//
// And the recreate must not happen on EVERY sync pass — a control that
// is rebuilt every frame flickers and loses its state.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

int main() {
    Application app;

    // ── DateTimePicker: the value survives the recreate ────────────────
    {
        std::printf("DateTimePicker\n");
        auto dt = std::make_unique<DateTimePicker>();
        dt->value.wYear = 2026;
        dt->value.wMonth = 3;
        dt->value.wDay = 17;

        auto root = std::make_unique<VStack>();
        root->Add(std::move(dt));
        Window w; w.title = L"dtp"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<DateTimePicker*>(app.windows.back()->root->children[0].get());

        SYSTEMTIME cur{};
        ::SendMessageW(v->hwnd, DTM_GETSYSTEMTIME, 0, (LPARAM)&cur);
        check(cur.wYear == 2026 && cur.wMonth == 3 && cur.wDay == 17,
              "the initial value reached the control");

        RECT before{};
        ::GetWindowRect(v->hwnd, &before);

        // Force the recreate.
        v->showUpDown = true;
        app.syncAll(*app.windows.back());

        SYSTEMTIME after{};
        ::SendMessageW(v->hwnd, DTM_GETSYSTEMTIME, 0, (LPARAM)&after);
        std::printf("      value after recreate: %d-%02d-%02d\n",
                    after.wYear, after.wMonth, after.wDay);
        check(after.wYear == 2026 && after.wMonth == 3 && after.wDay == 17,
              "the value survived the recreate");

        RECT now{};
        ::GetWindowRect(v->hwnd, &now);
        std::printf("      rect before: (%ld,%ld,%ld,%ld)\n",
                    (long)before.left, (long)before.top,
                    (long)before.right, (long)before.bottom);
        std::printf("      rect after:  (%ld,%ld,%ld,%ld)\n",
                    (long)now.left, (long)now.top,
                    (long)now.right, (long)now.bottom);
        check(before.left == now.left && before.top == now.top &&
              before.right == now.right && before.bottom == now.bottom,
              "the recreated control is at the same position");

        // The recreate must NOT happen on every sync pass.
        const HWND hwnd1 = v->hwnd;
        app.syncAll(*app.windows.back());
        app.syncAll(*app.windows.back());
        check(v->hwnd == hwnd1,
              "the control is not rebuilt on every sync pass");
    }

    // ── MonthCalendar: the value survives the recreate ─────────────────
    {
        std::printf("MonthCalendar\n");
        auto mc = std::make_unique<MonthCalendar_>();
        mc->value.wYear = 2026;
        mc->value.wMonth = 3;
        mc->value.wDay = 17;

        auto root = std::make_unique<VStack>();
        root->Add(std::move(mc));
        Window w; w.title = L"mcal"; w.size = { 400, 320 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<MonthCalendar_*>(app.windows.back()->root->children[0].get());

        SYSTEMTIME cur{};
        ::SendMessageW(v->hwnd, MCM_GETCURSEL, 0, (LPARAM)&cur);
        check(cur.wYear == 2026 && cur.wMonth == 3 && cur.wDay == 17,
              "the initial value reached the control");

        v->multiSelect = true;
        app.syncAll(*app.windows.back());

        // After the recreate the calendar is multi-select, so the value is
        // a SELECTION RANGE rather than a cursor.
        SYSTEMTIME sel[2] = {};
        const LRESULT got = ::SendMessageW(v->hwnd, MCM_GETSELRANGE, 0, (LPARAM)sel);
        std::printf("      MCM_GETSELRANGE -> %ld, start %d-%02d-%02d\n",
                    (long)got, sel[0].wYear, sel[0].wMonth, sel[0].wDay);
        check(got != 0 && sel[0].wYear == 2026 && sel[0].wMonth == 3 &&
              sel[0].wDay == 17,
              "the value survived the recreate");

        const HWND hwnd1 = v->hwnd;
        app.syncAll(*app.windows.back());
        app.syncAll(*app.windows.back());
        check(v->hwnd == hwnd1,
              "the control is not rebuilt on every sync pass");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
