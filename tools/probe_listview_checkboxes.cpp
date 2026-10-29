// The list view's check-box flag, and the single-select bit it used to
// collide with.
//
// The SDK used to define the missing `LVS_CHECKBOXES` constant itself as
// 0x4 — which is LVS_SINGLESEL. Two things followed from that:
//
//   * `checkboxes = true` did nothing: the bit was already set as
//     LVS_SINGLESEL, so no check boxes appeared;
//   * any code that rewrote the style with 0x4 in its mask CLEARED the
//     single-select bit, turning the list view multi-select — which
//     changed how the control reports selection changes.
//
// The check boxes now come from the EXTENDED style (LVS_EX_CHECKBOXES),
// which is where modern Windows puts them.
//
// These checks read the two bits apart:
//   * the extended style says whether check boxes are on;
//   * the plain style says whether the list is single-select.
#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static void check(bool ok, const char* name) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", name);
    if (!ok) ++g_fail;
}

static DWORD exStyle(HWND h) {
    return (DWORD)::SendMessageW(h, LVM_GETEXTENDEDLISTVIEWSTYLE, 0, 0);
}

int main() {
    Application app;

    // ---- 1. the check boxes turn on ----
    {
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"Name", 150 });
        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv-check"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "listview found"); return 1; }

        std::printf("ListView: the check-box flag\n");
        check((exStyle(v->hwnd) & LVS_EX_CHECKBOXES) == 0,
              "no check boxes to begin with");

        v->checkboxes = true;
        app.syncAll(*app.windows.back());
        check((exStyle(v->hwnd) & LVS_EX_CHECKBOXES) != 0,
              "checkboxes = true turns the check boxes on");

        v->checkboxes = false;
        app.syncAll(*app.windows.back());
        check((exStyle(v->hwnd) & LVS_EX_CHECKBOXES) == 0,
              "checkboxes = false turns them off again");
    }

    // ---- 2. the single-select bit survives ----
    //
    // This is the bit the old LVS_CHECKBOXES definition collided with.
    // If it gets cleared, the list view becomes multi-select and the
    // control reports selection changes differently.
    {
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"Name", 150 });
        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv-single"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "listview found"); return 1; }

        std::printf("\nListView: the single-select bit survives\n");
        const DWORD before = (DWORD)::GetWindowLongW(v->hwnd, GWL_STYLE);
        check((before & LVS_SINGLESEL) != 0,
              "the list view starts single-select");

        // Flip the check boxes on and off — this is what rewrote the
        // style and used to clear LVS_SINGLESEL.
        v->checkboxes = true;
        app.syncAll(*app.windows.back());
        v->checkboxes = false;
        app.syncAll(*app.windows.back());

        const DWORD after = (DWORD)::GetWindowLongW(v->hwnd, GWL_STYLE);
        check((after & LVS_SINGLESEL) != 0,
              "the list view is still single-select afterwards");
        check(after == before, "the style is unchanged apart from the check boxes");
    }

    // ---- 3. a selection change still raises the signal ----
    //
    // The symptom of the old bug: the control became multi-select and
    // stopped reporting the change the way the SDK expects.
    {
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"Name", 150 });
        lv->items = { ListViewRow{{ L"a" }}, ListViewRow{{ L"b" }} };
        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv-signal"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "listview found"); return 1; }

        std::printf("\nListView: a native selection change still signals\n");
        int hits = 0;
        v->onItemSelect.connect([&](const SelectEvent&) { ++hits; });

        ListView_SetItemState(v->hwnd, 1, LVIS_SELECTED, LVIS_SELECTED);
        check(hits == 1, "the signal is raised once");
        check(v->selectedIndex == 1, "the model follows the control");
    }

    if (g_fail == 0) std::printf("\nall checks passed\n");
    else std::printf("\n%d checks FAILED\n", g_fail);
    return g_fail ? 1 : 0;
}
