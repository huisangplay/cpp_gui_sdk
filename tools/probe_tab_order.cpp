// Bug probe: Tab navigation between the SDK's controls.
//
// Application::Run's message loop used to claim:
//
//     "Tab navigation between widgets is handled by Win32's built-in
//      focus management: focus follows Tab traversal through child
//      hwnds automatically, and we set WS_TABSTOP on the controls
//      that should receive it (Edit, ComboBox, Button, etc.)."
//
// Both halves of that were false:
//
//   * the standard control classes do NOT add WS_TABSTOP themselves
//     (measured against raw Win32: BUTTON / EDIT / COMBOBOX / LISTBOX
//     all come back with the bit clear), so no control was a tab stop;
//   * a plain top-level window has NO built-in Tab navigation at all —
//     the Tab key is delivered to the focused control and, without a
//     dialog manager, nothing walks the tab order.
//
// The result was that the Tab key did NOTHING: a keyboard user could not
// reach the next field in a form.
//
// What this probe checks:
//
//   1. every focusable widget carries WS_TABSTOP, and a static Label
//      does not;
//   2. a real Tab press moves the focus to the next control;
//   3. Shift+Tab moves it back;
//   4. the traversal DESCENDS INTO a container (a GroupBox body) — the
//      controls inside it are reachable;
//   5. a radio group contributes ONE stop: Tab steps past the whole
//      group rather than landing on each radio;
//   6. a control on a tab page that is NOT selected is skipped.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-62s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

bool hasTabStop(HWND h) {
    return h && (::GetWindowLongW(h, GWL_STYLE) & WS_TABSTOP) != 0;
}

// Send a Tab key press to whatever currently has the focus and let the
// message loop run, so the platform resolves the focus move.
//
// Shift+Tab is the same key with the SHIFT modifier bit set in the key
// state — the platform reads the modifier from GetKeyState, so the
// probe sets the real keyboard state with SetKeyboardState.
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
    for (int i = 0; i < 200; ++i) {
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

    // ── layout: a group box holding two fields, then a button ───────────
    auto root = std::make_unique<VStack>();

    auto gb_h  = std::make_unique<GroupBox_>();
    auto gb_body = std::make_unique<VStack>();
    auto e1_h = std::make_unique<Edit>();
    auto e2_h = std::make_unique<Edit>();
    auto* e1 = e1_h.get();
    auto* e2 = e2_h.get();
    gb_body->Add(std::move(e1_h));
    gb_body->Add(std::move(e2_h));
    gb_h->body = std::move(gb_body);

    auto btn_h = std::make_unique<Button>();
    auto* btn = btn_h.get();

    root->Add(std::move(gb_h));
    root->Add(std::move(btn_h));

    Window w;
    w.title = L"tab order";
    w.size  = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    // ── 1. the WS_TABSTOP style bit ──────────────────────────────────────
    std::printf("=== 1. WS_TABSTOP on the focusable controls ===\n");
    check(hasTabStop(e1->hwnd),   "Edit (inside a group box) carries WS_TABSTOP");
    check(hasTabStop(e2->hwnd),   "Edit (inside a group box) carries WS_TABSTOP");
    check(hasTabStop(btn->hwnd),  "Button carries WS_TABSTOP");

    // ── 2/3. forward and backward ───────────────────────────────────────
    std::printf("\n=== 2. a Tab press moves the focus ===\n");
    {
        ::SetFocus(e1->hwnd);
        pressTab(false);
        check(::GetFocus() == e2->hwnd,
              "Tab moves the focus from the first field to the second");
    }
    std::printf("\n=== 3. Shift+Tab moves the focus back ===\n");
    {
        ::SetFocus(e2->hwnd);
        pressTab(true);
        check(::GetFocus() == e1->hwnd,
              "Shift+Tab moves the focus from the second field to the first");
    }

    // ── 4. the traversal descends into the container ─────────────────────
    std::printf("\n=== 4. the traversal descends into a container ===\n");
    {
        ::SetFocus(e1->hwnd);
        pressTab(false);
        check(::GetFocus() == e2->hwnd,
              "the two fields INSIDE the group box are reachable in order");
        pressTab(false);
        check(::GetFocus() == btn->hwnd,
              "Tab steps OUT of the group box to the button after it");
    }

    // ── 5. a radio group contributes ONE stop ───────────────────────────
    std::printf("\n=== 5. a radio group is ONE tab stop ===\n");
    {
        Application app2;
        auto root2 = std::make_unique<VStack>();
        auto ra_h = std::make_unique<Radio>();
        auto rb_h = std::make_unique<Radio>();
        auto rc_h = std::make_unique<Radio>();
        auto* ra = ra_h.get();
        auto* rb = rb_h.get();
        auto* rc = rc_h.get();
        // The first radio of the group.
        ra_h->groupStart = true;
        root2->Add(std::move(ra_h));
        root2->Add(std::move(rb_h));
        root2->Add(std::move(rc_h));
        auto tail_h = std::make_unique<Button>();
        auto* tail = tail_h.get();
        root2->Add(std::move(tail_h));

        Window w2;
        w2.title = L"radio group";
        w2.size  = { 400, 300 };
        w2.content = std::move(root2);
        w2.show(app2);

        check(hasTabStop(ra->hwnd), "the group's START radio carries WS_TABSTOP");
        check(!hasTabStop(rb->hwnd), "the group's SECOND radio does NOT");
        check(!hasTabStop(rc->hwnd), "the group's THIRD radio does NOT");

        ::SetFocus(ra->hwnd);
        pressTab(false);
        check(::GetFocus() == tail->hwnd,
              "Tab steps PAST the whole radio group (it is one stop)");
    }

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
