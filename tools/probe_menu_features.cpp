// probe_menu_features.cpp
//
// Category B4 / B5 — the menu item states and the context popup menu.
//
// What this pins down:
//
//   1. `MenuItem::checked` / `radio` / `disabled` / `separator` reach
//      the NATIVE menu.
//   2. A radio group holds at most one checked item.
//   3. The menu's signature notices a state change, so the native menu
//      is rebuilt.
//   4. The context popup menu is built from the model and its items
//      carry the right flags.
//
// The native menu is inspected with GetMenuState, which is what the
// user actually sees.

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

    MenuItem plain(L"Open");
    MenuItem checked(L"Wrap", true);
    MenuItem radioA(L"Left", true);
    radioA.radio = true;
    MenuItem radioB(L"Right", false);
    radioB.radio = true;
    MenuItem disabled(L"Delete");
    disabled.disabled = true;
    MenuItem sep;
    sep.separator = true;

    // The MenuBar lives in the content tree — the same place an
    // application would put it.
    auto root = std::make_unique<VStack>();
    auto menu = std::make_unique<MenuBar_>();
    MenuEntry file;
    file.text = L"File";
    file.items = { plain, checked, sep, disabled, radioA, radioB };
    menu->menus = { file };
    root->Add(std::move(menu));

    Window w;
    w.title = L"menu-features";
    w.size  = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    auto* bar = dynamic_cast<MenuBar_*>(app.windows.back()->root->children[0].get());
    if (!bar) { std::printf("  FAIL the menu bar was not created\n"); return 1; }

    std::printf("Menu item states and the context menu\n");

    // ── the native menu carries the states ─────────────────────────────
    HWND top = app.windows.back()->hwnd;
    HMENU hMenu = ::GetMenu(top);
    check(hMenu != nullptr, "the window has a native menu");
    HMENU hSub = hMenu ? ::GetSubMenu(hMenu, 0) : nullptr;
    check(hSub != nullptr, "the File menu has a popup");

    if (hSub) {
        const UINT stOpen    = ::GetMenuState(hSub, 0, MF_BYPOSITION);
        const UINT stChecked = ::GetMenuState(hSub, 1, MF_BYPOSITION);
        const UINT stSep     = ::GetMenuState(hSub, 2, MF_BYPOSITION);
        const UINT stDis     = ::GetMenuState(hSub, 3, MF_BYPOSITION);
        const UINT stRadioA  = ::GetMenuState(hSub, 4, MF_BYPOSITION);
        const UINT stRadioB  = ::GetMenuState(hSub, 5, MF_BYPOSITION);

        check(!(stOpen & MF_CHECKED), "an unchecked item is not checked");
        check((stChecked & MF_CHECKED) != 0, "a checked item is checked");
        check((stSep & MF_SEPARATOR) != 0, "a separator is a separator");
        check((stDis & MF_GRAYED) != 0, "a disabled item is greyed out");
        check((stDis & MF_DISABLED) != 0, "a disabled item is disabled");
        check((stRadioA & MF_CHECKED) != 0, "the checked radio item is checked");
        check((stRadioA & MFT_RADIOCHECK) != 0, "the radio item shows a dot");
        check(!(stRadioB & MF_CHECKED), "the other radio item is not checked");
        check((stRadioB & MFT_RADIOCHECK) != 0, "the other radio item is a radio too");
    }

    // ── the radio group holds at most one ──────────────────────────────
    bar->SetItemChecked(0, 5, true);
    check(bar->IsItemChecked(0, 5), "the newly checked radio item is checked");
    check(!bar->IsItemChecked(0, 4), "the radio group unchecks its sibling");

    // ── the signature notices a state change ───────────────────────────
    //
    // The native menu is rebuilt when the model's CONTENT changes. A
    // state change has to be part of that content, or the native menu
    // would keep showing the old tick.
    {
        MenuBar_::MenuSignature before = bar->Signature();
        bar->menus[0].items[1].checked = false;
        MenuBar_::MenuSignature after = bar->Signature();
        check(!(before == after), "the signature notices a check-state change");
        bar->menus[0].items[1].checked = true;
    }

    // ── the context menu ────────────────────────────────────────────────
    {
        auto edit = std::make_unique<Edit>();
        std::vector<MenuItem> items;
        MenuItem copy(L"Copy");
        MenuItem paste(L"Paste");
        paste.disabled = true;
        MenuItem cut(L"Cut");
        cut.checked = true;
        MenuItem sep2;
        sep2.separator = true;
        items = { copy, paste, cut, sep2 };
        edit->contextMenu = items;

        auto root2 = std::make_unique<VStack>();
        root2->Add(std::move(edit));
        Window w2;
        w2.title = L"ctx";
        w2.size  = { 400, 300 };
        w2.content = std::move(root2);
        w2.show(app);

        auto* ev = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());
        check(ev != nullptr, "the edit with a context menu was created");
        check(ev && ev->contextMenu.size() == 4, "the context menu model has four items");

        // The native popup is built from the model — the same builder the
        // right-click path uses.
        HMENU pop = detail::BuildPopupMenu(ev->contextMenu);
        check(pop != nullptr, "the native popup was built");
        if (pop) {
            check(::GetMenuItemCount(pop) == 4, "the popup has four items");
            const UINT stCopy  = ::GetMenuState(pop, 0, MF_BYPOSITION);
            const UINT stPaste = ::GetMenuState(pop, 1, MF_BYPOSITION);
            const UINT stCut   = ::GetMenuState(pop, 2, MF_BYPOSITION);
            const UINT stSep   = ::GetMenuState(pop, 3, MF_BYPOSITION);
            check(!(stCopy & MF_CHECKED), "an unchecked popup item is not checked");
            check((stPaste & MF_GRAYED) != 0, "a disabled popup item is greyed out");
            check((stCut & MF_CHECKED) != 0, "a checked popup item is checked");
            check((stSep & MF_SEPARATOR) != 0, "a popup separator is a separator");
            // The command ids address the items by INDEX.
            const UINT id = ::GetMenuItemID(pop, 0);
            check((int)id == detail::kPopupMenuIdBase,
                  "the popup item's command id addresses the item by index");
            ::DestroyMenu(pop);
        }
    }

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
