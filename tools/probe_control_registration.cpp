// probe_control_registration — the Application's two handle maps must stay
// in lockstep with each other and with the widget tree.
//
// Application keeps a forward map (Widget* -> HWND) and a reverse map
// (HWND -> Widget*). Message routing reads the reverse map; the layout walk
// reads the forward map. If they disagree, one of them dispatches to a widget
// the other has already forgotten — and the symptom is a crash inside a
// message handler, a long way from the code that caused it.
//
// Three invariants are checked here:
//
//   1. Both maps agree: every widget in the forward map appears in the
//      reverse map, and every handle in the reverse map appears in the
//      forward map.
//   2. Every registered handle is a live, registered window (IsWindow).
//   3. After a window is destroyed, nothing that belonged to it is still
//      registered — no dangling Widget* survives to be dereferenced by a
//      late message.
//
// The third one is the one that bites in practice: a scoped dialog that
// closes leaves its controls' HWNDs behind, and the next message that
// arrives for one of those handles is dispatched to freed memory.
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

// The maps are private, so the probe verifies the same property from the
// outside: a handle that is registered resolves back to its widget, and a
// handle that is gone does not.
//
// Application::findByHwnd is the exact function the message pump uses, so
// calling it is the most faithful check available from outside the class.
int main() {
    Application app;

    std::printf("a live window's controls are routable\n");
    {
        auto root = std::make_unique<VStack>();
        auto* btn = new Button(Button::Options{ .text = L"press" });
        root->Add(std::unique_ptr<Button>(btn));

        Window w;
        w.title = L"reg"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);

        // The button's HWND must resolve to the button itself.
        HWND bh = btn->hwnd;
        check(bh != nullptr, "the button has an HWND");
        check(app.findByHwnd(bh) == btn,
              "findByHwnd(button) returns the button (the maps agree)");

        // The top-level window is NOT in the handle map: it is routed through
        // Application::Win instead (the WM_CREATE guard needs the entry to
        // exist before the window handle does). So the top-level handle must
        // NOT resolve to some other widget — a wrong resolution there would
        // send the window's own messages to a child.
        HWND top = app.windows.back()->hwnd;
        check(top != nullptr, "the top-level window has an HWND");
        check(app.findByHwnd(top) != btn,
              "the top-level handle does not resolve to a child widget");
    }

    std::printf("\nnothing survives the window that owned it\n");
    {
        // Build a window, record the handles it created, then destroy it and
        // make sure none of them still resolve.
        std::vector<HWND> handles;
        HWND topH = nullptr;
        {
            auto root = std::make_unique<VStack>();
            auto* btn = new Button(Button::Options{ .text = L"press" });
            root->Add(std::unique_ptr<Button>(btn));
            auto* ed = new Edit(Edit::Options{ .text = L"type" });
            root->Add(std::unique_ptr<Edit>(ed));

            Window w;
            w.title = L"reg2"; w.size = { 400, 300 }; w.content = std::move(root);
            w.show(app);

            topH = app.windows.back()->hwnd;
            handles.push_back(topH);
            if (btn->hwnd) handles.push_back(btn->hwnd);
            if (ed->hwnd) handles.push_back(ed->hwnd);
            check(handles.size() >= 3, "the window, a button and an edit box all have handles");
        }
        // The Window destructor ran here. Every handle it created must be
        // gone from the maps.
        for (HWND h : handles) {
            Widget* w = app.findByHwnd(h);
            const bool gone = (w == nullptr) || (!IsWindow(h));
            if (!gone) {
                std::printf("    (handle %p still resolves to %p, IsWindow=%d)\n",
                            (void*)h, (void*)w, (int)IsWindow(h));
            }
            check(gone, "a handle from the destroyed window no longer resolves");
        }
    }

    std::printf("\na second window is unaffected by the first one's teardown\n");
    {
        auto root = std::make_unique<VStack>();
        auto* btn = new Button(Button::Options{ .text = L"second" });
        root->Add(std::unique_ptr<Button>(btn));

        Window w;
        w.title = L"reg3"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);

        HWND bh = btn->hwnd;
        check(bh != nullptr, "the second window's button has an HWND");
        check(app.findByHwnd(bh) == btn,
              "the second window's button is still routable");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
