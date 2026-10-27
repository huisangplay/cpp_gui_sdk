// Functional probe: nested container bodies must end up at their LAID-OUT
// positions, not at (0,0).
//
// The sync walk is split in two passes: WalkDeepSync (OnSync) and WalkDeep
// (OnAfterSync). WalkDeepSync deliberately stops at a ScrollView because the
// ScrollView syncs its own body inside one atomic deferred-position batch —
// syncing a body from BOTH the walk and the container ran every body widget's
// OnSync twice per frame.
//
// The risk in that split is UNDER-syncing: if a nested container's body were
// reached by neither the walk nor its owner, its widgets would be measured
// and arranged (so they hold correct bounds_) but never moved, leaving their
// HWNDs at the (0,0,0,0) they were created at. That is invisible in a
// sync-COUNT assertion, so this probe checks the actual Win32 rectangles.
//
// Structure under test:
//
//   ScrollView
//     └─ VStack body
//          ├─ Label  "before"
//          └─ GroupBox
//               └─ VStack body
//                    └─ Label "deep"
//
// The GroupBox is nested inside the ScrollView's body — the case where the
// two walks have to hand off to each other.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// Finds a descendant window of `parent` whose text is `want`.
struct FindCtx { const wchar_t* want; HWND out; };
BOOL CALLBACK FindByTextProc(HWND h, LPARAM lp) {
    auto* c = (FindCtx*)lp;
    wchar_t buf[256]{};
    GetWindowTextW(h, buf, 256);
    if (wcscmp(buf, c->want) == 0) { c->out = h; return FALSE; }
    return TRUE;
}
HWND FindByText(HWND parent, const wchar_t* want) {
    FindCtx ctx{ want, nullptr };
    EnumChildWindows(parent, FindByTextProc, (LPARAM)&ctx);
    return ctx.out;
}

RECT ClientRectOf(HWND h) {
    RECT r{};
    GetWindowRect(h, &r);
    return r;
}
} // namespace

int main() {
    Application app;

    auto sv = std::make_unique<ScrollView>();
    auto body = std::make_unique<VStack>();
    body->Add(std::make_unique<Label>(Label::Options{ .text = L"before" }));

    auto gb = std::make_unique<GroupBox>(GroupBox::Options{ .title = L"Group" });
    gb->body = std::make_unique<VStack>();
    gb->body->Add(std::make_unique<Label>(Label::Options{ .text = L"deep" }));
    Label* deep = nullptr;
    {
        // Find the Label we just added so its native rect can be inspected.
        auto& v = static_cast<VStack&>(*gb->body);
        deep = static_cast<Label*>(v.children.back().get());
    }
    body->Add(std::move(gb));
    sv->body = std::move(body);

    Window window;
    window.title = L"probe_nested_geometry";
    window.size = { 600, 500 };
    window.content = std::move(sv);
    window.show(app);

    HWND top = nullptr;
    for (auto& w : app.windows) { top = w->hwnd; break; }
    if (!top) { std::printf("no window\n"); return 1; }

    check(deep != nullptr && deep->hwnd != nullptr, "nested Label got a native window");

    // The Label's Win32 rect must match its laid-out bounds. A widget that
    // was arranged but never synced keeps the 1x1 window CreateWindowDip
    // gave it at (0,0).
    RECT r = ClientRectOf(deep->hwnd);
    const int w = r.right - r.left;
    const int h = r.bottom - r.top;
    std::printf("deep label  win32=%dx%d   bounds_=%gx%g at (%g,%g)\n",
                w, h, deep->bounds_.w, deep->bounds_.h,
                deep->bounds_.x, deep->bounds_.y);

    check(w > 1 && h > 1, "nested Label is not stuck at its creation size");
    check(std::abs(w - detail::DipToPx(deep->bounds_.w)) <= 2,
          "nested Label's window width matches its arranged bounds");

    // Both labels must be on screen and non-overlapping — i.e. the layout
    // actually placed them rather than stacking them all at the origin.
    HWND before = FindByText(top, L"before");
    check(before != nullptr, "sibling Label above the GroupBox exists");
    if (before) {
        RECT rb = ClientRectOf(before);
        RECT rg = ClientRectOf(deep->hwnd);
        std::printf("before label win32=(%ld,%ld)  deep win32=(%ld,%ld)\n",
                    rb.left, rb.top, rg.left, rg.top);
        check(!(rb.left == rg.left && rb.top == rg.top),
              "nested Label is not stacked on its sibling at the origin");
        check(rg.top > rb.top || rg.left > rb.left,
              "nested Label sits after its sibling in the flow");
    }

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
