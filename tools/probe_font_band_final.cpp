// Probe: does the "centred band" of the BUTTON class track the FONT?
//
// WHY
//
// The measured rule for the classes that centre their text (BUTTON,
// CHECKBOX, RADIO) came out as
//
//     baseline = (boxHeight - band) / 2 + ascent
//
// with `band` = 38 for the default 9pt Segoe UI, whose tmHeight is 37.
// The extra pixel has to be explained, because the rule has to hold at
// other FONT SIZES too - and the SDK lets the caller pick the font.
//
// The measurement is a SCREEN capture, diffed against a capture with
// the caption CHANGED from "X" to "XY". "XY" shares the baseline of
// "X" (neither has a descender) and keeps the control's box exactly
// where it was, so the two captures are comparable and only the text
// pixels differ.
//
// The combo is measured the same way: the SDK creates it as a
// CBS_DROPDOWN, so its text lives in a CHILD EDIT, and that child's
// rectangle is needed to turn the child's baseline into the combo's.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <vector>

using namespace gui;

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

// The baseline of a control, measured from the top of its own window.
static int MeasureBaseline(HWND top, HWND hwnd, int w, int h) {
    RECT wr{};
    ::GetWindowRect(hwnd, &wr);
    std::vector<uint8_t> a, b;
    CaptureScreen(wr.left, wr.top, w, h, a);
    ::SetWindowTextW(hwnd, L"XY");
    ::RedrawWindow(top, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    ::UpdateWindow(top);
    ::Sleep(80);
    CaptureScreen(wr.left, wr.top, w, h, b);
    int f = 0, l = 0;
    DiffRows(a, b, w, h, f, l);
    return (l < 0) ? -1 : l + 1;
}

int main() {
    for (int pt : { 8, 9, 10, 12, 16 }) {
        Application app{ ApplicationOptions{ .font = FontOptions{ .sizePt = pt } } };

        const detail::TextMetricsCache& fm = detail::FontMetrics();
        std::printf("=== %dpt: ascent %d  lineHeight %d  capHeight %d ===\n",
                    pt, fm.ascent, fm.lineHeight, fm.capHeight);

        for (double hDip : { 20.0, 24.0, 28.0, 32.0, 40.0 }) {
            auto root = std::make_unique<VStack>();
            auto row = std::make_unique<HStack>();
            auto b = std::make_unique<Button>(Button::Options{ .text = L"X" });
            b->fixedHeight = hDip;
            row->Add(std::move(b));
            root->Add(std::move(row));

            Window win; win.title = L"m"; win.size = { 260, 90 };
            win.content = std::move(root);
            win.show(app);
            app.syncAll(*app.windows.front());
            HWND top = app.windows.front()->hwnd;
            ::SetForegroundWindow(top);
            ::RedrawWindow(top, nullptr, nullptr,
                           RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            ::UpdateWindow(top);
            ::Sleep(100);

            auto* rp = app.windows.front()->root;
            Widget* c = rp->children[0]->children[0].get();
            RECT wr{};
            ::GetWindowRect(c->hwnd, &wr);
            const int boxH = wr.bottom - wr.top;
            const int baseline = MeasureBaseline(top, c->hwnd,
                                                wr.right - wr.left, boxH);
            // band = boxH - 2 * (baseline - ascent)
            const int band = (baseline < 0) ? -1 : boxH - 2 * (baseline - fm.ascent);

            std::printf("   boxH %-4d baseline %-4d  implied band %-4d"
                        "   lineHeight %d  lineHeight+1 %d  %s\n",
                        boxH, baseline, band, fm.lineHeight, fm.lineHeight + 1,
                        (band == fm.lineHeight + 1) ? "<= lineHeight+1"
                        : (band == fm.lineHeight)   ? "<= lineHeight"
                        : (band == fm.capHeight + 1) ? "<= capHeight+1"
                        :                             "<= ???");

            ::DestroyWindow(top);
            app.windows.pop_back();
        }

        // ── the ComboBox's geometry at this font size ──
        {
            auto root = std::make_unique<VStack>();
            auto row = std::make_unique<HStack>();
            auto c = std::make_unique<ComboBox_>(ComboBox_::Options{ .items = { L"X" } });
            c->selectedIndex = 0;
            row->Add(std::move(c));
            root->Add(std::move(row));

            Window win; win.title = L"c"; win.size = { 300, 90 };
            win.content = std::move(root);
            win.show(app);
            app.syncAll(*app.windows.front());
            HWND top = app.windows.front()->hwnd;
            ::SetForegroundWindow(top);
            ::RedrawWindow(top, nullptr, nullptr,
                           RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            ::UpdateWindow(top);
            ::Sleep(100);

            auto* rp = app.windows.front()->root;
            ComboBox_* cb = dynamic_cast<ComboBox_*>(rp->children[0]->children[0].get());
            RECT wr{};
            ::GetWindowRect(cb->hwnd, &wr);
            const int boxH = wr.bottom - wr.top;
            const int itemH = (int)::SendMessageW(cb->hwnd, CB_GETITEMHEIGHT, 0, 0);

            COMBOBOXINFO cbi{};
            cbi.cbSize = sizeof(cbi);
            if (::GetComboBoxInfo(cb->hwnd, &cbi) && cbi.hwndItem) {
                RECT ir{};
                ::GetWindowRect(cbi.hwndItem, &ir);
                const int childBaseline = MeasureBaseline(top, cbi.hwndItem,
                                                          ir.right - ir.left,
                                                          ir.bottom - ir.top);
                std::printf("   COMBO boxH %-4d itemH %-4d item at +%-3d"
                            "  item baseline %-4d -> combo baseline %-4d\n",
                            boxH, itemH, (int)(ir.top - wr.top), childBaseline,
                            (childBaseline < 0 ? -1
                             : (int)(ir.top - wr.top) + childBaseline));
            } else {
                const int baseline = MeasureBaseline(top, cb->hwnd,
                                                    wr.right - wr.left, boxH);
                std::printf("   COMBO (no item edit) boxH %-4d itemH %-4d"
                            "  baseline %d\n", boxH, itemH, baseline);
            }
            ::DestroyWindow(top);
            app.windows.pop_back();
        }
        std::printf("\n");
    }
    return 0;
}
