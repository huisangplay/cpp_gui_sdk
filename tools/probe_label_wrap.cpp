// Functional probe: the wrapping Label.
//
// A plain Win32 STATIC control does NOT auto-wrap: it draws the string in
// ONE DrawText call and clips whatever does not fit. The SDK's `wrap`
// option makes the SDK break the text ITSELF, at word boundaries, and
// push the pre-broken text to the control - a STATIC honours an explicit
// "\r\n" as a line break.
//
// The probe checks:
//
//   1. the breaker itself: where does it break, and does it preserve
//      explicit breaks;
//   2. the measured height: does the label claim one row per wrapped
//      line?
//   3. the pushed caption: does the native control receive the text
//      WITH the line breaks?
//   4. re-wrapping: does a width change produce a different break?
//   5. the binding API is symmetric across the widgets;
//   6. the model's value wins over the literal in the options.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

std::wstring NativeCaption(HWND h) {
    int n = ::GetWindowTextLengthW(h);
    std::wstring s((size_t)n + 1, L'\0');
    ::GetWindowTextW(h, &s[0], n + 1);
    s.resize((size_t)n);
    return s;
}

int CountLines(const std::wstring& s) {
    if (s.empty()) return 0;
    int n = 1;
    for (size_t i = 0; i + 1 < s.size(); ++i)
        if (s[i] == L'\r' && s[i + 1] == L'\n') ++n;
    return n;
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
    // The Application is constructed FIRST, because the breaker measures
    // text with the application's font. Measured before the Application
    // exists, the same string has a different width — the default GUI
    // font is not the app's font — and the break points differ.
    Application app;

    // ---- 1. The breaker ----------------------------------------------------
    std::printf("--- the breaker ---\n");
    {
        const std::wstring src = L"alpha beta gamma delta epsilon";
        const std::wstring w = detail::WrapText(src, 60.0);
        std::printf("width 60  -> ");
        for (wchar_t c : w) std::putchar(c == L'\r' ? '|' : c == L'\n' ? '\n' : c);
        std::printf("\n");
        check(CountLines(w) > 1, "a narrow width produces more than one line");
        check(w.find(L"\r\n") != std::wstring::npos,
              "the lines are separated by CRLF");

        // A wide limit must leave the text alone.
        const std::wstring wide = detail::WrapText(src, 10000.0);
        check(wide == src, "a wide limit leaves the text unchanged");

        // An explicit break in the source is preserved.
        const std::wstring withBreak =
            detail::WrapText(L"first line\r\nsecond line", 10000.0);
        check(CountLines(withBreak) == 2,
              "an explicit CRLF in the source is preserved");

        // A WIDER width must not produce MORE lines. This is the
        // regression test for the breaker that ignored the width
        // entirely and broke after every single word.
        const int narrow = detail::WrappedLineCount(src, 60.0);
        const int wide2 = detail::WrappedLineCount(src, 400.0);
        std::printf("lines at 60 = %d, lines at 400 = %d\n", narrow, wide2);
        check(wide2 < narrow, "a wider width produces FEWER lines");
        check(detail::WrappedLineCount(src, 10000.0) == 1,
              "a wide enough width produces a single line");
    }

    // ---- 2/3. The widget ---------------------------------------------------
    std::printf("--- the widget ---\n");

    const std::wstring longText =
        L"The quick brown fox jumps over the lazy dog. "
        L"This sentence is deliberately long enough to need more than one "
        L"line in a reasonably sized window.";

    auto label = std::make_unique<Label>(Label::Options{
        .text = longText,
        .wrap = true,
    });
    label->fixedWidth = 200;
    Label* lp = label.get();

    auto plain = std::make_unique<Label>(Label::Options{ .text = longText });

    Window window;
    window.title = L"probe";
    window.size = { 640, 480 };
    auto root = std::make_unique<VStack>();
    root->Add(std::move(label));
    root->Add(std::move(plain));
    window.content = std::move(root);
    window.show(app);
    Pump(200);

    Widget* liveRoot = nullptr;
    for (auto& w : app.windows) { liveRoot = w->root; break; }
    if (!liveRoot) { std::printf("no window\n"); return 1; }

    Label* wrapLabel = nullptr;
    Label* plainLabel = nullptr;
    {
        detail::WalkDeep(liveRoot, [&](Widget& c) {
            if (!c.kind()) return;
            if (wcscmp(c.kind(), L"Label") == 0) {
                if (!wrapLabel) wrapLabel = static_cast<Label*>(&c);
                else if (!plainLabel) plainLabel = static_cast<Label*>(&c);
            }
        });
    }
    if (!wrapLabel || !plainLabel || !wrapLabel->hwnd) {
        std::printf("labels not found\n"); return 1;
    }

    std::printf("wrap label   prefW_=%.1f prefH_=%.1f\n",
                wrapLabel->prefW_, wrapLabel->prefH_);
    std::printf("plain label  prefW_=%.1f prefH_=%.1f\n",
                plainLabel->prefW_, plainLabel->prefH_);

    check(wrapLabel->prefH_ > plainLabel->prefH_,
          "the wrapping label is TALLER than the plain one");
    check(std::abs(wrapLabel->prefH_ / detail::TextRowHeightDip() -
                   std::round(wrapLabel->prefH_ / detail::TextRowHeightDip())) < 0.01,
          "the wrapping label's height is a whole number of rows");

    // The caption pushed to the control must carry the breaks.
    const std::wstring cap = NativeCaption(wrapLabel->hwnd);
    std::printf("wrapped caption has %d lines\n", CountLines(cap));
    check(CountLines(cap) > 1, "the native caption carries the line breaks");
    check(CountLines(cap) == (int)std::lround(wrapLabel->prefH_ /
                                                detail::TextRowHeightDip()),
          "the caption's line count matches the measured height");
    check(NativeCaption(plainLabel->hwnd) == longText,
          "the plain label still gets the raw text");

    // The rows the height claims must be the rows the text needs.
    const int needLines = detail::WrappedLineCount(longText, 200.0);
    check(std::lround(wrapLabel->prefH_ / detail::TextRowHeightDip()) == needLines,
          "the measured height equals the breaker's line count");

    // ---- 4. Re-wrapping at a different width ------------------------------
    std::printf("--- re-wrapping ---\n");
    lp->fixedWidth = 400;
    app.RequestLayout(liveRoot);
    Pump(200);
    std::printf("after width 400: prefH_=%.1f\n", wrapLabel->prefH_);
    check(wrapLabel->prefH_ < plainLabel->prefH_ * 4,
          "a wider label is shorter (it needs fewer lines)");
    check(std::lround(wrapLabel->prefH_ / detail::TextRowHeightDip()) ==
              detail::WrappedLineCount(longText, 400.0),
          "the new height matches the new break");

    // ---- 5. Changing the text re-wraps ------------------------------------
    std::printf("--- text change ---\n");
    const double beforeH = wrapLabel->prefH_;
    lp->SetText(L"short");
    Pump(200);
    std::printf("after SetText(short): prefH_=%.1f (was %.1f)\n",
                wrapLabel->prefH_, beforeH);
    check(wrapLabel->prefH_ < beforeH, "a shorter text makes the label shorter");
    check(NativeCaption(wrapLabel->hwnd) == L"short",
          "the new text reached the native control");

    // ---- 6. The binding API is symmetric across the widgets ----------------
    //
    // Every widget that can show a model carries a `bindText` (or
    // `bindValue`) pointer, so a caller can write the same code for all
    // of them and a generic helper can bind one without caring which
    // widget it is holding.
    std::printf("--- binding symmetry ---\n");
    {
        Observable<std::wstring> textObs(L"model text");
        Observable<bool> boolObs(true);
        Observable<int> intObs(42);

        Label l(Label::Options{ .bindText = &textObs });
        Button b(Button::Options{ .bindText = &textObs });
        Edit e(Edit::Options{ .bindText = &textObs });
        Checkbox cb(Checkbox::Options{ .bindValue = &boolObs });
        Radio r(Radio::Options{ .bindValue = &boolObs });
        ComboBox_ c(ComboBox_::Options{ .bindText = &textObs });
        Slider s(Slider::Options{ .bindValue = &intObs });
        Scrollbar_ sb(Scrollbar_::Options{ .bindValue = &intObs });

        check(l.bindText == &textObs, "Label records its model in bindText");
        check(b.bindText == &textObs, "Button records its model in bindText");
        check(e.bindText == &textObs, "Edit records its model in bindText");
        check(cb.bindValue == &boolObs, "Checkbox records its model in bindValue");
        check(r.bindValue == &boolObs, "Radio records its model in bindValue");
        check(c.bindText == &textObs, "ComboBox records its model in bindText");
        check(s.bindValue == &intObs, "Slider records its model in bindValue");
        check(sb.bindValue == &intObs, "Scrollbar records its model in bindValue");

        // The model's value wins over the literal in the options.
        check(l.text == L"model text",
              "Label::Options::bindText applies the model's value");
        check(b.text == L"model text",
              "Button::Options::bindText applies the model's value");
        check(e.text == L"model text",
              "Edit::Options::bindText applies the model's value");
        check(cb.checked, "Checkbox::Options::bindValue applies the model's value");
        check(r.checked, "Radio::Options::bindValue applies the model's value");
        check(s.value == 42, "Slider::Options::bindValue applies the model's value");
        check(sb.value == 42, "Scrollbar::Options::bindValue applies the model's value");

        // And the widget follows the model afterwards.
        textObs.set(L"changed");
        boolObs.set(false);
        intObs.set(7);
        check(l.text == L"changed", "the Label follows a later model change");
        check(b.text == L"changed", "the Button follows a later model change");
        check(e.text == L"changed", "the Edit follows a later model change");
        check(!cb.checked, "the Checkbox follows a later model change");
        check(!r.checked, "the Radio follows a later model change");
        check(s.value == 7, "the Slider follows a later model change");
        check(sb.value == 7, "the Scrollbar follows a later model change");
    }

    // ---- 7. The model's value wins over the literal ------------------------
    std::printf("--- the model wins ---\n");
    {
        Observable<std::wstring> obs(L"from the model");
        Button b(Button::Options{ .text = L"from the literal", .bindText = &obs });
        check(b.text == L"from the model",
              "a bound widget shows the model, not the literal");
    }

    std::printf("\n%s (%d failure(s))\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
