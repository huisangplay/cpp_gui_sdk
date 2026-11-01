// probe_combo_sort_runtime.cpp
//
// `CBS_SORT` is a creation-time style bit: the combo box reads it when it
// is created and keeps its behaviour afterwards.
//
// The SDK pushes it with `ApplyStyleBits` — a `SetWindowLongW` style
// rewrite. That changes the style WORD. Whether the control's BEHAVIOUR
// follows is the question.
//
// The behaviour is observable: with `CBS_SORT` the control keeps its own
// list in alphabetical order, so adding "Apple" to a list that already
// holds "Zebra" puts it FIRST. Without the bit it lands LAST.
//
// `LBS_EXTENDEDSEL` (the list box's multi-select bit) turned out to be
// exactly this kind of bit: the style word changed, the behaviour did
// not, and the whole selected-set mechanism was dead (DESIGN.md §16.21).
// The combo's sort bit is the same shape of bit, so it is worth
// measuring.
//
// This probe also checks the DROP-LIST ORDER directly, which is what the
// user actually sees.

#include "../gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

static std::string DropList(ComboBox_* cb) {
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

int main() {
    Application app;

    // ── the sort bit is turned on at RUNTIME ────────────────────────
    std::printf("ComboBox: does turning `sort` on at runtime sort the drop list?\n");
    {
        auto cbx = std::make_unique<ComboBox_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(cbx));
        Window w; w.title = L"sort runtime"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        ComboBox_* cb = nullptr;
        detail::Walk(app.windows.back()->root, [&](Widget& wd) {
            if (!cb && wd.kind() && wcscmp(wd.kind(), L"ComboBox") == 0)
                cb = static_cast<ComboBox_*>(&wd);
        });
        if (!cb || !cb->hwnd) { std::printf("  FAIL no combo box\n"); return 1; }

        // Start UNSORTED, and put one item in.
        cb->AddItem(L"Zebra");
        std::printf("  before: style has CBS_SORT = %s, drop list = %s\n",
            (::GetWindowLongW(cb->hwnd, GWL_STYLE) & CBS_SORT) ? "yes" : "no",
            DropList(cb).c_str());

        // Now turn sorting on, at runtime.
        cb->sort = true;
        app.relayout(cb);
        std::printf("  after:  style has CBS_SORT = %s, drop list = %s\n",
            (::GetWindowLongW(cb->hwnd, GWL_STYLE) & CBS_SORT) ? "yes" : "no",
            DropList(cb).c_str());

        // Add an item that sorts BEFORE "Zebra". If the control really
        // sorts, it lands first.
        cb->AddItem(L"Apple");
        const std::string order = DropList(cb);
        std::printf("  after adding Apple: drop list = %s\n", order.c_str());
        check(order == "Apple,Zebra",
              "the drop list is sorted — the runtime style bit took effect");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
