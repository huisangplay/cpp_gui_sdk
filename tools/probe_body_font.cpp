// A container body REPLACED at runtime — do its new windows get the
// window's font?
//
// The creation path (createAll) applies the window's font to every widget
// it creates. But a body assigned at runtime is created by
// detail::CreateSubtree, which only creates the window — it does not
// apply the font, the event-forwarding subclass or the tooltip.
//
// So the question is: does a body replaced at runtime render in the SDK's
// font, or in the stock system font?

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

static HFONT fontOf(HWND h) {
    return (HFONT)::SendMessageW(h, WM_GETFONT, 0, 0);
}

// The font the window's own controls use.
static HFONT windowFontOf(Application& app) {
    auto* win = app.windows.back().get();
    HFONT f = nullptr;
    detail::WalkDeep(win->root, [&](Widget& cw) {
        if (!f && cw.hwnd) f = fontOf(cw.hwnd);
    });
    return f;
}

int main() {
    Application app;

    // ── GroupBox whose body is replaced at runtime ──────────────────────
    {
        std::printf("GroupBox with a runtime-replaced body\n");
        auto gb = std::make_unique<GroupBox_>();
        gb->title = L"box";
        {
            auto body = std::make_unique<VStack>();
            auto lbl = std::make_unique<Label>();
            lbl->text = L"first";
            body->Add(std::move(lbl));
            gb->body = std::move(body);
        }

        auto root = std::make_unique<VStack>();
        root->Add(std::move(gb));
        Window w; w.title = L"gb"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<GroupBox_*>(app.windows.back()->root->children[0].get());

        const HFONT winFont = windowFontOf(app);
        check(winFont != nullptr, "the window has a font");

        // Replace the body at runtime.
        {
            auto body = std::make_unique<VStack>();
            auto lbl = std::make_unique<Label>();
            lbl->text = L"second";
            body->Add(std::move(lbl));
            v->body = std::move(body);
        }
        app.syncAll(*app.windows.back());

        auto* newLbl = dynamic_cast<Label*>(v->body->children[0].get());
        check(newLbl && newLbl->hwnd, "the new body has a native window");
        if (newLbl && newLbl->hwnd) {
            const HFONT f = fontOf(newLbl->hwnd);
            std::printf("      window font: %p   new label font: %p\n",
                        (void*)winFont, (void*)f);
            check(f != nullptr, "the new label has a font");
            check(f == winFont, "the new label has the WINDOW's font");
        }
    }

    // ── TabControl whose tab body is replaced at runtime ───────────────
    {
        std::printf("TabControl with a runtime-replaced tab body\n");
        auto tc = std::make_unique<TabControl_>();
        {
            TabPage p; p.title = L"One";
            auto body = std::make_unique<VStack>();
            auto lbl = std::make_unique<Label>();
            lbl->text = L"first";
            body->Add(std::move(lbl));
            p.body = std::move(body);
            tc->tabs.push_back(std::move(p));
        }

        auto root = std::make_unique<VStack>();
        root->Add(std::move(tc));
        Window w; w.title = L"tc"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<TabControl_*>(app.windows.back()->root->children[0].get());

        const HFONT winFont = windowFontOf(app);

        // Replace the tab's body at runtime.
        {
            auto body = std::make_unique<VStack>();
            auto lbl = std::make_unique<Label>();
            lbl->text = L"second";
            body->Add(std::move(lbl));
            v->tabs[0].body = std::move(body);
        }
        app.syncAll(*app.windows.back());

        auto* newLbl = dynamic_cast<Label*>(v->tabs[0].body->children[0].get());
        check(newLbl && newLbl->hwnd, "the new tab body has a native window");
        if (newLbl && newLbl->hwnd) {
            const HFONT f = fontOf(newLbl->hwnd);
            std::printf("      window font: %p   new label font: %p\n",
                        (void*)winFont, (void*)f);
            check(f != nullptr, "the new label has a font");
            check(f == winFont, "the new label has the WINDOW's font");
        }
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
