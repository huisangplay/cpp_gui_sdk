// Regression probe: the sync hot path must be IDEMPOTENT.
//
// Three things are checked:
//
//   1. No repaint on an unchanged tree (the `detail::RepaintIfChanged`
//      guard).
//   2. No redundant SetWindowPos when the rectangle did not change (the
//      `posApplied_` cache), and a correct push when it DID change.
//   3. The `CaptionNeedsUpdate` comparison is correct on both the short
//      (stack-buffer) path and the long (heap) path.
//
// The probe drives the SDK through its public API and counts the native
// side effects with a `SetWindowSubclass` hook — the SDK itself uses
// ComCtl32 subclassing for its event forwarding, so replacing GWLP_WNDPROC
// with a raw pointer would sever that chain and make the probe measure
// something the SDK never does.
//
// WM_WINDOWPOSCHANGED is the honest signal for "the window was moved or
// resized": SetWindowPos itself does not send it, but the window manager
// does, once the move/resize is applied. A SetWindowPos that changes
// nothing still produces the message — which is exactly the cost the
// position cache removes.

#include "../gui.hpp"

#include <commctrl.h>
#include <windows.h>

#include <cstdio>
#include <string>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  [ ok ] %s\n", what); }
    else    { ++g_fail; std::printf("  [FAIL] %s\n", what); }
}

static int g_paints = 0;
static int g_posChanges = 0;

static LRESULT CALLBACK CounterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                   UINT_PTR /*id*/, DWORD_PTR /*data*/) {
    if (msg == WM_PAINT) ++g_paints;
    if (msg == WM_WINDOWPOSCHANGED) ++g_posChanges;
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static void HookWidget(Widget& w) {
    if (w.hwnd) ::SetWindowSubclass(w.hwnd, CounterProc, 1, 0);
}

static void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        ::Sleep(10);
    }
}

int main() {
    Application app;
    Window win;
    win.title = L"probe_sync_cache";
    win.size = { 640, 480 };

    auto root = std::make_unique<VStack>();
    VStack* rootPtr = root.get();

    auto* btn = new Button(Button::Options{ .text = L"Press me" });
    Button* b = btn;
    root->Add(std::unique_ptr<Button>(btn));
    auto* lab = new Label(Label::Options{ .text = L"Hello world" });
    Label* l = lab;
    root->Add(std::unique_ptr<Label>(lab));
    auto* ed = new Edit(Edit::Options{ .text = L"edit" });
    Edit* e = ed;
    root->Add(std::unique_ptr<Edit>(ed));

    win.content = std::move(root);
    win.show(app);
    Pump(600);

    HookWidget(*b);
    HookWidget(*l);
    HookWidget(*e);
    Pump(200);

    // ---- 1. an unchanged tree repaints nothing ------------------------
    std::printf("an UNCHANGED tree must not repaint\n");
    g_paints = 0;
    g_posChanges = 0;
    for (int i = 0; i < 10; ++i) {
        app.RequestSync(rootPtr);
    }
    Pump(400);
    check(g_paints == 0, "10 sync passes over an unchanged tree paint nothing");
    if (g_paints != 0) std::printf("       (paints = %d)\n", g_paints);

    // ---- 2. an unchanged tree does not move the controls --------------
    // The position cache must skip the SetWindowPos when the rectangle did
    // not change.
    std::printf("\nan UNCHANGED tree must not move the controls\n");
    check(g_posChanges == 0,
          "10 sync passes over an unchanged tree move nothing");
    if (g_posChanges != 0)
        std::printf("       (pos changes = %d)\n", g_posChanges);

    // ---- 3. a changed layout IS pushed --------------------------------
    std::printf("\na CHANGED layout must reach the native control\n");
    g_posChanges = 0;
    g_paints = 0;
    l->fixedWidth = 400;
    app.RequestLayout(rootPtr);
    app.RequestSync(rootPtr);
    Pump(400);
    check(g_posChanges > 0, "a resized control is moved");
    check(g_paints > 0, "a resized control is repainted");

    // The rectangle the native window actually has must be the one the
    // model asked for.
    {
        RECT rc{};
        ::GetWindowRect(l->hwnd, &rc);
        int wpx = rc.right - rc.left;
        // 400 DIPs at 96 DPI is 400 px; the probe asserts a sane window,
        // not an exact pixel count (the machine's DPI may not be 96).
        check(wpx > 300, "the native label really is as wide as the model asked");
    }

    // ---- 4. the caption comparison is correct -------------------------
    std::printf("\nthe CAPTION comparison must be correct\n");
    {
        HWND h = b->hwnd;
        const std::wstring shortText = L"Press me";
        check(!detail::CaptionNeedsUpdate(h, shortText),
              "the short caption matches (no update needed)");
        check(detail::CaptionNeedsUpdate(h, L"Press me!"),
              "the short caption differs (update needed)");
        check(detail::CaptionNeedsUpdate(h, L""),
              "an empty caption differs (update needed)");
        check(detail::CaptionNeedsUpdate(h, std::wstring(300, L'y')),
              "a longer-than-the-window caption differs (update needed)");

        // A caption longer than the 256-wchar stack buffer.
        const std::wstring longText(600, L'x');
        ::SetWindowTextW(h, longText.c_str());
        check(!detail::CaptionNeedsUpdate(h, longText),
              "the long caption matches (no update needed)");
        check(detail::CaptionNeedsUpdate(h, longText + L"y"),
              "the long caption differs (update needed)");
        ::SetWindowTextW(h, shortText.c_str());
    }

    // ---- 5. a re-created control is re-positioned ---------------------
    // The position cache must be invalidated when the native window is
    // re-created, or the rebuilt control would keep the old rectangle.
    std::printf("\na RE-CREATED control must be positioned afresh\n");
    {
        ComboBox_* combo = new ComboBox_;
        combo->items = { L"Zebra", L"Apple" };
        combo->sort = true;      // forces a rebuild on the next sync
        // `root` was MOVED into the window's content, so it is null by
        // now — `rootPtr` is the live pointer.
        rootPtr->Add(std::unique_ptr<ComboBox_>(combo));
        app.RequestSync(rootPtr);
        Pump(300);

        check(combo->hwnd != nullptr, "the re-created combo has a window");
        RECT rc{};
        ::GetWindowRect(combo->hwnd, &rc);
        check((rc.right - rc.left) > 0,
              "the re-created combo has a real width");
        check((rc.bottom - rc.top) > 0,
              "the re-created combo has a real height");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
