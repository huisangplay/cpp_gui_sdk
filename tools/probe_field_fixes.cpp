// Verifies the fixes the field scanner prompted.
//
// The scanner (probe_field_scanner.cpp) says a field did not reach the
// native control. This probe says what the native control should look
// like AFTER the fix, and checks that it does.
//
// Each check is an assertion about an OBSERVABLE, so a fix that
// "changes something" but not the right thing still fails here.
//
// The fixes being verified:
//
//   1. DateTimePicker::showUpDown / showNone / rightAlign
//      — creation-time style bits on a control that REFUSES a runtime
//        style rewrite, so they now go through a rebuild.
//
//   2. DateTimePicker::customFormat
//      — pushed with DTM_SETFORMAT, which has a message behind it.
//
//   3. DateTimePicker::longFormat
//      — the format bit, which CAN be rewritten at runtime.
//
//   4. MonthCalendar_::multiSelect
//      — MCS_MULTISELECT, same rebuild path.
//
//   5. Toolbar_::textRightOfIcon
//      — TBSTYLE_LIST, which changes how the buttons are laid out.
//
//   6. Animate_::autoPlay
//      — ACS_AUTOPLAY plus an explicit play/stop.
//
//   7. Pager_::horizontal
//      — PGS_HORZ / PGS_VERT, another creation-time style bit.
//
//   8. MenuBar_::menus
//      — the native menu is rebuilt when the model changes.
#include "../gui.hpp"
#include <cstdio>
#include <string>
#include <vector>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

// The text a control shows.
static std::wstring Text(HWND h) {
    wchar_t buf[256]{};
    ::SendMessageW(h, WM_GETTEXT, 256, (LPARAM)buf);
    return buf;
}

