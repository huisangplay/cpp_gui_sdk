// probe_menu_checked_sync.cpp
//
// Clicking a menu item must update the MODEL's checked state.
//
// The SDK's MenuItem documentation says:
//
//   * `radio` — the item's check mark is a RADIO dot, and the item
//     belongs to a group: only one item of a group can be checked at a
//     time, and picking one unchecks the others.
//
// "Picking one unchecks the others" — but the WM_COMMAND dispatcher
// only emits the item's onClick handler. It never touches `checked`.
//
// So the model keeps saying "item 0 is checked" after the user picked
// item 1. The native menu (which Windows keeps itself consistent for
// MFT_RADIOCHECK items) and the model then disagree — and the next
// sync pass pushes the model's stale answer back into the native menu.
//
// The symptom: a menu item's check mark does not follow the click, and
// a radio group does not behave as a radio group.
//
// This probe dispatches the WM_COMMAND the way the menu does and
// checks that the model followed.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

int main() {
    Application app;

    std::printf("Menu: does clicking an item update the model's checked state?\n");

    auto mb = std::make_unique<MenuBar_>();
    MenuEntry view;
    view.text = L"View";
    MenuItem zoom;   zoom.text = L"Zoom";   zoom.radio = true; zoom.checked = true;
    MenuItem fit;    fit.text  = L"Fit";    fit.radio  = true;
    MenuItem grid;   grid.text = L"Grid";   grid.checked = true;
    view.items.push_back(zoom);
    view.items.push_back(fit);
    view.items.push_back(grid);
    mb->menus.push_back(view);

    int zoomClicks = 0;
    mb->menus[0].items[0].onClick.connect([&](const ClickEvent&) { ++zoomClicks; });

    MenuBar_* mbp = mb.get();
    Window w;
    w.title = L"menu checked";
    w.size  = { 400, 300 };
    w.extras.push_back(std::move(mb));
    w.show(app);

    HWND top = app.windows.back()->hwnd;

    check(mbp != nullptr, "the menu bar exists");
    check(top != nullptr, "the window was created");
    if (!mbp) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    // The model as it stands.
    check(mbp->menus[0].items[0].checked, "Zoom starts checked");
    check(!mbp->menus[0].items[1].checked, "Fit starts unchecked");

    // Dispatch the command the way the window does: a WM_COMMAND with
    // the item's command id.
    const int fitId = MenuBar_::kindId(0, 1);
    check(fitId > 0, "the Fit item has a command id");
    ::SendMessageW(top, WM_COMMAND, MAKEWPARAM(fitId, 0), 0);

    std::printf("  after the click: Zoom.checked=%d Fit.checked=%d\n",
                mbp->menus[0].items[0].checked ? 1 : 0,
                mbp->menus[0].items[1].checked ? 1 : 0);

    // The user picked "Fit", so the model must say so.
    check(mbp->menus[0].items[1].checked,
          "picking a menu item marks it checked in the model");
    check(!mbp->menus[0].items[0].checked,
          "picking a radio item unchecks the other radio items in the model");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
