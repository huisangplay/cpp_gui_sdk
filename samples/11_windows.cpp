// ============================================================================
//  11_windows — CHILD windows vs TOP-LEVEL windows, side by side.
//
//  Purpose: settle the question "does a sub-window pop up a new window?"
//  by showing all three kinds of window in one program:
//
//    (1) A CHILD WINDOW
//        The GroupBox and TabControl on the left each own a real HWND and
//        parent their body to it. Those HWNDs are clipped by the container
//        and move with it. They are NOT separate windows on screen — they
//        live inside the main window's client area.
//
//    (2) AN OWNED TOP-LEVEL WINDOW
//        Opened with show(app, owner). It is a real window of its own,
//        but it BELONGS to the main window: it floats above it, it
//        minimises with it, and it has no taskbar button.
//
//    (3) A MODAL DIALOG
//        Opened with showModal(app, owner). The main window is disabled
//        while it is up, and showModal() does not return until the dialog
//        is closed.
//
//  What to look for:
//    * the child windows never leave the main window — they are clipped
//      by their containers
//    * "Open an owned window" opens a SECOND window on screen; it stays
//      in front of the main one and closing it does NOT quit the app
//    * "Open a modal dialog" greys the main window out; only the dialog
//      can be clicked
//    * closing the modal dialog re-enables the main window
//    * the "Result:" label shows the value the dialog was closed with
//      (42 for OK, 0 for Cancel or the X button)
// ============================================================================

#include "gui.hpp"

#include <cstdio>
#include <memory>

using namespace gui;

namespace {

// The main window's HWND, so the buttons can open windows owned by it.
HWND g_mainHwnd = nullptr;

// The label in the main window that reports the last dialog result.
Label* g_resultLabel = nullptr;

// The owned windows stay alive until the application ends. A Window owns
// its widget tree, and the SDK's Application owns the native window, so
// letting the Window object die early would take the tree with it.
std::vector<std::unique_ptr<Window>> g_ownedWindows;

std::unique_ptr<Widget> Body(const wchar_t* text) {
    auto v = std::make_unique<VStack>();
    v->Add(Label{ Label::Options{ .text = text } });
    return v;
}

// ── the owned (non-modal) second window ──────────────────────────────────

void OpenOwnedWindow(Application& app) {
    auto w = std::make_unique<Window>();
    w->title  = L"Owned window";
    w->size   = { 380, 240 };
    w->centerScreen = false;
    w->content = Body(L"I am an OWNED top-level window.\n"
                      L"I float above the main window, I minimise with it,\n"
                      L"and I have no taskbar button.\n"
                      L"Closing me does NOT quit the application.");

    Window* raw = w.get();
    g_ownedWindows.push_back(std::move(w));

    // The owner makes this window an owned window: it is a real top-level
    // window, but it belongs to the main one.
    raw->show(app, g_mainHwnd);
}

// ── the modal dialog ─────────────────────────────────────────────────────

void OpenModalDialog(Application& app) {
    auto dlg = std::make_unique<Window>();
    dlg->title  = L"Modal dialog";
    dlg->size   = { 400, 220 };
    dlg->centerScreen = false;

    auto body = std::make_unique<VStack>();
    body->Add(Label{ Label::Options{ .text = L"I am a MODAL dialog." } });
    body->Add(Label{ Label::Options{ .text = L"The main window is disabled until I close." } });

    auto ok = std::make_unique<Button>();
    ok->text = L"OK (result 42)";
    ok->onClick.connect([&](const ClickEvent&) { dlg->close(42); });
    body->Add(std::move(ok));

    auto cancel = std::make_unique<Button>();
    cancel->text = L"Cancel (result 0)";
    cancel->onClick.connect([&](const ClickEvent&) { dlg->close(0); });
    body->Add(std::move(cancel));

    dlg->content = std::move(body);

    // showModal() blocks until the dialog is closed and returns the
    // result the dialog was closed with. The X button counts as 0.
    int r = dlg->showModal(app, g_mainHwnd);

    if (g_resultLabel) {
        wchar_t buf[64];
        std::swprintf(buf, 64, L"Result: %d", r);
        // SetText (not a direct assignment to `text`) — it also asks for a
        // layout pass, and a Label's width is MEASURED from its text, so a
        // plain field write would leave the control at the old width and
        // clip the new text.
        g_resultLabel->SetText(buf);
    }

    // The dialog is destroyed by showModal(); the Window object itself is
    // still ours to free.
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    Application app{ ApplicationOptions{ .density = Density::Comfortable } };

    // ── the main window ──────────────────────────────────────────────────
    auto root = std::make_unique<VStack>();
    root->Add(Label{ Label::Options{ .text = L"CHILD windows (below) vs TOP-LEVEL windows (pop up)" } });

    // A GroupBox owns a native window. Its body is parented to that
    // window, so the body is clipped by the group box's frame.
    auto group = std::make_unique<GroupBox>(GroupBox::Options{ .title = L"A GroupBox — this owns a child HWND" });
    {
        auto inner = std::make_unique<VStack>();
        inner->Add(Label{ Label::Options{ .text = L"I live INSIDE the group box's own HWND." } });
        inner->Add(Label{ Label::Options{ .text = L"The group box clips me; I never leave it." } });
        group->body = std::move(inner);
    }
    root->Add(std::move(group));

    // A TabControl also owns a native window, and each page's body is
    // parented to it.
    auto tabs = std::make_unique<TabControl>();
    tabs->fixedHeight = 110;
    {
        TabPage page;
        page.title = L"Page 1";
        auto body = std::make_unique<VStack>();
        body->Add(Label{ Label::Options{ .text = L"A tab page — also a child HWND, clipped by the tab control." } });
        page.body = std::move(body);
        tabs->tabs.push_back(std::move(page));
    }
    root->Add(std::move(tabs));

    // ── the buttons that open real windows ───────────────────────────────
    auto btnOwned = std::make_unique<Button>();
    btnOwned->text = L"Open an owned window";
    btnOwned->onClick.connect([&](const ClickEvent&) { OpenOwnedWindow(app); });

    auto btnModal = std::make_unique<Button>();
    btnModal->text = L"Open a modal dialog";
    btnModal->onClick.connect([&](const ClickEvent&) { OpenModalDialog(app); });

    root->Add(std::move(btnOwned));
    root->Add(std::move(btnModal));

    auto lblResult = std::make_unique<Label>();
    lblResult->text = L"Result: (none yet)";
    g_resultLabel = lblResult.get();
    root->Add(std::move(lblResult));

    Window window;
    window.title   = L"11_windows — child vs top-level";
    window.size    = { 660, 560 };
    window.content = std::move(root);
    window.show(app);
    g_mainHwnd = window.hwnd();

    return app.Run();
}