int main() {
    Application app;

    // ── 1-3. DateTimePicker ────────────────────────────────────────────
    {
        std::printf("DateTimePicker\n");
        auto dt = std::make_unique<DateTimePicker>();
        SYSTEMTIME when{};
        when.wYear = 2026; when.wMonth = 10; when.wDay = 29;
        dt->value = when;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(dt));
        Window w; w.title = L"dt"; w.size = { 400, 200 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<DateTimePicker*>(app.windows.back()->root->children[0].get());
        HWND h = v->hwnd;

        // The style bits the control actually has.
        const DWORD before = detail::WindowStyle(h);
        (void)before;

        // showUpDown: DTS_UPDOWN turns the drop-down arrow into a spin
        // control. The picker gains an up-down CHILD window.
        v->showUpDown = true;
        app.syncAll(*app.windows.back());
        {
            const DWORD after = detail::WindowStyle(v->hwnd);
            check((after & DTS_UPDOWN) != 0,
                  "showUpDown sets DTS_UPDOWN on the native control");
            // The window must have been REBUILT, not restyled: the old
            // handle is gone.
            check(v->hwnd != h, "showUpDown rebuilt the control");
            HWND spin = ::FindWindowExW(v->hwnd, nullptr, L"msctls_updown32", nullptr);
            check(spin != nullptr, "showUpDown produced a spin control");
        }

        // showNone: DTS_SHOWNONE makes the "None" state representable.
        // The observable is that GDT_NONE is now ACCEPTED: the control
        // reports GDT_NONE instead of keeping the old date.
        v->showNone = true;
        app.syncAll(*app.windows.back());
        {
            const DWORD after = detail::WindowStyle(v->hwnd);
            check((after & DTS_SHOWNONE) != 0,
                  "showNone sets DTS_SHOWNONE on the native control");
            v->value = SYSTEMTIME{};
            app.syncAll(*app.windows.back());
            SYSTEMTIME cur{};
            const DWORD r = (DWORD)::SendMessageW(v->hwnd, DTM_GETSYSTEMTIME, 0,
                (LPARAM)&cur);
            check(r == GDT_NONE,
                  "with showNone, an empty model date reaches the control");
        }

        // rightAlign: DTS_RIGHTALIGN.
        v->rightAlign = true;
        app.syncAll(*app.windows.back());
        check((detail::WindowStyle(v->hwnd) & DTS_RIGHTALIGN) != 0,
              "rightAlign sets DTS_RIGHTALIGN on the native control");

        // customFormat: DTM_SETFORMAT. The observable is the TEXT: a
        // custom format produces a different string than the default.
        v->customFormat = L"yyyy-MM-dd";
        app.syncAll(*app.windows.back());
        {
            v->value = when;
            app.syncAll(*app.windows.back());
            const std::wstring t = Text(v->hwnd);
            check(t.find(L"2026") != std::wstring::npos &&
                  t.find(L"-") != std::wstring::npos,
                  "customFormat reached the control");
            if (t.empty()) std::printf("      (text was empty)\n");
            else         std::printf("      (text = %ls)\n", t.c_str());
        }
    }

    // ── 4. MonthCalendar multiSelect ────────────────────────────────────
    {
        std::printf("MonthCalendar\n");
        auto mc = std::make_unique<MonthCalendar_>();
        SYSTEMTIME when{};
        when.wYear = 2026; when.wMonth = 10; when.wDay = 29;
        mc->value = when;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(mc));
        Window w; w.title = L"mc"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<MonthCalendar_*>(app.windows.back()->root->children[0].get());
        const HWND before = v->hwnd;

        v->multiSelect = true;
        app.syncAll(*app.windows.back());
        check((detail::WindowStyle(v->hwnd) & MCS_MULTISELECT) != 0,
              "multiSelect sets MCS_MULTISELECT on the native control");
        check(v->hwnd != before, "multiSelect rebuilt the control");

        // The selection must have survived the rebuild.
        //
        // MCM_GETCURSEL cannot be used to check this: on a multi-select
        // calendar the message is not supported at all and always fails
        // (measured). The selection lives in the MCM_SETSELRANGE /
        // MCM_GETSELRANGE pair instead.
        SYSTEMTIME rng[2] = {};
        const LRESULT got = ::SendMessageW(v->hwnd, MCM_GETSELRANGE, 0, (LPARAM)rng);
        check(got && rng[0].wYear == 2026 && rng[0].wMonth == 10 && rng[0].wDay == 29,
              "the selection survived the rebuild");
    }

    // ── 5. Toolbar textRightOfIcon ──────────────────────────────────────
    {
        std::printf("Toolbar\n");
        auto tb = std::make_unique<Toolbar_>();
        {
            ToolbarButton b;
            b.icon = StockIcon::None;
            b.text = L"Open";
            tb->buttons.push_back(std::move(b));
        }
        auto root = std::make_unique<VStack>();
        root->Add(std::move(tb));
        Window w; w.title = L"tb"; w.size = { 400, 200 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<Toolbar_*>(app.windows.back()->root->children[0].get());

        v->textRightOfIcon = true;
        app.syncAll(*app.windows.back());
        check((detail::WindowStyle(v->hwnd) & TBSTYLE_LIST) != 0,
              "textRightOfIcon sets TBSTYLE_LIST on the native control");
    }

    // ── 6. Animate autoPlay ─────────────────────────────────────────────
    {
        std::printf("Animate\n");
        auto an = std::make_unique<Animate_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(an));
        Window w; w.title = L"an"; w.size = { 300, 200 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<Animate_*>(app.windows.back()->root->children[0].get());

        v->autoPlay = true;
        app.syncAll(*app.windows.back());
        check((detail::WindowStyle(v->hwnd) & ACS_AUTOPLAY) != 0,
              "autoPlay sets ACS_AUTOPLAY on the native control");
    }

    // ── 7. Pager horizontal ─────────────────────────────────────────────
    {
        std::printf("Pager\n");
        auto pg = std::make_unique<Pager_>();
        auto body = std::make_unique<VStack>();
        auto lbl = std::make_unique<Label>();
        lbl->text = L"pager body";
        body->Add(std::move(lbl));
        pg->content = std::move(body);
        auto root = std::make_unique<VStack>();
        root->Add(std::move(pg));
        Window w; w.title = L"pg"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<Pager_*>(app.windows.back()->root->children[0].get());
        const HWND before = v->hwnd;

        v->horizontal = false;
        app.syncAll(*app.windows.back());
        check((detail::WindowStyle(v->hwnd) & PGS_HORZ) == 0,
              "horizontal=false clears PGS_HORZ on the native control");
        check(v->hwnd != before, "the pager was rebuilt");

        // The content must have come back with it.
        bool contentAlive = false;
        if (v->content) {
            detail::WalkDeep(v->content.get(), [&](Widget& cw) {
                if (cw.hwnd) contentAlive = true;
            });
        }
        check(contentAlive, "the pager content was rebuilt too");
    }

    // ── 8. MenuBar menus ────────────────────────────────────────────────
    {
        std::printf("MenuBar\n");
        auto mb = std::make_unique<MenuBar_>();
        mb->menus.push_back(MenuEntry{ L"File", {} });
        auto root = std::make_unique<VStack>();
        root->Add(std::move(mb));
        Window w; w.title = L"mb"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<MenuBar_*>(app.windows.back()->root->children[0].get());
        const HWND top = app.windows.back()->hwnd;

        const HMENU m0 = ::GetMenu(top);
        const int c0 = m0 ? ::GetMenuItemCount(m0) : -1;

        v->menus.push_back(MenuEntry{ L"Edit", {} });
        app.syncAll(*app.windows.back());

        const HMENU m1 = ::GetMenu(top);
        const int c1 = m1 ? ::GetMenuItemCount(m1) : -1;
        check(c1 == c0 + 1, "adding a menu grew the native menu");

        // The text of the new entry must be the one from the model.
        wchar_t buf[128]{};
        bool found = false;
        if (m1) {
            for (int i = 0; i < c1; ++i) {
                ::GetMenuStringW(m1, i, buf, 128, MF_BYPOSITION);
                if (wcscmp(buf, L"Edit") == 0) found = true;
            }
        }
        check(found, "the new menu entry carries the model's text");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
