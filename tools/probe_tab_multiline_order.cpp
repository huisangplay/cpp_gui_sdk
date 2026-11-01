// Bug probe: a MULTILINE text field is a tab stop too.
//
// A multiline edit keeps the Tab key for itself (it inserts a tab
// character), so it is never the target of the traversal — but the
// question this probe answers is different: is it still CORRECT for it
// to carry WS_TABSTOP?
//
// The answer matters because the traversal walks the tab order with
// GetNextDlgTabItem(), and a control that carries WS_TABSTOP but is
// never reachable is not harmful — it is simply skipped, because the
// traversal never lands on it (the multiline field keeps the key).
//
// But the reverse IS harmful: if the multiline field does NOT carry
// WS_TABSTOP, then the traversal cannot LEAVE it either — it would be
// an invisible wall in the tab order.
//
// So the check is: a multiline Edit still carries WS_TABSTOP, and the
// traversal still reaches the control AFTER it.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-64s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

void pressTab(bool shift = false) {
    BYTE ks[256] = {};
    ::GetKeyboardState(ks);
    ks[VK_SHIFT] = shift ? 0x80 : 0x00;
    ::SetKeyboardState(ks);
    HWND focus = ::GetFocus();
    if (!focus) return;
    ::PostMessageW(focus, WM_KEYDOWN, VK_TAB, 0);
    ::PostMessageW(focus, WM_KEYUP,   VK_TAB, 0);
    MSG msg;
    for (int i = 0; i < 150; ++i) {
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        ::Sleep(1);
    }
}
} // namespace

int main() {
    Application app;
    auto root = std::make_unique<VStack>();

    auto before_h = std::make_unique<Edit>();
    auto* before = before_h.get();
    root->Add(std::move(before_h));

    auto multi_h = std::make_unique<Edit>();
    auto* multi = multi_h.get();
    multi_h->multiline = true;
    root->Add(std::move(multi_h));

    auto tail_h = std::make_unique<Edit>();
    auto* tail = tail_h.get();
    root->Add(std::move(tail_h));

    Window w;
    w.title = L"multiline in the tab order";
    w.size  = { 400, 320 };
    w.content = std::move(root);
    w.show(app);

    std::printf("=== a multiline field in the tab order ===\n");
    check((::GetWindowLongW(multi->hwnd, GWL_STYLE) & WS_TABSTOP) != 0,
          "the multiline field still carries WS_TABSTOP");

    // The traversal must be able to STEP OVER it: from the field before
    // it, one Tab has to reach the field after it — the multiline field
    // must not be a wall.
    ::SetFocus(before->hwnd);
    pressTab();
    check(::GetFocus() == tail->hwnd,
          "the traversal steps OVER the multiline field");
    check(::GetFocus() != multi->hwnd,
          "the traversal never LANDS on the multiline field");

    // And coming back the other way.
    ::SetFocus(tail->hwnd);
    pressTab(true);
    check(::GetFocus() == before->hwnd,
          "Shift+Tab steps back over the multiline field");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
