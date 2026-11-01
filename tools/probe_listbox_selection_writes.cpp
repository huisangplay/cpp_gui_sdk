// probe_listbox_selection_writes.cpp
//
// Every API that changes the list box's selection must move the bound
// models with it. A bound model OWNS the selection — so a change made in
// code has to reach it (the same rule as `Slider::SetValue`).
//
// Three APIs used to change the native control and leave the models
// alone:
//
//   * `ClearSelection()` — the caret model kept naming the row that was
//     just deselected, and the set model kept naming the rows that were
//     just unticked. The next sync pass compared the set model against
//     the control's real selection and pushed the stale set back —
//     re-selecting the rows the caller had just cleared.
//
//   * `SelectString()` — selected a row without telling either model.
//
//   * `SelectRange()` — same.
//
// The last one is the subtler half: on a SINGLE-select list box
// LB_SELITEMRANGE does nothing at all (it is a multi-select message),
// so the models must NOT move — otherwise the models would claim a
// selection the control does not have.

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

    Fixture(Application& app, bool multi, const wchar_t* title) {
        auto lbx = std::make_unique<ListBox_>();
        lbx->items = { L"Apple", L"Banana", L"Cherry", L"Date" };
        lbx->multiSelect = multi;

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

    // ── single select ─────────────────────────────────────────────────
    std::printf("ListBox (single select): selection changes must reach the models\n");
    {
        Observable<int> caret{ -1 };
        Observable<std::vector<int>> sel{};
        Fixture fx(app, false, L"listbox sel writes single");
        if (!fx.lb || !fx.lb->hwnd) { std::printf("  FAIL no list box\n"); return 1; }
        ListBox_* lbw = fx.lb;
        lbw->bind(&caret);
        lbw->bindMulti(&sel);

        // ── ClearSelection ────────────────────────────────────────────
        lbw->SetSelectedIndex(1);
        check(caret.get() == 1, "the caret model took the selection");
        check(sel.get() == (std::vector<int>{ 1 }), "the set model took the selection");

        lbw->ClearSelection();
        std::printf("  after ClearSelection(): caret = %d, set size = %zu\n",
                    caret.get(), sel.get().size());
        check(caret.get() == -1, "the caret model followed the clear");
        check(sel.get().empty(), "the set model followed the clear");

        // ── SelectString ──────────────────────────────────────────────
        lbw->SelectString(L"Ch");
        std::printf("  after SelectString(\"Ch\"): caret = %d, set = {",
                    caret.get());
        for (size_t i = 0; i < sel.get().size(); ++i)
            std::printf("%d%s", sel.get()[i], i + 1 < sel.get().size() ? "," : "");
        std::printf("}\n");
        check(caret.get() == 2, "the caret model followed the string selection");
        check(sel.get() == (std::vector<int>{ 2 }), "the set model followed the string selection");

        // ── SelectRange ───────────────────────────────────────────────
        lbw->SelectRange(0, 1);
        std::printf("  after SelectRange(0, 1): caret = %d, set size = %zu\n",
                    caret.get(), sel.get().size());
        // LB_SELITEMRANGE is a multi-select message — on a single-select
        // control it does nothing, so the models must NOT move.
        check(caret.get() == 2, "the caret model did not move for a no-op range select");
        check(sel.get() == (std::vector<int>{ 2 }), "the set model did not move for a no-op range select");
    }

    // ── multi select ─────────────────────────────────────────────────
    std::printf("\nListBox (multi select): selection changes must reach the models\n");
    {
        Observable<int> caret{ -1 };
        Observable<std::vector<int>> sel{};
        Fixture fx(app, true, L"listbox sel writes multi");
        if (!fx.lb || !fx.lb->hwnd) { std::printf("  FAIL no list box\n"); return 1; }
        ListBox_* lbw = fx.lb;
        lbw->bind(&caret);
        lbw->bindMulti(&sel);

        lbw->SetSelectedIndices({ 1 });
        check(sel.get() == (std::vector<int>{ 1 }), "the set model took the selection");

        lbw->SelectRange(0, 2);
        std::printf("  after SelectRange(0, 2): caret = %d, set = {",
                    caret.get());
        for (size_t i = 0; i < sel.get().size(); ++i)
            std::printf("%d%s", sel.get()[i], i + 1 < sel.get().size() ? "," : "");
        std::printf("}\n");
        {
            // The range select turns ON 0 and 2; row 1 was already on.
            const std::vector<int> want = { 0, 1, 2 };
            check(sel.get() == want, "the set model followed the range select");
        }
        check(caret.get() >= 0, "the caret model is in sync");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
