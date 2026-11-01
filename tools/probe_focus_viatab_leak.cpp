// probe_focus_viatab_leak.cpp
//
// `FocusEvent::viaTab` must only be true for the focus change the Tab
// key actually caused.
//
// The SDK raises a global flag on WM_KEYDOWN(VK_TAB) and consumes it in
// the handler that reports the focus GAINING:
//
//     if (!sig->empty()) {
//         ...
//         ev.viaTab = g_focusChangeViaTab;
//         sig->emit(ev);
//         if (focused) g_focusChangeViaTab = false;
//     }
//
// The consumption is INSIDE the `!sig->empty()` guard. So when the
// widget that gains the focus has NO onFocus listener, the flag is
// never cleared — and it survives until the NEXT focus change, which
// then reports viaTab = true even though that change was made with the
// mouse.
//
// The symptom: the user presses Tab, focus moves to a widget nobody is
// watching, and then a mouse click on a watched widget reports a
// KEYBOARD focus change. An app that lays out differently for keyboard
// and mouse focus gets the wrong layout for no visible reason.
//
// This probe drives the exact sequence and checks the flag does not
// leak.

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

    std::printf("Focus: does the viaTab flag leak past a widget with no listener?\n");

    // A — no listener at all.
    // B — no listener at all.
    // C — HAS a listener, and reports what it saw.
    auto a = std::make_unique<Edit>(Edit::Options{ .text = L"A" });
    auto b = std::make_unique<Edit>(Edit::Options{ .text = L"B" });
    auto c = std::make_unique<Edit>(Edit::Options{ .text = L"C" });

    int cFocusCount = 0;
    bool cViaTab = false;
    c->onFocus.connect([&](const FocusEvent& e) {
        ++cFocusCount;
        cViaTab = e.viaTab;
    });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(a));
    root->Add(std::move(b));
    root->Add(std::move(c));

    Window w;
    w.title = L"focus viaTab";
    w.size  = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    HWND top = app.windows.back()->hwnd;

    // Find the three edit widgets.
    Edit* ea = nullptr; Edit* eb = nullptr; Edit* ec = nullptr;
    detail::Walk(app.windows.back()->root, [&](Widget& wd) {
        if (!wd.kind() || wcscmp(wd.kind(), L"Edit") != 0) return;
        if (!ea) ea = static_cast<Edit*>(&wd);
        else if (!eb) eb = static_cast<Edit*>(&wd);
        else if (!ec) ec = static_cast<Edit*>(&wd);
    });
    check(ea && eb && ec, "the three edit widgets were found");
    if (!ea || !eb || !ec) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    // ── Step 1: focus A, press Tab. Focus moves to B, which has NO
    //    listener — so the flag must still be consumed.
    ::SetFocus(ea->hwnd);
    // The Tab key has to go through the window that owns the focus, so
    // the focus navigation actually happens.
    ::SendMessageW(top, WM_KEYDOWN, VK_TAB, 0);
    ::SendMessageW(top, WM_KEYUP,   VK_TAB, 0);
    std::printf("  after Tab: focus is on %p (B=%p, C=%p)\n",
                (void*)::GetFocus(), (void*)eb->hwnd, (void*)ec->hwnd);

    // The Tab key's navigation depends on the focus order, so the test
    // does not insist on WHICH widget got the focus — only that the
    // flag does not survive to the next, mouse-driven, focus change.
    // (B is the widget without a listener, so the flag must be consumed
    // by whatever gained the focus.)
    if (::GetFocus() != eb->hwnd) {
        std::printf("  (focus landed on %p rather than B — the flag is still "
                    "consumed by whichever widget gained the focus)\n",
                    (void*)::GetFocus());
    }

    // ── Step 2: focus C with the MOUSE. The focus change was NOT
    //    caused by Tab, so viaTab must be false.
    //    The flag was left over from step 1 — B had no listener.
    ::SetFocus(ec->hwnd);
    std::printf("  C's onFocus fired %d time(s), viaTab=%d\n",
                cFocusCount, cViaTab ? 1 : 0);

    check(cFocusCount == 1, "C's onFocus fired once");
    check(cViaTab == false,
          "a mouse focus change reports viaTab = false (the flag did not leak)");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
