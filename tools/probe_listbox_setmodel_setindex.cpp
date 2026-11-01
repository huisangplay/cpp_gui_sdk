// probe_listbox_setmodel_setindex.cpp
//
// `ListBox::SetSelectedIndex` moves the CARET. In a SINGLE-select list box
// the caret IS the selection — there is only one — so the bound SET model
// has to follow it.
//
// It does not. So after `SetSelectedIndex(2)` the set model still says
// "nothing is selected", while the control plainly has a row selected.
// The next sync pass compares the set model against the control's real
// selection and pushes the stale set back — undoing the caller's change.
//
// In a MULTI-select list box the caret and the selected SET are two
// different questions (DESIGN.md §16.1), so moving the caret must NOT
// touch the set — that separation is checked here too, so the fix for
// the single-select case cannot silently break the multi-select case.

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

// Build a window with a list box of four items.
//
// The Window owns the widget tree, and the Application's record only
// POINTS at it — so the Window has to outlive the test. It is returned
// to the caller, which keeps it alive.
struct Fixture {
    Window w;
    ListBox_* lb = nullptr;

    Fixture(Application& app, bool multi, const wchar_t* title) {
        auto lbx = std::make_unique<ListBox_>();
        lbx->items = { L"A", L"B", L"C", L"D" };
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

    // ── single select: the caret IS the selection ────────────────────
    std::printf("ListBox (single select): does SetSelectedIndex reach the set model?\n");
    {
        Observable<int> caret{ -1 };
        Observable<std::vector<int>> sel{};
        Fixture fx(app, false, L"listbox setindex single");
        check(fx.lb != nullptr, "the list box was found");
        if (!fx.lb || !fx.lb->hwnd) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

        ListBox_* lbw = fx.lb;
        lbw->bind(&caret);
        lbw->bindMulti(&sel);

        lbw->SetSelectedIndex(2);
        std::printf("  after SetSelectedIndex(2): caret model = %d, set model = {",
                    caret.get());
        for (size_t i = 0; i < sel.get().size(); ++i)
            std::printf("%d%s", sel.get()[i], i + 1 < sel.get().size() ? "," : "");
        std::printf("}\n");
        check(caret.get() == 2, "the caret model followed the caret");
        {
            const std::vector<int> want = { 2 };
            check(sel.get() == want, "the set model followed the caret");
        }
        {
            const std::vector<int> actual = lbw->GetSelectedIndices();
            check(actual == sel.get(), "the control and the set model agree");
        }

        // Clearing the selection must empty the set model too.
        lbw->SetSelectedIndex(-1);
        check(caret.get() == -1, "clearing moved the caret model to -1");
        check(sel.get().empty(), "clearing emptied the set model");
    }

    // ── multi select: caret and set are independent ──────────────────
    std::printf("\nListBox (multi select): the caret must NOT disturb the set\n");
    {
        Observable<int> caret{ -1 };
        Observable<std::vector<int>> sel{};
        Fixture fx(app, true, L"listbox setindex multi");
        check(fx.lb != nullptr, "the list box was found");
        if (!fx.lb || !fx.lb->hwnd) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

        ListBox_* lbw = fx.lb;
        lbw->bind(&caret);
        lbw->bindMulti(&sel);

        lbw->SetSelectedIndices({ 0, 3 });
        check(sel.get() == (std::vector<int>{ 0, 3 }), "the set model took the requested rows");

        lbw->SetSelectedIndex(2);
        std::printf("  after SetSelectedIndex(2): caret model = %d, set model size = %zu\n",
                    caret.get(), sel.get().size());
        check(caret.get() == 2, "the caret model followed the caret");
        check(sel.get() == (std::vector<int>{ 0, 3 }),
              "the set model is untouched by a caret move");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
