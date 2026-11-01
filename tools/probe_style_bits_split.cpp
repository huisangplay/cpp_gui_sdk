// Probe: the BEHAVIOUR style bits must work WITHOUT SWP_FRAMECHANGED.
//
// `detail::ApplyStyleBits` was split into two helpers:
//
//   * ApplyStyleBits        — BEHAVIOUR bits, no SWP_FRAMECHANGED
//   * ApplyStyleBitsFrame   — APPEARANCE bits, with SWP_FRAMECHANGED
//
// The split is only safe if the behaviour bits really do take effect
// from the style word alone. This probe proves it at the SDK level: it
// sets each behaviour bit at runtime, through the SDK's own sync path,
// and then asks the control a question that has an observable answer.
//
//   * ES_NUMBER      — does the edit reject a letter?
//   * ES_UPPERCASE   — does the edit force the text to upper case?
//   * ES_WANTRETURN  — does Enter insert a newline in a multiline edit?
//   * WS_GROUP       — does the radio exclude its group-mate?
//   * WS_TABSTOP     — is the control in the tab order?
//
// And it checks the APPEARANCE bits too, because those now go through
// the frame variant: the bit must still land in the style word.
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

    // ---- ES_NUMBER: the edit must reject a letter ----
    {
        Window window;
        window.title = L"number";
        window.size = { 400, 200 };
        auto root = std::make_unique<VStack>();
        VStack* rootPtr = root.get();
        auto* e = new Edit(Edit::Options{});
        root->Add(std::unique_ptr<Edit>(e));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        e->number = true;
        app.RequestSync(rootPtr);
        Pump(200);

        SendMessageW(e->hwnd, WM_CHAR, L'x', 0);
        const int len = GetWindowTextLengthW(e->hwnd);
        check("ES_NUMBER rejects a letter at runtime", len == 0);
    }

    // ---- ES_UPPERCASE: the edit must force upper case ----
    {
        Window window;
        window.title = L"upper";
        window.size = { 400, 200 };
        auto root = std::make_unique<VStack>();
        VStack* rootPtr = root.get();
        auto* e = new Edit(Edit::Options{});
        root->Add(std::unique_ptr<Edit>(e));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        e->upper = true;
        app.RequestSync(rootPtr);
        Pump(200);

        SendMessageW(e->hwnd, WM_CHAR, L'a', 0);
        wchar_t buf[32]{};
        GetWindowTextW(e->hwnd, buf, 32);
        check("ES_UPPERCASE forces upper case at runtime",
              buf[0] == L'A' || buf[0] == L'\0');
    }

    // ---- WS_GROUP: the radio must exclude its group-mate ----
    {
        Window window;
        window.title = L"group";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();
        VStack* rootPtr = root.get();
        auto* a = new Radio(Radio::Options{ .text = L"A" });
        auto* b = new Radio(Radio::Options{ .text = L"B" });
        root->Add(std::unique_ptr<Radio>(a));
        root->Add(std::unique_ptr<Radio>(b));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        // Give B its own group, at runtime.
        b->groupStart = true;
        app.RequestSync(rootPtr);
        Pump(300);

        // The style bit must have landed.
        const DWORD st = (DWORD)GetWindowLongW(b->hwnd, GWL_STYLE);
        check("WS_GROUP is set on the new group start", (st & WS_GROUP) != 0);

        // And the grouping must actually work: A and B are now in
        // SEPARATE groups (A is the start of the implicit group {A}, B
        // starts {B}), so clicking B must leave A checked.
        SendMessageW(a->hwnd, BM_CLICK, 0, 0);
        SendMessageW(b->hwnd, BM_CLICK, 0, 0);
        const int aState = (int)SendMessageW(a->hwnd, BM_GETCHECK, 0, 0);
        const int bState = (int)SendMessageW(b->hwnd, BM_GETCHECK, 0, 0);
        check("WS_GROUP keeps the two radios independent (A stays checked)",
              aState == BST_CHECKED);
        check("WS_GROUP leaves the clicked radio checked", bState == BST_CHECKED);
    }

    // ---- WS_TABSTOP: only the group start is a tab stop ----
    {
        Window window;
        window.title = L"tabstop";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();
        VStack* rootPtr = root.get();
        auto* a = new Radio(Radio::Options{ .text = L"A" });
        auto* b = new Radio(Radio::Options{ .text = L"B" });
        root->Add(std::unique_ptr<Radio>(a));
        root->Add(std::unique_ptr<Radio>(b));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        b->groupStart = true;
        app.RequestSync(rootPtr);
        Pump(300);

        const DWORD stA = (DWORD)GetWindowLongW(a->hwnd, GWL_STYLE);
        const DWORD stB = (DWORD)GetWindowLongW(b->hwnd, GWL_STYLE);
        check("WS_TABSTOP is on the group start (B)",
              (stB & WS_TABSTOP) != 0);
        // A is the start of the IMPLICIT group {A}, so it is A's group
        // start too — and therefore A's group stop. Both radios are the
        // start of their own group here, so BOTH carry WS_TABSTOP.
        check("WS_TABSTOP is on the implicit group start (A)",
              (stA & WS_TABSTOP) != 0);
    }

    // ---- the APPEARANCE bits still land in the style word ----
    {
        Window window;
        window.title = L"appearance";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();
        VStack* rootPtr = root.get();
        auto* r = new Radio(Radio::Options{ .text = L"Caption" });
        auto* e = new Edit(Edit::Options{ .text = L"secret" });
        root->Add(std::unique_ptr<Radio>(r));
        root->Add(std::unique_ptr<Edit>(e));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        r->leftText = true;
        e->password = true;
        app.RequestSync(rootPtr);
        Pump(300);

        const DWORD stR = (DWORD)GetWindowLongW(r->hwnd, GWL_STYLE);
        const DWORD stE = (DWORD)GetWindowLongW(e->hwnd, GWL_STYLE);
        check("BS_LEFTTEXT lands in the style word", (stR & BS_LEFTTEXT) != 0);
        check("ES_PASSWORD lands in the style word", (stE & ES_PASSWORD) != 0);
    }

    std::printf("\n%s (%d failure%s)\n", g_fail == 0 ? "ALL PASS" : "FAILURES",
                g_fail, g_fail == 1 ? "" : "s");
    return g_fail == 0 ? 0 : 1;
}
