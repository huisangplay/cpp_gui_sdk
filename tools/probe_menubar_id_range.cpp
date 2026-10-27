// probe_menubar_id_range — the MenuBar's command ids must stay inside the
// 16 bits a WM_COMMAND can carry.
//
// A menu command arrives as a WM_COMMAND whose id is the low word of wParam.
// Anything above 0xFFFF is truncated on the way in, so an id that does not fit
// comes back as a DIFFERENT number — and the dispatcher, which compares the
// received id against kindId(mi, ii) for every item, then either finds no
// match (the click does nothing) or the WRONG match (a click on one item
// fires another).
//
// MenuBar_::kindId packs the menu index and the item index into one id:
//
//     IdBase + mi * IdStride + ii
//
// The scheme has to satisfy three properties at once:
//
//   * every id fits in a WORD, so it survives the WM_COMMAND low word
//   * no two (menu, item) pairs share an id
//   * no id lands in the toolbar's 3000+ range, because that is where a
//     truncated menu id would land
//
// The third one is what makes a silently truncated id dangerous rather than
// merely broken: 65536 truncates to 0 (the click does nothing), but 70000
// truncates to 4464 — inside the toolbar's range — so clicking a menu item
// fires a toolbar button.
//
// This probe also covers the id-scheme history: the stride used to be 100, so
// a menu with more than 100 ITEMS overflowed into the next menu's range and
// two different items shared one id. The 120-item case below is the one that
// caught it.
#include "gui.hpp"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <set>
#include <vector>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    std::printf("the id scheme stays inside a WORD for realistic menus\n");
    {
        // A menu with 6 top-level entries of 20 items each. This has to work.
        int worst = 0;
        for (int mi = 0; mi < 6; ++mi)
            for (int ii = 0; ii < 20; ++ii)
                worst = std::max(worst, MenuBar_::kindId(mi, ii));
        std::printf("    6 menus x 20 items: highest id %d\n", worst);
        check(worst > 0, "a 6x20 menu's ids are all valid");
        check(worst <= 0xFFFF, "a 6x20 menu's ids fit in a WORD");
        check(worst < 0xFFFF, "and leave room before the WORD boundary");
    }

    std::printf("\nids do not collide with the toolbar's 3000 range\n");
    {
        bool collide = false;
        for (int mi = 0; mi < MenuBar_::MaxMenus && !collide; ++mi)
            for (int ii = 0; ii < MenuBar_::MaxItems && !collide; ++ii) {
                const int id = MenuBar_::kindId(mi, ii);
                if (id >= 3000 && id < 3000 + 2000) collide = true;
            }
        check(!collide, "menu ids never land in the toolbar's range");
    }

    std::printf("\nevery id the scheme can produce survives the WORD intact\n");
    {
        // The whole point: an id above 0xFFFF is truncated by the WM_COMMAND
        // low word and then arrives as a DIFFERENT number. The scheme must
        // never produce such an id in the first place; it must refuse instead.
        int overflowing = 0;
        int refused = 0;
        int highest = 0;
        for (int mi = 0; mi < 200; ++mi) {
            for (int ii = 0; ii < 1200; ++ii) {
                const int id = MenuBar_::kindId(mi, ii);
                if (id < 0) { ++refused; continue; }
                if (id > 0xFFFF) ++overflowing;
                highest = std::max(highest, id);
            }
        }
        std::printf("    (highest valid id %d, %d pairs refused as unaddressable)\n",
                    highest, refused);
        check(overflowing == 0, "the scheme never produces an id above 0xFFFF");
        check(refused > 0, "pairs outside the addressable space are refused, not truncated");
    }

    std::printf("\na refused id is reported as -1, never as a truncated number\n");
    {
        const int beyond = MenuBar_::kindId(200, 0);
        check(beyond == -1, "a far-out-of-range pair reports -1");
        const int pastMenus = MenuBar_::kindId(MenuBar_::MaxMenus, 0);
        check(pastMenus == -1, "a menu past the cap reports -1");
        const int pastItems = MenuBar_::kindId(0, MenuBar_::MaxItems);
        check(pastItems == -1, "an item past the per-menu cap reports -1");
        check(MenuBar_::kindId(-1, 0) == -1, "a negative menu index reports -1");
        check(MenuBar_::kindId(0, -1) == -1, "a negative item index reports -1");
    }

    std::printf("\nvalid ids stay unique across the whole reachable space\n");
    {
        std::vector<int> ids;
        for (int mi = 0; mi < MenuBar_::MaxMenus; ++mi)
            for (int ii = 0; ii < MenuBar_::MaxItems; ++ii) {
                const int id = MenuBar_::kindId(mi, ii);
                if (id >= 0) ids.push_back(id);
            }
        std::sort(ids.begin(), ids.end());
        const bool dup = std::adjacent_find(ids.begin(), ids.end()) != ids.end();
        check(!dup, "no two addressable pairs share a command id");
        std::printf("    (%d addressable pairs)\n", (int)ids.size());
    }

    std::printf("\na menu with more items than the old stride allowed\n");
    {
        // The stride used to be 100, so a menu with more than 100 ITEMS
        // overflowed into the next menu's id range and two different items
        // shared one id. 120 items is the case that caught it.
        MenuBar mb;
        MenuEntry& first = mb.menus.emplace_back();
        first.text = L"Big";
        for (int i = 0; i < 120; ++i) {
            MenuItem& it = first.items.emplace_back();
            it.text = L"Item " + std::to_wstring(i);
        }
        MenuEntry& second = mb.menus.emplace_back();
        second.text = L"Small";
        for (int i = 0; i < 5; ++i) {
            MenuItem& it = second.items.emplace_back();
            it.text = L"Other " + std::to_wstring(i);
        }

        std::set<int> ids;
        size_t pairs = 0;
        bool collided = false;
        for (size_t i = 0; i < mb.menus.size(); ++i) {
            for (size_t j = 0; j < mb.menus[i].items.size(); ++j) {
                const int id = MenuBar_::kindId((int)i, (int)j);
                if (!ids.insert(id).second) {
                    collided = true;
                    std::printf("  collision: menu %zu item %zu -> id %d\n", i, j, id);
                }
                ++pairs;
            }
        }
        check(!collided, "a 120-item menu and a 5-item menu get distinct ids");
        check(ids.size() == pairs, "the id count matches the item count");

        // The dispatcher recognises a menu command as `lParam == 0 && id
        // >= 100`, so every id has to be inside that range too.
        int minId = 0x7FFFFFFF, maxId = 0;
        for (int id : ids) {
            if (id < minId) minId = id;
            if (id > maxId) maxId = id;
        }
        check(minId >= 100, "the lowest id is in the dispatcher range");
        check(maxId <= 0xFFFF, "the highest id fits in a WORD");
    }

    std::printf("\nthe SDK refuses to create a menu that cannot be addressed\n");
    {
        // Build a menu with more top-level entries than the id space can
        // address, and check that the SDK does not create duplicate-id items.
        Application app;
        auto bar = std::make_unique<MenuBar>();
        for (int mi = 0; mi < 70; ++mi) {
            MenuEntry e;
            e.text = L"Menu" + std::to_wstring(mi);
            bar->menus.push_back(e);
        }
        for (int mi = 0; mi < 70; ++mi) {
            MenuItem item;
            item.text = L"Item" + std::to_wstring(mi);
            bar->menus[(size_t)mi].items.push_back(item);
        }

        auto root = std::make_unique<VStack>();
        root->Add(std::move(bar));

        Window w;
        w.title = L"ids"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);

        HMENU hMenu = ::GetMenu(app.windows.back()->hwnd);
        check(hMenu != nullptr, "the window has a menu attached");

        if (hMenu) {
            std::vector<int> ids;
            const int nMenus = ::GetMenuItemCount(hMenu);
            std::printf("    (the menu has %d top-level entries)\n", nMenus);
            for (int mi = 0; mi < nMenus; ++mi) {
                HMENU sub = ::GetSubMenu(hMenu, mi);
                if (!sub) continue;
                const int nItems = ::GetMenuItemCount(sub);
                for (int ii = 0; ii < nItems; ++ii) {
                    UINT id = ::GetMenuItemID(sub, ii);
                    ids.push_back((int)id);
                }
            }
            std::printf("    (%d item ids collected)\n", (int)ids.size());

            bool dup = false;
            for (size_t a = 0; a < ids.size() && !dup; ++a)
                for (size_t b = a + 1; b < ids.size(); ++b)
                    if (ids[a] == ids[b]) { dup = true; break; }
            check(!dup, "no two menu items share a command id");

            bool inToolbarRange = false;
            for (int id : ids)
                if (id >= 3000 && id < 3000 + 2000) inToolbarRange = true;
            check(!inToolbarRange, "no menu id lands in the toolbar's command range");
        }
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
