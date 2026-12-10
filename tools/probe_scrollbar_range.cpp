// probe_scrollbar_range — the scrollbar's range / page / position have to
// agree, in the model and in the native control.
//
// Three things are checked here:
//
//   1. SetRange must send the range, the page size and the position
//      TOGETHER. SetScrollRange cannot express nPage, and with nPage left
//      at 0 Win32 draws a thumb as long as the whole track and gives it
//      NO travel — a scrollbar that looks present but cannot be moved.
//      So after SetRange the control must report a non-zero nPage.
//
//   2. The model value must never sit on a position the thumb cannot
//      reach. The reachable range of a scrollbar is nMin .. nMax - nPage
//      (the last full page of content is already on screen when the thumb
//      is at the bottom), so SetRange / SetValue / SetScrollInfo must all
//      clamp to that same bound. They used to disagree: SetValue and
//      SetScrollInfo stopped at nMax - nPage, SetRange at nMax.
//
//   3. "Not specified" must mean the same thing whether the widget is
//      default-constructed or built from an Options struct. HStack's
//      wrapSpacing default disagreed between the two (0 vs 8), so a
//      wrapped row came out with a zero gap depending on how it was
//      built.
#include "gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

// Read the native scrollbar's own idea of its range / page / position.
static bool ReadNative(HWND h, int& nMin, int& nMax, int& nPage, int& nPos) {
    SCROLLINFO si{}; si.cbSize = sizeof(si); si.fMask = SIF_ALL;
    if (!::GetScrollInfo(h, SB_CTL, &si)) return false;
    nMin = si.nMin; nMax = si.nMax; nPage = (int)si.nPage; nPos = si.nPos;
    return true;
}

