// Bug probe: the Tab key — traversal vs. the control's own use of it.
//
// The SDK drives the Tab traversal itself (a plain top-level window has
// no built-in one — see DESIGN.md §16.26). But a control that HAS a
// use for the Tab key keeps it.
//
// The native behaviour, measured against raw Win32:
//
//     single-line EDIT   "abc"  ->  "abc"          (the Tab is ignored)
//     MULTILINE EDIT    "abc"  ->  "\t\tabc"       (the Tab is inserted)
//
// So a multiline text field is a place where Tab means "indent", not
// "next field". Consuming it there would break the multi-line editor.
//
// What this probe checks:
//
//   1. a single-line Edit: Tab moves the focus;
//   2. a multiline Edit: Tab INSERTS a tab character and keeps the focus;
//   3. a multiline Edit with Shift+Tab: also inserts (the shift is not a
//      "go back" signal inside a text field either).
//
// And, in probe_tab_multiline_order.cpp, that the traversal steps OVER a
// multiline field instead of landing on it.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-64s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

void pressTab(bool shift) {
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

// The text currently in the edit, read back from the native control.
std::wstring editText(HWND h) {
    const int len = (int)::SendMessageW(h, WM_GETTEXTLENGTH, 0, 0);
    std::vector<wchar_t> buf((size_t)len + 2, L'\0');
    ::GetWindowTextW(h, buf.data(), len + 2);
    return std::wstring(buf.data());
}
} // namespace

int main() {
    Application app;
    auto root = std::make_unique<VStack>();

    auto single_h = std::make_unique<Edit>();
    auto* single = single_h.get();
    single_h->text = L"abc";

    auto multi_h = std::make_unique<Edit>();
    auto* multi = multi_h.get();
    multi_h->text = L"abc";
    multi_h->multiline = true;

    auto tail_h = std::make_unique<Edit>();
    auto* tail = tail_h.get();

    root->Add(std::move(single_h));
    root->Add(std::move(multi_h));
    root->Add(std::move(tail_h));

    Window w;
    w.title = L"tab in a text field";
    w.size  = { 400, 320 };
    w.content = std::move(root);
    w.show(app);

    // ── 1. a single-line edit: the Tab moves the focus ──────────────────
    std::printf("=== 1. a single-line Edit ===\n");
    {
        ::SetFocus(single->hwnd);
        pressTab(false);
        check(::GetFocus() != single->hwnd,
              "Tab moves the focus away from the single-line field");
        check(editText(single->hwnd) == L"abc",
              "the single-line field's text is unchanged");
    }

    // ── 2. a multiline edit: the Tab is inserted ───────────────────────
    std::printf("\n=== 2. a multiline Edit ===\n");
    {
        ::SetFocus(multi->hwnd);
        // Put the caret at the end, so the inserted tab is unambiguous.
        ::SendMessageW(multi->hwnd, EM_SETSEL, -1, -1);
        pressTab(false);
        const std::wstring t = editText(multi->hwnd);
        std::printf("  the field now holds %zu chars\n", t.size());
        check(t.find(L'\t') != std::wstring::npos,
              "Tab inserted a tab character into the multiline field");
        check(::GetFocus() == multi->hwnd,
              "the focus STAYED in the multiline field");
    }

    // ── 3. Shift+Tab in a multiline edit ────────────────────────────────
    std::printf("\n=== 3. Shift+Tab in a multiline Edit ===\n");
    {
        ::SetFocus(multi->hwnd);
        const std::wstring before = editText(multi->hwnd);
        pressTab(true);
        const std::wstring after = editText(multi->hwnd);
        check(after.size() > before.size(),
              "Shift+Tab inserted a tab character too");
        check(::GetFocus() == multi->hwnd,
              "the focus STAYED in the multiline field");
    }

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
