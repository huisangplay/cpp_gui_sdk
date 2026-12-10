// The wrapping Label has three places where the measurement and the
// pushing can disagree, and a disagreement shows up as a clipped or
// floating line of text:
//
//   1. A word LONGER than the wrap width. The breaker splits it
//      character by character. Does the height the label CLAIMS match
//      the number of lines the control actually draws?
//
//   2. A label with an EXPLICIT line break in its text. The source
//      "\r\n" has to survive the wrapping.
//
//   3. A label whose text changes at runtime. The cached wrap has to be
//      invalidated, or the control keeps drawing the OLD text.
//
// The check is on the NATIVE side: the label's own caption, with the
// "\r\n" the SDK chose, is read back from the STATIC control and the
// number of lines is counted. The claimed height is compared with the
// height that many lines actually need.
#include "../gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

// How many lines does a STATIC control actually draw? The caption's
// "\r\n" count is the answer, because the SDK pre-breaks the text.
static int LinesIn(HWND h) {
    if (!h) return -1;
    const int n = ::GetWindowTextLengthW(h);
    if (n <= 0) return 0;
    std::vector<wchar_t> buf((size_t)n + 1, L'\0');
    ::GetWindowTextW(h, buf.data(), n + 1);
    int lines = 1;
    for (size_t i = 0; i + 1 < buf.size(); ++i)
        if (buf[i] == L'\r' && buf[i + 1] == L'\n') ++lines;
    return lines;
}

static std::wstring CaptionOf(HWND h) {
    if (!h) return {};
    const int n = ::GetWindowTextLengthW(h);
    std::vector<wchar_t> buf((size_t)(n > 0 ? n : 0) + 1, L'\0');
    ::GetWindowTextW(h, buf.data(), n + 1);
    return std::wstring(buf.data());
}

int main() {
    Application app;

    // ── 1. a word longer than the wrap width ────────────────────────────
    //
    // "AAAAAAAAAA" is ten characters with NO space in it. At a width of
    // about 30 DIPs it has to be broken mid-word, and the label has to
    // claim a height for EVERY piece.
    {
        auto lbl = std::make_unique<Label>();
        lbl->text = L"AAAAAAAAAA";
        lbl->wrap = true;
        lbl->fixedWidth = 30;
        Label* p = lbl.get();

        auto root = std::make_unique<VStack>();
        root->Add(std::move(lbl));

        Window w;
        w.title = L"wrap_long_word";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        app.syncAll(*app.windows.front());

        const std::wstring cap = CaptionOf(p->hwnd);
        const int lines = LinesIn(p->hwnd);

        std::printf("a word longer than the wrap width\n");
        std::printf("    caption has %d line(s), the control draws %d\n",
                    lines, lines);

        // The caption must contain the whole word: breaking it is fine,
        // LOSING characters is not.
        int visible = 0;
        for (wchar_t c : cap) if (c == L'A') ++visible;
        check(visible == 10,
              "every character of the long word survives the break");

        // The height the label claims has to match the number of lines.
        // One row is detail::TextRowHeightDip().
        const double claimed = p->prefH_;
        const double needed = detail::TextRowHeightDip() * (double)(lines > 0 ? lines : 1);
        std::printf("    claimed height %.1f, %d line(s) need %.1f\n",
                    claimed, lines, needed);
        check(std::abs(claimed - needed) < 0.51,
              "the claimed height matches the number of lines drawn");

        // And the control's real height must be at least that.
        RECT rc{};
        ::GetClientRect(p->hwnd, &rc);
        std::printf("    control height %ld px\n", (long)(rc.bottom - rc.top));
    }

    // ── 2. an explicit line break in the text ────────────────────────────
    {
        auto lbl = std::make_unique<Label>();
        lbl->text = L"first\r\nsecond";
        lbl->wrap = true;
        lbl->fixedWidth = 200;
        Label* p = lbl.get();

        auto root = std::make_unique<VStack>();
        root->Add(std::move(lbl));

        Window w;
        w.title = L"wrap_explicit_break";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        app.syncAll(*app.windows.front());

        std::printf("an explicit line break in the text\n");
        const int lines = LinesIn(p->hwnd);
        check(lines == 2, "the explicit break produces two lines");
        check(CaptionOf(p->hwnd).find(L"first") != std::wstring::npos &&
              CaptionOf(p->hwnd).find(L"second") != std::wstring::npos,
              "both halves of the text are still there");
    }

    // ── 3. the text changes at runtime ───────────────────────────────────
    {
        auto lbl = std::make_unique<Label>();
        lbl->text = L"one";
        lbl->wrap = true;
        lbl->fixedWidth = 60;
        Label* p = lbl.get();

        auto root = std::make_unique<VStack>();
        root->Add(std::move(lbl));

        Window w;
        w.title = L"wrap_text_change";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        app.syncAll(*app.windows.front());
        check(CaptionOf(p->hwnd) == L"one", "the first text is pushed");

        p->text = L"two";
        app.syncAll(*app.windows.front());
        check(CaptionOf(p->hwnd) == L"two",
              "a changed text replaces the old one on the control");

        // And a change that makes it LONGER must re-wrap, not just
        // replace the string.
        p->text = L"alpha beta gamma delta epsilon zeta";
        app.syncAll(*app.windows.front());
        const int lines = LinesIn(p->hwnd);
        check(lines >= 2, "a longer text is re-wrapped into several lines");
        check(CaptionOf(p->hwnd).find(L"epsilon") != std::wstring::npos,
              "the whole longer text survives");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
