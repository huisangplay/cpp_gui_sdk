// probe_multiwindow — regression checks for the multiple-top-level-window
// support: owned windows, modal dialogs, and the "quit only when the LAST
// top-level window is gone" rule.
//
// Before this, a second window could be created but not USED: clicking the
// X on it posted WM_QUIT and killed the whole application, even though the
// main window was still alive. The probe pins down that behaviour so it
// cannot regress.
//
// Each check prints "ok" or "FAIL". A non-zero exit code means at least
// one check failed.

#include "gui.hpp"

#include <cstdio>
#include <memory>

using namespace gui;

static int g_failures = 0;

static void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok) ++g_failures;
}

// ── helpers ──────────────────────────────────────────────────────────

static std::unique_ptr<Widget> MakeBody(const wchar_t* text) {
    auto v = std::make_unique<VStack>();
    v->Add(Label{ Label::Options{ .text = text } });
    return v;
}

// Pump every queued message; report whether a WM_QUIT showed up.
static bool PumpForQuit(bool* sawQuit) {
    MSG m;
    *sawQuit = false;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        if (m.message == WM_QUIT) { *sawQuit = true; break; }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return *sawQuit;
}

// Close a window the way the X button does.
static void CloseLikeUser(HWND h) {
    if (h) SendMessageW(h, WM_CLOSE, 0, 0);
}

// ── 1. an owned window belongs to its owner ───────────────────────────

static void TestOwnership() {
    Application app;
    Window main;
    main.title  = L"Main";
    main.size   = { 400, 300 };
    main.content = MakeBody(L"main");
    main.show(app);

    Window dlg;
    dlg.title  = L"Owned";
    dlg.size   = { 300, 200 };
    dlg.content = MakeBody(L"owned window");
    dlg.show(app, main.hwnd());

    check(main.hwnd() != nullptr, "the main window has an HWND");
    check(dlg.hwnd()  != nullptr, "the owned window has an HWND");
    check(dlg.hwnd() != main.hwnd(), "the owned window is a DIFFERENT HWND");

    // The owner relationship is what makes it float above the main window,
    // minimise with it, and stay out of the taskbar.
    check(GetWindow(dlg.hwnd(), GW_OWNER) == main.hwnd(),
          "the owned window's owner is the main window");

    // It must NOT be a child window — a child is clipped by its parent
    // and can never float above it.
    check((GetWindowLongW(dlg.hwnd(), GWL_STYLE) & WS_CHILD) == 0,
          "the owned window is not a WS_CHILD window");

    check(IsWindowVisible(dlg.hwnd()) != FALSE, "the owned window is visible");
}

// ── 2. closing a secondary window must not kill the app ──────────────

static void TestCloseDoesNotQuitApp() {
    Application app;
    Window main;
    main.title  = L"Main";
    main.size   = { 400, 300 };
    main.content = MakeBody(L"main");
    main.show(app);

    Window second;
    second.title  = L"Second";
    second.size   = { 300, 200 };
    second.content = MakeBody(L"second");
    second.show(app, main.hwnd());

    HWND hMain   = main.hwnd();
    HWND hSecond = second.hwnd();

    CloseLikeUser(hSecond);
    bool sawQuit = false;
    PumpForQuit(&sawQuit);

    check(IsWindow(hSecond) == FALSE, "the second window is gone");
    check(IsWindow(hMain)   != FALSE, "the MAIN window is still alive");
    check(!sawQuit, "closing a secondary window did NOT post WM_QUIT");

    // The application must still be able to run its message loop.
    bool sawQuit2 = false;
    PumpForQuit(&sawQuit2);
    check(!sawQuit2, "the message loop is still usable afterwards");

    // And closing the LAST window must end the application.
    CloseLikeUser(hMain);
    bool sawQuit3 = false;
    PumpForQuit(&sawQuit3);
    check(sawQuit3, "closing the LAST window DOES post WM_QUIT");
}

