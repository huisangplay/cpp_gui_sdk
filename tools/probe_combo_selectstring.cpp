// probe_combo_selectstring.cpp
//
// `ComboBox::SelectString` selects an item in the native control but
// never told the bound model about it.
//
// The combo binds a TEXT, not an index, so the model holds the selected
// item's caption. After `SelectString(L"Ch")` the control showed "Cherry"
// while the model still said whatever it said before.
//
// The next sync pass pushes the model's text back into the control, so
// the selection snapped back to the old item.
//
// With CBS_SORT the answer is a NATIVE ROW, not the model's index —
// so the model has to be resolved by TEXT (ModelIndexOfNativeRow), not
// by treating the row as the index.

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
    ComboBox_* cb = nullptr;

    Fixture(Application& app, bool sorted, std::vector<std::wstring> items,
            const wchar_t* title) {
        auto cbx = std::make_unique<ComboBox_>();
        cbx->items = std::move(items);
        cbx->sort = sorted;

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

    // ── unsorted ──────────────────────────────────────────────────────
    std::printf("ComboBox: does SelectString reach the bound text model?\n");
    {
        Observable<std::wstring> text{ L"" };
        Fixture fx(app, false, { L"Apple", L"Banana", L"Cherry", L"Date" },
                   L"combo selectstring");
        if (!fx.cb || !fx.cb->hwnd) { std::printf("  FAIL no combo box\n"); return 1; }
        ComboBox_* cbw = fx.cb;
        cbw->bind(&text);

        const int hit = cbw->SelectString(L"Ch");
        std::printf("  after SelectString(\"Ch\"): native row = %d, model text = \"%ls\"\n",
                    hit, text.get().c_str());
        check(hit == 2, "the native row is the matching item");
        check(text.get() == L"Cherry", "the bound text model followed the selection");
        check(cbw->selectedIndex == 2, "the model's index followed the selection");
    }

    // ── sorted ────────────────────────────────────────────────────────
    std::printf("\nComboBox (CBS_SORT): the native row is not the model index\n");
    {
        Observable<std::wstring> text{ L"" };
        // The MODEL's order differs from the sorted one, so the row/index
        // mapping actually matters.
        Fixture fx(app, true, { L"Date", L"Cherry", L"Banana", L"Apple" },
                   L"combo selectstring sorted");
        if (!fx.cb || !fx.cb->hwnd) { std::printf("  FAIL no combo box\n"); return 1; }
        ComboBox_* cbw = fx.cb;
        cbw->bind(&text);

        const int hit = cbw->SelectString(L"Ch");
        std::printf("  after SelectString(\"Ch\"): native row = %d, model index = %d, model text = \"%ls\"\n",
                    hit, cbw->selectedIndex, text.get().c_str());
        check(hit == 2, "the native row is the sorted position of Cherry");
        check(cbw->selectedIndex == 1, "the model's index names Cherry in the MODEL's order");
        check(text.get() == L"Cherry", "the bound text model followed the selection");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
