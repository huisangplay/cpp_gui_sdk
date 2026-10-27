// Contract probe: ApplicationOptions::visualStyles must be honoured.
//
// `visualStyles` is a documented public option:
//
//     gui::Application app{ gui::ApplicationOptions{ .visualStyles = false } };
//
// It was accepted and then silently ignored: every common control was
// still themed with the "Explorer" visual style, because the SDK called
// SetWindowTheme unconditionally in UseModernVisualStyle() and never
// consulted the option.
//
// Detecting "is this control themed?" needs care:
//
//   * GetWindowTheme returns an empty string for a themed common control
//     — it is not a usable probe.
//   * AreVisualStylesEnabled / IsThemeActive describe the PROCESS-wide
//     theme service, not whether THIS window opted in.
//   * OpenThemeData succeeds for the class's default theme regardless
//     of what SetWindowTheme was told.
//
// What does work is the control's own RENDERING: a themed ListView
// paints its header with the theme's colours, an unthemed one paints
// the classic Win95 header. The probe hashes the control's pixels
// through PrintWindow and compares the two configurations.
//
// The probe also covers the second defect found in the same area:
//
//   * `acceptFiles` is a public, mutable field, but DragAcceptFiles was
//     only ever called with TRUE. Turning the flag off at runtime left
//     the control registered with the shell as a drop target.
//
// The drag-drop registration is checked through the SDK's own applied
// state (the cache the sync maintains), because DragAcceptFiles has no
// getter and the shell only delivers WM_DROPFILES for a real drag.
#include "gui.hpp"
#include <windows.h>
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// Hash the control's rendered pixels.
//
// PrintWindow renders the control into the given DC without needing the
// window to be on top of anything, so the probe works headless.
unsigned RenderHash(HWND h) {
    RECT r{};
    GetClientRect(h, &r);
    const int w = r.right - r.left;
    const int ht = r.bottom - r.top;
    if (w <= 0 || ht <= 0) return 0;

    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -ht;          // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    PrintWindow(h, mem, PW_CLIENTONLY);

    unsigned hash = 2166136261u;
    const unsigned char* p = (const unsigned char*)bits;
    for (size_t i = 0; i < (size_t)w * ht * 4; i += 4) {
        hash ^= p[i];     hash *= 16777619u;
        hash ^= p[i + 1]; hash *= 16777619u;
        hash ^= p[i + 2]; hash *= 16777619u;
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return hash;
}

// Build a window with a ListView in it and return the ListView's HWND.
HWND MakeListViewHwnd(Application& app, Window& window,
                      std::unique_ptr<ListView>& out) {
    out = std::make_unique<ListView>();
    ListView* lv = out.get();
    auto root = std::make_unique<VStack>();
    root->Add(std::move(out));

    window.title = L"probe_visual_styles";
    window.size = { 600, 400 };
    window.content = std::move(root);
    window.show(app);
    if (!lv->hwnd) return nullptr;

    // Give the list a column so its header actually has something to paint.
    LVCOLUMNW col{};
    col.mask = LVCF_TEXT | LVCF_WIDTH;
    col.cx = 200;
    wchar_t txt[] = L"Column";
    col.pszText = txt;
    ::SendMessageW(lv->hwnd, LVM_INSERTCOLUMNW, 0, (LPARAM)&col);

    ::RedrawWindow(lv->hwnd, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_UPDATENOW | RDW_ERASE);
    return lv->hwnd;
}

} // namespace

int main() {
    // ── 1. visualStyles = true (the default) → themed ───────────────────
    unsigned themedHash = 0;
    {
        Application app{ ApplicationOptions{ .visualStyles = true } };
        std::unique_ptr<ListView> lv;
        Window window;
        HWND h = MakeListViewHwnd(app, window, lv);
        if (!h) { std::printf("no listview\n"); return 1; }
        themedHash = RenderHash(h);
        std::printf("  themed   listview render hash = %08X\n", themedHash);
    }

    // ── 2. visualStyles = false → NOT themed ────────────────────────────
    unsigned plainHash = 0;
    {
        Application app{ ApplicationOptions{ .visualStyles = false } };
        std::unique_ptr<ListView> lv;
        Window window;
        HWND h = MakeListViewHwnd(app, window, lv);
        if (!h) { std::printf("no listview\n"); return 1; }
        plainHash = RenderHash(h);
        std::printf("  unthemed listview render hash = %08X\n", plainHash);
    }

    check(themedHash != 0, "the themed control rendered something");
    check(plainHash  != 0, "the unthemed control rendered something");
    check(themedHash != plainHash,
          "visualStyles = false changes the control's rendering");

    // ── 3. acceptFiles can be turned OFF at runtime ─────────────────────
    {
        Application app;
        auto list = std::make_unique<ListView>();
        ListView* lv = list.get();
        lv->acceptFiles = true;

        auto root = std::make_unique<VStack>();
        root->Add(std::move(list));

        Window window;
        window.title = L"probe_accept_files";
        window.size = { 400, 300 };
        window.content = std::move(root);
        window.show(app);

        if (!lv->hwnd) { std::printf("no listview\n"); return 1; }

        // The flag was set BEFORE the window existed, so the first sync
        // must have registered the control as a drop target.
        check(lv->acceptFilesApplied_,
              "acceptFiles = true is applied at creation");

        // Now turn it off and sync. The control must be unregistered.
        lv->acceptFiles = false;
        app.syncAll(*app.windows.front());
        check(!lv->acceptFilesApplied_,
              "acceptFiles = false is applied on the next sync pass");
    }

    // ── 4. acceptFiles turned back ON at runtime ────────────────────────
    {
        Application app;
        auto list = std::make_unique<ListView>();
        ListView* lv = list.get();

        auto root = std::make_unique<VStack>();
        root->Add(std::move(list));

        Window window;
        window.title = L"probe_accept_files_on";
        window.size = { 400, 300 };
        window.content = std::move(root);
        window.show(app);

        if (!lv->hwnd) { std::printf("no listview\n"); return 1; }
        check(!lv->acceptFilesApplied_, "acceptFiles = false is the default");

        lv->acceptFiles = true;
        app.syncAll(*app.windows.front());
        check(lv->acceptFilesApplied_, "acceptFiles = true is applied on sync");
    }

    std::printf("\n%s\n", failures ? "DEFECTS PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
