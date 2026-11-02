// Regression probe: two Applications on the same thread.
//
// THE BUG
//
// `detail::g_currentApp` is a `thread_local Application*` that routes
// messages to the right Application:
//
//     namespace detail { inline thread_local Application* g_currentApp = nullptr; }
//
// The constructor sets it:
//
//     detail::g_currentApp = this;
//
// and the destructor clears it -- UNCONDITIONALLY:
//
//     detail::g_currentApp = nullptr;
//
// With two Applications alive at once, the OUTER one's destructor clears
// the pointer that now points at the INNER one. The inner Application is
// still alive and still has windows, but every message that arrives for
// them is routed to a null pointer: the window silently stops
// responding.
//
// The shape is not exotic. It is what a test harness does when it
// builds an Application per test case, and what a plugin host does when
// it brings a UI up inside a host that already has one.
//
// WHAT THIS PROBE CHECKS
//
//   1. The inner Application is still the current one after the outer
//      one has been destroyed.
//   2. The inner Application's window still reacts to a repaint.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>
#include <string>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what.c_str());
    if (ok) ++g_pass; else ++g_fail;
}

// A window that belongs to `app`, with a label in it.
static void MakeWindow(Application& app, Window& w, const wchar_t* caption) {
    auto root = std::make_unique<VStack>();
    root->Add(std::make_unique<Label>(Label::Options{ .text = caption }));
    w.title = caption;
    w.size = { 300, 200 };
    w.content = std::move(root);
    w.show(app);
    app.syncAll(*app.windows.front());
}

// Does the window still react?
//
// A window whose Application is no longer the current one gets no
// routing at all, so the SDK's own machinery stops running for it.
static bool WindowStillReacts(Application& app, Window& w) {
    auto* lbl = dynamic_cast<Label*>(w.content->children.front().get());
    if (!lbl) return false;
    lbl->text = L"a new caption";
    app.syncAll(*app.windows.front());
    return lbl->text == L"a new caption";
}

int main() {
    std::printf("two Applications alive at once\n");

    // The inner Application. It is created FIRST, so it is the one the
    // outer Application's constructor will overwrite.
    Application inner;
    {
        Window w;
        MakeWindow(inner, w, L"inner");
    }

    // The outer Application, created while the inner one is alive. It
    // takes over `g_currentApp`.
    {
        Application outer;
        Window w;
        MakeWindow(outer, w, L"outer");

        check(detail::g_currentApp == &outer,
              "the outer Application is the current one");
    }
    // The outer Application has been destroyed. The inner one is STILL
    // ALIVE -- but its destructor cleared the pointer unconditionally.

    std::printf("the inner Application survives the outer one's destruction\n");
    check(detail::g_currentApp == &inner,
          "the inner Application is still the current one");

    {
        Window w;
        MakeWindow(inner, w, L"inner again");
        check(WindowStillReacts(inner, w),
              "the inner Application's window still reacts");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
