// probe_range_sync — the model fields of Slider / Progress / Animate have
// to reach the native control, and they have to survive ranges that do
// not fit in 16 bits.
//
// The bug this guards against:
//
//   1. `Slider::OnSync` and `Progress::OnSync` pushed only the POSITION.
//      `minValue` / `maxValue` were write-only: assigning them after the
//      widget existed left the native control on its old range, and the
//      model and the control disagreed about what the range was.
//
//        slider->minValue = 10; slider->maxValue = 50;  sync
//        model 10..50   native 0..100        <-- before the fix
//
//   2. Both controls set the range with the 16-bit messages
//      (TBM_SETRANGE / PBM_SETRANGE), which pack the pair into 16 bits.
//      A range beyond 65535 wraps around — the trackbar reported a
//      NEGATIVE maximum:
//
//        slider max=100000   native max=-31072
//        progress max=100000 native max=34464
//
//      The 32-bit forms (TBM_SETRANGEMIN/MAX, PBM_SETRANGE32) have to
//      be used instead.
//
//   3. `Animate::filePath` was read once, at creation. Pointing it at a
//      different clip afterwards left the control playing the old one.
//      Re-opening on every sync pass would be worse: Animate_Open resets
//      the control, so the animation would restart on every layout pass.
//
// The checks below are on the NATIVE control's own idea of its state
// (TBM_GETRANGEMIN/MAX, PBM_GETRANGE), read back through the real
// window, not on the model's fields — a model-only check would pass even
// when the control never heard about the change.
#include "gui.hpp"
#include <windows.h>
#include <commctrl.h>
#include <cstdio>
#include <memory>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

static void ReadTrackbar(HWND h, int& mn, int& mx, int& pos) {
    mn  = (int)::SendMessageW(h, TBM_GETRANGEMIN, 0, 0);
    mx  = (int)::SendMessageW(h, TBM_GETRANGEMAX, 0, 0);
    pos = (int)::SendMessageW(h, TBM_GETPOS, 0, 0);
}