int main() {
    Application app;

    // ---------------------------------------------------------------
    std::printf("SetRange sends range + page + position together\n");
    {
        auto sb = std::make_unique<Scrollbar>();
        sb->page = 20;

        auto root = std::make_unique<VStack>();
        root->Add(std::move(sb));

        Window w;
        w.title = L"sb-range"; w.size = { 400, 200 }; w.content = std::move(root);
        w.show(app);

        auto* bar = dynamic_cast<Scrollbar*>(app.windows.back()->root->children[0].get());
        check(bar != nullptr, "the scrollbar was found in the tree");
        if (bar) {
            bar->SetRange(0, 100);

            int nMin = 0, nMax = 0, nPage = 0, nPos = 0;
            const bool got = ReadNative(bar->hwnd, nMin, nMax, nPage, nPos);
            std::printf("    (native nMin=%d nMax=%d nPage=%d nPos=%d)\n",
                        nMin, nMax, nPage, nPos);
            check(got, "the native scrollbar reported its scroll info");
            check(nPage > 0,
                  "nPage is non-zero — SetRange did not leave the thumb immovable");
            check(nMin == 0 && nMax == 100, "the native range matches the request");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nthe model value stays on a reachable position\n");
    {
        auto sb = std::make_unique<Scrollbar>();
        sb->page = 20;

        auto root = std::make_unique<VStack>();
        root->Add(std::move(sb));

        Window w;
        w.title = L"sb-clamp"; w.size = { 400, 200 }; w.content = std::move(root);
        w.show(app);

        auto* bar = dynamic_cast<Scrollbar*>(app.windows.back()->root->children[0].get());
        if (bar) {
            // The reachable range is 0 .. 100 - 20 = 80.
            bar->SetValue(100);
            check(bar->value == 80,
                  "SetValue clamps to nMax - nPage, not to nMax");
            if (bar->value != 80)
                std::printf("    (value is %d, expected 80)\n", bar->value);

            // SetRange must apply the SAME bound. It used to clamp to
            // nMax, which left the model on a position the thumb cannot
            // reach.
            bar->SetValue(100);
            bar->SetRange(0, 100);
            check(bar->value == 80,
                  "SetRange clamps to nMax - nPage too");
            if (bar->value != 80)
                std::printf("    (value is %d, expected 80)\n", bar->value);

            // The native control and the model must agree.
            int nMin = 0, nMax = 0, nPage = 0, nPos = 0;
            if (ReadNative(bar->hwnd, nMin, nMax, nPage, nPos)) {
                std::printf("    (model value %d, native nPos %d)\n", bar->value, nPos);
                check(nPos == bar->value,
                      "the model value and the native position agree");
            }

            // And SetScrollInfo, the third setter, must use the same bound.
            bar->SetScrollInfo(0, 100, 20, 100);
            check(bar->value == 80,
                  "SetScrollInfo clamps to nMax - nPage too");
            if (bar->value != 80)
                std::printf("    (value is %d, expected 80)\n", bar->value);
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nSetRange moves the native thumb as well as the model\n");
    {
        // The scenario that separates the two implementations:
        //
        // SetScrollRange only changes nMin / nMax. It does NOT move the
        // thumb, and it cannot carry nPage. So a SetRange that pulls the
        // model value back into range leaves the native control showing
        // the OLD position — the model and the thumb then disagree.
        //
        // SBM_SETSCROLLINFO carries the range, the page and the position
        // together, so both sides move at once.
        auto sb = std::make_unique<Scrollbar>();
        sb->page = 20;

        auto root = std::make_unique<VStack>();
        root->Add(std::move(sb));

        Window w;
        w.title = L"sb-sync"; w.size = { 400, 200 }; w.content = std::move(root);
        w.show(app);

        auto* bar = dynamic_cast<Scrollbar*>(app.windows.back()->root->children[0].get());
        if (bar) {
            bar->SetScrollInfo(0, 100, 20, 80);
            int nMin = 0, nMax = 0, nPage = 0, nPos = 0;
            ReadNative(bar->hwnd, nMin, nMax, nPage, nPos);
            std::printf("    (before: model %d, native nPos %d)\n", bar->value, nPos);

            // Shrink the range so the current position no longer fits:
            // 80 is beyond the new reachable maximum of 50 - 20 = 30.
            bar->SetRange(0, 50);

            ReadNative(bar->hwnd, nMin, nMax, nPage, nPos);
            std::printf("    (after:  model %d, native nPos %d, nMax %d)\n",
                        bar->value, nPos, nMax);
            check(bar->value == 30,
                  "the model value is pulled back into the new range");
            check(nPos == bar->value,
                  "the native thumb moved with the model value");
            check(nMax == 50, "the native range was updated");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nall three setters agree on the reachable bound\n");
    {
        // The bound is the same everywhere — but the setters do different
        // things to the value:
        //
        //   SetValue(v)      sets the value to v (clamped)
        //   SetScrollInfo(…) sets the value to the `pos` argument (clamped)
        //   SetRange(mn, mx) changes the RANGE and keeps the value where
        //                    it is, clamping it only if it no longer fits
        //
        // So the comparison has to drive each of them to the same place.
        Scrollbar a, b, c;
        a.page = b.page = c.page = 15;

        a.SetValue(100);              // -> 85
        b.SetScrollInfo(0, 100, 15, 100);   // -> 85
        c.SetValue(100);              // -> 85

        std::printf("    (SetValue -> %d, SetScrollInfo -> %d, SetValue -> %d)\n",
                    a.value, b.value, c.value);
        check(a.value == b.value, "SetValue and SetScrollInfo agree");
        check(b.value == c.value, "all three setters agree");
        check(a.value == 85, "the reachable maximum is nMax - nPage (85)");

        // SetRange keeps a still-valid value where it is ...
        a.SetRange(0, 100);
        check(a.value == 85, "SetRange keeps a value that still fits");

        // ... and pulls an out-of-range one back in.
        Scrollbar d;
        d.page = 15;
        d.value = 100;          // hand-placed out of reach
        d.SetRange(0, 100);
        check(d.value == 85, "SetRange pulls an unreachable value back in");
        if (d.value != 85)
            std::printf("    (value is %d, expected 85)\n", d.value);
    }

    // ---------------------------------------------------------------
    std::printf("\n'not specified' means the same either way\n");
    {
        // HStack's wrapSpacing default disagreed between the Options
        // struct (0) and the widget field (8).
        HStack plain;                              // default-constructed
        HStack built{ HStack::Options{} };         // built from Options

        std::printf("    (default-constructed %g, from Options %g)\n",
                    plain.wrapSpacing, built.wrapSpacing);
        check(plain.wrapSpacing == built.wrapSpacing,
              "HStack::wrapSpacing is the same however the widget was built");
        check(plain.wrapSpacing == kInherit,
              "unspecified wrap spacing inherits the density metric");
        plain.wrap = true;
        plain.OnMeasure({ 100, 100 });
        check(plain.wrapSpacing == ActiveMetrics().spacing,
              "layout resolves inherited wrap spacing to the density default");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
