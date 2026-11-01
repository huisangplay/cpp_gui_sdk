// probe_listbox_pending_selection.cpp
//
// `ListBox_` DEFERS a bound selection that names no row yet — the
// model's value can arrive before the rows do, and `ApplyPendingSelection`
// makes that promise real.
//
// The promise is only kept if a SYNC pass actually runs after the rows
// arrive. `ApplyPendingSelection` is called from `OnSync`, and the SDK's
// own mutators (`AddItem` / `InsertItem`) do NOT trigger a layout pass —
// so nothing re-tries, and the model's selection is lost.
//
// This probe checks the promise on both paths:
//
//   * the rows arrive through the SDK's own mutator;
//   * the rows arrive by assigning the public `items` vector.
//
// The fix is to apply the pending selection from the mutator itself, not
// only from the sync pass.

#include "../gui.hpp"
#include <cstdio>
#include <vector>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

struct Fixture {
    Window w;
    ListBox_* lb = nullptr;

    Fixture(Application& app, const wchar_t* title) {
        auto lbx = std::make_unique<ListBox_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(lbx));
        w.title = title;
        w.size  = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        detail::Walk(app.windows.back()->root, [&](Widget& wd) {
            if (!lb && wd.kind() && wcscmp(wd.kind(), L"ListBox") == 0) {
                lb = static_cast<ListBox_*>(&wd);
            }
        });
    }
};

int main() {
    Application app;

    // ── the rows arrive through the SDK's own mutator ────────────────
    std::printf("ListBox: does a deferred selection survive AddItem?\n");
    {
        Observable<int> pick{ 2 };
        Fixture fx(app, L"listbox pending");
        if (!fx.lb || !fx.lb->hwnd) { std::printf("  FAIL no list box\n"); return 1; }
        ListBox_* lbw = fx.lb;
        lbw->bind(&pick);

        lbw->AddItem(L"A");
        lbw->AddItem(L"B");
        lbw->AddItem(L"C");

        std::printf("  after three AddItem calls: selectedIndex = %d\n",
                    lbw->selectedIndex);
        check(lbw->selectedIndex == 2,
              "the deferred selection was applied once the rows arrived");
    }

    // ── the rows arrive by assigning the public vector ───────────────
    std::printf("\nListBox: does a deferred selection survive an `items` assignment?\n");
    {
        Observable<int> pick{ 2 };
        Fixture fx(app, L"listbox pending assign");
        if (!fx.lb || !fx.lb->hwnd) { std::printf("  FAIL no list box\n"); return 1; }
        ListBox_* lbw = fx.lb;
        lbw->bind(&pick);

        lbw->items = { L"A", L"B", L"C" };
        // The assignment does not reach the native control by itself — the
        // next layout pass does that. So the pending selection can only
        // be applied by that pass.
        app.relayout(fx.lb);

        std::printf("  after assigning items: selectedIndex = %d\n",
                    lbw->selectedIndex);
        check(lbw->selectedIndex == 2,
              "the deferred selection was applied by the layout pass");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
