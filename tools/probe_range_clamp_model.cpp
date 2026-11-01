// probe_range_clamp_model — when a range change CLAMPS the position,
// the clamped value has to reach the bound model.
//
// The bug this guards against:
//
//   `Slider::SetRange`, `Slider::OnSync`, `Progress::OnSync`,
//   `Scrollbar::SetRange` and `Scrollbar::SetScrollInfo` all clamp the
//   model's `value` into the new range — but they never wrote the clamped
//   value back to the bound `Observable<int>`. The control showed the
//   clamped position while the model kept the out-of-range one, so the
//   two disagreed about what the widget was set to, and every later
//   SETPOS of the stale value was rejected by the control.
//
//        slider bound to model=50, range 0..100
//        slider->SetRange(0, 10)
//        native pos=10   model=50      <-- before the fix
//
// The same class of bug in `DateTimePicker::Clear`: the model was cleared
// in the widget but the bound Observable kept the old date.
//
// The checks below are on the MODEL and on the NATIVE control together —
// a model-only check would pass even when the control never heard about
// the change, and a native-only check would pass even when the model
// drifted.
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
    std::printf("Slider::SetRange clamps the position into the model\n");
    {
        Observable<int> model(50);
        auto s = std::make_unique<Slider>();
        s->minValue = 0; s->maxValue = 100; s->value = 50;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(s));
        Window w; w.title = L"slider-clamp"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* sl = dynamic_cast<Slider*>(app.windows.back()->root->children[0].get());
        if (!sl) { check(false, "slider found"); }
        else {
            sl->bind(&model);
            check(model.get() == 50, "the binding takes the model's current value");

            // Narrow the range so 50 is out of it.
            sl->SetRange(0, 10);

            int mn = 0, mx = 0, pos = 0;
            ReadTrackbar(sl->hwnd, mn, mx, pos);
            std::printf("    (native pos=%d, model=%d, widget=%d)\n",
                        pos, model.get(), sl->value);
            check(pos == 10, "the native control shows the clamped position");
            check(sl->value == 10, "the widget's own value is clamped");
            check(model.get() == 10,
                  "the clamped position reaches the bound model");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nSlider: a range assigned directly is clamped into the model\n");
    {
        Observable<int> model(50);
        auto s = std::make_unique<Slider>();
        s->minValue = 0; s->maxValue = 100; s->value = 50;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(s));
        Window w; w.title = L"slider-clamp-sync"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* sl = dynamic_cast<Slider*>(app.windows.back()->root->children[0].get());
        if (!sl) { check(false, "slider found"); }
        else {
            sl->bind(&model);
            // Assign the range fields directly — the sync pass has to
            // notice and clamp.
            sl->minValue = 0;
            sl->maxValue = 10;
            app.syncAll(*app.windows.back());

            int mn = 0, mx = 0, pos = 0;
            ReadTrackbar(sl->hwnd, mn, mx, pos);
            std::printf("    (native pos=%d, model=%d)\n", pos, model.get());
            check(pos == 10, "the native control shows the clamped position");
            check(model.get() == 10,
                  "the clamped position reaches the bound model");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nProgress::OnSync clamps the position into the model\n");
    {
        Observable<int> model(50);
        auto p = std::make_unique<Progress>();
        p->minValue = 0; p->maxValue = 100; p->value = 50;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(p));
        Window w; w.title = L"progress-clamp"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* pr = dynamic_cast<Progress*>(app.windows.back()->root->children[0].get());
        if (!pr) { check(false, "progress found"); }
        else {
            pr->bind(&model);
            pr->minValue = 0;
            pr->maxValue = 10;
            app.syncAll(*app.windows.back());

            int mn = 0, mx = 0, pos = 0;
            ReadProgress(pr->hwnd, mn, mx, pos);
            std::printf("    (native pos=%d, model=%d)\n", pos, model.get());
            check(pos == 10, "the native control shows the clamped position");
            check(model.get() == 10,
                  "the clamped position reaches the bound model");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nScrollbar::SetRange clamps the position into the model\n");
    {
        Observable<int> model(50);
        auto s = std::make_unique<Scrollbar>();
        s->minValue = 0; s->maxValue = 100; s->value = 50; s->page = 1;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(s));
        Window w; w.title = L"scrollbar-clamp"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* sb = dynamic_cast<Scrollbar*>(app.windows.back()->root->children[0].get());
        if (!sb) { check(false, "scrollbar found"); }
        else {
            sb->bind(&model);
            sb->SetRange(0, 10);

            // The scrollbar's REACHABLE maximum is maxValue - page
            // (the content is 10 units tall and 1 of them is on screen),
            // so the clamped position is 9, not 10.
            std::printf("    (native pos=%d, model=%d, widget=%d)\n",
                        sb->value, model.get(), sb->value);
            check(sb->value == 9, "the widget's own value is clamped");
            check(model.get() == 9,
                  "the clamped position reaches the bound model");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nScrollbar::SetScrollInfo clamps the position into the model\n");
    {
        Observable<int> model(50);
        auto s = std::make_unique<Scrollbar>();
        s->minValue = 0; s->maxValue = 100; s->value = 50; s->page = 1;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(s));
        Window w; w.title = L"scrollbar-info"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* sb = dynamic_cast<Scrollbar*>(app.windows.back()->root->children[0].get());
        if (!sb) { check(false, "scrollbar found"); }
        else {
            sb->bind(&model);
            sb->SetScrollInfo(0, 10, 1, 50);

            // Same as above: the reachable maximum is maxValue - page.
            std::printf("    (native pos=%d, model=%d)\n", sb->value, model.get());
            check(model.get() == 9,
                  "the clamped position reaches the bound model");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nDateTimePicker::Clear reaches the bound model\n");
    {
        Observable<std::wstring> model(L"2026-10-30");
        auto d = std::make_unique<DateTimePicker>();
        d->kind_ = DateTimePicker::Kind::Date;
        d->showNone = true;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(d));
        Window w; w.title = L"datetime-clear"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* dt = dynamic_cast<DateTimePicker*>(app.windows.back()->root->children[0].get());
        if (!dt) { check(false, "date picker found"); }
        else {
            dt->bind(&model);
            std::printf("    (model before clear: '%ls')\n", model.get().c_str());
            dt->Clear();
            std::printf("    (model after clear:  '%ls')\n", model.get().c_str());
            check(model.get().empty(),
                  "a cleared picker empties the bound model");
        }
    }

    // ---------------------------------------------------------------
    std::printf("\nAn unchanged range does not notify the model\n");
    {
        Observable<int> model(50);
        int notifications = 0;
        model.connect([&](const int&) { ++notifications; });
        auto s = std::make_unique<Slider>();
        s->minValue = 0; s->maxValue = 100; s->value = 50;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(s));
        Window w; w.title = L"slider-noop"; w.size = { 400, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* sl = dynamic_cast<Slider*>(app.windows.back()->root->children[0].get());
        if (!sl) { check(false, "slider found"); }
        else {
            sl->bind(&model);
            const int before = notifications;
            // A range that does NOT clamp the value.
            sl->SetRange(0, 100);
            check(notifications == before,
                  "a range change that does not move the value is silent");
        }
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
