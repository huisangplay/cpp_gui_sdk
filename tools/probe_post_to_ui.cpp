// Probe: posting work to the UI thread, and driving a bound model from
// a worker thread.
//
// THE PROBLEM
//
// A "run this long job and show its log" button needs two things:
//
//   1. The job must not run on the UI thread. A ten-minute method on the
//      UI thread freezes the message loop, so the window stops repainting,
//      stops responding to the mouse, and Windows paints "Not Responding"
//      over it.
//
//   2. The log has to appear ON SCREEN as the job runs. But a worker
//      thread may not touch a HWND — the window belongs to the thread
//      that created it.
//
// The SDK's answer:
//
//   * `Application::postToUi(fn)` — queue a callback from ANY thread and
//     have the UI thread run it.
//
//   * `Observable::set(...)` — set a bound MODEL from any thread. The
//     value lands immediately; the PUSH into the widget is marshalled
//     onto the UI thread automatically. See the first layer.
//
// WHAT THIS PROBE CHECKS
//
//   1. A callback posted from a worker thread runs on the UI thread.
//   2. A callback posted from the UI thread itself also runs on the UI
//      thread (and not re-entrantly).
//   3. The callbacks run in the order they were posted.
//   4. Every queued callback runs — a long burst is not truncated.
//   5. A worker's model write reaches the widget.
//   6. The model stays in step with the control.
//   7. The generic `Widget::SetValue` entry point works for text,
//      numbers and flags.
//   8. A callback that arrives while the window is being destroyed does
//      not crash.
#include "../gui.hpp"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what.c_str());
    if (ok) ++g_pass; else ++g_fail;
}

// The text the NATIVE control holds.
static std::wstring NativeText(HWND h) {
    if (!h) return std::wstring();
    const int len = ::GetWindowTextLengthW(h);
    if (len <= 0) return std::wstring();
    std::wstring s((size_t)len + 1, L'\0');
    const int got = ::GetWindowTextW(h, &s[0], (int)s.size());
    if (got <= 0) return std::wstring();
    s.resize((size_t)got);
    return s;
}

static void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        ::Sleep(10);
    }
}