// ── 3. a modal dialog blocks its owner and returns a result ──────────

// State shared with the timer callback, which fires from inside the
// nested modal message loop.
static Window* g_modalWindow = nullptr;
static HWND   g_modalOwner  = nullptr;
static bool   g_ownerWasDisabled = false;
static int    g_resultToSend = 0;
static bool   g_closeViaCloseApi = true;

// Styles sampled from a live modal window (see TestModalStyling).
static LONG_PTR g_capturedStyle   = 0;
static LONG_PTR g_capturedExStyle = 0;

static void CALLBACK OnModalTimer(HWND h, UINT, UINT_PTR id, DWORD) {
    KillTimer(h, id);
    g_ownerWasDisabled = (IsWindowEnabled(g_modalOwner) == FALSE);
    if (g_closeViaCloseApi) {
        g_modalWindow->close(g_resultToSend);
    } else {
        // The user pressing the X button: WM_CLOSE without our API.
        PostMessageW(g_modalWindow->hwnd(), WM_CLOSE, 0, 0);
    }
}

static int RunModalCase(bool closeViaCloseApi, int resultToSend) {
    Application app;
    Window main;
    main.title  = L"Main";
    main.size   = { 400, 300 };
    main.content = MakeBody(L"main");
    main.show(app);

    auto dlg = std::make_unique<Window>();
    dlg->title  = L"Modal";
    dlg->size   = { 300, 200 };
    dlg->content = MakeBody(L"modal dialog");

    g_modalWindow   = dlg.get();
    g_modalOwner    = main.hwnd();
    g_ownerWasDisabled = false;
    g_resultToSend  = resultToSend;
    g_closeViaCloseApi = closeViaCloseApi;

    // The timer fires once the nested modal loop is running, and closes
    // the dialog from the inside — the only way to prove showModal()
    // really blocks its caller.
    SetTimer(g_modalOwner, 1, 250, OnModalTimer);

    int result = dlg->showModal(app, g_modalOwner);

    bool ownerEnabledAfter = (IsWindowEnabled(g_modalOwner) != FALSE);
    bool dialogGone        = (dlg->hwnd() == nullptr);
    bool mainAlive         = (IsWindow(g_modalOwner) != FALSE);
    bool sawQuit           = false;
    PumpForQuit(&sawQuit);

    g_modalWindow = nullptr;
    g_modalOwner  = nullptr;
    dlg.reset();

    std::printf("  (modal case: %s, result %d)\n",
                closeViaCloseApi ? "close() API" : "X button", resultToSend);
    check(g_ownerWasDisabled, "the owner was DISABLED while the modal was up");
    check(result == resultToSend, "showModal() returned the requested result");
    check(ownerEnabledAfter, "the owner was RE-ENABLED after the modal closed");
    check(dialogGone, "the modal window was destroyed");
    check(mainAlive, "the owner window is still alive");
    check(!sawQuit, "the modal left no stray WM_QUIT behind");
    return result;
}

// ── 4. a modal dialog is a dialog, not an application window ──────────

