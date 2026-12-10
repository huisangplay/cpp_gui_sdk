// probe_tab_close_paint.cpp
//
// Is the TabControl's close button actually VISIBLE?
//
// The SDK draws the X itself, in NM_CUSTOMDRAW, at the CDDS_ITEMPREPAINT
// stage. The stage's NAME says "pre paint" — the notification arrives
// BEFORE the control draws the tab. The SDK's own comment claims the
// opposite ("the control has already drawn the tab, and the SDK paints
// the X on top of it").
//
// Those two cannot both be true. If the X really is drawn at
// CDDS_ITEMPREPAINT, the control paints the tab afterwards and covers
// the X — the button would be INVISIBLE, and every probe that only
// checks the hit test would still pass.
//
// So this probe measures the PIXELS with the real SDK: it puts a tab
// control with the close button on screen, finds the button's rectangle
// the same way the SDK does, and counts the dark pixels in it. Then it
// does the same for a tab control WITHOUT the close button. If the two
// counts are the same, the X is not being drawn where the hit test
// looks for it.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

// Count the dark pixels inside a rectangle of `tc`.
//
// The X is two diagonal strokes, so it contributes roughly
// 2 * buttonSize dark pixels. Empty tab background contributes none.
static int DarkPixelsIn(HWND tc, RECT area) {
    HDC dc = ::GetDC(tc);
    int n = 0;
    for (int y = area.top; y < area.bottom; ++y) {
        for (int x = area.left; x < area.right; ++x) {
            const COLORREF c = ::GetPixel(dc, x, y);
            if (GetRValue(c) + GetGValue(c) + GetBValue(c) < 400) ++n;
        }
    }
    ::ReleaseDC(tc, dc);
    return n;
}

// The rectangle the SDK draws the X in — the same arithmetic as
// TabControl_::TabCloseHitTest and the NM_CUSTOMDRAW handler.
static RECT ButtonRect(HWND tc, int index) {
    RECT r{};
    ::SendMessageW(tc, TCM_GETITEMRECT, (WPARAM)index, (LPARAM)&r);
    const int btn = detail::TabCloseButtonSize();
    RECT br{};
    br.left   = r.right - btn - detail::DipToPx(2);
    br.right  = br.left + btn;
    br.top    = r.top + ((r.bottom - r.top) - btn) / 2;
    br.bottom = br.top + btn;
    return br;
}

int main() {
    Application app;

    std::printf("Tab close button: is the X actually painted?\n");

    // A tab control WITH the close button, and an identical one WITHOUT.
    // They must differ only in that one flag, so any pixel difference in
    // the button's box is the X.
    auto withBtn = std::make_unique<TabControl_>();
    withBtn->closeButton = true;
    withBtn->tabs.push_back(TabPage{ L"Alpha", nullptr });
    withBtn->tabs.push_back(TabPage{ L"Beta",  nullptr });

    auto without = std::make_unique<TabControl_>();
    without->tabs.push_back(TabPage{ L"Alpha", nullptr });
    without->tabs.push_back(TabPage{ L"Beta",  nullptr });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(withBtn));
    root->Add(std::move(without));

    Window w;
    w.title = L"tab close paint";
    w.size  = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    HWND top = app.windows.back()->hwnd;

    // The two tab controls, in creation order.
    HWND tcOn = nullptr, tcOff = nullptr;
    struct Ctx { HWND* on; HWND* off; int seen; } ctx{ &tcOn, &tcOff, 0 };
    struct H {
        static BOOL CALLBACK Proc(HWND h, LPARAM l) {
            Ctx* c = (Ctx*)l;
            wchar_t cls[64]{};
            ::GetClassNameW(h, cls, 64);
            if (wcscmp(cls, WC_TABCONTROLW) == 0) {
                if (c->seen == 0) *c->on = h; else *c->off = h;
                ++c->seen;
            }
            return TRUE;
        }
    };
    ::EnumChildWindows(top, H::Proc, (LPARAM)&ctx);
    check(tcOn && tcOff, "both tab controls were found");
    if (!tcOn || !tcOff) { std::printf("\n%d passed, %d failed\n", g_pass, g_fail); return 1; }

    // Paint both and let the screen settle.
    ::RedrawWindow(top, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    ::Sleep(120);
    ::RedrawWindow(top, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    ::Sleep(120);

    const RECT brOn  = ButtonRect(tcOn, 0);
    const RECT brOff = ButtonRect(tcOff, 0);

    const int onPixels  = DarkPixelsIn(tcOn, brOn);
    const int offPixels = DarkPixelsIn(tcOff, brOff);
    std::printf("  button box (%ld,%ld..%ld,%ld): with=%d dark px, without=%d dark px\n",
                (long)brOn.left, (long)brOn.top, (long)brOn.right, (long)brOn.bottom, onPixels, offPixels);

    // The X is drawn with a 1px pen in RGB(32,32,32) on the SELECTED tab
    // and RGB(96,96,96) on the others. The first tab is the selected one.
    //
    // The threshold above (sum < 400) catches the RGB(32,32,32) strokes
    // (sum 96) but NOT the RGB(96,96,96) ones (sum 288 < 400 — it does
    // catch them too). Either way the strokes are far darker than the
    // tab background.
    check(onPixels > offPixels + 2,
          "the close button's X is painted in the button's rectangle");

    // A second, independent check: the X must be INSIDE the button's
    // box. If the control painted over it, the whole strip would be
    // uniform and the count would be 0.
    check(onPixels >= 4,
          "the button's rectangle contains drawn strokes, not just background");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
