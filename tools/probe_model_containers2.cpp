// The remaining container-shaped model fields.
//
// probe_model_containers.cpp covered TreeView_::roots and ListView_::columns.
// This one covers the other three:
//
//   * TabControl_::tabs        — the tab strip
//   * Toolbar_::buttons        — the button row
//   * Statusbar_::parts        — the status bar sections
//
// Each is a PUBLIC vector, so a caller can replace it wholesale, and
// each has to reach the native control.
//
// The status bar is expected to be fine already: its SyncParts() pushes
// the parts on every pass. The tab strip and the toolbar are the ones
// worth checking.

#include "../gui.hpp"
#include <cstdio>
#include <string>
#include <oleacc.h>

using namespace gui;

// The text of a native toolbar button.
//
// The toolbar messages cannot read it back:
//   * TB_GETBUTTONTEXT answers -1 for EVERY button;
//   * TB_GETSTRING reports the right LENGTH but does not copy the
//     characters (neither the W nor the A variant, and not after
//     TB_SETUNICODEFORMAT).
//
// All of that was verified against a RAW Win32 toolbar built with the
// same TB_ADDSTRING / TB_ADDBUTTONS sequence and no SDK involved at all,
// so it is a comctl32 v6 quirk, not an SDK defect.
//
// What does work is the ACCESSIBILITY object: the toolbar exposes one
// accessible child per button, and the child's NAME is the button's text.
// That is the route used here.
static std::wstring ButtonText(HWND tb, int index) {
    IAccessible* acc = nullptr;
    if (FAILED(AccessibleObjectFromWindow(tb, OBJID_CLIENT,
                                          IID_IAccessible, (void**)&acc)) || !acc)
        return {};
    VARIANT v; v.vt = VT_I4; v.lVal = index + 1;   // children are 1-based
    BSTR b = nullptr;
    std::wstring s;
    if (SUCCEEDED(acc->get_accName(v, &b)) && b) {
        s = b;
        ::SysFreeString(b);
    }
    acc->Release();
    return s;
}

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

int main() {
    Application app;

    // ── TabControl_::tabs ──────────────────────────────────────────────
    {
        std::printf("TabControl_::tabs\n");
        auto tc = std::make_unique<TabControl_>();
        {
            TabPage p; p.title = L"First";
            auto body = std::make_unique<VStack>();
            auto lbl = std::make_unique<Label>();
            lbl->text = L"page one";
            body->Add(std::move(lbl));
            p.body = std::move(body);
            tc->tabs.push_back(std::move(p));
        }
        auto root = std::make_unique<VStack>();
        root->Add(std::move(tc));
        Window w; w.title = L"tc"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<TabControl_*>(app.windows.back()->root->children[0].get());

        const int before = (int)::SendMessageW(v->hwnd, TCM_GETITEMCOUNT, 0, 0);
        check(before == 1, "the tab strip starts with the one tab from the model");

        // Replace the tabs wholesale — three instead of one.
        {
            std::vector<TabPage> fresh;
            for (int i = 0; i < 3; ++i) {
                TabPage p;
                p.title = L"Tab" + std::to_wstring(i);
                auto body = std::make_unique<VStack>();
                auto lbl = std::make_unique<Label>();
                lbl->text = L"page " + std::to_wstring(i);
                body->Add(std::move(lbl));
                p.body = std::move(body);
                fresh.push_back(std::move(p));
            }
            v->tabs = std::move(fresh);
        }
        app.syncAll(*app.windows.back());

        const int after = (int)::SendMessageW(v->hwnd, TCM_GETITEMCOUNT, 0, 0);
        std::printf("      native tab count: %d -> %d\n", before, after);
        check(after == 3,
              "assigning `tabs` reaches the native tab strip (TCM_GETITEMCOUNT == 3)");

        wchar_t buf[128]{};
        TCITEMW t{};
        t.mask = TCIF_TEXT;
        t.pszText = buf;
        t.cchTextMax = 128;
        ::SendMessageW(v->hwnd, TCM_GETITEMW, 0, (LPARAM)&t);
        check(wcscmp(buf, L"Tab0") == 0,
              "the first native tab carries the model's title");
        if (buf[0]) std::printf("      (first tab title = %ls)\n", buf);
    }

    // ── Toolbar_::buttons ──────────────────────────────────────────────
    {
        std::printf("Toolbar_::buttons\n");
        auto tb = std::make_unique<Toolbar_>();
        {
            ToolbarButton b;
            b.icon = StockIcon::None;
            b.text = L"Open";
            tb->buttons.push_back(std::move(b));
        }
        auto root = std::make_unique<VStack>();
        root->Add(std::move(tb));
        Window w; w.title = L"tb"; w.size = { 500, 200 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<Toolbar_*>(app.windows.back()->root->children[0].get());

        const int before = (int)::SendMessageW(v->hwnd, TB_BUTTONCOUNT, 0, 0);
        check(before == 1, "the toolbar starts with the one button from the model");

        // Replace the buttons wholesale — three instead of one.
        {
            std::vector<ToolbarButton> fresh;
            for (int i = 0; i < 3; ++i) {
                ToolbarButton b;
                b.icon = StockIcon::None;
                b.text = L"Btn" + std::to_wstring(i);
                fresh.push_back(std::move(b));
            }
            v->buttons = std::move(fresh);
        }
        app.syncAll(*app.windows.back());

        const int after = (int)::SendMessageW(v->hwnd, TB_BUTTONCOUNT, 0, 0);
        std::printf("      native button count: %d -> %d\n", before, after);
        check(after == 3,
              "assigning `buttons` reaches the native toolbar (TB_BUTTONCOUNT == 3)");

        const std::wstring t = ButtonText(v->hwnd, 0);
        check(t == L"Btn0",
              "the first native button carries the model's text");
        if (!t.empty()) std::printf("      (first button text = %ls)\n", t.c_str());
    }

    // ── Statusbar_::parts ──────────────────────────────────────────────
    {
        std::printf("Statusbar_::parts\n");
        auto sb = std::make_unique<Statusbar_>();
        sb->parts.push_back(StatusbarPart{ L"hello", 80 });
        auto root = std::make_unique<VStack>();
        root->Add(std::move(sb));
        Window w; w.title = L"sb"; w.size = { 500, 200 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<Statusbar_*>(app.windows.back()->root->children[0].get());

        const int before = (int)::SendMessageW(v->hwnd, SB_GETPARTS, 0, 0);
        check(before == 1, "the status bar starts with the one part from the model");

        {
            std::vector<StatusbarPart> fresh;
            for (int i = 0; i < 3; ++i) {
                fresh.push_back(StatusbarPart{ L"part" + std::to_wstring(i), 60 });
            }
            v->parts = std::move(fresh);
        }
        app.syncAll(*app.windows.back());

        const int after = (int)::SendMessageW(v->hwnd, SB_GETPARTS, 0, 0);
        std::printf("      native part count: %d -> %d\n", before, after);
        check(after == 3,
              "assigning `parts` reaches the native status bar (SB_GETPARTS == 3)");

        wchar_t buf[128]{};
        ::SendMessageW(v->hwnd, SB_GETTEXT, 0, (LPARAM)buf);
        check(wcscmp(buf, L"part0") == 0,
              "the first native part carries the model's text");
        if (buf[0]) std::printf("      (first part text = %ls)\n", buf);
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
