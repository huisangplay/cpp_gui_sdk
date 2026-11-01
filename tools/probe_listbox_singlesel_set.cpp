// probe_listbox_singlesel_set.cpp
//
// `SetSelectedIndices` must work in SINGLE-select mode too.
//
// `GetSelectedIndices` is built on LB_GETSELCOUNT and LB_GETSEL —
// and those are MULTI-select messages. In a single-select list box
// LB_GETSELCOUNT returns 0 (there is no "selection count"; the control
// has one selection), so GetSelectedIndices returns an EMPTY vector
// even though exactly one item is selected.
//
// The consequence: `SetSelectedIndices({1})` on a single-select list
// box selects the item correctly (LB_SETSEL works there too) and then
// writes back what it believes the selection is — nothing. So a bound
// `bindSelection` model is set to the empty set instead of {1}, and
// the model and the control disagree.
//
// The symptom: an app that binds a single-select list box's selected
// set sees an empty set, and the selection appears to vanish from the
// model the moment it is set programmatically.
//
// This probe checks the single-select path specifically.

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

    std::printf("ListBox: SetSelectedIndices in single-select mode\n");

    // ── single-select ────────────────────────────────────────────────
    {
        auto lb = std::make_unique<ListBox_>();
        lb->items = { L"One", L"Two", L"Three" };
        lb->multiSelect = false;

        Observable<std::vector<int>> sel{ std::vector<int>{} };
        lb->bindMulti(&sel);

        auto root = std::make_unique<VStack>();
        root->Add(std::move(lb));
        Window w;
        w.title = L"single select";
        w.size  = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        // Find the list box.
        ListBox_* lbw = nullptr;
        detail::Walk(app.windows.back()->root, [&](Widget& wd) {
            if (!lbw && wd.kind() && wcscmp(wd.kind(), L"ListBox") == 0) {
                lbw = static_cast<ListBox_*>(&wd);
            }
        });
        check(lbw != nullptr, "the list box was found");
        if (!lbw) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }
        check(lbw->hwnd != nullptr, "the list box has a native window");
        if (!lbw->hwnd) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

        // The native selection, read back directly.
        const int nativeSel = (int)::SendMessageW(lbw->hwnd, LB_GETCURSEL, 0, 0);
        const int selCount  = (int)::SendMessageW(lbw->hwnd, LB_GETSELCOUNT, 0, 0);
        std::printf("  LB_GETCURSEL=%d LB_GETSELCOUNT=%d\n", nativeSel, selCount);

        lbw->SetSelectedIndices({ 1 });

        const int nativeSel2 = (int)::SendMessageW(lbw->hwnd, LB_GETCURSEL, 0, 0);
        std::printf("  after SetSelectedIndices({1}): native sel=%d, model={%zu entries}\n",
                    nativeSel2, sel.get().size());
        if (!sel.get().empty()) {
            std::printf("  model holds: %d\n", sel.get()[0]);
        }

        check(nativeSel2 == 1, "the native control selected item 1");
        check(lbw->GetSelectedIndices().size() == 1,
              "GetSelectedIndices reports one selected item");
        check(sel.get().size() == 1,
              "the bound selection model holds one index");
        check(!sel.get().empty() && sel.get()[0] == 1,
              "the bound selection model holds index 1");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
