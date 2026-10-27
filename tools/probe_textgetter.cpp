// Functional probe: the text getters of ComboBox, ListBox and Statusbar.
//
// CB_GETLBTEXT, LB_GETTEXT and SB_GETTEXT all take NO buffer size: the
// control copies the WHOLE string into the caller's buffer. The SDK used
// to hand each of them a fixed local array (256 / 512 / 256 wchar_t), so
// any item longer than that wrote past the end of the array — a heap
// buffer overflow driven entirely by user data.
//
// Each getter now sizes its destination from the matching *LENGTH message
// first (CB_GETLBTEXTLEN / LB_GETTEXTLEN / SB_GETTEXTLENGTH), so an item
// of any length is read back exactly.
//
// This probe drives the REAL SDK getters with an item far longer than the
// old fixed buffers and checks the text round-trips.
#include "gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
// A string with a recognisable head, middle and tail so a truncation or a
// garbage tail is obvious. Length is well past every old fixed buffer.
std::wstring LongItem(size_t n) {
    std::wstring s(n, L'x');
    s[0] = L'<';
    s[n / 2] = L'|';
    s[n - 1] = L'>';
    return s;
}
} // namespace

int main() {
    Application app;

    const std::wstring comboText  = LongItem(700);   // old ComboBox buffer: 256
    const std::wstring listText   = LongItem(900);   // old ListBox buffer:  512
    const std::wstring statusText = LongItem(400);   // old Statusbar buffer:256

    auto combo = std::make_unique<ComboBox>();
    combo->items = { comboText };
    combo->selectedIndex = 0;

    auto list = std::make_unique<ListBox>();
    list->items = { listText };

    auto status = std::make_unique<Statusbar_>();
    status->parts.push_back({});          // one full-width part
    status->parts[0].text = statusText;

    Window window;
    window.title = L"probe_textgetter";
    window.size = { 900, 500 };
    auto root = std::make_unique<VStack>();
    root->Add(std::move(combo));
    root->Add(std::move(list));
    root->Add(std::move(status));
    window.content = std::move(root);
    window.show(app);

    ComboBox*   cb = nullptr;
    ListBox*    lb = nullptr;
    Statusbar_* sb = nullptr;
    for (auto& w : app.windows) {
        detail::WalkDeep(w->root, [&](Widget& c) {
            if (!c.kind()) return;
            if (!cb && wcscmp(c.kind(), L"ComboBox")  == 0) cb = static_cast<ComboBox*>(&c);
            if (!lb && wcscmp(c.kind(), L"ListBox")   == 0) lb = static_cast<ListBox*>(&c);
            if (!sb && wcscmp(c.kind(), L"Statusbar") == 0) sb = static_cast<Statusbar_*>(&c);
        });
        break;
    }

    if (!cb || !lb || !sb) { std::printf("widget not found\n"); return 1; }

    std::printf("combo item is %zu wchar, list %zu, statusbar %zu\n",
                comboText.size(), listText.size(), statusText.size());

    std::wstring c = cb->GetItemText(0);
    check(c == comboText, "ComboBox::GetItemText round-trips a 700-char item");

    std::wstring l = lb->GetItemText(0);
    check(l == listText, "ListBox::GetItemText round-trips a 900-char item");

    std::wstring s = sb->GetPartText(0);
    check(s == statusText, "Statusbar::GetPartText round-trips a 400-char item");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all getters safe");
    return failures ? 1 : 0;
}
