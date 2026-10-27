// Probe: Statusbar SIMPLE mode, read back the way the control models it.
//
// A status bar has two modes:
//
//   * normal (parts) — the bar is split by SB_SETPARTS, one text per part;
//   * simple        — the bar shows ONE string across its whole width.
//
// In simple mode the control keeps the whole-bar string in PART 0, and
// SB_SETTEXT calls for other part indices are ignored. (Verified on
// comctl32 v6: in simple mode SB_GETTEXTLENGTH(255) is 0 and part 0 holds
// the string; SB_SETTEXT(1, ...) does not disturb it.) Reading index 255 is
// therefore NOT how to see the simple string — part 0 is.
//
// Two things have to hold, and the second one is the interesting one:
//
//  1. SetSimpleText() puts the string into the bar and switches the mode;
//  2. it SURVIVES a sync pass. SyncParts() runs on every layout/DPI change
//     and pushes parts[i].text with SB_SETTEXT(i). In simple mode those
//     writes must not reach the visible string. If a future change made
//     SyncParts unconditional — or made the SDK copy parts[0] into the
//     simple text — the bar would silently revert to "part zero" the next
//     time the window was resized.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// Read a part's text, using the length the control reports.
std::wstring ReadText(HWND h, int index) {
    LRESULT len = ::SendMessageW(h, SB_GETTEXTLENGTH, (WPARAM)index, 0);
    const size_t n = (size_t)(len & 0xFFFF);
    std::wstring s(n + 1, L'\0');
    LRESULT got = ::SendMessageW(h, SB_GETTEXT, (WPARAM)index, (LPARAM)&s[0]);
    if (got < 0) return {};
    s.resize(std::min(n, (size_t)(got & 0xFFFF)));
    return s;
}
} // namespace

int main() {
    Application app;

    auto sb = std::make_unique<Statusbar>();
    sb->parts.push_back({ L"part zero" });
    sb->parts[0].width = 120;
    sb->parts.push_back({ L"part one" });
    Statusbar* bar = sb.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::make_unique<Label>(Label::Options{ .text = L"body" }));

    Window window;
    window.title = L"probe_statusbar_simple";
    window.size = { 800, 400 };
    window.content = std::move(root);
    window.overlays.push_back(std::move(sb));
    window.show(app);

    if (!bar->hwnd) { std::printf("no statusbar\n"); return 1; }

    check(!bar->IsSimple(), "the bar starts in normal (parts) mode");
    check(ReadText(bar->hwnd, 0) == L"part zero", "part 0 starts with its own text");
    check(ReadText(bar->hwnd, 1) == L"part one", "part 1 starts with its own text");

    // ---- 1. SetSimpleText puts the string in the bar -------------------
    bar->SetSimpleText(L"simple message");
    check(bar->IsSimple(), "SetSimpleText switches the bar to simple mode");
    const std::wstring shown = ReadText(bar->hwnd, 0);
    std::wprintf(L"  part 0 in simple mode = L\"%ls\"\n", shown.c_str());
    check(shown == L"simple message", "SetSimpleText writes the string into the bar");

    // ---- 2. it must survive sync passes --------------------------------
    app.syncAll(*app.windows.front());
    const std::wstring after = ReadText(bar->hwnd, 0);
    std::wprintf(L"  part 0 after a sync pass = L\"%ls\"\n", after.c_str());
    check(after == L"simple message", "the simple-mode text survives a sync pass");

    app.syncAll(*app.windows.front());
    app.syncAll(*app.windows.front());
    const std::wstring after3 = ReadText(bar->hwnd, 0);
    std::wprintf(L"  part 0 after three passes = L\"%ls\"\n", after3.c_str());
    check(after3 == L"simple message", "the simple-mode text survives repeated sync passes");

    // ---- 3. leaving simple mode restores the parts ---------------------
    bar->SetSimple(false);
    check(!bar->IsSimple(), "SetSimple(false) leaves simple mode");
    const std::wstring p0 = ReadText(bar->hwnd, 0);
    const std::wstring p1 = ReadText(bar->hwnd, 1);
    std::wprintf(L"  parts after leaving simple mode = L\"%ls\" / L\"%ls\"\n", p0.c_str(), p1.c_str());
    check(p0 == L"part zero" && p1 == L"part one",
          "the parts are intact after leaving simple mode");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
