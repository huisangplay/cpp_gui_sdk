// probe_combo_type_runtime.cpp
//
// The combo box TYPE — `CBS_DROPDOWN` / `CBS_DROPDOWNLIST` / `CBS_SIMPLE`
// — is a creation-time style field, and the SDK pushes it with a style
// rewrite (`ApplyStyleBits`).
//
// A style rewrite changes the style WORD. Whether the control's BEHAVIOUR
// follows is the question — and `CBS_SORT` (the same kind of bit, in the
// same widget) turned out to answer "no": the style word changed, the
// control kept sorting the old way.
//
// The type is observable in two ways:
//
//   * `CBS_SIMPLE` draws its list INLINE, so the control's own height IS
//     the list's height. A `CBS_DROPDOWN` of the same height shows one
//     row and a drop arrow;
//   * `CBS_DROPDOWNLIST` is read-only — the user cannot type into it,
//     while `CBS_DROPDOWN` lets them.
//
// This probe checks the first, because it is a pure read of the control's
// own geometry.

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

    std::printf("ComboBox: does changing the TYPE at runtime take effect?\n");
    {
        auto cbx = std::make_unique<ComboBox_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(cbx));
        Window w; w.title = L"combo type"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        ComboBox_* cb = nullptr;
        detail::Walk(app.windows.back()->root, [&](Widget& wd) {
            if (!cb && wd.kind() && wcscmp(wd.kind(), L"ComboBox") == 0)
                cb = static_cast<ComboBox_*>(&wd);
        });
        if (!cb || !cb->hwnd) { std::printf("  FAIL no combo box\n"); return 1; }

        // Start as a plain dropdown, with three items.
        cb->items = { L"Alpha", L"Beta", L"Gamma" };
        app.relayout(cb);
        std::printf("  before: style type bits = 0x%02X, item count = %d\n",
                    (unsigned)(::GetWindowLongW(cb->hwnd, GWL_STYLE) & 0x03),
                    (int)::SendMessageW(cb->hwnd, CB_GETCOUNT, 0, 0));

        // Now switch to SIMPLE, at runtime. A simple combo draws its list
        // inline, so the control must become TALL enough to show the rows.
        cb->simple = true;
        app.relayout(cb);
        std::printf("  after:  style type bits = 0x%02X, item count = %d\n",
                    (unsigned)(::GetWindowLongW(cb->hwnd, GWL_STYLE) & 0x03),
                    (int)::SendMessageW(cb->hwnd, CB_GETCOUNT, 0, 0));

        // The style word says what the caller asked for.
        check((::GetWindowLongW(cb->hwnd, GWL_STYLE) & 0x03) == CBS_SIMPLE,
              "the style word reports the new type");

        // And the CONTROL behaves like it: a simple combo shows its whole
        // list inline, so its height grows with the item count.
        RECT rc{};
        ::GetWindowRect(cb->hwnd, &rc);
        const int h = rc.bottom - rc.top;
        std::printf("  the control's height is now %d px for 3 items\n", h);
        check(h >= 40,
              "the control grew to show the list inline — the type took effect");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
