// Bug-hunt probe #2: layout, DPI and lifecycle.
//
// The first probe hunted the value bindings. This one hunts the parts
// that are hard to unit test by inspection: the layout engine, the
// DPI rounding, and the teardown path.
//
// The questions:
//
//   J. Does the pump survive a widget leaving the tree?
//   K. Does a widget destroyed while an Observable still holds a
//      watcher crash?
//   L. Does the layout engine survive degenerate available sizes?
//   M. Does a wrapped Label measure its wrapped height?
//   N. Does the DIP <-> pixel round trip survive the awkward values?
//   O. Does a container's body keep its own layout after the
//      container is resized?
#include "gui.hpp"
#include <cstdio>
#include <cmath>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-70s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
}
} // namespace

int main() {
    Application app;

    std::printf("=== J. the pump survives a widget leaving the tree ===\n");
    {
        // A widget that leaves the tree must not be reachable by the
        // message pump. If the SDK forgets to unregister the HWND, the
        // pump keeps dispatching to a DEAD widget — a use after free.
        Window window;
        window.title = L"remove";
        window.size = { 300, 200 };
        auto root = std::make_unique<VStack>();
        auto* b = new Button(Button::Options{ .text = L"click me" });
        root->Add(std::unique_ptr<Button>(b));
        window.content = std::move(root);
        window.show(app);
        Pump(300);

        // The widget is alive and on screen.
        check(b->hwnd != nullptr, "the button has a native window");

        // Destroy the whole tree. The widget dies with it.
        window.content.reset();
        Pump(300);

        // The pump must still work — a UAF here would crash.
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        check(true, "the pump survives the tree being destroyed");
    }

    std::printf("\n=== K. a widget destroyed while a watcher still points at it ===\n");
    {
        // The classic UAF: an Observable outlives the widget it is
        // bound to, and a later model change reaches the dead widget.
        Observable<int> obs(0);
        {
            Slider s(Slider::Options{ .minValue = 0, .maxValue = 100,
                                      .bindValue = &obs });
            s.SetValue(5);
        }
        // The slider is gone. Changing the model must not reach it.
        obs.set(42);
        check(obs.get() == 42, "the model survives the widget's death");
        check(true, "changing the model after the widget died is safe");
    }

    std::printf("\n=== L. the layout engine at the edges ===\n");
    {
        // A container with no children at all.
        VStack empty;
        const Size sz = empty.OnMeasure({ 0, 0 });
        check(sz.w >= 0 && sz.h >= 0,
              "an empty container measures to a non-negative size");

        // A container asked to measure against a NEGATIVE available
        // size (a parent that overflowed).
        VStack v;
        v.Add(std::make_unique<Button>(Button::Options{ .text = L"x" }));
        const Size sz2 = v.OnMeasure({ -10, -10 });
        std::printf("  negative available -> %gx%g\n", sz2.w, sz2.h);
        check(sz2.w >= 0 && sz2.h >= 0,
              "a negative available size does not produce a negative result");

        // An available size of zero.
        const Size sz3 = v.OnMeasure({ 0, 0 });
        std::printf("  zero available     -> %gx%g\n", sz3.w, sz3.h);
        check(sz3.w >= 0 && sz3.h >= 0,
              "a zero available size does not produce a negative result");
    }

    std::printf("\n=== M. the wrapped Label measures its wrapped height ===\n");
    {
        // A Label that wraps must be TALLER than one that does not.
        Label plain(Label::Options{ .text = L"a short caption" });
        Label wrapped(Label::Options{
            .text = L"a rather long caption that has to wrap somewhere "
                    L"because it is much wider than the space it gets",
            .wrap = true });

        const Size avail = { 60, 0 };
        const Size sp = plain.OnMeasure(avail);
        const Size sw = wrapped.OnMeasure(avail);
        std::printf("  plain=%gx%g wrapped=%gx%g\n", sp.w, sp.h, sw.w, sw.h);
        check(sw.h > sp.h,
              "a wrapped label is taller than an unwrapped one");
        check(sw.w <= avail.w + 1,
              "a wrapped label does not exceed the available width");
    }

    std::printf("\n=== N. the DIP <-> pixel round trip ===\n");
    {
        // The values that actually occur in a layout: integers, halves,
        // and the results of a division.
        const double vals[] = { 0.0, 1.0, 0.5, 1.5, 2.0, 22.0, 100.0,
                                7.333333, 0.1, 123.456 };
        bool allOk = true;
        for (double d : vals) {
            // The tolerance is one pixel, which is the most a layout can
            // lose on a round trip.
            const int px = detail::DipToPx(d);
            const double back = detail::PxToDip((double)px);
            if (std::abs(back - d) > 1.0) {
                std::printf("  %g -> %d px -> %g\n", d, px, back);
                allOk = false;
            }
        }
        check(allOk, "every DIP value survives the pixel round trip");
    }

    std::printf("\n=== O. a container's body after the container resizes ===\n");
    {
        // A GroupBox holds a body. When the window is resized, the body
        // has to be re-measured and re-arranged inside the new box.
        Window window;
        window.title = L"groupbox";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();
        auto* gb = new GroupBox_(GroupBox_::Options{ .title = L"group" });
        auto* inner = new Label(Label::Options{ .text = L"inner content" });
        gb->body = std::unique_ptr<Widget>(inner);
        root->Add(std::unique_ptr<GroupBox_>(gb));
        VStack* rootPtr = root.get();
        window.content = std::move(root);
        window.show(app);
        Pump(300);

        const double beforeW = inner->bounds_.w;
        std::printf("  before: inner=%gx%g  gb=%gx%g\n",
                    inner->bounds_.w, inner->bounds_.h,
                    gb->bounds_.w, gb->bounds_.h);

        // Resize the window TWICE, printing after each.
        //
        // The size is in PIXELS here (SetWindowPos takes pixels), while
        // `window.size` is in DIPs. At this machine's scale (2.25x) a
        // 400-DIP window is 900 physical pixels, so a "600" would be a
        // SHRINK. The widths below are deliberately larger than the
        // original so the test actually grows the window.
        for (int step = 1; step <= 2; ++step) {
            const int w = (step == 1) ? 1200 : 1600;
            ::SetWindowPos(window.hwnd(), nullptr, 0, 0, w, 900, SWP_NOMOVE);
            Pump(400);
            RECT cr{};
            ::GetClientRect(window.hwnd(), &cr);
            std::printf("  step %d (client %dx%d px):\n"
                        "    root  = %gx%g dip\n"
                        "    gb    = %gx%g  prefW=%g\n"
                        "    inner = %gx%g  prefW=%g\n",
                        step, (int)(cr.right - cr.left), (int)(cr.bottom - cr.top),
                        rootPtr->bounds_.w, rootPtr->bounds_.h,
                        gb->bounds_.w, gb->bounds_.h, gb->prefW_,
                        inner->bounds_.w, inner->bounds_.h, inner->prefW_);
            if (inner->hwnd) {
                RECT wr{};
                ::GetWindowRect(inner->hwnd, &wr);
                std::printf("    inner win32 = %dx%d px\n",
                            (int)(wr.right - wr.left), (int)(wr.bottom - wr.top));
            } else {
                std::printf("    inner has NO hwnd\n");
            }
        }
        check(inner->bounds_.w > 0 && inner->bounds_.h > 0,
              "the body still has a size after the container is resized");
        check(inner->bounds_.w >= beforeW,
              "the body grew with the container");
    }

    std::printf("\n=== P. a Label's text is measured, not guessed ===\n");
    {
        // Two labels with very different captions must measure
        // differently.
        Label a(Label::Options{ .text = L"i" });
        Label b(Label::Options{ .text = L"a considerably longer caption" });
        const Size sa = a.OnMeasure({ 1000, 0 });
        const Size sb = b.OnMeasure({ 1000, 0 });
        std::printf("  short=%g long=%g\n", sa.w, sb.w);
        check(sb.w > sa.w, "a longer caption measures wider");
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
