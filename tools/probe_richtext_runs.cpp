// RichEdit_::runs — the formatting must reach the native control when the
// RUNS change, not only when the text length changes.
//
// The re-apply condition used to be keyed on the text length alone:
//
//     mustApplyRuns = ... && (!runsApplied_ || runsAppliedForTextLen_ != text.size());
//
// So changing the FORMATTING while the text stayed the same length —
// turning bold off, adding an underline, changing the font — never
// re-applied the character format, and `runs` was a write-only field.
//
// Measured before the fix:
//
//     bold run applied            -> native bold = 1
//     model says "not bold"       -> native bold = 1   (still bold!)
//     model says "underline"      -> native underline = 0

#include "../gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

// The character format of a range, read back from the native control.
static DWORD Effects(HWND h, int start, int end) {
    CHARRANGE cr{ start, end };
    ::SendMessageW(h, EM_EXSETSEL, 0, (LPARAM)&cr);
    CHARFORMAT2W cf{};
    cf.cbSize = sizeof(cf);
    ::SendMessageW(h, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    return cf.dwEffects;
}

int main() {
    Application app;

    auto re = std::make_unique<RichEdit_>();
    re->text = L"Hello World";
    re->runs.push_back(RichEdit_::CharRun{ 0, 5, /*bold*/ true });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(re));
    Window w; w.title = L"rich"; w.size = { 500, 300 }; w.content = std::move(root);
    w.show(app);
    auto* v = dynamic_cast<RichEdit_*>(app.windows.back()->root->children[0].get());

    check((Effects(v->hwnd, 0, 5) & CFE_BOLD) != 0,
          "the initial bold run reaches the native control");

    // Change ONLY the runs: same text, same length, but not bold.
    v->runs.clear();
    v->runs.push_back(RichEdit_::CharRun{ 0, 5, /*bold*/ false });
    app.syncAll(*app.windows.back());
    check((Effects(v->hwnd, 0, 5) & CFE_BOLD) == 0,
          "clearing the bold run removes the bold from the native control");

    // Change only the underline.
    v->runs.clear();
    v->runs.push_back(RichEdit_::CharRun{ 0, 5, false, false, /*underline*/ true });
    app.syncAll(*app.windows.back());
    check((Effects(v->hwnd, 0, 5) & CFE_UNDERLINE) != 0,
          "an underline run reaches the native control");

    // Change the font size only.
    v->runs.clear();
    v->runs.push_back(RichEdit_::CharRun{ 0, 5, false, false, false, L"", 32 });
    app.syncAll(*app.windows.back());
    {
        CHARRANGE cr{ 0, 5 };
        ::SendMessageW(v->hwnd, EM_EXSETSEL, 0, (LPARAM)&cr);
        CHARFORMAT2W cf{};
        cf.cbSize = sizeof(cf);
        ::SendMessageW(v->hwnd, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        check(cf.yHeight == 32,
              "a font-size run reaches the native control");
    }

    // A run that SHRINKS must not leave the old formatting behind.
    v->runs.clear();
    v->runs.push_back(RichEdit_::CharRun{ 0, 2, /*bold*/ true });
    app.syncAll(*app.windows.back());
    check((Effects(v->hwnd, 0, 2) & CFE_BOLD) != 0,
          "the shrunken run is bold");
    check((Effects(v->hwnd, 3, 5) & CFE_BOLD) == 0,
          "the part the run no longer covers is NOT bold");

    // The text still changes the runs' reach — a longer text keeps the
    // formatting where it was.
    v->text = L"Hello World, again";
    app.syncAll(*app.windows.back());
    check((Effects(v->hwnd, 0, 2) & CFE_BOLD) != 0,
          "the run survives a text change");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
