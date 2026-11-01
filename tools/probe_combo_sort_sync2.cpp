// probe_combo_sort_sync2.cpp
//
// The mutators (AddItem / InsertItem / RemoveItem / Clear) change BOTH
// the model and the native control, but they do NOT update the
// `itemsPushed_` snapshot that OnSync compares against.
//
// So the very next sync pass sees "the model changed since the last
// push" and re-splices the native list from the model.
//
// With CBS_SORT that splice is destructive: the control's own sorted
// order never matches the model's insertion order, so the comparison
// always fails, the whole list is deleted and re-inserted in the
// MODEL's order — and the sort the caller asked for is gone.
//
// The symptom: the drop list stops being sorted after any mutator, and
// the list is rebuilt on every layout pass.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

// The native drop list's contents, in order.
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

    std::printf("ComboBox: does a mutator survive the next sync pass under CBS_SORT?\n");

    auto cb = std::make_unique<ComboBox_>();
    cb->items = { L"Zebra", L"Apple", L"Mango" };
    cb->sort = true;

    auto root = std::make_unique<VStack>();
    root->Add(std::move(cb));
    Window w;
    w.title = L"combo sort sync 2";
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
    std::printf("  native list: %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Mango,Zebra", "the drop list starts sorted");

    // ── AddItem, then a sync ─────────────────────────────────────────
    cbw->AddItem(L"Bee");
    std::printf("  after AddItem(\"Bee\"): %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Bee,Mango,Zebra",
          "AddItem put the new item in the sorted list");

    cbw->OnSync();
    std::printf("  after the sync:          %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Bee,Mango,Zebra",
          "the drop list is STILL sorted after a sync pass");

    // ── RemoveItem, then a sync ──────────────────────────────────────
    cbw->RemoveItem(0);   // removes the model's first item, "Zebra"
    std::printf("  after RemoveItem(0):     %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Bee,Mango",
          "RemoveItem removed the model's first item");

    cbw->OnSync();
    std::printf("  after the sync:          %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Bee,Mango",
          "the drop list is STILL sorted after a sync pass");

    // ── InsertItem, then a sync ──────────────────────────────────────
    cbw->InsertItem(0, L"Cherry");
    std::printf("  after InsertItem(0):     %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Bee,Cherry,Mango",
          "InsertItem put the new item in the sorted list");

    cbw->OnSync();
    std::printf("  after the sync:          %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Bee,Cherry,Mango",
          "the drop list is STILL sorted after a sync pass");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
