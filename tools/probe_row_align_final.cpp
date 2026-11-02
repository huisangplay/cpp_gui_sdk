// Probe: the FINAL check — do the controls in a row share one baseline?
//
// WHY
//
// This is the probe that matters for the user's complaint: "a Label and
// a text field in the same row do not line up".
//
// WHY THE CAPTION IS PAINTED, NOT DIFFED
//
// The two obvious methods both fail, and they fail DIFFERENTLY:
//
//   * capturing the SCREEN and diffing it against a capture with the
//     caption cleared: clearing the caption repaints the whole control
//     (the focus state changes, and a themed button repaints its face),
//     so the "last changed row" is the bottom of the BOX rather than
//     the bottom of the TEXT;
//   * capturing the SCREEN and diffing "X" against "XY": the same
//     problem — the whole control repaints.
//
// So the caption is PAINTED with WM_PRINTCLIENT and the ink is read
// directly. That gives the exact rows the glyphs occupy.
//
// The scan is limited to the CAPTION COLUMNS: to the right of a check
// glyph or a radio dot, and away from a frame's edge. Otherwise the
// glyph's own ink would be mistaken for the caption's.
//
// A capitals-only string is used because its ink stops exactly ON the
// baseline, so the baseline is one row below the last ink row.
//
// The baseline is reported in the TOP WINDOW's client coordinates, so
// every number is comparable.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <vector>

using namespace gui;

// The ink rows of a control's caption, in CLIENT coordinates.
//
// Only the DARK pixels are counted. The themed controls draw their
// frame and their drop button in MIDTONE pixels, and counting those
// would make the "last ink row" the bottom of the BOX rather than the
// bottom of the TEXT. The glyph's own core is dark.
static void CaptionInk(HWND h, int x0, int x1, int& first, int& last) {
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
        for (int x = x0; x < x1 && x < w; ++x) {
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

    const detail::TextMetricsCache& fm = detail::FontMetrics();
    std::printf("font: ascent %d  lineHeight %d\n\n", fm.ascent, fm.lineHeight);

    auto root = std::make_unique<VStack>();
    auto row = std::make_unique<HStack>();
    row->spacing = 8;
    auto lbl = std::make_unique<Label>(Label::Options{ .text = L"X" });
    auto ed  = std::make_unique<Edit>();
    ed->text = L"X";
    ed->readOnly = true;
    ed->fixedWidth = 70;
    auto btn = std::make_unique<Button>(Button::Options{ .text = L"X" });
    auto chk = std::make_unique<Checkbox>(Checkbox::Options{ .text = L"X" });
    auto rad = std::make_unique<Radio>(Radio::Options{ .text = L"X" });
    auto cmb = std::make_unique<ComboBox_>(ComboBox_::Options{ .items = { L"X" } });
    cmb->selectedIndex = 0;
    row->Add(std::move(lbl));
    row->Add(std::move(ed));
    row->Add(std::move(btn));
    row->Add(std::move(chk));
    row->Add(std::move(rad));
    row->Add(std::move(cmb));
    root->Add(std::move(row));

    Window w; w.title = L"v"; w.size = { 460, 90 };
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
    auto* theRow = rp->children[0].get();
    std::vector<Widget*> ctrls;
    for (auto& c : theRow->children) ctrls.push_back(c.get());

    std::printf("%-10s %-10s %-12s %-10s %-14s %-12s %s\n",
                "widget", "offset(px)", "box y(px)", "box h(px)", "baseline(px)",
                "predicted", "ink rows");
    int ref = -1, maxDelta = 0;
    for (Widget* c : ctrls) {
        RECT wr{}, cr{};
        ::GetWindowRect(c->hwnd, &wr);
        ::GetClientRect(c->hwnd, &cr);
        POINT tl{ wr.left, wr.top };
        ::ScreenToClient(top, &tl);
        const int boxY = tl.y;
        const int boxH = wr.bottom - wr.top;

        // The caption's columns: past the check glyph / radio dot, and
        // past a frame's edge.
        int x0 = 4;
        if (std::wcscmp(c->kind(), L"Checkbox") == 0) x0 = 30;
        else if (std::wcscmp(c->kind(), L"Radio") == 0)   x0 = 30;
        else if (std::wcscmp(c->kind(), L"Button") == 0)  x0 = 20;
        else if (std::wcscmp(c->kind(), L"ComboBox") == 0) x0 = 4;

        // A combo's caption lives in its CHILD EDIT.
        HWND target = c->hwnd;
        if (std::wcscmp(c->kind(), L"ComboBox") == 0) {
            COMBOBOXINFO cbi{};
            cbi.cbSize = sizeof(cbi);
            if (::GetComboBoxInfo(c->hwnd, &cbi) && cbi.hwndItem) target = cbi.hwndItem;
        }

        int f = 0, l = 0;
        CaptionInk(target, x0, 100000, f, l);

        // The caption's rectangle, relative to the control's window.
        RECT tr{};
        ::GetWindowRect(target, &tr);
        const int capTopInControl = tr.top - wr.top;

        // The client's origin inside the window. A control with a frame
        // (an EDIT's sunken edge) has one, and the caption's ink is
        // relative to the CLIENT area.
        RECT cr2{};
        ::GetClientRect(target, &cr2);
        POINT ctl{ 0, 0 };
        ::ClientToScreen(target, &ctl);
        const int clientTopInControl = ctl.y - wr.top;

        const int baseline = (f < 0) ? -1 : boxY + clientTopInControl + l + 1;
        const int off = c->TextBaselineOffset((int)std::lround(c->bounds_.h * detail::Scale()));
        const int predicted = boxY + off;

        if (ref < 0 && baseline > 0) ref = baseline;
        if (baseline > 0 && ref > 0) maxDelta = std::max(maxDelta, std::abs(baseline - ref));

        std::printf("%-10s %-10d %-12d %-10d %-14d %-12d %d..%d%s\n",
                    c->kind(), off, boxY, boxH, baseline, predicted, f, l,
                    (baseline < 0) ? "  [no text]" : "");
    }
    std::printf("\nmax baseline delta within the row: %d px\n", maxDelta);

    // The check: every control in the row must draw its text on the
    // SAME baseline. A row is aligned when the baselines coincide, not
    // when the ink happens to line up.
    std::printf("%s\n", (maxDelta == 0) ? "PASSED: every control shares one baseline"
                                        : "FAILED: the baselines differ");
    return maxDelta == 0 ? 0 : 1;
}
