// Does the SDK leak USER objects?
//
// The SDK creates fonts, brushes, pens, bitmaps and menus. A leak here
// shows up as a slow GDI-handle exhaustion: after a few hundred window
// rebuilds the process simply cannot create any more controls, and the
// symptom is "the app crashed" with no obvious cause.
//
// The probe counts the process's GDI handles before and after a lot of
// work, and reports the DIFFERENCE. A small constant difference is
// fine (the caches hold a few); a difference that grows with the number
// of iterations is a leak.
//
// The work is deliberately varied: create windows, rebuild controls
// (the path that recreates native windows), push text through the
// widgets (the path that creates brushes and pens), and tear everything
// down.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>

using namespace gui;

// How many USER objects does this process hold right now?
static DWORD GdiCount() {
    return GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
}

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    Application app;

    // Warm everything up first: the first pass creates the fonts, the
    // brushes, the memoized extents and the cached measuring DC. Counting
    // from BEFORE that would report the one-time setup as a leak.
    {
        auto root = std::make_unique<VStack>();
        root->Add(std::make_unique<Label>(Label::Options{ .text = L"warmup" }));
        root->Add(std::make_unique<Button>(Button::Options{ .text = L"warmup" }));
        Window w;
        w.title = L"warmup";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());
    }

    const DWORD before = GdiCount();
    std::printf("USER objects before: %lu\n", (unsigned long)before);

    // ── 1. windows opened and closed ─────────────────────────────────────
    //
    // Each window owns a font, a background brush and a tooltip. If the
    // destructor does not release them, this loop leaks three objects
    // per iteration.
    for (int i = 0; i < 30; ++i) {
        auto root = std::make_unique<VStack>();
        root->Add(std::make_unique<Label>(Label::Options{ .text = L"hello" }));
        root->Add(std::make_unique<Button>(Button::Options{ .text = L"press" }));
        root->Add(std::make_unique<Edit>());
        Window w;
        w.title = L"cycle";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());
        ::SendMessageW(w.hwnd(), WM_CLOSE, 0, 0);
    }
    {
        const DWORD after = GdiCount();
        std::printf("USER objects after 30 window cycles: %lu (delta %ld)\n",
                    (unsigned long)after, (long)after - (long)before);
        // A leak of three objects per window would be 90 here.
        check((long)after - (long)before < 20,
              "opening and closing windows does not leak USER objects");
    }

    // ── 2. controls rebuilt ──────────────────────────────────────────────
    //
    // Rebuilding a control destroys the old native window and creates a
    // new one. Some controls (the Sys* family) have to be recreated to
    // change their style, and the recreation path allocates a font and a
    // brush.
    for (int i = 0; i < 30; ++i) {
        auto d = std::make_unique<DateTimePicker>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(d));
        Window w;
        w.title = L"rebuild";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());
        ::SendMessageW(w.hwnd(), WM_CLOSE, 0, 0);
    }
    {
        const DWORD after = GdiCount();
        std::printf("USER objects after 30 rebuild cycles: %lu (delta %ld)\n",
                    (unsigned long)after, (long)after - (long)before);
        check((long)after - (long)before < 20,
              "rebuilding controls does not leak USER objects");
    }

    // ── 3. text pushed through the widgets ───────────────────────────────
    //
    // The painting path creates pens and brushes. If a paint leaks one
    // per call, this loop leaks by the thousand.
    {
        auto root = std::make_unique<VStack>();
        auto* lbl = new Label();
        lbl->text = L"a long caption that gets measured and drawn";
        root->Add(std::unique_ptr<Label>(lbl));
        Window w;
        w.title = L"paint";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        for (int i = 0; i < 50; ++i) {
            lbl->text = L"caption number " + std::to_wstring(i);
            app.syncAll(*app.windows.front());
            ::InvalidateRect(lbl->hwnd, nullptr, TRUE);
            ::UpdateWindow(lbl->hwnd);
        }
        ::SendMessageW(w.hwnd(), WM_CLOSE, 0, 0);
    }
    {
        const DWORD after = GdiCount();
        std::printf("USER objects after 50 paint cycles: %lu (delta %ld)\n",
                    (unsigned long)after, (long)after - (long)before);
        check((long)after - (long)before < 20,
              "painting does not leak USER objects");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