int main() {
    Application app;

    auto root = std::make_unique<VStack>();
    auto* edit = new Edit(Edit::Options{ .text = L"", .multiline = true });
    root->Add(std::unique_ptr<Edit>(edit));
    Window w;
    w.title = L"post_to_ui";
    w.size = { 500, 400 };
    w.content = std::move(root);
    w.show(app);
    app.syncAll(*app.windows.front());

    const DWORD uiThread = ::GetCurrentThreadId();
    check(uiThread != 0, "the UI thread id was read");

    // ── 1. a worker thread's callback runs on the UI thread ────────────
    std::printf("a callback posted from a worker runs on the UI thread\n");
    {
        std::atomic<DWORD> ranOn{ 0 };
        std::atomic<int>  ran{ 0 };
        std::thread worker([&] {
            app.postToUi([&] {
                ranOn.store(::GetCurrentThreadId());
                ran.fetch_add(1);
            });
        });
        worker.join();

        // The callback has been QUEUED but has not run yet — the UI
        // thread is the one that runs it, and this thread IS the UI
        // thread, so it can only run once the message pump is pumped.
        check(ran.load() == 0,
              "the callback did not run on the worker thread");

        // Pump the message queue until the wake-up arrives.
        for (int i = 0; i < 200 && ran.load() == 0; ++i) {
            MSG msg;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            ::Sleep(5);
        }
        check(ran.load() == 1, "the callback ran exactly once");
        check(ranOn.load() == uiThread,
              "the callback ran on the UI thread, not the worker");
    }

    // ── 2. a callback posted from the UI thread ───────────────────────
    // It must NOT run re-entrantly: it runs on the NEXT pump, not inside
    // the postToUi call.
    std::printf("a callback posted from the UI thread is not re-entrant\n");
    {
        bool ranInside = false;
        bool done = false;
        app.postToUi([&] { ranInside = true; done = true; });
        check(!ranInside, "the callback did not run inside postToUi");
        for (int i = 0; i < 200 && !done; ++i) {
            MSG msg;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            ::Sleep(5);
        }
        check(done, "the callback ran on the next pump");
    }

    // ── 3. the callbacks run in the order they were posted ────────────
    std::printf("posted callbacks run in order\n");
    {
        std::vector<int> order;
        std::atomic<int> count{ 0 };
        for (int i = 0; i < 50; ++i) {
            app.postToUi([&, i] {
                order.push_back(i);
                count.fetch_add(1);
            });
        }
        for (int i = 0; i < 400 && count.load() < 50; ++i) {
            MSG msg;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            ::Sleep(2);
        }
        check(count.load() == 50, "all 50 callbacks ran");
        bool inOrder = (order.size() == 50);
        for (size_t i = 0; inOrder && i < order.size(); ++i) {
            if (order[i] != (int)i) inOrder = false;
        }
        check(inOrder, "the callbacks ran in the order they were posted");
    }

    // ── 4. a worker that writes the MODEL while the UI pumps ─────────
    // The whole point: a worker streaming progress while the window
    // stays responsive.
    std::printf("a worker can drive the model while the UI stays alive\n");
    {
        Observable<std::wstring> log(L"");
        edit->bind(&log);

        std::atomic<int> posted{ 0 };
        std::atomic<bool> stop{ false };
        std::thread worker([&] {
            for (int i = 0; i < 200; ++i) {
                // The model write is SAFE from here: the value lands
                // immediately, and the push into the widget is marshalled
                // onto the UI thread.
                log.set(L"line " + std::to_wstring(i));
                posted.fetch_add(1);
                ::Sleep(1);
            }
            stop.store(true);
        });

        // Pump while the worker streams.
        int spins = 0;
        while (!stop.load() && spins < 4000) {
            MSG msg;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            ::Sleep(1);
            ++spins;
        }
        worker.join();

        // Drain whatever is left.
        Pump(300);

        check(posted.load() == 200, "the worker wrote the model 200 times");
        check(log.get() == L"line 199",
              "the model holds the last value the worker wrote");
        const std::wstring native = NativeText(edit->hwnd);
        check(native == L"line 199",
              "the widget shows the last value the worker wrote");
    }

    // ── 5. the model is in step with the control ───────────────────────
    // The sync pass owns the model -> native mirror. If the model were
    // not extended, the next sync pass would rewrite the control with
    // the model's older text and the change would disappear.
    std::printf("the model stays in step with the control\n");
    {
        const std::wstring native = NativeText(edit->hwnd);
        check(edit->text == native,
              "the model text equals the native control text");

        // Run a sync pass and re-check — this is the regression that
        // would eat the change.
        app.syncAll(*app.windows.front());
        check(NativeText(edit->hwnd) == native,
              "the sync pass did not change the control's text");
    }

    // ── 6. a UI-thread model write is applied IN PLACE ────────────────
    // On the UI thread the push must not be deferred: a caller that sets
    // a model and then reads the widget back has to see its own change.
    std::printf("a UI-thread model write lands at once\n");
    {
        Observable<std::wstring> obs(L"");
        auto root2 = std::make_unique<VStack>();
        auto* e2 = new Edit(Edit::Options{ .multiline = true });
        e2->bind(&obs);
        root2->Add(std::unique_ptr<Edit>(e2));
        Window w2;
        w2.title = L"model_bound";
        w2.size = { 400, 300 };
        w2.content = std::move(root2);
        w2.show(app);
        app.syncAll(*app.windows.back());

        obs.set(L"hello");
        check(obs.get() == L"hello", "the model holds the new value");
        check(NativeText(e2->hwnd) == L"hello",
              "the native control already shows it — no pump needed");
    }

    // ── 7. the generic `Widget::SetValue` entry point ─────────────────
    // One name for every value-bearing widget, so a caller that holds a
    // `Widget*` does not have to know which widget it is in.
    std::printf("Widget::SetValue is the generic entry point\n");
    {
        auto root3 = std::make_unique<VStack>();
        auto* btn  = new Button(Button::Options{ .text = L"b" });
        auto* lbl  = new Label(Label::Options{ .text = L"l" });
        auto* chk  = new Checkbox(Checkbox::Options{ .text = L"c" });
        auto* sl   = new Slider(Slider::Options{ .minValue = 0, .maxValue = 100 });
        root3->Add(std::unique_ptr<Button>(btn));
        root3->Add(std::unique_ptr<Label>(lbl));
        root3->Add(std::unique_ptr<Checkbox>(chk));
        root3->Add(std::unique_ptr<Slider>(sl));
        Window w3;
        w3.title = L"setvalue";
        w3.size = { 400, 300 };
        w3.content = std::move(root3);
        w3.show(app);
        app.syncAll(*app.windows.back());

        // The text overload.
        Widget* wb = btn;
        wb->SetValue(L"from the model");
        check(btn->text == L"from the model",
              "SetValue(wstring) set the button's caption");

        Widget* wl = lbl;
        wl->SetValue(L"label text");
        check(lbl->text == L"label text",
              "SetValue(wstring) set the label's text");

        // The flag overload.
        Widget* wc = chk;
        wc->SetValue(true);
        check(chk->checked, "SetValue(bool) checked the checkbox");
        wc->SetValue(false);
        check(!chk->checked, "SetValue(bool) unchecked the checkbox");

        // The number overload.
        Widget* ws = sl;
        ws->SetValue(42);
        check(sl->value == 42, "SetValue(int) moved the slider");

        // A widget that has no value of that kind IGNORES the call —
        // it is a no-op, not an error. The SLIDER has no caption and no
        // flag, so a text value is ignored by it.
        const int sliderValue = sl->value;
        ws->SetValue(L"not a number");
        check(sl->value == sliderValue, "a slider ignores a text value");
    }

    // ── 8. the queue is dropped, not run, when the Application dies ──
    std::printf("a queued callback does not run after the app is gone\n");
    {
        std::atomic<bool> ran{ false };
        {
            Application app2;
            std::thread([&] {
                app2.postToUi([&] { ran.store(true); });
                // The Application may be destroyed before the wake-up is
                // pumped — that is the case under test.
                ::Sleep(50);
            }).join();
        }
        check(!ran.load(),
              "the callback did not run against a destroyed Application");
    }

    // ── 9. the wake-up target follows the live windows ───────────────
    // The wake-up target must never be a handle the OS has recycled.
    // When the target window is destroyed, another live window takes the
    // role; when there is none, the queue simply waits.
    std::printf("the wake-up target follows the live windows\n");
    {
        Application app3;
        std::atomic<int> ran{ 0 };

        auto r1 = std::make_unique<VStack>();
        r1->Add(std::make_unique<Label>(Label::Options{ .text = L"one" }));
        Window w1;
        w1.title = L"win1";
        w1.size = { 300, 200 };
        w1.content = std::move(r1);
        w1.show(app3);

        auto r2 = std::make_unique<VStack>();
        r2->Add(std::make_unique<Label>(Label::Options{ .text = L"two" }));
        Window w2;
        w2.title = L"win2";
        w2.size = { 300, 200 };
        w2.content = std::move(r2);
        w2.show(app3);

        // Close the FIRST window — it is the wake-up target.
        w1.close();
        // `close()` POSTS WM_CLOSE, so the window is destroyed when the
        // message is pumped.
        for (int i = 0; i < 100 && IsWindow(w1.hwnd()); ++i) {
            MSG msg;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            ::Sleep(5);
        }
        check(!IsWindow(w1.hwnd()), "the first window is gone");

        // A post must still reach a window.
        app3.postToUi([&] { ran.fetch_add(1); });
        for (int i = 0; i < 200 && ran.load() == 0; ++i) {
            MSG msg;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            ::Sleep(5);
        }
        check(ran.load() == 1,
              "the callback still ran after the first window closed");
    }

    // ── 10. a callback queued while the target window dies ────────────
    // The wake-up that was on its way to the dying window is LOST with
    // it. If the queue is not woken again, the callbacks would sit
    // there until the next post — a silent stall.
    std::printf("a queued callback survives the death of its wake-up target\n");
    {
        Application app4;
        std::atomic<int> ran{ 0 };

        auto r1 = std::make_unique<VStack>();
        r1->Add(std::make_unique<Label>(Label::Options{ .text = L"one" }));
        Window w1;
        w1.title = L"win1";
        w1.size = { 300, 200 };
        w1.content = std::move(r1);
        w1.show(app4);

        auto r2 = std::make_unique<VStack>();
        r2->Add(std::make_unique<Label>(Label::Options{ .text = L"two" }));
        Window w2;
        w2.title = L"win2";
        w2.size = { 300, 200 };
        w2.content = std::move(r2);
        w2.show(app4);

        // Queue a callback while the first window is still the target,
        // then destroy it before the wake-up is pumped.
        app4.postToUi([&] { ran.fetch_add(1); });
        w1.close();
        for (int i = 0; i < 100 && IsWindow(w1.hwnd()); ++i) {
            MSG msg;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            ::Sleep(5);
        }

        for (int i = 0; i < 300 && ran.load() == 0; ++i) {
            MSG msg;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            ::Sleep(5);
        }
        check(ran.load() == 1,
              "the queued callback ran after its target window died");
    }

    // ── 11. the widget's shorthand for the same thing ─────────────────
    std::printf("Widget::postToUi is the same bridge\n");
    {
        std::atomic<int> ran{ 0 };
        std::atomic<bool> ok{ false };
        std::thread worker([&] {
            ok.store(edit->postToUi([&] { ran.fetch_add(1); }));
        });
        worker.join();
        check(ok.load(), "Widget::postToUi accepted the callback");

        for (int i = 0; i < 200 && ran.load() == 0; ++i) {
            MSG msg;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            ::Sleep(5);
        }
        check(ran.load() == 1, "the callback ran on the UI thread");

        // A widget that has never been shown has no owner, so there is
        // nothing to post to.
        Edit orphan(Edit::Options{});
        check(!orphan.postToUi([]{}),
              "a widget with no owner refuses the post");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
