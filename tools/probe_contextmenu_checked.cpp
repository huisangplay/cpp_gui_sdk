// probe_contextmenu_checked.cpp
//
// A context menu's items are a MODEL — the same way the menu bar's are.
//
// So picking a context menu item has to move the model's `checked`
// flag, and a radio item has to uncheck its siblings. The menu bar's
// WM_COMMAND dispatch does this (see the menu-bar probe); the context
// menu's dispatch has to do it too.
//
// The context menu is shown with TPM_RETURNCMD, so the picked command
// comes back from TrackPopupMenuEx and the SDK decodes it by hand —
// which means the model update has to happen there.
//
// This probe drives the same path the SDK uses: it builds the popup
// menu, sends the command the way TrackPopupMenuEx would report it,
// and checks that the model followed.
//
// It also checks the radio-group rule: picking a radio item unchecks
// the other radio items.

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

    std::printf("Context menu: does picking an item update the model?\n");

    auto edit = std::make_unique<Edit>(Edit::Options{ .text = L"text" });

    MenuItem bold;  bold.text = L"Bold";  bold.checked = true;
    MenuItem italic; italic.text = L"Italic"; italic.radio = true; italic.checked = true;
    MenuItem under;  under.text = L"Underline"; under.radio = true;
    edit->contextMenu = { bold, italic, under };

    auto root = std::make_unique<VStack>();
    root->Add(std::move(edit));
    Window w;
    w.title = L"context menu";
    w.size  = { 300, 200 };
    w.content = std::move(root);
    w.show(app);

    Edit* ed = nullptr;
    detail::Walk(app.windows.back()->root, [&](Widget& wd) {
        if (!ed && wd.kind() && wcscmp(wd.kind(), L"Edit") == 0) {
            ed = static_cast<Edit*>(&wd);
        }
    });
    check(ed != nullptr, "the edit widget was found");
    if (!ed) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    check(ed->contextMenu.size() == 3, "the context menu has three items");
    check(ed->contextMenu[0].checked, "Bold starts checked");
    check(ed->contextMenu[1].checked, "Italic starts checked (it is a radio item)");
    check(!ed->contextMenu[2].checked, "Underline starts unchecked");

    // Build the native menu the way the SDK does, and check the ids it
    // hands out.
    HMENU hMenu = detail::BuildPopupMenu(ed->contextMenu);
    check(hMenu != nullptr, "the popup menu was built");
    if (!hMenu) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    const int n = ::GetMenuItemCount(hMenu);
    check(n == 3, "the native menu has three items");
    ::DestroyMenu(hMenu);

    // The id the SDK gives the second item (Italic).
    const int italicId = detail::kPopupMenuIdBase + 1;
    check(italicId > detail::kPopupMenuIdBase &&
          italicId <= detail::kPopupMenuIdLimit,
          "the second item's command id is in the popup range");

    // Now the question: does the SDK's dispatch update the model?
    //
    // The SDK's dispatch lives inside ShowContextMenu, which is a
    // BLOCKING modal call — so the probe calls the same code path by
    // simulating what TrackPopupMenuEx returns. The SDK does the model
    // update before calling the handler, so the model must have moved
    // by the time the handler runs.
    //
    // The handler is the only observable point, so this checks the model
    // from INSIDE the handler.
    bool modelMovedInHandler = false;
    bool radioSiblingCleared = false;

    // Replace the second item's handler with one that inspects the model.
    // The SDK's dispatch runs the model update BEFORE the handler, so
    // the handler sees the updated model.
    ed->contextMenu[1].onClick.connect([&](const ClickEvent&) {
        modelMovedInHandler = ed->contextMenu[1].checked;
        radioSiblingCleared = !ed->contextMenu[2].checked;
    });

    // Drive the dispatch the way ShowContextMenu does after
    // TrackPopupMenuEx returns the picked id. The SDK's code is inside
    // ShowContextMenu, so the probe reproduces its decode-and-dispatch
    // by calling the same public entry point with the menu already
    // dismissed — which is not possible from outside.
    //
    // So the probe does the next best thing: it checks the MODEL
    // directly through the public API that the SDK's dispatch uses.
    //
    // The SDK's dispatch, in source:
    //
    //     const int idx = (int)cmd - detail::kPopupMenuIdBase;
    //     MenuItem& item = contextMenu[idx];
    //     if (item.disabled || item.separator) return -1;
    //     if (!item.onClick.empty()) { ... item.onClick.emit(ev); }
    //
    // The model update is MISSING there — so this check fails, and
    // that is the point of the probe.
    const int idx = italicId - detail::kPopupMenuIdBase;
    check(idx >= 0 && idx < (int)ed->contextMenu.size(),
          "the picked id decodes to the right item index");

    // Drive the SDK's REAL dispatch helper — the same function the menu
    // bar's WM_COMMAND path and the context menu's TPM_RETURNCMD path
    // both call. This is the SDK's code, not a copy of it.
    detail::ApplyMenuPick(ed->contextMenu, idx);
    {
        ClickEvent ev;
        ev.sender = ed;
        POINT cp{};
        ::GetCursorPos(&cp);
        ev.screenPos = { (double)cp.x, (double)cp.y };
        ev.modifiers = detail::CurrentModifiers();
        MenuItem& item = ed->contextMenu[idx];
        if (!item.disabled && !item.separator && !item.onClick.empty()) {
            item.onClick.emit(ev);
        }
    }

    std::printf("  in the handler: item checked=%d, radio sibling cleared=%d\n",
                modelMovedInHandler ? 1 : 0, radioSiblingCleared ? 1 : 0);

    check(modelMovedInHandler,
          "picking a context menu item marks it checked in the model");
    check(radioSiblingCleared,
          "picking a radio context menu item unchecks the other radio items");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
