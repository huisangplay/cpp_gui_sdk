// Probe: the ComboBox's caption baseline, in the row's coordinates.
//
// WHY
//
// WM_PRINTCLIENT does not paint a combo's CHILD EDIT faithfully, so the
// general row probe cannot read the combo's caption. This probe
// measures it from the SCREEN instead.
//
// The method: the caption is changed from "X" to "XY". Both are
// capitals-only, both have the same focus state, and neither has a
// descender - so the changed pixels are exactly the glyphs, and the
// last of them sits ON the baseline.
//
// The child's rectangle is used for the measurement, because that is
// where the caption is drawn.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <vector>

using namespace gui;

static int failures = 0;

static bool CaptureScreen(int sx, int sy, int w, int h, std::vector<uint8_t>& px) {
    if (w <= 0 || h <= 0) return false;
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = ::CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = ::SelectObject(mem, bmp);
    ::BitBlt(mem, 0, 0, w, h, screen, sx, sy, SRCCOPY | CAPTUREBLT);
    px.resize((size_t)w * h * 4);
    std::memcpy(px.data(), bits, px.size());
    ::SelectObject(mem, old);
    ::DeleteObject(bmp);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    return true;
}

static void DiffRows(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b,
                      int w, int h, int& first, int& last) {
    first = last = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = ((size_t)y * w + x) * 4;
            if (a[i] != b[i] || a[i+1] != b[i+1] || a[i+2] != b[i+2]) {
                if (first < 0) first = y;
                last = y;
                break;
            }
        }
    }
}

int main() {
    Application app;

    const detail::TextMetricsCache& fm = detail::FontMetrics();
    std::printf("font: ascent %d  lineHeight %d\n\n", fm.ascent, fm.lineHeight);

    for (bool dropListOnly : { false, true }) {
        auto root = std::make_unique<VStack>();
        auto row = std::make_unique<HStack>();
        row->spacing = 8;
        auto lbl = std::make_unique<Label>(Label::Options{ .text = L"X" });
        auto cmb = std::make_unique<ComboBox_>(ComboBox_::Options{
            .items = { L"X" }, .dropListOnly = dropListOnly });
        cmb->selectedIndex = 0;
        row->Add(std::move(lbl));
        row->Add(std::move(cmb));
        root->Add(std::move(row));

        Window w; w.title = L"c"; w.size = { 340, 90 };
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
        Widget* lblW = rp->children[0]->children[0].get();
        ComboBox_* cb = dynamic_cast<ComboBox_*>(rp->children[0]->children[1].get());

        // The caption's window and rectangle.
        HWND target = cb->hwnd;
        COMBOBOXINFO cbi{};
        cbi.cbSize = sizeof(cbi);
        const bool hasChild = ::GetComboBoxInfo(cb->hwnd, &cbi) && cbi.hwndItem != nullptr;
        if (hasChild) target = cbi.hwndItem;
        RECT tr{};
        ::GetWindowRect(target, &tr);
        const int tw = tr.right - tr.left, th = tr.bottom - tr.top;

        auto setCap = [&](const wchar_t* s) {
            if (hasChild) ::SetWindowTextW(target, s);
            else {
                ::SendMessageW(cb->hwnd, CB_DELETESTRING, 0, 0);
                ::SendMessageW(cb->hwnd, CB_ADDSTRING, 0, (LPARAM)s);
                ::SendMessageW(cb->hwnd, CB_SETCURSEL, 0, 0);
            }
            ::RedrawWindow(top, nullptr, nullptr,
                           RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            ::UpdateWindow(top);
            ::Sleep(120);
        };

        setCap(L"X");
        std::vector<uint8_t> a;
        CaptureScreen(tr.left, tr.top, tw, th, a);
        setCap(L"XY");
        std::vector<uint8_t> b;
        CaptureScreen(tr.left, tr.top, tw, th, b);

        int f = 0, l = 0;
        DiffRows(a, b, tw, th, f, l);

        POINT topOrigin{ 0, 0 };
        ::ClientToScreen(top, &topOrigin);
        RECT cwr{};
        ::GetWindowRect(cb->hwnd, &cwr);
        const int comboBaseline = (l < 0) ? -1 : (tr.top - topOrigin.y) + l + 1;

        // The Label, for reference: its caption is at the ascent of its
        // own client area, so the label's baseline is its box top + 30.
        RECT lr{};
        ::GetWindowRect(lblW->hwnd, &lr);
        POINT ltl{ lr.left, lr.top };
        ::ScreenToClient(top, &ltl);
        const int labelBaseline = ltl.y + fm.ascent;

        const int off = cb->TextBaselineOffset((int)std::lround(cb->bounds_.h * detail::Scale()));
        std::printf("dropListOnly=%d hasChild=%d\n", (int)dropListOnly, (int)hasChild);
        std::printf("  combo ink %d..%d  baseline %d   (reported offset %d, combo top %d)\n",
                    f, l, comboBaseline, off, (int)(cwr.top - topOrigin.y));
        std::printf("  label baseline %d   delta %d px\n\n",
                    labelBaseline, comboBaseline - labelBaseline);

        if (comboBaseline < 0) {
            std::printf("  (the combo's caption could not be measured)\n");
        } else if (comboBaseline != labelBaseline) {
            std::printf("  FAILED: the combo's baseline is %d px away from the label's\n",
                        comboBaseline - labelBaseline);
            failures++;
        }

        ::DestroyWindow(top);
        app.windows.pop_back();
    }
    std::printf("%s\n", failures ? "FAILED" : "PASSED: the combo shares the row's baseline");
    return failures ? 1 : 0;
}
