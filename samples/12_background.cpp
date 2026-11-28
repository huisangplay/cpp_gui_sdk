// ============================================================================
//  12_background — a long-running job that reports into a text box.
//
//  Purpose: the "click a button, run a method that takes ten minutes, and
//  watch its log scroll by" pattern.
//
//  The architecture has TWO layers, and this sample shows both:
//
//    * THE MODEL is the channel. The job's progress and its log text live
//      in `Observable`s. The worker writes the MODEL, and the SDK pushes
//      the model into the widget — ON THE UI THREAD, automatically.
//
//    * `Application::postToUi` is the low-level bridge, for the cases
//      that are not a value: enabling a button, closing a window.
//
//  What to look for:
//
//    * while the job runs, the window still moves, repaints and responds
//      to clicks
//    * the log lines appear one by one, not in bursts
//    * the progress bar and the status label keep updating
//    * "Cancel" stops the job; the worker notices and stops reporting
//
//  WHAT IS SAFE FROM A WORKER THREAD
//
//    * `Observable::set(...)` — the value lands immediately, and the push
//      into the widget is marshalled onto the UI thread. No deadlock,
//      even if the UI thread is waiting for the worker.
//
//    * `Application::postToUi(fn)` — an arbitrary callback, run on the UI
//      thread.
//
//  WHAT IS NOT
//
//    * `Widget::SetValue(...)` and every other widget setter — they touch
//      the widget's HWND, which belongs to the UI thread.
// ============================================================================

#include "gui.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

using namespace gui;

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    Application app;

    // ══════════════════════════════════════════════════════════════════════
    //  The state the worker and the UI share
    // ══════════════════════════════════════════════════════════════════════
    //
    // `cancel` is the ONLY thing the worker is allowed to read from the
    // UI's side. It is an atomic, so reading it from the worker is safe
    // without a lock.
    std::atomic<bool> cancel{ false };

    // ══════════════════════════════════════════════════════════════════════
    //  The MODELS — the channel between the job and the UI
    // ══════════════════════════════════════════════════════════════════════
    //
    // The job's progress and its log live here. The worker writes them;
    // the widgets watch them. Neither side needs to know about the other.
    //
    // They are declared BEFORE the widgets, because the widgets bind to
    // them.
    Observable<int>          progressValue{ 0 };
    Observable<std::wstring> logText{ L"" };
    Observable<std::wstring> statusText{ L"idle" };

    // ══════════════════════════════════════════════════════════════════════
    //  The widgets
    // ══════════════════════════════════════════════════════════════════════
    auto root = std::make_unique<VStack>();
    root->spacing = 10;
    root->paddingLeft = root->paddingRight = 14;
    root->paddingTop = root->paddingBottom = 14;

    root->Add(Label{ Label::Options{
        .text = L"The job below runs on a worker thread. The window stays alive while it runs.",
    } });

    // ── The log pane ─────────────────────────────────────────────────────
    //
    // A read-only multiline Edit. ES_READONLY stops the USER from typing
    // in it — which is what a log pane wants: the app writes, the user
    // cannot edit the log.
    //
    // It is BOUND to `logText`, so the worker only has to set the model.
    auto log = std::make_unique<Edit>(Edit::Options{
        .text      = L"",
        .multiline = true,
    });
    log->SetReadOnly(true);
    log->bind(&logText);
    // The log pane takes whatever vertical space is left over.
    log->setFlexGrowY(1.0);
    Edit* logPtr = log.get();
    root->Add(std::move(log));

    // ── The progress bar ─────────────────────────────────────────────────
    auto progress = std::make_unique<Progress>(Progress::Options{
        .minValue = 0,
        .maxValue = 100,
    });
    progress->bind(&progressValue);
    Progress* progressPtr = progress.get();
    root->Add(std::move(progress));

    // ── The status label ─────────────────────────────────────────────────
    //
    // Bound to `statusText`, so the worker can report what it is doing
    // without touching the widget.
    auto status = std::make_unique<Label>(Label::Options{ .text = L"idle" });
    status->bind(&statusText);
    root->Add(std::move(status));

    // ── The buttons ──────────────────────────────────────────────────────
    auto buttonRow = std::make_unique<HStack>();
    buttonRow->spacing = 8;

    auto startBtn = std::make_unique<Button>(Button::Options{ .text = L"Start" });
    Button* startPtr = startBtn.get();

    auto cancelBtn = std::make_unique<Button>(Button::Options{ .text = L"Cancel" });
    cancelBtn->enabled = false;
    Button* cancelPtr = cancelBtn.get();

    buttonRow->Add(std::move(startBtn));
    buttonRow->Add(std::move(cancelBtn));
    root->Add(std::move(buttonRow));

    // ══════════════════════════════════════════════════════════════════════
    //  The job
    // ══════════════════════════════════════════════════════════════════════
    //
    // Three rules, and the sample is mostly a demonstration of them:
    //
    //   1. The worker does PURE COMPUTATION. It reads no widget.
    //   2. Every report goes into a MODEL. The SDK takes it from there to
    //      the widget, on the UI thread.
    //   3. The worker checks `cancel` regularly, so it can actually be
    //      stopped.
    startPtr->onClick.connect([&, logPtr, progressPtr, startPtr, cancelPtr](const ClickEvent&) {
        cancel.store(false);
        cancelPtr->enabled = true;
        startPtr->enabled = false;

        std::thread worker([&] {
            const int steps = 100;
            for (int i = 1; i <= steps; ++i) {
                // A stop request is honoured here, between steps.
                if (cancel.load()) break;

                // ── pure computation ─────────────────────────────────────
                // This is where the real work would be. It must not touch
                // a widget.
                std::this_thread::sleep_for(std::chrono::milliseconds(120));

                // ── report ───────────────────────────────────────────────
                // A model write is SAFE from here.
                //
                // The VALUE lands immediately — the worker can read it
                // back at once — and the PUSH into the widget is
                // marshalled onto the UI thread by the SDK. So there is
                // no cross-thread message, and no deadlock even if the
                // UI thread is waiting for this worker.
                const std::wstring line =
                    L"step " + std::to_wstring(i) + L" / " + std::to_wstring(steps);

                // The log is a growing string, so the model is REPLACED
                // with the new text. That is the model's business — the
                // SDK does not care what a model means, only that it
                // changed.
                logText.set(logText.get() + line + L"\r\n");
                progressValue.set(i * 100 / steps);
                statusText.set(L"running — " + line);
            }

            // The last report tells the UI the job is over. The BUTTONS
            // are widgets, and a widget cannot be touched from here — so
            // that part goes through `postToUi`.
            const bool stopped = cancel.load();
            statusText.set(stopped ? L"cancelled" : L"done");
            app.postToUi([startPtr, cancelPtr] {
                startPtr->enabled = true;
                cancelPtr->enabled = false;
            });
        });
        worker.detach();
    });

    // ── Cancel ───────────────────────────────────────────────────────────
    cancelPtr->onClick.connect([&](const ClickEvent&) {
        // The flag is the ONLY thing the worker reads from the UI side.
        cancel.store(true);
    });

    // ══════════════════════════════════════════════════════════════════════
    //  Show it
    // ══════════════════════════════════════════════════════════════════════
    Window win;
    win.title = L"12 — background job with a live log";
    win.size  = { 640, 460 };
    win.content = std::move(root);
    win.show(app);

    return app.Run();
}
