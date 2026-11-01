// Bug-hunt probe #3: the caret.
//
// `Edit` and `RichEdit` are bound to a model. When the user types, the
// widget writes the text back into the model; the model's watcher then
// calls SetText() with the SAME value.
//
// If SetText() rewrites the control, the caret jumps back to the start
// of the field and the user has to re-click to keep typing. That was a
// real bug once, and the `applyingModel` flag exists to prevent it.
//
// The flag ALSO has to keep the model from being written twice, and the
// write-back must not loop. These are the three invariants this probe
// checks:
//
//   Q. The caret survives the model's echo.
//   R. The model is written exactly once per keystroke.
//   S. The write-back does not loop.
#include "gui.hpp"
#include <cstdio>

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

// The caret position, in characters from the start.
int CaretPos(HWND h) {
    if (!h) return -1;
    DWORD r = (DWORD)::SendMessageW(h, EM_GETSEL, 0, 0);
    return (int)LOWORD(r);
}
} // namespace

int main() {
    Application app;

    std::printf("=== Q. the caret survives the model's echo ===\n");
    {
        // Type into a bound Edit and check that the caret ends up at the
        // END of the text — not back at position 0.
        Window window;
        window.title = L"caret";
        window.size = { 400, 200 };
        auto root = std::make_unique<VStack>();
        Observable<std::wstring> obs(L"");
        auto* e = new Edit(Edit::Options{ .text = L"", .bindText = &obs });
        root->Add(std::unique_ptr<Edit>(e));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        check(e->hwnd != nullptr, "the edit has a native window");

        // Focus it and type "abc".
        ::SetFocus(e->hwnd);
        Pump(100);
        for (wchar_t ch : { L'a', L'b', L'c' }) {
            ::SendMessageW(e->hwnd, WM_CHAR, (WPARAM)ch, 0);
            Pump(50);
        }

        std::printf("  text=%ls caret=%d\n",
                    obs.get().c_str(), CaretPos(e->hwnd));
        check(obs.get() == L"abc", "the model received the typed text");
        check(CaretPos(e->hwnd) == 3,
              "the caret sits at the end of the text, not at the start");
    }

    std::printf("\n=== R. the model is written exactly once per keystroke ===\n");
    {
        // Each keystroke must produce exactly ONE notification. More than
        // one means the write-back and the echo are both writing.
        Window window;
        window.title = L"once";
        window.size = { 400, 200 };
        auto root = std::make_unique<VStack>();
        Observable<std::wstring> obs(L"");
        auto* e = new Edit(Edit::Options{ .text = L"", .bindText = &obs });
        root->Add(std::unique_ptr<Edit>(e));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        int n = 0;
        obs.connect([&](const std::wstring&) { ++n; });

        ::SetFocus(e->hwnd);
        Pump(100);
        for (wchar_t ch : { L'x', L'y', L'z' }) {
            ::SendMessageW(e->hwnd, WM_CHAR, (WPARAM)ch, 0);
            Pump(50);
        }
        std::printf("  notifications=%d text=%ls\n", n, obs.get().c_str());
        check(n == 3, "three keystrokes produced three notifications");
    }

    std::printf("\n=== S. the write-back does not loop ===\n");
    {
        // A model whose watcher writes the model back would loop forever
        // if the write-back were unguarded. The notification count is
        // the loop detector.
        Observable<std::wstring> obs(L"a");
        int n = 0;
        obs.connect([&](const std::wstring& v) {
            ++n;
            // A watcher that tries to set the SAME value must not cause
            // another notification.
            if (v != L"a") obs.set(L"a");
        });

        Edit e(Edit::Options{ .text = L"a", .bindText = &obs });
        // The binding applies the model's value immediately.
        n = 0;
        e.SetText(L"b");
        std::printf("  notifications=%d\n", n);
        check(n <= 2, "a caption change does not loop the watchers");
        check(e.text == L"b", "the caption really changed");
    }

    std::printf("\n=== T. a programmatic change from outside still reaches the model ===\n");
    {
        // The model push (the app renaming the field) must not be
        // mistaken for the user's typing: the model keeps the app's
        // value, and the caret is free to move.
        Observable<std::wstring> obs(L"one");
        Edit e(Edit::Options{ .text = L"one", .bindText = &obs });
        obs.set(L"two");
        check(e.text == L"two", "the model push reached the widget");
        check(obs.get() == L"two", "the model kept its own value");
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
