// Bug probe: the radio group's tab stop must be on the group's START.
//
// A radio group is ONE tab stop: Tab steps past the whole group, and the
// arrow keys move between the radios inside it.
//
// That means exactly ONE radio in a group carries WS_TABSTOP — the
// group's first one. Putting the bit on every radio turns one stop into
// N and breaks the group's keyboard semantics; putting it on none makes
// the group unreachable by keyboard.
//
// The subtle part is WHEN the start is decided. The radios are created
// one after another, and the group's start is "the nearest radio at or
// before this one that carries `groupStart`" — a rule that depends on
// the siblings that exist AT THAT MOMENT.
//
// So the order of creation matters:
//   * the group's FIRST radio is created before its siblings exist, and
//     it must still get the bit;
//   * the SECOND radio of the group must NOT get it, even though it was
//     created after the first one.
//
// This probe builds the groups in both orders and checks the result.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-64s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

bool hasTabStop(HWND h) {
    return h && (::GetWindowLongW(h, GWL_STYLE) & WS_TABSTOP) != 0;
}
} // namespace

int main() {
    // ── an EXPLICIT group: the first radio has groupStart ───────────────
    {
        Application app;
        auto root = std::make_unique<VStack>();
        auto a_h = std::make_unique<Radio>();
        auto b_h = std::make_unique<Radio>();
        auto c_h = std::make_unique<Radio>();
        auto* a = a_h.get();
        auto* b = b_h.get();
        auto* c = c_h.get();
        a_h->groupStart = true;
        root->Add(std::move(a_h));
        root->Add(std::move(b_h));
        root->Add(std::move(c_h));

        Window w;
        w.title = L"explicit group";
        w.size  = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        std::printf("=== an explicit group (the first radio has groupStart) ===\n");
        check(hasTabStop(a->hwnd), "the group's FIRST radio is the tab stop");
        check(!hasTabStop(b->hwnd), "the group's SECOND radio is not");
        check(!hasTabStop(c->hwnd), "the group's THIRD radio is not");
    }

    // ── an IMPLICIT group: no radio has groupStart ───────────────────────
    {
        Application app;
        auto root = std::make_unique<VStack>();
        auto a_h = std::make_unique<Radio>();
        auto b_h = std::make_unique<Radio>();
        auto* a = a_h.get();
        auto* b = b_h.get();
        root->Add(std::move(a_h));
        root->Add(std::move(b_h));

        Window w;
        w.title = L"implicit group";
        w.size  = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        std::printf("\n=== an implicit group (no radio has groupStart) ===\n");
        check(hasTabStop(a->hwnd),
              "the FIRST radio of an implicit group is the tab stop");
        check(!hasTabStop(b->hwnd),
              "the SECOND radio of an implicit group is not");
    }

    // ── TWO groups in one parent ────────────────────────────────────────
    {
        Application app;
        auto root = std::make_unique<VStack>();
        auto a_h = std::make_unique<Radio>();
        auto b_h = std::make_unique<Radio>();
        auto c_h = std::make_unique<Radio>();
        auto d_h = std::make_unique<Radio>();
        auto* a = a_h.get();
        auto* b = b_h.get();
        auto* c = c_h.get();
        auto* d = d_h.get();
        a_h->groupStart = true;   // group 1 starts here
        c_h->groupStart = true;   // group 2 starts here
        root->Add(std::move(a_h));
        root->Add(std::move(b_h));
        root->Add(std::move(c_h));
        root->Add(std::move(d_h));

        Window w;
        w.title = L"two groups";
        w.size  = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        std::printf("\n=== two groups in one parent ===\n");
        check(hasTabStop(a->hwnd), "the FIRST group's start is a tab stop");
        check(!hasTabStop(b->hwnd), "the FIRST group's second radio is not");
        check(hasTabStop(c->hwnd), "the SECOND group's start is a tab stop");
        check(!hasTabStop(d->hwnd), "the SECOND group's second radio is not");
    }

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
