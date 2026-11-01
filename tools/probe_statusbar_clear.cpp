// probe_statusbar_clear — clearing the status bar's `parts` model must clear
// the NATIVE parts too.
//
// `Statusbar_::parts` is a public vector, so a caller can replace it
// wholesale — including with an EMPTY vector. That is the natural way to say
// "this status bar has no parts any more".
//
// Statusbar_::SyncParts guards with
//
//     const int n = (int)parts.size();
//     if (n <= 0) return;
//
// so an empty model never reaches SB_SETPARTS. The native control keeps the
// boundaries and the texts it had — the model says "no parts", the screen
// still shows three. That is the write-only-field defect the SDK fixes
// everywhere else (§3.6: whatever the model says, the control has to show).
//
// SB_SETPARTS with a count of 0 is the documented way to remove every part,
// so the fix is to push the empty set instead of returning early.
//
// This probe drives the real control and asks it (SB_GETPARTS) how many parts
// it has, before and after the model is cleared.
#include "gui.hpp"
#include <windows.h>
#include <cstdio>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

template <typename T>
static T* FindFirst(Widget& w) {
    if (auto* hit = dynamic_cast<T*>(&w)) return hit;
    for (auto& c : w.children) {
        if (!c) continue;
        if (auto* hit = FindFirst<T>(*c)) return hit;
    }
    return nullptr;
}

int main() {
    std::printf("status bar: clearing the model clears the native parts\n");

    Application app;
    auto sb = std::make_unique<Statusbar>();
    sb->parts.push_back(StatusbarPart{ L"alpha", 80.0 });
    sb->parts.push_back(StatusbarPart{ L"beta",  80.0 });
    sb->parts.push_back(StatusbarPart{ L"gamma", 0.0 });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(sb));

    Window w;
    w.title = L"statusbar clear"; w.size = { 600, 300 }; w.content = std::move(root);
    w.show(app);

    auto* bar = FindFirst<Statusbar_>(*app.windows.back()->root);
    check(bar != nullptr, "a status bar was created");
    check(bar && bar->hwnd != nullptr, "the status bar has an HWND");

    if (!bar || !bar->hwnd) {
        std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
        return 1;
    }

    const int before = (int)::SendMessageW(bar->hwnd, SB_GETPARTS, 0, 0);
    std::printf("    native parts before the clear: %d\n", before);
    check(before == 3, "the control shows the three parts the model declared");

    // Clear the model — the natural way to say "this bar has no parts".
    bar->parts.clear();
    app.relayout(bar);

    // "No parts" is not natively representable: a Win32 status bar ALWAYS
    // has at least one part, and SB_SETPARTS with a count of zero is
    // silently ignored (measured). So the empty model has to be expressed
    // as a single BLANK part — which is exactly what a freshly created
    // status bar looks like.
    const int after = (int)::SendMessageW(bar->hwnd, SB_GETPARTS, 0, 0);
    std::printf("    native parts after the clear:  %d\n", after);
    check(after == 1, "the bar is collapsed to a single part once the model is empty");

    // The part texts must be gone too — a stale text belongs to a part that
    // no longer exists.
    const std::wstring stale = bar->GetPartText(0);
    std::printf("    part 0 text after the clear: \"%ls\"\n", stale.c_str());
    check(stale.empty(), "the first part has no text left");

    // And the bar must come back: re-declaring the parts has to reach the
    // control again, so the fix is not "just wipe and never push again".
    bar->parts.push_back(StatusbarPart{ L"delta", 100.0 });
    app.relayout(bar);
    const int again = (int)::SendMessageW(bar->hwnd, SB_GETPARTS, 0, 0);
    std::printf("    native parts after re-declaring: %d\n", again);
    check(again == 1, "the control picks the new part back up");
    check(bar->GetPartText(0) == L"delta", "the new part carries its text");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
