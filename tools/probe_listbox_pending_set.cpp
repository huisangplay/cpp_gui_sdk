// probe_listbox_pending_set.cpp
//
// `ListBox_` has TWO bound models: the caret index (`bindValue`) and the
// selected SET (`bindSelection`). They are INDEPENDENT questions in a
// multi-select list box (DESIGN.md §16.1).
//
// The caret has a deferral mechanism — `ApplyPendingSelection` — so a
// model that says "row 2" before the rows exist is applied once they
// arrive.
//
// The SET had NO such mechanism, and worse: the write-back in
// `SetSelectedIndices` unconditionally pushed the CONTROL's real
// selection into the model. When the rows had not arrived yet the real
// selection was empty — so the model's request was CLEARED, and the
// request was lost twice over:
//
//     Observable<std::vector<int>> sel{ {0, 2} };
//     lb->bindMulti(&sel);      // the model says rows 0 and 2
//     lb->AddItem(L"A");        // ...and the rows arrive later
//     // -> the model was cleared to {}, and nothing ever applied it
//
// The fix has to mirror the caret's: a deferral that is applied by the
// mutator as well as by the sync pass, and a write-back that does not
// clear a request the control simply cannot satisfy YET.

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

static void dump(const char* tag, const std::vector<int>& v) {
    std::printf("  %s = {", tag);
    for (int i : v) std::printf(" %d", i);
    std::printf(" }");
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
    std::printf("ListBox: does a deferred SELECTED SET survive AddItem?\n");
    {
        Observable<std::vector<int>> sel{ { 0, 2 } };
        const std::vector<int> want{ 0, 2 };
        Fixture fx(app, L"listbox pending set");
        if (!fx.lb || !fx.lb->hwnd) { std::printf("  FAIL no list box\n"); return 1; }
        ListBox_* lbw = fx.lb;
        // `LBS_EXTENDEDSEL` is a creation-time style bit, so the mode has
        // to be in place before the control is created. The fixture
        // creates it, so the style bit is pushed by a sync pass and the
        // mode is checked before the binding.
        lbw->multiSelect = true;
        app.relayout(lbw);
        std::printf("  multi-select mode active: %s\n",
                    (::GetWindowLongW(lbw->hwnd, GWL_STYLE) & LBS_EXTENDEDSEL)
                        ? "yes" : "NO");

        lbw->bindMulti(&sel);
        std::printf("  right after bindMulti:"); dump("model", sel.get());
        std::printf("\n");

        lbw->AddItem(L"A");
        lbw->AddItem(L"B");
        lbw->AddItem(L"C");

        const std::vector<int> got = lbw->GetSelectedIndices();
        std::printf("  after three AddItem calls:"); dump("selected", got);
        std::printf("  "); dump("model", sel.get());
        std::printf("\n");
        check(got == want,
              "the deferred set was applied once the rows arrived");
        check(sel.get() == want,
              "the model kept the set it asked for");
    }

    // ── the rows arrive by assigning the public vector ───────────────
    std::printf("\nListBox: does a deferred SELECTED SET survive an `items` assignment?\n");
    {
        Observable<std::vector<int>> sel{ { 0, 2 } };
        const std::vector<int> want{ 0, 2 };
        Fixture fx(app, L"listbox pending set assign");
        if (!fx.lb || !fx.lb->hwnd) { std::printf("  FAIL no list box\n"); return 1; }
        ListBox_* lbw = fx.lb;
        lbw->multiSelect = true;
        app.relayout(lbw);
        lbw->bindMulti(&sel);

        lbw->items = { L"A", L"B", L"C" };
        app.relayout(fx.lb);

        const std::vector<int> got = lbw->GetSelectedIndices();
        std::printf("  after assigning items:"); dump("selected", got);
        std::printf("  "); dump("model", sel.get());
        std::printf("\n");
        check(got == want,
              "the deferred set was applied by the layout pass");
        check(sel.get() == want,
              "the model kept the set it asked for");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
