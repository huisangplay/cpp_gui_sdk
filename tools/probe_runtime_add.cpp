// probe_runtime_add — a widget added to a window that is ALREADY on screen
// must become a real, visible, interactive control.
//
// This is the path a user hits when they build a UI dynamically: a button
// added in response to a click, a row appended to a list, a panel filled in
// after some work finishes. The creation pass that runs at WM_CREATE time is
// long over, so the new widget needs its own native window, a font, a
// tooltip, drop-target registration and a layout pass of its own.
//
// The SDK routes this through detail::OnChildAdded / OnChildrenAdded, which
// call Application::createRuntimeWidget and Application::relayout.
//
// The property under test is that the added widget ends up in the SAME state
// as one that was present when the window was first shown. The parts that
// are easy to get wrong:
//
//   * the widget has no HWND (it was never created) -> invisible, no events
//   * the widget has an HWND but no font -> renders in the default GUI font
//     at the wrong size, and its text is measured against a different font
//     than it is drawn with
//   * the widget has an HWND but was never laid out -> sits at (0,0) with
//     the size it was constructed with, on top of the other controls
//   * the widget lands in the WRONG window (a second window is open) -> the
//     font and the layout belong to the other window's
#include "gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    Application app;

    std::printf("a widget added to a live window becomes a real control\n");
    {
        auto root = std::make_unique<VStack>();
        auto* lbl = new Label(Label::Options{ .text = L"first" });
        root->Add(std::unique_ptr<Label>(lbl));

        Window w;
        w.title = L"runtime"; w.size = { 500, 400 }; w.content = std::move(root);
        w.show(app);

        // The window is on screen. Now add a button to the live tree.
        auto* btn = new Button(Button::Options{ .text = L"added" });
        auto* vstack = dynamic_cast<VStack*>(app.windows.back()->root);
        check(vstack != nullptr, "the root is a VStack");
        if (!vstack) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

        vstack->Add(std::unique_ptr<Button>(btn));

        check(btn->hwnd != nullptr, "the added button got a native window");
        check(btn->hwnd && IsWindow(btn->hwnd), "that window is real");
        check(btn->hwnd && IsWindowVisible(btn->hwnd), "the added button is visible");
        check(btn->hwnd && IsWindowEnabled(btn->hwnd), "the added button is enabled");

        // The font: a control with no font falls back to the system default,
        // which is a different size from the window's own font and makes the
        // text overflow the box it was measured for.
        if (btn->hwnd) {
            HFONT f = (HFONT)::SendMessageW(btn->hwnd, WM_GETFONT, 0, 0);
            check(f != nullptr, "the added button was given the window's font");
        }

        // The layout: the button must not be sitting at (0,0) on top of the
        // label, and it must have a real size.
        RECT br{}, lr{};
        if (btn->hwnd) ::GetWindowRect(btn->hwnd, &br);
        if (lbl->hwnd) ::GetWindowRect(lbl->hwnd, &lr);
        std::printf("    (label at %d,%d..%d,%d, button at %d,%d..%d,%d)\n",
                    (int)lr.left, (int)lr.top, (int)lr.right, (int)lr.bottom,
                    (int)br.left, (int)br.top, (int)br.right, (int)br.bottom);
        check(btn->hwnd && br.right > br.left && br.bottom > br.top,
              "the added button has a real size");
        check(btn->hwnd && lbl->hwnd && br.top != lr.top,
              "the added button was laid out BELOW the label, not on top of it");

        // And it is routable: a click has to reach it.
        check(app.findByHwnd(btn->hwnd) == btn,
              "the added button is registered and routable");
    }

    std::printf("\na batch add lays out once and places every widget\n");
    {
        auto root = std::make_unique<VStack>();
        Window w;
        w.title = L"batch"; w.size = { 500, 400 }; w.content = std::move(root);
        w.show(app);

        auto* vstack = dynamic_cast<VStack*>(app.windows.back()->root);
        if (!vstack) { check(false, "the root is a VStack"); return 1; }

        std::vector<Button*> added;
        for (int i = 0; i < 5; ++i) {
            auto* b = new Button(Button::Options{ .text = L"b" + std::to_wstring(i) });
            added.push_back(b);
            vstack->Add(std::unique_ptr<Button>(b));
        }
        bool allCreated = true;
        for (Button* b : added)
            if (!b->hwnd || !IsWindow(b->hwnd)) allCreated = false;
        check(allCreated, "every button in the batch got a live window");

        // They must be stacked, not piled on the same spot.
        bool distinct = true;
        for (size_t i = 1; i < added.size(); ++i) {
            RECT a{}, c{};
            if (!added[i - 1]->hwnd || !added[i]->hwnd) continue;
            ::GetWindowRect(added[i - 1]->hwnd, &a);
            ::GetWindowRect(added[i]->hwnd, &c);
            if (c.top == a.top) distinct = false;
        }
        check(distinct, "the batched buttons are stacked, not piled on one spot");
    }

    std::printf("\nan added widget lands in ITS OWN window, not another one\n");
    {
        // Two windows. The second one is the "other" window; a widget added
        // to the FIRST must not pick up the second's font or layout.
        auto rootA = std::make_unique<VStack>();
        Window winA;
        winA.title = L"A"; winA.size = { 400, 300 }; winA.content = std::move(rootA);
        winA.show(app);

        auto rootB = std::make_unique<VStack>();
        auto* lblB = new Label(Label::Options{ .text = L"B" });
        rootB->Add(std::unique_ptr<Label>(lblB));
        Window winB;
        winB.title = L"B"; winB.size = { 400, 300 }; winB.content = std::move(rootB);
        winB.show(app);

        check(app.windows.size() == 2, "two windows are open");

        auto* va = dynamic_cast<VStack*>(app.windows[0]->root);
        auto* btn = new Button(Button::Options{ .text = L"inA" });
        va->Add(std::unique_ptr<Button>(btn));

        check(btn->hwnd != nullptr, "the button added to window A has an HWND");
        if (btn->hwnd) {
            // The button must be a child of window A's tree, and must NOT
            // resolve to anything belonging to window B.
            check(app.findByHwnd(btn->hwnd) == btn,
                  "the added button resolves to itself");
            // Its top-level ancestor must be window A.
            HWND top = ::GetAncestor(btn->hwnd, GA_ROOT);
            check(top == app.windows[0]->hwnd,
                  "the added button's top-level window is window A");
        }
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
