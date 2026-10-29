// Checks that Edit's scalar model fields reach the native control on a
// sync pass (DESIGN.md §12).
//
// `text` was already mirrored. These three were write-only: assigning
// them after the widget existed left the native control unchanged.
#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static void check(bool ok, const char* name) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", name);
    if (!ok) ++g_fail;
}

int main() {
    Application app;

    std::printf("Edit: a directly assigned placeholder reaches the control\n");
    {
        auto e = std::make_unique<Edit>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(e));
        Window w; w.title = L"edit-ph"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* ed = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());
        if (!ed) { check(false, "edit found"); }
        else {
            ed->text.clear();
            app.syncAll(*app.windows.back());

            ed->placeholder = L"type here";
            app.syncAll(*app.windows.back());

            // EM_GETCUEBANNER takes the buffer in wParam and its length
            // (in chars, INCLUDING the terminator) in lParam. The return
            // is the chars copied, NOT counting the terminator.
            wchar_t banner[256]{};
            LRESULT got = ::SendMessageW(ed->hwnd, EM_GETCUEBANNER,
                                         (WPARAM)banner, (LPARAM)256);
            std::printf("    (EM_GETCUEBANNER -> %d, text=%ls)\n",
                        (int)got, banner);
            // EM_GETCUEBANNER returns nonzero on SUCCESS (it is a BOOL),
            // not a character count — the text comes back through the
            // buffer. An empty buffer means "no banner", whether or not
            // the call itself succeeded.
            check(got != 0 && std::wstring(banner) == L"type here",
                  "placeholder reaches the control");

            // An empty placeholder CLEARS the banner — the "no hint" state
            // has to be representable, or it can never be turned off.
            //
            // EM_SETCUEBANNER with an empty string clears the text, but
            // EM_GETCUEBANNER still reports success — only the BUFFER
            // tells "no banner".
            ed->placeholder.clear();
            app.syncAll(*app.windows.back());
            banner[0] = L'X'; banner[1] = L'\0';
            got = ::SendMessageW(ed->hwnd, EM_GETCUEBANNER,
                                 (WPARAM)banner, (LPARAM)256);
            std::printf("    (after clear: EM_GETCUEBANNER -> %d, text=%ls)\n",
                        (int)got, banner);
            check(banner[0] == L'\0',
                  "clearing the placeholder clears the banner");

            // The banner must not come back on its own: the model says
            // "no hint" and the control has to keep saying that.
            app.syncAll(*app.windows.back());
            got = ::SendMessageW(ed->hwnd, EM_GETCUEBANNER,
                                 (WPARAM)banner, (LPARAM)256);
            check(banner[0] == L'\0',
                  "the cleared banner stays cleared");
        }
    }

    std::printf("\nEdit: a directly assigned maxChars reaches the control\n");
    {
        auto e = std::make_unique<Edit>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(e));
        Window w; w.title = L"edit-max"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* ed = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());
        if (!ed) { check(false, "edit found"); }
        else {
            ed->maxChars = 5;
            app.syncAll(*app.windows.back());
            LRESULT lim = ::SendMessageW(ed->hwnd, EM_GETLIMITTEXT, 0, 0);
            check(lim == 5, "maxChars reaches the control");
        }
    }

    std::printf("\nEdit: a directly assigned readOnly reaches the control\n");
    {
        auto e = std::make_unique<Edit>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(e));
        Window w; w.title = L"edit-ro"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* ed = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());
        if (!ed) { check(false, "edit found"); }
        else {
            ed->readOnly = true;
            app.syncAll(*app.windows.back());
            LONG style = ::GetWindowLongW(ed->hwnd, GWL_STYLE);
            check((style & ES_READONLY) != 0,
                  "readOnly=true reaches the control");

            ed->readOnly = false;
            app.syncAll(*app.windows.back());
            style = ::GetWindowLongW(ed->hwnd, GWL_STYLE);
            check((style & ES_READONLY) == 0,
                  "readOnly=false reaches the control");
        }
    }

    if (g_fail == 0) std::printf("\nall checks passed\n");
    else std::printf("\n%d checks FAILED\n", g_fail);
    return g_fail ? 1 : 0;
}
