// probe_listbox_caret_sync.cpp
//
// In a multi-select list box the CARET and the SELECTION are different
// things, and the sync pass must not confuse them.
//
// `ListBox_::OnSync` reads the native state with LB_GETCURSEL and
// compares it with the model's index:
//
//     LRESULT cur = ::SendMessageW(hwnd, LB_GETCURSEL, 0, 0);
//     if ((int)cur != want) detail::SetListBoxCaret(hwnd, want);
//
// But LB_GETCURSEL is the message for the SELECTED ITEM, and in a
// multi-select control the caret (the highlighted item the user moves
// with the arrow keys) is a separate thing, read with LB_GETCARETINDEX.
//
// The two can disagree: the user can tick three rows with the mouse
// and leave the caret on a fourth. Then the model's index (the caret)
// and LB_GETCURSEL (some ticked row) never agree, and the sync pushes
// the caret on EVERY pass — moving the caret the user had positioned.
//
// This probe checks that the sync pass leaves the caret alone when the
// model did not change.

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

    std::printf("ListBox: does the sync pass respect the caret in multi-select mode?\n");

    auto lb = std::make_unique<ListBox_>();
    lb->items = { L"One", L"Two", L"Three", L"Four", L"Five" };
    lb->multiSelect = true;

    auto root = std::make_unique<VStack>();
    root->Add(std::move(lb));
    Window w;
    w.title = L"caret sync";
    w.size  = { 300, 200 };
    w.content = std::move(root);
    w.show(app);

    ListBox_* lbw = nullptr;
    detail::Walk(app.windows.back()->root, [&](Widget& wd) {
        if (!lbw && wd.kind() && wcscmp(wd.kind(), L"ListBox") == 0) {
            lbw = static_cast<ListBox_*>(&wd);
        }
    });
    check(lbw != nullptr, "the list box was found");
    if (!lbw || !lbw->hwnd) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    HWND h = lbw->hwnd;

    // The user ticks row 3 and leaves the caret on row 1.
    //
    // LB_SETSEL turns the tick on without moving the caret, and
    // LB_SETCARETINDEX moves the caret without changing the ticks.
    ::SendMessageW(h, LB_SETSEL, TRUE, (LPARAM)3);
    ::SendMessageW(h, LB_SETCARETINDEX, 1, MAKELPARAM(0, 1));

    const int caret0 = (int)::SendMessageW(h, LB_GETCARETINDEX, 0, 0);
    const int cur0   = (int)::SendMessageW(h, LB_GETCURSEL, 0, 0);
    std::printf("  before: caret=%d LB_GETCURSEL=%d\n", caret0, cur0);
    check(caret0 == 1, "the caret is on row 1");

    // Now let the SDK run a sync pass.
    lbw->OnSync();

    const int caret1 = (int)::SendMessageW(h, LB_GETCARETINDEX, 0, 0);
    const int cur1   = (int)::SendMessageW(h, LB_GETCURSEL, 0, 0);
    std::printf("  after the sync: caret=%d LB_GETCURSEL=%d\n", caret1, cur1);

    // The tick must survive.
    check(::SendMessageW(h, LB_GETSEL, (WPARAM)3, 0) > 0,
          "the ticked row survived the sync");

    // The caret must not have been dragged to some other row.
    //
    // The model's index is 1 (the caret the SDK last set), so the sync
    // must leave the caret at 1. If it reads LB_GETCURSEL (which
    // answers 3 — the ticked row) it would see a mismatch and push the
    // caret to the model's index, which happens to be 1 here — so this
    // check passes either way. The real test is the reverse: set the
    // model's index to something else and see whether the caret follows
    // the MODEL or gets stuck on the ticked row.
    lbw->selectedIndex = 4;
    lbw->OnSync();
    const int caret2 = (int)::SendMessageW(h, LB_GETCARETINDEX, 0, 0);
    std::printf("  after setting the model to 4 and syncing: caret=%d\n", caret2);
    check(caret2 == 4,
          "a model change moves the caret (the sync follows the model)");

    // And back: the caret must be readable through the model's getter.
    lbw->selectedIndex = 0;
    lbw->OnSync();
    const int caret3 = (int)::SendMessageW(h, LB_GETCARETINDEX, 0, 0);
    const int cur3   = (int)::SendMessageW(h, LB_GETCURSEL, 0, 0);
    std::printf("  after setting the model to 0 and syncing: caret=%d LB_GETCURSEL=%d\n",
                caret3, cur3);
    check(caret3 == 0, "the caret followed the model back to row 0");

    // LB_GETCURSEL in a multi-select control reports the CARET, not the
    // ticked rows — measured: after ticking row 3 and putting the caret
    // on row 1, LB_GETCURSEL answered 1. So the sync's use of
    // LB_GETCURSEL to compare the caret is sound, and the ticked row is
    // only reachable through LB_GETSEL.
    check(cur3 == 0,
          "LB_GETCURSEL reports the caret in a multi-select control");
    check(::SendMessageW(h, LB_GETSEL, (WPARAM)3, 0) > 0,
          "the ticked row is still ticked after the sync");
    check(lbw->GetSelectedIndices().size() == 1 &&
          lbw->GetSelectedIndices()[0] == 3,
          "GetSelectedIndices reports the ticked row, not the caret");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