static void ReadProgress(HWND h, int& mn, int& mx, int& pos) {
    // PBM_GETRANGE writes TWO DWORDs through the pointer (low limit, then
    // high limit) and returns the high limit as the message's result.
    // A one-DWORD buffer is an out-of-bounds write.
    DWORD range[2] = { 0, 0 };
    LRESULT high = ::SendMessageW(h, PBM_GETRANGE, 0, (LPARAM)range);
    mn  = (int)range[0];
    mx  = (int)high;
    pos = (int)::SendMessageW(h, PBM_GETPOS, 0, 0);
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    Application app;

    // ---------------------------------------------------------------
    std::printf("Slider: the range reaches the native control\n");
    {
        auto s = std::make_unique<Slider>();
        s->minValue = 0; s->maxValue = 100; s->value = 0;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(s));
        Window w; w.title = L"slider-range"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* sl = dynamic_cast<Slider*>(app.windows.back()->root->children[0].get());
        if (!sl) { check(false, "slider found"); }
        else {
            int mn = 0, mx = 0, pos = 0;
            ReadTrackbar(sl->hwnd, mn, mx, pos);
            std::printf("    (constructed: native %d..%d)\n", mn, mx);
            check(mn == 0 && mx == 100, "the constructed range is applied");

            // Assign the range AFTER the widget exists.
            sl->minValue = 10;
            sl->maxValue = 50;
            app.syncAll(*app.windows.back());

            ReadTrackbar(sl->hwnd, mn, mx, pos);
            std::printf("    (after min=10 max=50 + sync: native %d..%d)\n", mn, mx);
            check(mn == 10 && mx == 50,
                  "a range assigned after construction reaches the control");
            check(pos == sl->value,
                  "the position stays consistent with the model");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nProgress: the range reaches the native control\n");
    {
        auto p = std::make_unique<Progress>();
        p->minValue = 0; p->maxValue = 100; p->value = 0;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(p));
        Window w; w.title = L"progress-range"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* pr = dynamic_cast<Progress*>(app.windows.back()->root->children[0].get());
        if (!pr) { check(false, "progress found"); }
        else {
            int mn = 0, mx = 0, pos = 0;
            ReadProgress(pr->hwnd, mn, mx, pos);
            std::printf("    (constructed: native %d..%d)\n", mn, mx);
            check(mn == 0 && mx == 100, "the constructed range is applied");

            pr->minValue = 10;
            pr->maxValue = 50;
            app.syncAll(*app.windows.back());

            ReadProgress(pr->hwnd, mn, mx, pos);
            std::printf("    (after min=10 max=50 + sync: native %d..%d)\n", mn, mx);
            check(mn == 10 && mx == 50,
                  "a range assigned after construction reaches the control");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nA range beyond 16 bits survives\n");
    {
        auto s = std::make_unique<Slider>();
        s->minValue = 0; s->maxValue = 100000; s->value = 0;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(s));
        Window w; w.title = L"slider-32"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* sl = dynamic_cast<Slider*>(app.windows.back()->root->children[0].get());
        if (!sl) { check(false, "slider found"); }
        else {
            int mn = 0, mx = 0, pos = 0;
            ReadTrackbar(sl->hwnd, mn, mx, pos);
            std::printf("    (native %d..%d)\n", mn, mx);
            check(mx == 100000, "the slider's maximum is not truncated");
            check(mx > 0, "the slider's maximum did not wrap around negative");

            sl->SetValue(90000);
            ReadTrackbar(sl->hwnd, mn, mx, pos);
            std::printf("    (after SetValue(90000): pos=%d)\n", pos);
            check(pos == 90000, "a position inside the 32-bit range is reachable");
        }
    }
    {
        auto p = std::make_unique<Progress>();
        p->minValue = 0; p->maxValue = 100000; p->value = 0;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(p));
        Window w; w.title = L"progress-32"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* pr = dynamic_cast<Progress*>(app.windows.back()->root->children[0].get());
        if (!pr) { check(false, "progress found"); }
        else {
            int mn = 0, mx = 0, pos = 0;
            ReadProgress(pr->hwnd, mn, mx, pos);
            std::printf("    (native %d..%d)\n", mn, mx);
            check(mx == 100000, "the progress bar's maximum is not truncated");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nSetRange agrees with the model\n");
    {
        auto p = std::make_unique<Progress>();
        p->minValue = 0; p->maxValue = 100; p->value = 0;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(p));
        Window w; w.title = L"progress-setrange"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* pr = dynamic_cast<Progress*>(app.windows.back()->root->children[0].get());
        if (!pr) { check(false, "progress found"); }
        else {
            pr->SetRange(0, 100000);
            int mn = 0, mx = 0, pos = 0;
            ReadProgress(pr->hwnd, mn, mx, pos);
            std::printf("    (after SetRange(0,100000): native %d..%d)\n", mn, mx);
            check(mx == 100000, "SetRange keeps a 32-bit range intact");
            check(pr->maxValue == 100000, "SetRange updated the model");

            // An inverted range must not reach the control inverted.
            pr->SetRange(200, 100);
            ReadProgress(pr->hwnd, mn, mx, pos);
            std::printf("    (after SetRange(200,100): native %d..%d)\n", mn, mx);
            check(mn < mx, "an inverted range is corrected before it is sent");
            check(mn == pr->minValue && mx == pr->maxValue,
                  "the control's range matches the model");
        }
    }
    {
        auto s = std::make_unique<Slider>();
        s->minValue = 0; s->maxValue = 100; s->value = 0;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(s));
        Window w; w.title = L"slider-setrange"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* sl = dynamic_cast<Slider*>(app.windows.back()->root->children[0].get());
        if (!sl) { check(false, "slider found"); }
        else {
            sl->SetRange(200, 100);
            int mn = 0, mx = 0, pos = 0;
            ReadTrackbar(sl->hwnd, mn, mx, pos);
            std::printf("    (after SetRange(200,100): native %d..%d)\n", mn, mx);
            check(mn < mx, "an inverted range is corrected before it is sent");
            check(mn == sl->minValue && mx == sl->maxValue,
                  "the control's range matches the model");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nAnimate: a new path is loaded\n");
    {
        // Two different clips, so the second one is a real change.
        // A missing file still counts as a change: Animate_Open reports
        // failure, but the control's state does change (the old clip is
        // unloaded), and the model path is what matters here.
        auto a = std::make_unique<Animate>();
        a->filePath = L"samples/assets/spinner.avi";
        auto root = std::make_unique<VStack>();
        root->Add(std::move(a));
        Window w; w.title = L"animate-path"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* an = dynamic_cast<Animate*>(app.windows.back()->root->children[0].get());
        if (!an) { check(false, "animate found"); }
        else {
            // The animation control has no "which file is loaded" getter,
            // so the check is on the SDK's own state: the cached path has
            // to follow the model's path, and the control must still be a
            // live animation window.
            check(an->openedPath_ == an->filePath,
                  "the opened path follows the model path");
            check(IsWindow(an->hwnd), "the animation control is alive");

            an->filePath = L"samples/assets/checker.png";
            app.syncAll(*app.windows.back());
            check(an->openedPath_ == an->filePath,
                  "a new path is re-opened on the next sync");

            // And back again.
            an->filePath = L"samples/assets/spinner.avi";
            app.syncAll(*app.windows.back());
            check(an->openedPath_ == an->filePath,
                  "switching back re-opens the first path");

            // An empty path clears the control.
            an->filePath.clear();
            app.syncAll(*app.windows.back());
            check(an->openedPath_.empty(), "an empty path closes the clip");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nA sync pass does not re-open the clip\n");
    {
        // `Animate_Open` resets the control: issuing it on every sync
        // pass would restart the animation on every layout (resize, DPI
        // change, tab switch). So the check here is on the MESSAGE that
        // does the re-opening — count ACM_OPEN deliveries with a subclass
        // on the control.
        //
        // Two notes on why the check looks like this:
        //
        //   * ACM_ISPLAYING cannot be used: on comctl32 v6 it reports 0
        //     even while the clip is playing (checked against a 12-frame
        //     clip that returns 1 from Animate_Open).
        //
        //   * ACN_START / ACN_STOP cannot be used either: they arrive
        //     asynchronously, sometimes only at shutdown, and sometimes
        //     not at all. Counting ACM_OPEN is synchronous and exact.
        static int g_open = 0;
        struct OpenSpy {
            static LRESULT CALLBACK Proc(HWND h, UINT m, [[maybe_unused]] WPARAM w,
                                         [[maybe_unused]] LPARAM l,
                                         [[maybe_unused]] UINT_PTR, [[maybe_unused]] DWORD_PTR) {
                if (m == ACM_OPENW) ++g_open;
                return DefWindowProcW(h, m, w, l);
            }
        };

        auto a = std::make_unique<Animate>();
        a->filePath = L"samples/assets/spinner.avi";
        a->autoPlay = true;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(a));
        Window w; w.title = L"animate-norestart"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* an = dynamic_cast<Animate*>(app.windows.back()->root->children[0].get());
        if (!an) { check(false, "animate found"); }
        else {
            SetWindowSubclass(an->hwnd, OpenSpy::Proc, 1, 0);

            for (int i = 0; i < 5; ++i) app.syncAll(*app.windows.back());
            std::printf("    (ACM_OPEN after 5 syncs: %d)\n", g_open);
            check(g_open == 0,
                  "syncing the same path does not re-open the clip");

            // The spy has to be able to SEE a re-open, otherwise the
            // check above would pass for the wrong reason (the subclass
            // missing the message). Change the path and confirm.
            g_open = 0;
            an->filePath = L"samples/assets/checker.png";
            app.syncAll(*app.windows.back());
            std::printf("    (ACM_OPEN after a path change: %d)\n", g_open);
            check(g_open >= 1, "the spy sees a real re-open");

            g_open = 0;
            for (int i = 0; i < 5; ++i) app.syncAll(*app.windows.back());
            std::printf("    (ACM_OPEN after 5 more syncs: %d)\n", g_open);
            check(g_open == 0,
                  "syncing the new path does not re-open it again");
            check(an->openedPath_ == an->filePath,
                  "the opened path follows the model");
        }
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
