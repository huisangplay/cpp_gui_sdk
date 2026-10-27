// Functional probe: MenuBar command IDs must not collide.
//
// `MenuBar::kindId` packs the menu index and the item index into one
// command id:
//
//     int kindId(int mi, int ii) { return IdBase + mi * IdStride + ii; }
//
// The stride used to be 100, so a menu with MORE THAN 100 ITEMS overflowed
// into the next menu's id range:
//
//     kindId(0, 100) == 5000 + 0 + 100 == 5100
//     kindId(1,   0) == 5000 + 100 + 0 == 5100   <- same id!
//
// Two different menu items then share one command id, and the dispatcher
// fires whichever it finds first — the user clicks "Save" and something
// else happens.
//
// The ids are also sent to Win32 as the menu item's command id, which is
// a UINT, so they must stay unique AND fit in the low word of a
// WM_COMMAND's wParam.
//
// The probe checks that every (menu, item) pair in a menu with more than
// 100 items gets a DISTINCT id. The word-boundary half of the id scheme
// is covered by probe_menubar_id_range.
#include "gui.hpp"
#include <cstdio>
#include <set>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-52s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    MenuBar mb;

    // Two menus: the first with 120 items, the second with 5.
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

    // Every (menu, item) pair must map to a distinct command id.
    std::set<int> ids;
    size_t pairs = 0;
    bool collided = false;
    for (size_t i = 0; i < mb.menus.size(); ++i) {
        for (size_t j = 0; j < mb.menus[i].items.size(); ++j) {
            const int id = mb.kindId((int)i, (int)j);
            if (!ids.insert(id).second) {
                collided = true;
                std::printf("  collision: menu %zu item %zu -> id %d\n", i, j, id);
            }
            ++pairs;
        }
    }
    check(!collided, "every menu item has a distinct command id");
    check(ids.size() == pairs, "the id count matches the item count");

    // The ids must also stay inside the range the dispatcher recognises
    // (a menu command is lParam == 0 && id >= 100).
    int minId = 0x7FFFFFFF, maxId = 0;
    for (int id : ids) {
        if (id < minId) minId = id;
        if (id > maxId) maxId = id;
    }
    check(minId >= 100, "the lowest id is in the dispatcher range");
    check(maxId <= 0xFFFF, "the highest id fits in a WORD");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
