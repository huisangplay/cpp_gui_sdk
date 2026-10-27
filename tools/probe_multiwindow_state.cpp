// probe_multiwindow_state — cross-window isolation of per-window state.
//
// Two bugs lived here, both caused by "per-window" state being applied with
// Application-wide reach:
//
//   1. WM_DPICHANGED applied `owningWin->windowFont` to every HWND in
//      `app->hwnds` — and that map holds every widget of every window. A DPI
//      change on ONE window therefore re-fonted the controls of the OTHER
//      ones, and because the old `windowFont` had just been DeleteObject'd,
//      those controls were left holding a dangling HFONT.
//
//   2. WM_SETCURSOR resolved the widget under the pointer with
//      ChildWindowFromPointEx, which is a SHALLOW hit-test: from the
//      top-level window it only ever found the first container. The `cursor`
//      of anything nested deeper was unreachable.
//
// (2) is checked through the resolution logic the handler uses, because a
// real WM_SETCURSOR needs the probe window to be the topmost window on the
// desktop — not something a headless probe can guarantee.
#include "gui.hpp"
#include <windows.h>
#include <cstdio>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

static std::vector<HFONT> FontsOf(HWND top) {
    std::vector<HFONT> v;
    EnumChildWindows(top, [](HWND h, LPARAM p) -> BOOL {
        reinterpret_cast<std::vector<HFONT>*>(p)->push_back(
            (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        return TRUE;
    }, (LPARAM)&v);
    return v;
}

// Exactly the resolution AppWndProc::WM_SETCURSOR performs.
static Widget* ResolveCursor(Application& app, HWND top, HWND deep) {
    if (!deep || (deep != top && !::IsChild(top, deep))) deep = top;
    for (HWND cur = deep; cur; cur = ::GetParent(cur)) {
        Widget* s = app.findByHwnd(cur);
        if (s && s->cursor != 0) return s;
        if (cur == top) break;
    }
    return nullptr;
}

int main() {
    // ---- 1. a DPI change on one window must not touch another -----------
    {
        Application app;
        auto mk = [](const wchar_t* t) {
            auto r = std::make_unique<VStack>();
            r->Add(std::make_unique<Label>(Label::Options{ .text = t }));
            return r;
        };
        Window a, b;
        a.title = L"A"; a.size = { 400, 300 }; a.content = mk(L"AAA");
        b.title = L"B"; b.size = { 400, 300 }; b.content = mk(L"BBB");
        a.show(app);
        b.show(app);

        HWND rootA = nullptr, rootB = nullptr;
        for (auto& kv : app.hwnds) {
            HWND r = GetAncestor(kv.second, GA_ROOT);
            if (!r) continue;
            if (!rootA) rootA = r;
            else if (r != rootA) rootB = r;
        }

        std::printf("cross-window DPI isolation\n");
        check(rootA && rootB, "two top-level windows exist");

        auto before = FontsOf(rootA);
        RECT sugg{}; GetWindowRect(rootB, &sugg);
        SendMessageW(rootB, WM_DPICHANGED, MAKEWPARAM(192, 192), (LPARAM)&sugg);
        auto after = FontsOf(rootA);

        check(!before.empty(), "window A has child controls to compare");
        check(before == after,
              "a DPI change on B leaves A's fonts untouched");
    }

    // ---- 2. nested `cursor` resolution ----------------------------------
    {
        Application app;
        auto deep = std::make_unique<Label>(Label::Options{ .text = L"DEEP" });
        Label* dp = deep.get();
        dp->fixedHeight = 40;
        dp->cursor = 32512;                 // IDC_ARROW

        auto inner = std::make_unique<VStack>();
        inner->Add(std::move(deep));

        auto gb = std::make_unique<GroupBox>(GroupBox::Options{ .title = L"g" });
        GroupBox* gbp = gb.get();
        gb->fixedHeight = 160;
        gb->body = std::move(inner);

        auto root = std::make_unique<VStack>();
        root->Add(std::move(gb));
        Window w;
        w.title = L"probe_multiwindow_state";
        w.size = { 480, 420 };
        w.content = std::move(root);
        w.show(app);

        HWND top = GetAncestor(dp->hwnd, GA_ROOT);
        std::printf("\nnested cursor resolution\n");
        check(top && GetParent(GetParent(dp->hwnd)) == top,
              "the Label is a grandchild of the top-level window");

        check(ResolveCursor(app, top, dp->hwnd) == (Widget*)dp,
              "a Label nested two levels down is reachable for `cursor`");

        dp->cursor = 0;
        gbp->cursor = 32513;                // IDC_IBEAM
        check(ResolveCursor(app, top, dp->hwnd) == (Widget*)gbp,
              "an unset cursor inherits from the nearest ancestor");

        dp->cursor = 32512;
        gbp->cursor = 0;
        check(ResolveCursor(app, dp->hwnd, dp->hwnd) == (Widget*)dp,
              "the WM_SETCURSOR receiver itself is considered");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
