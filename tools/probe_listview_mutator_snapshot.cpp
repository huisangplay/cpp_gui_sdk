// probe_listview_mutator_snapshot.cpp
//
// The list view's row mutators (AddRow / InsertRow / RemoveRow /
// ClearRows) update the model and the native control together, but they
// do NOT update the `itemsPushed_` snapshot that OnSync compares
// against.
//
// So the very next sync pass sees "the model changed since the last
// push" and re-splices the whole row list — deleting and re-inserting
// every row.
//
// The splice sends LVN_ITEMCHANGED for each row, which the SDK
// suppresses, but the visible cost is real: the selection blinks, and
// the row list is rebuilt on every layout pass for no reason.
//
// This probe checks that a mutator's result SURVIVES a sync pass.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

// The native row list's first cells, in order.
static std::wstring NativeRows(HWND h) {
    std::wstring s;
    const int n = (int)::SendMessageW(h, LVM_GETITEMCOUNT, 0, 0);
    for (int i = 0; i < n; ++i) {
        wchar_t buf[64] = {};
        ListView_GetItemText(h, i, 0, buf, 64);
        if (!s.empty()) s += L",";
        s += buf;
    }
    return s;
}

int main() {
    Application app;

    std::printf("ListView: does a row mutator survive the next sync pass?\n");

    auto lv = std::make_unique<ListView_>();
    lv->columns = { ListViewColumn{ L"Name" } };
    lv->items = {
        ListViewRow{ { L"One" } },
        ListViewRow{ { L"Two" } },
    };

    auto root = std::make_unique<VStack>();
    root->Add(std::move(lv));
    Window w;
    w.title = L"listview mutator snapshot";
    w.size  = { 300, 200 };
    w.content = std::move(root);
    w.show(app);

    ListView_* lvw = nullptr;
    detail::Walk(app.windows.back()->root, [&](Widget& wd) {
        if (!lvw && wd.kind() && wcscmp(wd.kind(), L"ListView") == 0) {
            lvw = static_cast<ListView_*>(&wd);
        }
    });
    check(lvw != nullptr, "the list view was found");
    if (!lvw || !lvw->hwnd) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    HWND h = lvw->hwnd;
    std::printf("  native rows: %ls\n", NativeRows(h).c_str());
    check(NativeRows(h) == L"One,Two", "the rows are in the native control");

    // ── AddRow ───────────────────────────────────────────────────────
    lvw->AddRow(ListViewRow{ { L"Three" } });
    std::printf("  after AddRow:    %ls\n", NativeRows(h).c_str());
    check(NativeRows(h) == L"One,Two,Three", "AddRow appended the row");

    lvw->OnSync();
    std::printf("  after the sync:  %ls\n", NativeRows(h).c_str());
    check(NativeRows(h) == L"One,Two,Three", "the rows SURVIVED a sync pass");

    // ── InsertRow ────────────────────────────────────────────────────
    lvw->InsertRow(0, ListViewRow{ { L"Zero" } });
    std::printf("  after InsertRow: %ls\n", NativeRows(h).c_str());
    check(NativeRows(h) == L"Zero,One,Two,Three", "InsertRow put the row in place");

    lvw->OnSync();
    std::printf("  after the sync:  %ls\n", NativeRows(h).c_str());
    check(NativeRows(h) == L"Zero,One,Two,Three", "the rows SURVIVED a sync pass");

    // ── RemoveRow ────────────────────────────────────────────────────
    lvw->RemoveRow(0);
    std::printf("  after RemoveRow: %ls\n", NativeRows(h).c_str());
    check(NativeRows(h) == L"One,Two,Three", "RemoveRow deleted the row");

    lvw->OnSync();
    std::printf("  after the sync:  %ls\n", NativeRows(h).c_str());
    check(NativeRows(h) == L"One,Two,Three", "the rows SURVIVED a sync pass");

    // ── ClearRows ────────────────────────────────────────────────────
    lvw->ClearRows();
    std::printf("  after ClearRows: %ls\n", NativeRows(h).c_str());
    check(NativeRows(h).empty(), "ClearRows emptied the control");

    lvw->OnSync();
    std::printf("  after the sync:  %ls\n", NativeRows(h).c_str());
    check(NativeRows(h).empty(), "the empty list SURVIVED a sync pass");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
