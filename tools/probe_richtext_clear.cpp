// RichEdit_::runs — CLEARING the runs must remove the formatting.
//
// The re-apply condition was:
//
//     bool mustApplyRuns = bounds_.w > 0 && bounds_.h > 0
//         && !runs.empty()
//         && (runs != runsPushed_ || runsAppliedForTextLen_ != text.size() || !runsApplied_);
//
// The `!runs.empty()` clause means the whole block is skipped when the
// model has NO runs. So a caller that clears the runs to say "this text is
// plain now" never reaches the control: the old bold / underline stays on
// screen.
//
// Measured before the fix:
//
//     runs = { bold 0..5 }   -> native bold = 1
//     runs.clear()           -> native bold = 1   (still bold!)
//
// The same clause also leaves `runsPushed_` stale, so the "did the model
// change" comparison keeps saying "changed" forever — the SDK never
// converges.
//
// The fix: the "apply" pass must run for an EMPTY run list too, because
// emptying the list IS a formatting change (it means "clear all the
// formatting"). The clearing step inside the block already handles that
// case — it resets the whole text to the default format.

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
    re->runs.push_back(RichEdit_::CharRun{ 0, 5, /*bold*/ true, false, false, L"", 0 });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(re));
    Window w; w.title = L"rich"; w.size = { 500, 300 }; w.content = std::move(root);
    w.show(app);
    auto* v = dynamic_cast<RichEdit_*>(app.windows.back()->root->children[0].get());

    check((Effects(v->hwnd, 0, 5) & CFE_BOLD) != 0,
          "the initial bold run reaches the native control");

    // Clear ALL the runs: the text must become plain.
    v->runs.clear();
    app.syncAll(*app.windows.back());
    check((Effects(v->hwnd, 0, 5) & CFE_BOLD) == 0,
          "clearing ALL the runs removes the bold from the native control");

    // The SDK must CONVERGE: a second sync pass must not change anything,
    // and the pushed snapshot must now match the model.
    check(v->runsPushed_.empty(),
          "the pushed snapshot follows the emptied model (the SDK converged)");

    // Re-apply a run afterwards — it must still work.
    v->runs.push_back(RichEdit_::CharRun{ 0, 5, false, false, /*underline*/ true, L"", 0 });
    app.syncAll(*app.windows.back());
    check((Effects(v->hwnd, 0, 5) & CFE_UNDERLINE) != 0,
          "a run applied after a clear still reaches the control");
    check((Effects(v->hwnd, 0, 5) & CFE_BOLD) == 0,
          "the re-applied run is not bold (the clear really took effect)");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
