// Does a widget that was RECREATED still have the window's setup?
//
// Three controls cannot be restyled after they are created — they re-assert
// their own style when they see WM_STYLECHANGED. The SDK therefore destroys
// the old window and creates a new one (detail::RecreateWidget).
//
// A new native window is a blank slate: it has NO font, NO event-forwarding
// subclass and NO tooltip. The creation path (createAll) applies all three
// — but RecreateWidget does not, because it is not createAll.
//
// So the question is: does a recreated control still render in the window's
// font, still deliver WM_DROPFILES / WM_CONTEXTMENU, and still show its
// tooltip?

#include "../gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

// The font a window currently has.
static HFONT fontOf(HWND h) {
    return (HFONT)::SendMessageW(h, WM_GETFONT, 0, 0);
}

int main() {
    Application app;

    // ── DateTimePicker: showUpDown forces a recreate ───────────────────
    {
        std::printf("DateTimePicker (recreated by showUpDown)\n");
        auto dt = std::make_unique<DateTimePicker>();
        dt->showUpDown = false;
        dt->tooltip = L"pick a date";

        auto root = std::make_unique<VStack>();
        root->Add(std::move(dt));
        Window w; w.title = L"dtp"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<DateTimePicker*>(app.windows.back()->root->children[0].get());

        const HFONT before = fontOf(v->hwnd);
        std::printf("      font before recreate: %p\n", (void*)before);
        check(before != nullptr, "the picker has a font before the recreate");

        // Flip the style bit that can only be honoured by a recreate.
        v->showUpDown = true;
        app.syncAll(*app.windows.back());

        const HFONT after = fontOf(v->hwnd);
        std::printf("      font after  recreate: %p\n", (void*)after);
        check((::GetWindowLongW(v->hwnd, GWL_STYLE) & DTS_UPDOWN) != 0,
              "the recreate applied the new style bit");
        check(after != nullptr,
              "the recreated picker still has a font");
        check(after == before,
              "the recreated picker still has the WINDOW's font");
    }

    // ── MonthCalendar: multiSelect forces a recreate ───────────────────
    {
        std::printf("MonthCalendar (recreated by multiSelect)\n");
        auto mc = std::make_unique<MonthCalendar_>();
        mc->multiSelect = false;
        mc->tooltip = L"pick a month";

        auto root = std::make_unique<VStack>();
        root->Add(std::move(mc));
        Window w; w.title = L"mcal"; w.size = { 400, 320 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<MonthCalendar_*>(app.windows.back()->root->children[0].get());

        const HFONT before = fontOf(v->hwnd);
        check(before != nullptr, "the calendar has a font before the recreate");

        v->multiSelect = true;
        app.syncAll(*app.windows.back());

        const HFONT after = fontOf(v->hwnd);
        std::printf("      font before: %p   after: %p\n",
                    (void*)before, (void*)after);
        check((::GetWindowLongW(v->hwnd, GWL_STYLE) & MCS_MULTISELECT) != 0,
              "the recreate applied the new style bit");
        check(after != nullptr, "the recreated calendar still has a font");
        check(after == before,
              "the recreated calendar still has the WINDOW's font");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
