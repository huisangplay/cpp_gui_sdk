// probe_combo_sort_sync.cpp
//
// The sync pass must not rebuild the native drop list on every pass
// when the model has not changed.
//
// The sync splices the native list against the model: it compares the
// native rows with the model's items, deletes the rows that differ and
// re-inserts the model's items.
//
// That comparison assumes the native list is in the MODEL's order. With
// CBS_SORT the native list is in ITS OWN sorted order, so the very
// first comparison fails, the whole list is deleted and re-inserted —
// and the native list ends up in the MODEL's order, which undoes the
// sort the caller asked for.
//
// The symptom: the drop list stops being sorted, and the list is
// rebuilt on every single layout pass.
//
// This probe checks that the sorted drop list SURVIVES a sync pass.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

static std::wstring NativeList(HWND h) {
    std::wstring s;
    const int n = (int)::SendMessageW(h, CB_GETCOUNT, 0, 0);
    for (int i = 0; i < n; ++i) {
        const LRESULT len = ::SendMessageW(h, CB_GETLBTEXTLEN, (WPARAM)i, 0);
        std::wstring t((size_t)len + 1, L'\0');
        ::SendMessageW(h, CB_GETLBTEXT, (WPARAM)i, (LPARAM)(void*)t.data());
        t.resize((size_t)len);
        if (!s.empty()) s += L",";
        s += t;
    }
    return s;
}

int main() {
    Application app;

    std::printf("ComboBox: does a sync pass preserve the sorted drop list?\n");

    auto cb = std::make_unique<ComboBox_>();
    cb->items = { L"Zebra", L"Apple", L"Mango" };
    cb->sort = true;

    auto root = std::make_unique<VStack>();
    root->Add(std::move(cb));
    Window w;
    w.title = L"combo sort sync";
    w.size  = { 300, 200 };
    w.content = std::move(root);
    w.show(app);

    ComboBox_* cbw = nullptr;
    detail::Walk(app.windows.back()->root, [&](Widget& wd) {
        if (!cbw && wd.kind() && wcscmp(wd.kind(), L"ComboBox") == 0) {
            cbw = static_cast<ComboBox_*>(&wd);
        }
    });
    check(cbw != nullptr, "the combo box was found");
    if (!cbw || !cbw->hwnd) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    HWND h = cbw->hwnd;
    std::printf("  native list before the sync: %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Mango,Zebra",
          "the drop list is sorted before the sync");

    // The model has NOT changed, so the sync must not touch the list.
    cbw->OnSync();
    std::printf("  native list after the sync:  %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Mango,Zebra",
          "the drop list is STILL sorted after a sync pass");

    // And again — the sync has to be idempotent.
    cbw->OnSync();
    std::printf("  native list after 2 syncs:   %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Mango,Zebra",
          "the drop list is still sorted after a second sync pass");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
