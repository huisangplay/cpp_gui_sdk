// Probe: the sync pass must not repaint anything that did not change.
//
// The four caption-style widgets (Button / Label / Checkbox / Radio) used
// to end their sync pass with an UNCONDITIONAL:
//
//     ::InvalidateRect(hwnd, nullptr, TRUE);   // erase = TRUE
//     ::UpdateWindow(hwnd);                    // SYNCHRONOUS repaint
//
// Measured inside the SDK: the pair costs ~208 us per widget, and it was
// issued on EVERY sync pass — including the ones where nothing changed.
// That made an idempotent layout pass cost ~208 us per widget.
//
// The fix issues the pair only when something that is DRAWN changed.
//
// This probe locks the behaviour in from the OUTSIDE, by counting
// WM_PAINT:
//
//   * an UNCHANGED tree must paint NOTHING
//   * a changed caption must paint
//   * a changed check state must paint
//   * a changed alignment (an appearance style bit) must paint
//   * a RESIZE must paint (the update region goes partial otherwise)
//
// IMPORTANT: the paint counter is installed with SetWindowSubclass, NOT
// by overwriting GWLP_WNDPROC.
//
// The SDK installs its own subclass on every control (the notify
// forwarder and the widget event forwarder). Overwriting GWLP_WNDPROC
// replaces comctl32's subclass dispatcher, so the SDK's own window
// procedure never runs — and with it the check-state write-back. A probe
// that overwrites GWLP_WNDPROC therefore measures ITSELF, not the SDK:
// the control's native check state stays stale and the model looks
// broken when it is not (verified — see the comment on
// `countPaints` below).
#include "gui.hpp"
#include <commctrl.h>
#include <cstdio>

using namespace gui;

namespace {

void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
}

int g_paint = 0;

// A SUBCLASS, not a GWLP_WNDPROC replacement — see the note at the top.
LRESULT CALLBACK PaintCounter(HWND h, UINT m, WPARAM w, LPARAM l,
                              UINT_PTR, DWORD_PTR) {
    if (m == WM_PAINT) ++g_paint;
    return DefSubclassProc(h, m, w, l);
}

void countPaints(HWND h) {
    if (h) SetWindowSubclass(h, PaintCounter, 0x9F0B7A13, 0);
}

int g_failures = 0;
void check(bool ok, const char* what) {
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failures;
}

} // namespace

int main() {
    Application app;
    Window window;
    window.title = L"conditional repaint";
    window.size = { 800, 600 };
    auto root = std::make_unique<VStack>();
    VStack* rootPtr = root.get();

    auto* radio = new Radio(Radio::Options{ .text = L"radio" });
    Radio* r = radio;
    root->Add(std::unique_ptr<Radio>(radio));
    auto* cb = new Checkbox(Checkbox::Options{ .text = L"cb" });
    Checkbox* c = cb;
    root->Add(std::unique_ptr<Checkbox>(cb));
    auto* lbl = new Label(Label::Options{ .text = L"label" });
    Label* l = lbl;
    root->Add(std::unique_ptr<Label>(lbl));
    auto* btn = new Button(Button::Options{ .text = L"btn" });
    Button* b = btn;
    root->Add(std::unique_ptr<Button>(btn));

    window.content = std::move(root);
    window.show(app);
    Pump(600);

    countPaints(r->hwnd);
    countPaints(c->hwnd);
    countPaints(l->hwnd);
    countPaints(b->hwnd);
    Pump(300);

    std::printf("an UNCHANGED tree must not repaint\n");

    g_paint = 0;
    for (int i = 0; i < 10; ++i) app.RequestSync(rootPtr);
    Pump(400);
    check(g_paint == 0, "10 sync passes over an unchanged tree paint nothing");
    if (g_paint != 0) std::printf("       (paints = %d)\n", g_paint);

    std::printf("\na CHANGE must reach the screen\n");

    g_paint = 0;
    r->text = L"a NEW radio caption";
    app.RequestSync(rootPtr);
    Pump(300);
    check(g_paint >= 1, "a changed radio caption is painted");

    g_paint = 0;
    c->text = L"a NEW checkbox caption";
    app.RequestSync(rootPtr);
    Pump(300);
    check(g_paint >= 1, "a changed checkbox caption is painted");

    g_paint = 0;
    l->text = L"a NEW label caption";
    app.RequestSync(rootPtr);
    Pump(300);
    check(g_paint >= 1, "a changed label caption is painted");

    g_paint = 0;
    b->text = L"a NEW button caption";
    app.RequestSync(rootPtr);
    Pump(300);
    check(g_paint >= 1, "a changed button caption is painted");

    std::printf("\na changed CHECK STATE must reach the screen\n");

    g_paint = 0;
    c->checked = true;
    app.RequestSync(rootPtr);
    Pump(300);
    check(g_paint >= 1, "a ticked checkbox is painted");
    check(::SendMessageW(c->hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED,
          "the native checkbox really is ticked");

    g_paint = 0;
    r->checked = true;
    app.RequestSync(rootPtr);
    Pump(300);
    check(g_paint >= 1, "a selected radio is painted");
    check(::SendMessageW(r->hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED,
          "the native radio really is selected");

    g_paint = 0;
    // `SetChecked`, not `checked = false`: `checkState` is the tristate-
    // aware source of truth and `checked` is the derived view, so writing
    // `checked` alone leaves `checkState` alone and the sync pass pushes
    // the state it already had (and paints nothing, correctly).
    c->SetChecked(false);
    app.RequestSync(rootPtr);
    Pump(300);
    check(g_paint >= 1, "an unticked checkbox is painted");
    check(::SendMessageW(c->hwnd, BM_GETCHECK, 0, 0) == BST_UNCHECKED,
          "the native checkbox really is unticked");

    std::printf("\na changed ALIGNMENT must reach the screen\n");

    g_paint = 0;
    l->align = Align::Right;
    app.RequestSync(rootPtr);
    Pump(300);
    check(g_paint >= 1, "a re-aligned label is painted");

    std::printf("\na RESIZE must reach the screen\n");

    // A resize leaves the update region PARTIAL — the old client
    // rectangle and the new one are different rectangles, and the pixels
    // outside their union are never painted. That is the "hole" the full
    // invalidate exists to prevent, so a resize has to repaint.
    g_paint = 0;
    {
        // The resize needs a LAYOUT pass: RequestSync only pushes the
        // state, it does not re-measure or re-arrange. So the label is
        // given a new width and the layout is requested.
        l->fixedWidth = 400;
        app.RequestLayout(rootPtr);
        app.RequestSync(rootPtr);
    }
    Pump(400);
    check(g_paint >= 1, "a resized label is painted");

    std::printf("\nthe MODEL still matches the NATIVE control\n");

    check(!detail::CaptionNeedsUpdate(r->hwnd, L"a NEW radio caption"),
          "the radio's native caption is the new one");
    check(!detail::CaptionNeedsUpdate(c->hwnd, L"a NEW checkbox caption"),
          "the checkbox's native caption is the new one");
    check(!detail::CaptionNeedsUpdate(l->hwnd, L"a NEW label caption"),
          "the label's native caption is the new one");
    check(!detail::CaptionNeedsUpdate(b->hwnd, L"a NEW button caption"),
          "the button's native caption is the new one");

    std::printf("\n%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