static void TestModalStyling() {
    Application app;
    Window main;
    main.title  = L"Main";
    main.size   = { 400, 300 };
    main.content = MakeBody(L"main");
    main.show(app);

    // A modal window that is dismissed immediately: we only care about
    // the styles it was created with.
    auto dlg = std::make_unique<Window>();
    dlg->title  = L"Modal";
    dlg->size   = { 300, 200 };
    dlg->content = MakeBody(L"modal");

    // Start the modal and close it from a timer.
    g_modalWindow   = dlg.get();
    g_modalOwner    = main.hwnd();
    g_ownerWasDisabled = false;
    g_resultToSend  = 7;
    g_closeViaCloseApi = true;
    SetTimer(g_modalOwner, 2, 250, OnModalTimer);

    // The style is sampled from inside a timer that runs while the modal
    // is up, because the window is destroyed by the time showModal()
    // returns.
    struct StyleProbe { static void Grab(HWND h, UINT, UINT_PTR, DWORD) {
        KillTimer(h, 3);
        if (g_modalWindow && g_modalWindow->hwnd()) {
            g_capturedStyle    = GetWindowLongW(g_modalWindow->hwnd(), GWL_STYLE);
            g_capturedExStyle  = GetWindowLongW(g_modalWindow->hwnd(), GWL_EXSTYLE);
        }
    } };
    SetTimer(g_modalOwner, 3, 100, StyleProbe::Grab);

    dlg->showModal(app, g_modalOwner);

    check((g_capturedStyle & WS_CHILD) == 0, "the modal window is not a WS_CHILD window");
    check((g_capturedStyle & WS_POPUP) != 0, "the modal window uses the WS_POPUP style");
    check((g_capturedStyle & WS_CAPTION) != 0, "the modal window has a caption");
    check((g_capturedStyle & WS_SYSMENU) != 0, "the modal window has a system menu");
    check((g_capturedStyle & WS_MINIMIZEBOX) == 0,
          "the modal window has NO minimise box (it is a dialog)");
    check((g_capturedExStyle & WS_EX_DLGMODALFRAME) != 0,
          "the modal window has the WS_EX_DLGMODALFRAME dialog frame");

    g_modalWindow = nullptr;
    g_modalOwner  = nullptr;
    dlg.reset();
}

// ── 5. a Window may outlive its Application ──────────────────────────

// The SDK requires `Application` to be declared BEFORE `Window` (the
// widget tree is freed while the native windows are still alive), but the
// reverse order is legal C++ and easy to write by accident:
//
//     Window      window;      // destroyed LAST
//     Application app;          // destroyed FIRST
//
// When the Application dies first, the widget tree is still alive and its
// destructors run against a FREED Application. Two things must hold:
//   * the tree's destruction must not touch the dead Application, and
//   * close() on the dead window must be a no-op, not a write to freed
//     memory.
static void TestWindowOutlivesApplication() {
    auto w = std::make_unique<Window>();
    {
        Application app;
        auto body = std::make_unique<VStack>();
        body->Add(Label{ Label::Options{ .text = L"body" } });
        w->title  = L"Outlives";
        w->size   = { 300, 200 };
        w->content = std::move(body);
        w->show(app);
        check(w->hwnd() != nullptr, "the window has an HWND before the app dies");
    }
    // The Application is gone. The Window object is still alive.
    check(w->hwnd() == nullptr, "hwnd() reports no window after the app died");
    // close() must be safe: it used to write the close result through a
    // pointer into the destroyed Application's window list.
    w->close(7);
    check(w->closeResult() == 7, "close() on a dead window is a safe no-op");
    w.reset();   // the widget tree is destroyed here — after the app died
    check(true, "the widget tree survived the Application's destruction");
}

// Globals for the style probe above are declared near the top.

// Note: this probe uses `int main()` (console subsystem) rather than
// wWinMain, matching every other probe in tools/ — run_probes.bat does not
// pass -mwindows, so a GUI entry point would never be called.
int main() {
    std::printf("=== probe_multiwindow ===\n");

    std::printf("-- ownership --\n");
    TestOwnership();

    std::printf("-- closing a secondary window --\n");
    TestCloseDoesNotQuitApp();

    std::printf("-- modal dialog --\n");
    RunModalCase(/*closeViaCloseApi*/ true, 42);
    RunModalCase(/*closeViaCloseApi*/ false, 0);

    std::printf("-- modal styling --\n");
    TestModalStyling();

    std::printf("-- outliving the application --\n");
    TestWindowOutlivesApplication();

    if (g_failures) {
        std::printf("\n%d check(s) FAILED\n", g_failures);
        return 1;
    }
    std::printf("\nall checks passed\n");
    return 0;
}
