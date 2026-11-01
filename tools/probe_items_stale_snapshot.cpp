// probe_items_stale_snapshot.cpp
//
// The SDK's own mutators (`AddItem` / `InsertItem`) set the "items pushed"
// snapshot to the WHOLE model vector after they push their one item.
//
// That is only true when the native list was IN SYNC with the model
// before the call. `items` is a PUBLIC vector, so a caller can assign it
// wholesale — and that assignment does NOT reach the native control (the
// next layout pass does that). So the native list can be stale when a
// mutator runs, and the snapshot then LIES:
//
//     cb->items = { L"Apple", L"Banana" };   // model has 2, native has 0
//     cb->AddItem(L"Cherry");               // native gets "Cherry" -> 1 item
//     // the snapshot now says {Apple, Banana, Cherry} == the model
//     // so the next sync pass sees "no change" and pushes NOTHING
//     // -> the native list stays [Cherry] FOREVER
//
// The symptom: the drop list shows one item while the model says three,
// and no amount of layout passes fixes it.
//
// The fix: the snapshot may only be advanced when the native list really
// did match the model before the mutation. Otherwise it has to stay
// STALE, so the next sync pass re-pushes the whole list and repairs the
// native side.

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
    ListBox_*  lb = nullptr;

    Fixture(Application& app, const wchar_t* title) {
        auto cbx = std::make_unique<ComboBox_>();
        auto lbx = std::make_unique<ListBox_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(cbx));
        root->Add(std::move(lbx));
        w.title = title;
        w.size  = { 300, 300 };
        w.content = std::move(root);
        w.show(app);

        detail::Walk(app.windows.back()->root, [&](Widget& wd) {
            if (wd.kind() && wcscmp(wd.kind(), L"ComboBox") == 0 && !cb)
                cb = static_cast<ComboBox_*>(&wd);
            if (wd.kind() && wcscmp(wd.kind(), L"ListBox") == 0 && !lb)
                lb = static_cast<ListBox_*>(&wd);
        });
    }
};

static std::string ComboTexts(ComboBox_* cb) {
    std::string out;
    const LRESULT n = ::SendMessageW(cb->hwnd, CB_GETCOUNT, 0, 0);
    for (LRESULT i = 0; i < n; ++i) {
        const LRESULT len = ::SendMessageW(cb->hwnd, CB_GETLBTEXTLEN, (WPARAM)i, 0);
        std::wstring s((size_t)len + 1, L'\0');
        ::SendMessageW(cb->hwnd, CB_GETLBTEXT, (WPARAM)i, (LPARAM)&s[0]);
        s.resize((size_t)len);
        if (!out.empty()) out += ",";
        out += std::string(s.begin(), s.end());
    }
    return out;
}

static std::string ListBoxTexts(ListBox_* lb) {
    std::string out;
    const LRESULT n = ::SendMessageW(lb->hwnd, LB_GETCOUNT, 0, 0);
    for (LRESULT i = 0; i < n; ++i) {
        const LRESULT len = ::SendMessageW(lb->hwnd, LB_GETTEXTLEN, (WPARAM)i, 0);
        std::wstring s((size_t)len + 1, L'\0');
        ::SendMessageW(lb->hwnd, LB_GETTEXT, (WPARAM)i, (LPARAM)&s[0]);
        s.resize((size_t)len);
        if (!out.empty()) out += ",";
        out += std::string(s.begin(), s.end());
    }
    return out;
}

int main() {
    Application app;

    // ── ComboBox ──────────────────────────────────────────────────────
    std::printf("ComboBox: does the mutator keep the native list honest?\n");
    {
        Fixture fx(app, L"stale snapshot");
        if (!fx.cb || !fx.cb->hwnd) { std::printf("  FAIL no combo box\n"); return 1; }
        ComboBox_* cbw = fx.cb;

        // The model gets three items; the native control learns about
        // only the last one, because the assignment above it never
        // reached the control.
        cbw->items = { L"Apple", L"Banana" };
        cbw->AddItem(L"Cherry");

        std::printf("  native drop list right after the mutator: %s\n",
                    ComboTexts(cbw).c_str());

        // A layout pass must repair the native list.
        app.relayout(fx.cb);
        const std::string after = ComboTexts(cbw);
        std::printf("  native drop list after a layout pass:      %s\n", after.c_str());
        check(after == "Apple,Banana,Cherry",
              "the layout pass pushed every item, not just the added one");
    }

    // ── ListBox ───────────────────────────────────────────────────────
    std::printf("\nListBox: does the mutator keep the native list honest?\n");
    {
        Fixture fx(app, L"stale snapshot lb");
        if (!fx.lb || !fx.lb->hwnd) { std::printf("  FAIL no list box\n"); return 1; }
        ListBox_* lbw = fx.lb;

        lbw->items = { L"Apple", L"Banana" };
        lbw->AddItem(L"Cherry");

        std::printf("  native list right after the mutator: %s\n",
                    ListBoxTexts(lbw).c_str());

        app.relayout(fx.lb);
        const std::string after = ListBoxTexts(lbw);
        std::printf("  native list after a layout pass:      %s\n", after.c_str());
        check(after == "Apple,Banana,Cherry",
              "the layout pass pushed every item, not just the added one");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
