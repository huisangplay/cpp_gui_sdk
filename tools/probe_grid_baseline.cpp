// Probe: the Grid aligns the widgets in a row onto one baseline.
//
// WHY
//
// A Grid's row is a row of controls, just like an HStack's — so the
// widgets in one grid row must share a baseline too. Without it a Grid
// of a Label and a text field shows the same misalignment as an HStack.
//
// The measurement is by WM_PRINTCLIENT, which paints the control's own
// client area — so the ink is the glyphs, not the surrounding chrome.
//
// Only DARK pixels are counted: the themed controls draw their frame
// and their drop button in MIDTONE pixels, and counting those would
// make the "last ink row" the bottom of the BOX rather than the bottom
// of the TEXT.
//
// A capitals-only string is used because its ink stops exactly ON the
// baseline, so the baseline is one row below the last ink row.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <vector>

using namespace gui;

// The ink rows of a control's caption, in CLIENT coordinates.
static void CaptionInk(HWND h, int x0, int& first, int& last) {
    first = last = -1;
    RECT cr{};
    ::GetClientRect(h, &cr);
    const int w = cr.right - cr.left;
    const int ht = cr.bottom - cr.top;
    if (w <= 0 || ht <= 0) return;

    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -ht;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = ::CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = ::SelectObject(mem, bmp);
    ::SendMessageW(h, WM_PRINTCLIENT, (WPARAM)mem, PRF_CLIENT | PRF_ERASEBKGND);
    const unsigned char* p = (const unsigned char*)bits;
    for (int y = 0; y < ht; ++y) {
        for (int x = x0; x < w; ++x) {
            const size_t i = ((size_t)y * w + x) * 4;
            const int lum = (p[i] * 30 + p[i + 1] * 59 + p[i + 2] * 11) / 100;
            if (lum < 90) { if (first < 0) first = y; last = y; break; }
        }
    }
    ::SelectObject(mem, old);
    ::DeleteObject(bmp);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
}

int main() {
    Application app;

    auto root = std::make_unique<VStack>();
    auto grid = std::make_unique<Grid>();
    grid->columns = { GridLength{ GridUnit::Auto, 0 },
                      GridLength{ GridUnit::Auto, 0 },
                      GridLength{ GridUnit::Auto, 0 } };
    grid->rows = { GridLength{ GridUnit::Auto, 0 },
                   GridLength{ GridUnit::Auto, 0 } };

    auto lbl = std::make_unique<Label>(Label::Options{ .text = L"X" });
    auto ed  = std::make_unique<Edit>();
    ed->text = L"X";
    ed->readOnly = true;
    ed->fixedWidth = 70;
    auto btn = std::make_unique<Button>(Button::Options{ .text = L"X" });
    auto chk = std::make_unique<Checkbox>(Checkbox::Options{ .text = L"X" });

    Widget* wlbl = lbl.get();
    Widget* wed  = ed.get();
    Widget* wbtn = btn.get();
    grid->Add(std::move(lbl));
    grid->Add(std::move(ed));
    grid->Add(std::move(btn));
    grid->attach(*wlbl, 0, 0);
    grid->attach(*wed,  1, 0);
    grid->attach(*wbtn, 2, 0);

    // A SECOND row, to show that each row gets its own baseline.
    auto lbl2 = std::make_unique<Label>(Label::Options{ .text = L"Y" });
    auto ed2  = std::make_unique<Edit>();
    ed2->text = L"Y";
    ed2->readOnly = true;
    ed2->fixedWidth = 70;
    Widget* wlbl2 = lbl2.get();
    Widget* wed2  = ed2.get();
    grid->Add(std::move(lbl2));
    grid->Add(std::move(ed2));
    grid->attach(*wlbl2, 0, 1);
    grid->attach(*wed2,  1, 1);

    root->Add(std::move(grid));

    Window w; w.title = L"g"; w.size = { 400, 160 };
    w.content = std::move(root);
    w.show(app);
    app.syncAll(*app.windows.front());
    HWND top = app.windows.front()->hwnd;
    ::SetForegroundWindow(top);
    ::RedrawWindow(top, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    ::UpdateWindow(top);
    ::Sleep(150);

    auto* rp = app.windows.front()->root;
    Grid* g = dynamic_cast<Grid*>(rp->children[0].get());

    std::printf("%-10s %-8s %-12s %-12s %-14s %s\n",
                "widget", "cell", "box y(px)", "box h(px)", "baseline(px)", "ink rows");
    int ref = -1, maxDelta = 0;
    int row = 0;
    for (auto& c : g->children) {
        RECT wr{}, cr{};
        ::GetWindowRect(c->hwnd, &wr);
        ::GetClientRect(c->hwnd, &cr);
        POINT tl{ wr.left, wr.top };
        ::ScreenToClient(top, &tl);

        int x0 = 4;
        const wchar_t* k = c->kind();
        if (std::wcscmp(k, L"Checkbox") == 0) x0 = 30;
        else if (std::wcscmp(k, L"Radio") == 0)   x0 = 30;
        else if (std::wcscmp(k, L"Button") == 0)  x0 = 20;

        int f = 0, l = 0;
        CaptionInk(c->hwnd, x0, f, l);

        POINT ctl{ 0, 0 };
        ::ClientToScreen(c->hwnd, &ctl);
        const int clientTopInControl = ctl.y - wr.top;
        const int baseline = (f < 0) ? -1 : tl.y + clientTopInControl + l + 1;

        std::printf("%-10ls %-8d %-12ld %-12ld %-14d %d..%d%s\n",
                    k, row, (long)tl.y, (long)(wr.bottom - wr.top), baseline, f, l,
                    (baseline < 0) ? "  [no text]" : "");

        // A new row resets the reference.
        if (row == 0) { ref = baseline; }
        else if (baseline > 0 && ref > 0)
            maxDelta = std::max(maxDelta, std::abs(baseline - ref));

        ++row;
        if (row == 3) { row = 0; ref = -1; }
    }

    std::printf("\nmax baseline delta within a grid row: %d px\n", maxDelta);
    std::printf("%s\n", (maxDelta == 0) ? "PASSED: every grid row shares one baseline"
                                        : "FAILED: the baselines differ");
    return maxDelta == 0 ? 0 : 1;
}
