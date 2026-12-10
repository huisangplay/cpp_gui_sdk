// probe_combo_sort_index.cpp
//
// With CBS_SORT the native drop list is in a DIFFERENT ORDER from the
// model's `items` — the control sorts its own copy.
//
// So the native selection index and the model's index are two different
// numbers. The user picks the third ROW OF THE DROP LIST, and the
// model has to say which ITEM was picked — by the model's own index,
// not by the native row.
//
// If the SDK writes the native index into the model, the model names
// the wrong item: with items = {Zebra, Apple, Mango} the drop list
// shows {Apple, Mango, Zebra}, and picking the third row (Zebra) would
// write index 2 into the model — which is Mango.
//
// The model and the control then disagree about what is selected, and
// a bound model's text says "Mango" while the screen shows "Zebra".
//
// This probe checks that the model's index follows the ITEM, not the
// native row.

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

    std::printf("ComboBox: does the model's index follow the item under CBS_SORT?\n");

    auto cb = std::make_unique<ComboBox_>();
    // Deliberately NOT in sorted order, so the native list's order
    // differs from the model's.
    cb->items = { L"Zebra", L"Apple", L"Mango" };
    cb->sort = true;

    Observable<std::wstring> text{ L"" };
    cb->bind(&text);

    auto root = std::make_unique<VStack>();
    root->Add(std::move(cb));
    Window w;
    w.title = L"combo sort";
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
    HWND top = app.windows.back()->hwnd;

    // The native drop list's order.
    const int n = (int)::SendMessageW(h, CB_GETCOUNT, 0, 0);
    check(n == 3, "the native list holds three items");
    std::printf("  native drop list:");
    for (int i = 0; i < n; ++i) {
        wchar_t buf[64]{};
        ::SendMessageW(h, CB_GETLBTEXT, (WPARAM)i, (LPARAM)buf);
        std::printf(" [%d]=%ls", i, buf);
    }
    std::printf("\n");

    // The native list must be sorted.
    wchar_t b0[64]{}, b1[64]{};
    ::SendMessageW(h, CB_GETLBTEXT, 0, (LPARAM)b0);
    ::SendMessageW(h, CB_GETLBTEXT, 1, (LPARAM)b1);
    check(wcscmp(b0, L"Apple") == 0 && wcscmp(b1, L"Mango") == 0,
          "the native drop list is sorted (Apple, Mango, Zebra)");

    // The user picks the THIRD row of the drop list — "Zebra", which is
    // item 0 in the model.
    ::SendMessageW(h, CB_SETCURSEL, 2, 0);
    // The notification goes to the PARENT window — that is where a
    // control's WM_COMMAND is delivered. CBN_SELCHANGE is the
    // NOTIFICATION code, so it goes in the HIGH word of wParam; the low
    // word carries the control id.
    ::SendMessageW(top, WM_COMMAND,
                   MAKEWPARAM(1 /* control id */, CBN_SELCHANGE), (LPARAM)h);

    std::printf("  after picking native row 2: model selectedIndex=%d, bound text=%ls\n",
                cbw->selectedIndex, text.get().c_str());

    // The model must name the ITEM the user picked: "Zebra", which is
    // model index 0.
    check(cbw->selectedIndex == 0,
          "the model's index names the picked ITEM (0 = Zebra), not the native row (2)");
    check(text.get() == L"Zebra",
          "the bound text is the picked item's text (Zebra)");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
