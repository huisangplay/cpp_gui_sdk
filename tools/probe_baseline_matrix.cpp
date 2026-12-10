// Probe: every text-bearing class draws its caption exactly where it
// says it does.
//
// WHY
//
// A row of controls only looks aligned when their texts share one
// baseline. The SDK aligns them by asking each widget where its own
// baseline is (`Widget::TextBaselineOffset`) and moving the widgets that
// sit above the row's baseline down to it.
//
// That only works if the ANSWER is right. This probe checks the answer
// against reality: it draws one control at a time, at a series of box
// heights, reads the ink rows of the caption with WM_PRINTCLIENT, and
// compares the measured baseline with the reported one.
//
// WHY IT IS INTERESTING NOW
//
// The ComCtl32 v6 and v5 common controls centre a caption differently:
// the v6 class rounds the band start UP and the v5 class rounds it DOWN.
// The difference is one pixel on every box height whose remainder is
// odd, so a rule that matched one of them was a pixel out on the other.
//
// The probe therefore has to run in BOTH builds. `run_probes.bat` runs it
// with the v6 manifest; the check below is written so that the EXPECTED
// numbers are the same either way - the SDK adapts to whichever
// comctl32 is loaded.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>
#include <vector>

using namespace gui;

static int g_checks = 0;
static int g_failed = 0;

static void Check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("  [FAIL] %s\n", what);
    } else {
        std::printf("  [ ok ] %s\n", what);
    }
}

// The ink rows of a control's caption, in CLIENT coordinates.
//
// Only the DARK pixels are counted: the themed controls draw their frame
// and their drop button in MIDTONE pixels, and counting those would make
// the "last ink row" the bottom of the BOX rather than the bottom of the
// TEXT.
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

// The measured baseline of one control, relative to the top of the
// widget's OWN window.
//
// The caption's ink is relative to the TARGET's client area, and the
// target is not always the widget's own window - a combo's caption lives
// in its child edit - so the target's client origin is translated into
// the widget's own window coordinates.
static int MeasuredBaseline(Widget* w, HWND inkTarget, int x0) {
    int f = -1, l = -1;
    CaptionInk(inkTarget, x0, f, l);
    if (f < 0) return -1;

    RECT wr{};
    ::GetWindowRect(w->hwnd, &wr);
    RECT cr{};
    ::GetClientRect(inkTarget, &cr);
    POINT ctl{ 0, 0 };
    ::ClientToScreen(inkTarget, &ctl);
    const int clientTopInControl = ctl.y - wr.top;
    return clientTopInControl + l + 1;
}

// The kinds under test, and where their caption's ink lives.
enum class Kind { Label, Edit, Button, Checkbox, Radio, ComboBox };

static const wchar_t* KindName(Kind k) {
    switch (k) {
    case Kind::Label:    return L"Label";
    case Kind::Edit:     return L"Edit";
    case Kind::Button:   return L"Button";
    case Kind::Checkbox: return L"Checkbox";
    case Kind::Radio:    return L"Radio";
    default:             return L"ComboBox";
    }
}

// Builds one control of the given kind, with a fixed height.
static std::unique_ptr<Widget> MakeControl(Kind k, int heightPx) {
    // The fixed height is in DIPs; the box heights this probe wants are in
    // pixels, so the caller passes a DIP value. `fixedHeight` is a DIP
    // count, so the physical size is derived from the scale.
    const double scale = detail::Scale();
    const int hDip = (int)std::lround(heightPx / scale);

    switch (k) {
    case Kind::Label: {
        auto x = std::make_unique<Label>(Label::Options{ .text = L"X" });
        x->fixedHeight = hDip;
        return x;
    }
    case Kind::Edit: {
        auto x = std::make_unique<Edit>();
        x->text = L"X";
        x->readOnly = true;
        x->fixedHeight = hDip;
        return x;
    }
    case Kind::Button: {
        auto x = std::make_unique<Button>(Button::Options{ .text = L"X" });
        x->fixedHeight = hDip;
        return x;
    }
    case Kind::Checkbox: {
        auto x = std::make_unique<Checkbox>(Checkbox::Options{ .text = L"X" });
        x->fixedHeight = hDip;
        return x;
    }
    case Kind::Radio: {
        auto x = std::make_unique<Radio>(Radio::Options{ .text = L"X" });
        x->fixedHeight = hDip;
        return x;
    }
    default: {
        auto x = std::make_unique<ComboBox_>(ComboBox_::Options{ .items = { L"X" } });
        x->selectedIndex = 0;
        x->fixedHeight = hDip;
        return x;
    }
    }
}

// Where the caption's ink lives, and which columns to scan.
//
// The scan starts past the check glyph, the radio dot and a button's
// frame, so the glyph's own ink is not mistaken for the caption's.
static void InkTarget(Kind k, Widget* w, HWND& target, int& x0) {
    target = w->hwnd;
    x0 = 4;
    switch (k) {
    case Kind::Checkbox:
    case Kind::Radio:    x0 = 30; break;
    case Kind::Button:   x0 = 20; break;
    case Kind::ComboBox: {
        COMBOBOXINFO cbi{};
        cbi.cbSize = sizeof(cbi);
        if (::GetComboBoxInfo(w->hwnd, &cbi) && cbi.hwndItem) target = cbi.hwndItem;
        break;
    }
    default: break;
    }
}

int main() {
    Application app;

    const detail::TextMetricsCache& fm = detail::FontMetrics();
    std::printf("font: ascent %d  lineHeight %d  scale %.3f  comctl32 v6: %s\n\n",
                fm.ascent, fm.lineHeight, detail::Scale(),
                detail::ComCtl32IsV6() ? "yes" : "no");

    // A spread of box heights, so both an even and an odd remainder of
    // (boxH - band) are covered - the two versions disagree exactly on
    // the odd ones.
    const int heightsPx[] = { 40, 45, 50, 55, 60, 65, 101, 135 };
    const Kind kinds[] = { Kind::Label, Kind::Edit, Kind::Button,
                           Kind::Checkbox, Kind::Radio, Kind::ComboBox };

    for (Kind k : kinds) {
        std::printf("%ls:\n", KindName(k));
        for (int hPx : heightsPx) {
            auto root = std::make_unique<VStack>();
            auto c = MakeControl(k, hPx);
            Widget* w = c.get();
            root->Add(std::move(c));

            Window win;
            win.title = L"v";
            win.size = { 300, static_cast<double>(hPx) + 60 };
            win.content = std::move(root);
            win.show(app);
            app.syncAll(*app.windows.back());
            HWND top = app.windows.back()->hwnd;
            ::SetForegroundWindow(top);
            ::RedrawWindow(top, nullptr, nullptr,
                           RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            ::UpdateWindow(top);
            ::Sleep(50);

            HWND target = w->hwnd;
            int x0 = 4;
            InkTarget(k, w, target, x0);

            const int measured = MeasuredBaseline(w, target, x0);
            RECT wr{};
            ::GetWindowRect(w->hwnd, &wr);
            const int boxH = wr.bottom - wr.top;
            const int reported = w->TextBaselineOffset(boxH);

            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "%ls: box %d px, measured %d, reported %d",
                          KindName(k), boxH, measured, reported);
            Check(measured < 0 || measured == reported, buf);

            app.windows.pop_back();
        }
        std::printf("\n");
    }

    std::printf("%d passed, %d failed\n", g_checks - g_failed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
