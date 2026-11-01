// probe_combo_sort_mutators.cpp
//
// With CBS_SORT the control keeps its own sorted copy of the list, so
// the model's indices and the native row indices are DIFFERENT
// numbers.
//
// The mutators — AddItem, InsertItem, RemoveItem, Clear — address the
// model by index, but they push that index straight into the native
// control (CB_INSERTSTRING / CB_DELETESTRING). Under CBS_SORT that
// removes or inserts the WRONG ROW.
//
// This probe checks the two mutators that are most visible: inserting
// a new item and removing an existing one.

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

    std::printf("ComboBox: do the mutators address the right row under CBS_SORT?\n");

    auto cb = std::make_unique<ComboBox_>();
    cb->items = { L"Zebra", L"Apple", L"Mango" };
    cb->sort = true;

    auto root = std::make_unique<VStack>();
    root->Add(std::move(cb));
    Window w;
    w.title = L"combo sort mutators";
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
    check(NativeList(h) == L"Apple,Mango,Zebra",
          "the native drop list is sorted");

    // ── AddItem ──────────────────────────────────────────────────────
    // The model's items are {Zebra, Apple, Mango}; adding "Bee" should
    // give {Zebra, Apple, Mango, Bee} in the model and a sorted native
    // list of Apple, Bee, Mango, Zebra.
    cbw->AddItem(L"Bee");
    std::printf("  after AddItem(\"Bee\"): native list: %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Bee,Mango,Zebra",
          "AddItem put the new item in the sorted native list");

    // ── RemoveItem ───────────────────────────────────────────────────
    // The model's items are {Zebra, Apple, Mango, Bee}. Removing model
    // index 0 removes "Zebra" — the model's FIRST item, which is the
    // LAST row of the sorted native list.
    cbw->RemoveItem(0);
    std::printf("  after RemoveItem(0): native list: %ls\n", NativeList(h).c_str());
    check(NativeList(h) == L"Apple,Bee,Mango",
          "RemoveItem(0) removed the model's first item (Zebra)");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
