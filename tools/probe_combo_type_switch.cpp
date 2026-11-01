// probe_combo_type_switch — the combo box's TYPE (CBS_DROPDOWN /
// CBS_DROPDOWNLIST / CBS_SIMPLE) must be honoured when it is changed at
// runtime.
//
// The SDK already knows that CBS_SORT is creation-time only: a combo box
// reads the bit when it is created and keeps its behaviour afterwards, so
// `sort` has to be honoured by RE-CREATING the control (see
// ComboBox_::OnSync).
//
// The TYPE bits live in the same low two bits of the style word and are
// read the same way — a combo box decides at creation whether it has an
// editable field (CBS_DROPDOWN), a read-only drop list (CBS_DROPDOWNLIST)
// or an inline list (CBS_SIMPLE). A style rewrite changes the WORD but not
// the control.
//
// Measured against a raw combo (no SDK involved):
//
//   created CBS_DROPDOWNLIST, style rewritten to CBS_DROPDOWN
//       the control still had no edit field
//   a natively created CBS_DROPDOWN
//       it had one
//
// So the style word said one thing and the control was another: the field
// stayed read-only, and a CBS_SIMPLE combo never grew past one row even
// with a dozen items in it.
//
// The decisive, unambiguous discriminator is the CONTROL'S HEIGHT:
//
//   CBS_DROPDOWN / CBS_DROPDOWNLIST   one row  (~45 px in this SDK)
//   CBS_SIMPLE                        the whole list inline (~270 px)
//
// A CBS_SIMPLE combo draws its list in the control itself, so its height
// is the list's height; a drop-down combo's visible height is just the
// closed field. The style word alone cannot be trusted — it was rewritten
// by the very bug this probe guards against.
#include "gui.hpp"
#include <windows.h>
#include <cstdio>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

template <typename T>
static T* FindFirst(Widget& w) {
    if (auto* hit = dynamic_cast<T*>(&w)) return hit;
    for (auto& c : w.children) {
        if (!c) continue;
        if (auto* hit = FindFirst<T>(*c)) return hit;
    }
    return nullptr;
}

static int HeightOf(HWND h) {
    RECT rc{};
    ::GetWindowRect(h, &rc);
    return rc.bottom - rc.top;
}

static int TypeBits(HWND h) { return (int)(::GetWindowLongW(h, GWL_STYLE) & 0x03); }

int main() {
    std::printf("combo box: the type must be honoured when it changes\n");

    Application app;
    auto cb = std::make_unique<ComboBox>();
    cb->items = { L"alpha", L"beta", L"gamma", L"delta", L"epsilon" };
    cb->dropListOnly = true;

    auto root = std::make_unique<VStack>();
    root->Add(std::move(cb));

    Window w;
    w.title = L"combo type"; w.size = { 600, 400 }; w.content = std::move(root);
    w.show(app);

    auto* combo = FindFirst<ComboBox_>(*app.windows.back()->root);
    check(combo != nullptr, "a combo box was created");
    check(combo && combo->hwnd != nullptr, "the combo box has an HWND");
    if (!combo || !combo->hwnd) {
        std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
        return 1;
    }

    // ── CBS_DROPDOWNLIST: a one-row closed field ───────────────────────
    const int dropdownH = HeightOf(combo->hwnd);
    std::printf("    drop-down list: type=%d height=%d px\n",
                TypeBits(combo->hwnd), dropdownH);
    check(TypeBits(combo->hwnd) == 3, "the control was created as a drop-down LIST");
    check(dropdownH < 80, "a drop-down list is one row tall");

    // ── switch to CBS_SIMPLE: it must grow with the items ──────────────
    combo->simple = true;
    combo->dropListOnly = false;
    app.relayout(combo);

    const int simpleH = HeightOf(combo->hwnd);
    std::printf("    after the switch to CBS_SIMPLE: type=%d height=%d px\n",
                TypeBits(combo->hwnd), simpleH);
    check(TypeBits(combo->hwnd) == 1, "the style word says CBS_SIMPLE");
    check(simpleH > dropdownH * 2,
          "the control actually grew into an inline list");

    // The items must have survived the rebuild.
    const LRESULT count = ::SendMessageW(combo->hwnd, CB_GETCOUNT, 0, 0);
    std::printf("    item count after the switch: %lld\n", count);
    check(count == 5, "the five items survived the type switch");
    check(combo->items.size() == 5, "the model still lists five items");

    // ── and back to a drop-down list ────────────────────────────────────
    combo->simple = false;
    combo->dropListOnly = true;
    app.relayout(combo);

    const int backH = HeightOf(combo->hwnd);
    std::printf("    after the switch back: type=%d height=%d px\n",
                TypeBits(combo->hwnd), backH);
    check(TypeBits(combo->hwnd) == 3, "the style word says CBS_DROPDOWNLIST");
    check(backH < 80, "the control collapsed back to a one-row closed field");
    check((int)::SendMessageW(combo->hwnd, CB_GETCOUNT, 0, 0) == 5,
          "the items are still there after the second switch");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
