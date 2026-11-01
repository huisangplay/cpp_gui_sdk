// probe_widget_events.cpp
//
// Category B1 / B2 / B3 — the keyboard, focus and hover signals.
//
// What this pins down:
//
//   1. `onKeyDown` / `onChar` / `onKeyUp` fire for the FOCUSED widget,
//      with the right virtual key and character.
//   2. `onFocus` / `onBlur` fire when the focus moves, and `viaTab` says
//      whether the move came from the keyboard.
//   3. `onMouseEnter` / `onMouseLeave` fire as the pointer crosses the
//      widget's edge.
//
// The events are driven the way Windows delivers them: the messages are
// posted straight to the top-level window, which is where the SDK's
// dispatcher sees them.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

int main() {
    Application app;

    auto edit = std::make_unique<Edit>();
    edit->text = L"hello";

    auto root = std::make_unique<VStack>();
    root->Add(std::move(edit));
    Window w;
    w.title = L"widget-events";
    w.size  = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    auto* v = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());
    if (!v) { std::printf("  FAIL the edit was not created\n"); return 1; }

    HWND top = app.windows.back()->hwnd;

    std::printf("Widget keyboard / focus / hover signals\n");

    // ── the keyboard signals ────────────────────────────────────────────
    int keyDown = 0, keyUp = 0, charCount = 0;
    int lastVKey = 0, lastChar = 0;
    bool sawRepeat = false;
    v->onKeyDown.connect([&](const KeyEvent& e) {
        ++keyDown; lastVKey = e.vkey; sawRepeat = e.repeat;
    });
    v->onChar.connect([&](const KeyEvent& e) {
        ++charCount; lastChar = (int)e.ch;
    });
    v->onKeyUp.connect([&](const KeyEvent& e) {
        ++keyUp; lastVKey = e.vkey;
    });

    // The key events are reported for the widget that HAS the focus.
    ::SetFocus(v->hwnd);
    check(::GetFocus() == v->hwnd, "the edit has the focus");

    ::SendMessageW(top, WM_KEYDOWN, 'A', 0);
    ::SendMessageW(top, WM_CHAR,  'A', 0);
    ::SendMessageW(top, WM_KEYUP,   'A', 0);

    check(keyDown == 1, "onKeyDown fired once");
    check(charCount == 1, "onChar fired once");
    check(keyUp == 1, "onKeyUp fired once");
    check(lastVKey == 'A', "the virtual key is reported");
    check(lastChar == 'A', "the character is reported");
    check(!sawRepeat, "a fresh key press is not a repeat");

    // A key with the repeat bit set (lParam bit 30) is a repeat.
    ::SendMessageW(top, WM_KEYDOWN, 'B', 1LL << 30);
    check(sawRepeat, "the repeat flag is reported");

    // ── the focus signals ───────────────────────────────────────────────
    int focusCount = 0, blurCount = 0;
    bool lastFocused = false, lastViaTab = false;
    v->onFocus.connect([&](const FocusEvent& e) {
        ++focusCount; lastFocused = e.focused; lastViaTab = e.viaTab;
    });
    v->onBlur.connect([&](const FocusEvent& e) {
        ++blurCount; lastFocused = e.focused; lastViaTab = e.viaTab;
    });

    // Give the focus away — the blur fires.
    ::SetFocus(top);
    check(blurCount == 1, "onBlur fired when the focus left");
    check(!lastFocused, "the blur event says the widget is not focused");
    check(!lastViaTab, "a mouse focus change is not viaTab");

    // Take it back.
    ::SetFocus(v->hwnd);
    check(focusCount == 1, "onFocus fired when the focus arrived");
    check(lastFocused, "the focus event says the widget is focused");

    // A Tab key press before the focus moves marks the move as viaTab.
    //
    // The flag is raised by the subclass on WM_KEYDOWN(VK_TAB) and
    // cleared when that key handling finishes, so the focus change it
    // causes is reported as a keyboard move.
    ::SetFocus(top);
    focusCount = 0; blurCount = 0;
    ::SendMessageW(v->hwnd, WM_KEYDOWN, VK_TAB, 0);
    ::SetFocus(v->hwnd);
    check(focusCount == 1, "the focus event fired after the Tab");
    check(lastViaTab, "the Tab focus change is reported as viaTab");

    // ── the hover signals ───────────────────────────────────────────────
    int enterCount = 0, leaveCount = 0;
    bool lastInside = false;
    v->onMouseEnter.connect([&](const HoverEvent& e) {
        ++enterCount; lastInside = e.inside;
    });
    v->onMouseLeave.connect([&](const HoverEvent& e) {
        ++leaveCount; lastInside = e.inside;
    });

    // The pointer moves onto the widget. The SDK asks for WM_MOUSELEAVE
    // on the widget's behalf, so the leave can be delivered later.
    ::SendMessageW(v->hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(5, 5));
    check(enterCount == 1, "onMouseEnter fired when the pointer arrived");
    check(lastInside, "the enter event says the pointer is inside");

    // A second move inside the widget does not fire the enter again.
    ::SendMessageW(v->hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(9, 9));
    check(enterCount == 1, "a move inside does not fire the enter again");

    // The pointer leaves.
    ::SendMessageW(v->hwnd, WM_MOUSELEAVE, 0, 0);
    check(leaveCount == 1, "onMouseLeave fired when the pointer left");
    check(!lastInside, "the leave event says the pointer is outside");

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
