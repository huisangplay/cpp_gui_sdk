// Probe: the unified value entry point — `Widget::SetValue`.
//
// WHY
//
// A value-bearing widget used to have a DIFFERENT setter name for each
// kind of value: `SetText` for a caption, `SetChecked` for a flag,
// `SetSelectedIndex` for an index, `SetValue` for a number. That is
// precise, and it stays — but it means a caller that holds a `Widget*`
// (a generic helper, a list of widgets, a table-driven form) cannot set
// a value without knowing which widget it is holding.
//
// The second layer adds ONE name for all of them:
//
//     widget->SetValue(L"Ada Lovelace");   // text
//     widget->SetValue(42);               // number / index
//     widget->SetValue(true);             // flag
//
// A widget that has no value of the requested kind IGNORES the call —
// it is a no-op, not an error.
//
// WHAT THIS PROBE CHECKS
//
//   1. Every value-bearing widget answers to the generic spelling.
//   2. The generic spelling reaches the NATIVE control, not just the
//      widget's own field.
//   3. The widget-specific setters still work, and still agree with the
//      generic ones.
//   4. A widget ignores a value of a kind it does not have.
//   5. The generic spelling writes back into a bound model, exactly
//      like the specific setter does.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>
#include <string>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what.c_str());
    if (ok) ++g_pass; else ++g_fail;
}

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

    // ── the widgets under test ─────────────────────────────────────────
    auto root = std::make_unique<VStack>();

    auto* btn = new Button(Button::Options{ .text = L"button" });
    auto* lbl = new Label(Label::Options{ .text = L"label" });
    auto* edt = new Edit(Edit::Options{ .text = L"edit" });
    auto* chk = new Checkbox(Checkbox::Options{ .text = L"check" });
    auto* rad = new Radio(Radio::Options{ .text = L"radio" });
    auto* sl  = new Slider(Slider::Options{ .minValue = 0, .maxValue = 100 });
    auto* pr  = new Progress(Progress::Options{ .minValue = 0, .maxValue = 100 });
    auto* cb  = new ComboBox(ComboBox::Options{ .items = { L"one", L"two", L"three" } });

    root->Add(std::unique_ptr<Button>(btn));
    root->Add(std::unique_ptr<Label>(lbl));
    root->Add(std::unique_ptr<Edit>(edt));
    root->Add(std::unique_ptr<Checkbox>(chk));
    root->Add(std::unique_ptr<Radio>(rad));
    root->Add(std::unique_ptr<Slider>(sl));
    root->Add(std::unique_ptr<Progress>(pr));
    root->Add(std::unique_ptr<ComboBox>(cb));

    Window w;
    w.title = L"set_value";
    w.size = { 500, 600 };
    w.content = std::move(root);
    w.show(app);
    app.syncAll(*app.windows.front());
    Pump(120);

    // ── 1. the TEXT overload ───────────────────────────────────────────
    std::printf("SetValue(wstring) reaches the widgets that hold text\n");
    {
        Widget* wb = btn;
        wb->SetValue(L"new caption");
        check(btn->text == L"new caption", "the button's caption changed");
        check(NativeText(btn->hwnd) == L"new caption",
              "the native button shows the new caption");

        Widget* wl = lbl;
        wl->SetValue(L"new label");
        check(lbl->text == L"new label", "the label's text changed");
        check(NativeText(lbl->hwnd) == L"new label",
              "the native label shows the new text");

        Widget* we = edt;
        we->SetValue(L"new edit");
        check(edt->text == L"new edit", "the edit's text changed");
        check(NativeText(edt->hwnd) == L"new edit",
              "the native edit shows the new text");
    }

    // ── 2. the FLAG overload ───────────────────────────────────────────
    std::printf("SetValue(bool) reaches the widgets that hold a flag\n");
    {
        Widget* wc = chk;
        wc->SetValue(true);
        check(chk->checked, "the checkbox is checked");
        check(chk->checkState == 1, "its check state followed");
        wc->SetValue(false);
        check(!chk->checked, "the checkbox is unchecked");

        Widget* wr = rad;
        wr->SetValue(true);
        check(rad->checked, "the radio is checked");
    }

    // ── 3. the NUMBER overload ─────────────────────────────────────────
    std::printf("SetValue(int) reaches the widgets that hold a number\n");
    {
        Widget* ws = sl;
        ws->SetValue(42);
        check(sl->value == 42, "the slider's value changed");
        check((int)::SendMessageW(sl->hwnd, TBM_GETPOS, 0, 0) == 42,
              "the native slider moved");

        Widget* wp = pr;
        wp->SetValue(73);
        check(pr->value == 73, "the progress bar's value changed");
        check((int)::SendMessageW(pr->hwnd, PBM_GETPOS, 0, 0) == 73,
              "the native progress bar moved");
    }

    // ── 4. a combo box's value is its CAPTION, not an index ───────────
    std::printf("a combo box takes its value as a caption\n");
    {
        Widget* wc = cb;
        wc->SetValue(L"three");
        check(cb->GetSelectedIndex() == 2,
              "the combo selected the item with that caption");
        check(NativeText(cb->hwnd) == L"three",
              "the native combo shows that item");

        // The index overload still works too.
        wc->SetValue(0);
        check(cb->GetSelectedIndex() == 0, "the index overload also works");
    }

    // ── 5. a widget IGNORES a value of a kind it does not have ─────────
    std::printf("a widget ignores a value it cannot hold\n");
    {
        // The CHECKBOX does have a caption, so the text overload applies
        // to it — the caption IS its text value. What it does NOT have is
        // a number, so a number is ignored.
        const int before = chk->checkState;
        Widget* wc = chk;
        wc->SetValue(5);
        check(chk->checkState == before, "the checkbox ignored a number");
        check(chk->checked == (before == 1),
              "the checkbox kept its flag");

        // The SLIDER has no caption and no flag.
        const int sliderValue = sl->value;
        Widget* ws = sl;
        ws->SetValue(true);
        check(sl->value == sliderValue, "the slider ignored a flag");
        ws->SetValue(L"not a number");
        check(sl->value == sliderValue, "the slider ignored a text value");

        // The PROGRESS BAR has no caption either.
        const int barValue = pr->value;
        Widget* wp = pr;
        wp->SetValue(L"not a number");
        check(pr->value == barValue, "the progress bar ignored a text value");
    }

    // ── 6. the specific setters still work, and still agree ───────────
    std::printf("the widget-specific setters still work\n");
    {
        btn->SetText(L"specific");
        check(btn->text == L"specific", "Button::SetText still works");
        check(NativeText(btn->hwnd) == L"specific",
              "Button::SetText reaches the native control");

        chk->SetChecked(true);
        check(chk->checked, "Checkbox::SetChecked still works");

        sl->SetValue(11);
        check(sl->value == 11, "Slider::SetValue still works");

        cb->SetSelectedIndex(1);
        check(cb->GetSelectedIndex() == 1,
              "ComboBox::SetSelectedIndex still works");
    }

    // ── 7. the generic spelling writes back into a bound model ────────
    // The generic entry point has to behave EXACTLY like the specific
    // one — including the write-back into a bound model.
    std::printf("the generic spelling writes back into a bound model\n");
    {
        Observable<std::wstring> text(L"");
        Observable<bool>          flag(false);
        Observable<int>           number(0);

        auto root2 = std::make_unique<VStack>();
        auto* b2 = new Button(Button::Options{ .text = L"b" });
        auto* c2 = new Checkbox(Checkbox::Options{ .text = L"c" });
        auto* s2 = new Slider(Slider::Options{ .minValue = 0, .maxValue = 100 });
        b2->bind(&text);
        c2->bind(&flag);
        s2->bind(&number);
        root2->Add(std::unique_ptr<Button>(b2));
        root2->Add(std::unique_ptr<Checkbox>(c2));
        root2->Add(std::unique_ptr<Slider>(s2));
        Window w2;
        w2.title = L"set_value_bound";
        w2.size = { 400, 300 };
        w2.content = std::move(root2);
        w2.show(app);
        app.syncAll(*app.windows.back());

        Widget* wb = b2;
        wb->SetValue(L"written");
        check(text.get() == L"written",
              "the bound text model received the write");

        Widget* wc = c2;
        wc->SetValue(true);
        check(flag.get(), "the bound flag model received the write");

        Widget* ws = s2;
        ws->SetValue(64);
        check(number.get() == 64,
              "the bound number model received the write");
    }

    // ── 8. a NARROW literal must not land on the flag overload ─────────
    // `const char*` does not convert to `const wchar_t*`, so the wide
    // overload cannot catch it — but `const char*` -> `bool` IS a
    // standard conversion, so without a `const char*` overload of its
    // own, `SetValue("narrow")` silently set the FLAG.
    //
    // Measured before the fix: `checkbox->SetValue("narrow")` left the
    // caption alone and CHECKED THE BOX.
    std::printf("a narrow literal is applied as TEXT, not as a flag\n");
    {
        Widget* wc = chk;
        wc->SetValue(false);
        wc->SetValue("narrow");
        check(!chk->checked, "the narrow literal did not set the flag");
        check(chk->text == L"narrow", "the narrow literal became the caption");

        Widget* wb = btn;
        wb->SetValue("plain");
        check(btn->text == L"plain", "the button took the narrow literal");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
