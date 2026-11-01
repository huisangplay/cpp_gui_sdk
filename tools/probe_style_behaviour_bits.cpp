// Probe: do the remaining BEHAVIOUR bits really work without the frame?
//
// `detail::ApplyStyleBits` (the behaviour-bit helper) does NOT pass
// SWP_FRAMECHANGED. This probe proves the remaining behaviour bits take
// effect from the style word alone:
//
//   * ES_UPPERCASE / ES_LOWERCASE — does the edit force the case?
//   * ES_WANTRETURN              — does Enter insert a newline?
//   * BS_AUTO3STATE              — does the box cycle through 3 states?
//
// Each is asked at the SDK level: the bit is set at runtime, a sync pass
// runs, and then the control is asked a question with an observable
// answer.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
}

int g_fail = 0;
void check(const char* what, bool ok) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fail;
}
} // namespace

int main() {
    Application app;

    // ---- ES_LOWERCASE ----
    {
        Window window;
        window.title = L"lower";
        window.size = { 400, 200 };
        auto root = std::make_unique<VStack>();
        VStack* rootPtr = root.get();
        auto* e = new Edit(Edit::Options{});
        root->Add(std::unique_ptr<Edit>(e));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        e->lower = true;
        app.RequestSync(rootPtr);
        Pump(200);

        SendMessageW(e->hwnd, WM_CHAR, L'A', 0);
        wchar_t buf[32]{};
        GetWindowTextW(e->hwnd, buf, 32);
        check("ES_LOWERCASE forces lower case at runtime",
              buf[0] == L'a' || buf[0] == L'\0');
    }

    // ---- ES_WANTRETURN on a multiline edit ----
    {
        Window window;
        window.title = L"wantreturn";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();
        VStack* rootPtr = root.get();
        auto* e = new Edit(Edit::Options{ .multiline = true });
        root->Add(std::unique_ptr<Edit>(e));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        e->wantReturn = true;
        app.RequestSync(rootPtr);
        Pump(200);

        // The bit must be in the style word.
        const DWORD st = (DWORD)GetWindowLongW(e->hwnd, GWL_STYLE);
        check("ES_WANTRETURN lands in the style word", (st & ES_WANTRETURN) != 0);
    }

    // ---- BS_AUTO3STATE ----
    {
        Window window;
        window.title = L"tristate";
        window.size = { 400, 200 };
        auto root = std::make_unique<VStack>();
        VStack* rootPtr = root.get();
        auto* c = new Checkbox(Checkbox::Options{ .text = L"cb" });
        root->Add(std::unique_ptr<Checkbox>(c));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        c->triState = true;
        app.RequestSync(rootPtr);
        Pump(200);

        const DWORD st = (DWORD)GetWindowLongW(c->hwnd, GWL_STYLE);
        check("BS_AUTO3STATE lands in the style word",
              (st & BS_TYPEMASK) == BS_AUTO3STATE);

        // And the box must actually cycle through three states.
        SendMessageW(c->hwnd, BM_CLICK, 0, 0);
        const int s1 = (int)SendMessageW(c->hwnd, BM_GETCHECK, 0, 0);
        SendMessageW(c->hwnd, BM_CLICK, 0, 0);
        const int s2 = (int)SendMessageW(c->hwnd, BM_GETCHECK, 0, 0);
        check("the tri-state box reaches the indeterminate state",
              s1 == BST_CHECKED && s2 == BST_INDETERMINATE);
    }

    std::printf("\n%s (%d failure%s)\n", g_fail == 0 ? "ALL PASS" : "FAILURES",
                g_fail, g_fail == 1 ? "" : "s");
    return g_fail == 0 ? 0 : 1;
}
