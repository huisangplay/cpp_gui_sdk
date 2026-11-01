// probe_combo_pending_text.cpp
//
// `ListBox` / `ListView` / `TabControl` all DEFER a bound selection that
// names nothing yet: the model's value can arrive BEFORE the rows do,
// and the binding promises the value will be applied once the rows
// exist. `ApplyPendingSelection` is what makes that promise real.
//
// `ComboBox` binds a TEXT rather than an index, and it has NO such
// mechanism. So the promise is broken there:
//
//     Observable<std::wstring> pick{ L"Cherry" };
//     cb->bind(&pick);            // the model says "Cherry"
//     cb->items = { "Apple", "Banana" };   // ... and "Cherry" is not here yet
//     cb->items.push_back("Cherry");      // now it IS here
//     // -> the combo still shows nothing selected.
//
// The text the model asked for is lost, and nothing ever applies it: the
// bound callback only runs when the MODEL changes, and the model did not
// change when the items arrived.
//
// The fix has to be symmetric with the other widgets: a sync pass has to
// re-apply the model's text whenever the model's text names an item that
// the control has not selected yet.
//
// Note the DEFERRED case is different from the "no such item" case: a
// text that names NO item at all can never be applied, so the control
// must show "no selection" — but it must not CLEAR the model, because the
// items may still arrive.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

struct Fixture {
    Window w;
    ComboBox_* cb = nullptr;

    Fixture(Application& app, const wchar_t* title) {
        auto cbx = std::make_unique<ComboBox_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(cbx));
        w.title = title;
        w.size  = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        detail::Walk(app.windows.back()->root, [&](Widget& wd) {
            if (!cb && wd.kind() && wcscmp(wd.kind(), L"ComboBox") == 0) {
                cb = static_cast<ComboBox_*>(&wd);
            }
        });
    }
};

int main() {
    Application app;

    // ── the deferred case: the item arrives later ────────────────────
    std::printf("ComboBox: does a bound TEXT that arrives early get applied?\n");
    {
        Observable<std::wstring> pick{ L"Cherry" };
        Fixture fx(app, L"combo pending text");
        if (!fx.cb || !fx.cb->hwnd) { std::printf("  FAIL no combo box\n"); return 1; }
        ComboBox_* cbw = fx.cb;
        cbw->bind(&pick);

        // The model says "Cherry", but the combo has no items yet.
        cbw->items = { L"Apple", L"Banana" };
        cbw->AddItem(L"Cherry");

        std::printf("  after adding Cherry: selectedIndex = %d, native cur = %d\n",
                    cbw->selectedIndex,
                    (int)::SendMessageW(cbw->hwnd, CB_GETCURSEL, 0, 0));
        check(cbw->selectedIndex == 2,
              "the deferred text was applied once the item arrived");

        // The native list may still be stale at this point (the `items`
        // assignment above only reaches the control on the next layout
        // pass), but the ROW it does hold that shows "Cherry" has to be
        // the selected one — found by TEXT, because the model's index
        // names a row the control does not have yet.
        const int cur = (int)::SendMessageW(cbw->hwnd, CB_GETCURSEL, 0, 0);
        std::wstring shown;
        if (cur >= 0) {
            const LRESULT len = ::SendMessageW(cbw->hwnd, CB_GETLBTEXTLEN, (WPARAM)cur, 0);
            shown.assign((size_t)len + 1, L'\0');
            ::SendMessageW(cbw->hwnd, CB_GETLBTEXT, (WPARAM)cur, (LPARAM)&shown[0]);
            shown.resize((size_t)len);
        }
        std::printf("  the selected native row shows: \"%ls\"\n", shown.c_str());
        check(shown == L"Cherry",
              "the native control shows the deferred item");

        // And after a layout pass the whole list is pushed and the
        // selection follows it.
        app.relayout(fx.cb);
        const int cur2 = (int)::SendMessageW(cbw->hwnd, CB_GETCURSEL, 0, 0);
        std::wstring shown2;
        if (cur2 >= 0) {
            const LRESULT len = ::SendMessageW(cbw->hwnd, CB_GETLBTEXTLEN, (WPARAM)cur2, 0);
            shown2.assign((size_t)len + 1, L'\0');
            ::SendMessageW(cbw->hwnd, CB_GETLBTEXT, (WPARAM)cur2, (LPARAM)&shown2[0]);
            shown2.resize((size_t)len);
        }
        std::printf("  after a layout pass: selectedIndex = %d, shows \"%ls\"\n",
                    cbw->selectedIndex, shown2.c_str());
        check(shown2 == L"Cherry",
              "the selection survived the layout pass that pushed the list");
    }

    // ── the unmatched case: the text names nothing at all ────────────
    std::printf("\nComboBox: a text that names no item must not clear the model\n");
    {
        Observable<std::wstring> pick{ L"Zucchini" };
        Fixture fx(app, L"combo pending text none");
        if (!fx.cb || !fx.cb->hwnd) { std::printf("  FAIL no combo box\n"); return 1; }
        ComboBox_* cbw = fx.cb;
        cbw->bind(&pick);

        cbw->items = { L"Apple", L"Banana" };
        cbw->AddItem(L"Cherry");

        std::printf("  model text = \"%ls\"\n", pick.get().c_str());
        check(pick.get() == L"Zucchini",
              "the model still holds the text it asked for");
        check(cbw->selectedIndex == -1,
              "the control shows no selection for a text that names nothing");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
