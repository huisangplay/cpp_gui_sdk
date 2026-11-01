// probe_listview_checkstate.cpp
//
// Category A1 — the ListView's check-box state.
//
// What this pins down:
//
//   1. `ListViewRow::checked` is part of the model: a row built with a
//      tick shows the tick, and the model remembers it.
//   2. The tick SURVIVES a rebuild. A row that is re-pushed (an insert,
//      a remove, a sort) must not lose its check mark — that was the
//      whole point of moving the state into the model.
//   3. `SetRowChecked` / `IsRowChecked` agree with the control.
//   4. `GetCheckedRows` / `SetAllRowsChecked` work on the whole set.
//   5. A user's tick is written back into the model, and `onItemCheck`
//      fires exactly once for it.
//
// The user tick is simulated the way Win32 delivers it: the native
// control sends LVN_ITEMCHANGED with the state-image bits changed. The
// probe sends that notification itself, so the behaviour under test is
// the SDK's handling of it — not the platform's mouse handling.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

// Does the native control show a tick on this row?
static bool NativeChecked(HWND lv, int row) {
    const UINT state = (UINT)::SendMessageW(lv, LVM_GETITEMSTATE,
        (WPARAM)row, LVIS_STATEIMAGEMASK);
    return ((state & LVIS_STATEIMAGEMASK) >> 12) == 2;
}

int main() {
    Application app;

    auto lv = std::make_unique<ListView_>();
    lv->columns.push_back(ListViewColumn{ L"Name", 160 });
    lv->columns.push_back(ListViewColumn{ L"Qty",   60 });
    lv->checkboxes = true;
    // The model carries the check state.
    lv->items.push_back(ListViewRow{ { L"Alpha", L"1" }, false });
    lv->items.push_back(ListViewRow{ { L"Beta",  L"2" }, true  });
    lv->items.push_back(ListViewRow{ { L"Gamma", L"3" }, false });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(lv));
    Window w;
    w.title = L"lv-checkstate";
    w.size  = { 500, 320 };
    w.content = std::move(root);
    w.show(app);

    auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());
    if (!v) { std::printf("  FAIL the list view was not created\n"); return 1; }

    std::printf("ListView check state\n");

    // ── the tick reaches the control ───────────────────────────────────
    check(NativeChecked(v->hwnd, 1), "row 1 shows its tick (from the model)");
    check(!NativeChecked(v->hwnd, 0), "row 0 shows no tick");

    // ── the API agrees with the control ────────────────────────────────
    check(v->IsRowChecked(1), "IsRowChecked(1) is true");
    check(!v->IsRowChecked(0), "IsRowChecked(0) is false");
    check(v->items[1].checked, "the model holds the tick");

    // ── SetRowChecked ──────────────────────────────────────────────────
    v->SetRowChecked(0, true);
    check(NativeChecked(v->hwnd, 0), "SetRowChecked(0, true) ticks the row");
    check(v->IsRowChecked(0), "IsRowChecked(0) is true after the set");

    // ── the tick survives a rebuild ────────────────────────────────────
    //
    // A rebuild happens on every insert / remove / sort. The tick must
    // come back.
    v->items.push_back(ListViewRow{ { L"Delta", L"4" }, false });
    app.syncAll(*app.windows.back());
    check(NativeChecked(v->hwnd, 0), "row 0 keeps its tick after a rebuild");
    check(NativeChecked(v->hwnd, 1), "row 1 keeps its tick after a rebuild");

    // ── the whole set ──────────────────────────────────────────────────
    v->SetAllRowsChecked(false);
    check(!v->IsRowChecked(0) && !v->IsRowChecked(1),
          "SetAllRowsChecked(false) clears every tick");
    v->SetAllRowsChecked(true);
    check(v->IsRowChecked(0) && v->IsRowChecked(1) && v->IsRowChecked(3),
          "SetAllRowsChecked(true) ticks every row");

    const std::vector<int> rows = v->GetCheckedRows();
    check(rows.size() == 4, "GetCheckedRows returns every ticked row");
    bool inOrder = true;
    for (size_t i = 1; i < rows.size(); ++i) if (rows[i] <= rows[i-1]) inOrder = false;
    check(inOrder, "GetCheckedRows is in ascending order");

    // ── a user's tick is written back into the model ───────────────────
    //
    // The notification is delivered the way the control delivers it: the
    // state-image bits changed from unchecked to checked.
    int checkEvents = 0;
    int lastIndex = -1;
    bool lastChecked = false;
    v->onItemCheck.connect([&](const SelectEvent& ev) {
        ++checkEvents;
        lastIndex = ev.index;
        lastChecked = ev.checked;
    });

    // Clear the model's ticks so the notification is a real change.
    v->SetAllRowsChecked(false);
    checkEvents = 0;

    NMLISTVIEW nm{};
    nm.hdr.hwndFrom = v->hwnd;
    nm.hdr.idFrom = 0;
    nm.hdr.code = LVN_ITEMCHANGED;
    nm.iItem = 2;
    nm.uOldState = INDEXTOSTATEIMAGEMASK(1);   // was unchecked
    nm.uNewState = INDEXTOSTATEIMAGEMASK(2);   // now checked
    // The notification is delivered to the TOP-LEVEL window, which is
    // where the SDK's dispatcher lives — that is how the control really
    // sends it.
    ::SendMessageW(app.windows.back()->hwnd, WM_NOTIFY, 0, (LPARAM)&nm);

    check(checkEvents == 1, "the user's tick fires onItemCheck exactly once");
    check(lastIndex == 2, "the event names the row that changed");
    check(lastChecked, "the event carries the NEW state");
    check(v->items[2].checked, "the model's row was updated");

    // ── an unchanged state is not reported ─────────────────────────────
    checkEvents = 0;
    NMLISTVIEW nm2 = nm;
    nm2.uOldState = INDEXTOSTATEIMAGEMASK(2);
    nm2.uNewState = INDEXTOSTATEIMAGEMASK(2);
    ::SendMessageW(app.windows.back()->hwnd, WM_NOTIFY, 0, (LPARAM)&nm2);
    check(checkEvents == 0, "an unchanged state fires nothing");

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
