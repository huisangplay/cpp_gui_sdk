// Regression probe: a Grid child must never be silently DROPPED.
//
// The bug: Grid::OnArrange built its owner map from the caller's
// REQUESTED cell only. A widget that spanned (0,0)-(1,0) and a second
// widget that also claimed (1,0) left the second one with no cell at
// all. It was never arranged, so it kept its default 2x2 rect and stayed
// invisible while the spanning widget grew over it.
//
// The measure pass and the arrange pass also disagreed: the measure pass
// sized the row for the REQUESTED cell while the arrange pass put the
// widget in a different one — so the widget landed in a row that had been
// given no height at all and came out 0 pixels tall.
//
// The fix resolves the cells ONCE (detail::ResolveGridCells) and uses the
// same answer in both passes. A conflicting widget is moved to the first
// free cell instead of being dropped.
//
// Checks:
//   1. A widget that overlaps a span is still laid out with a real size.
//   2. Two widgets in the same cell are both laid out (one moves).
//   3. The measure and arrange passes agree on the placement.
//   4. A grid whose cells are all taken does not crash.

#include "gui.hpp"

#include <cstdio>
#include <memory>

using namespace gui;

static int failures = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok) ++failures;
}

// Finds the child HWND whose caption matches, and returns its size.
static bool childSize(HWND top, const wchar_t* caption, long* outW, long* outH) {
    struct Ctx { const wchar_t* cap; long w; long h; bool found; } ctx{ caption, 0, 0, false };
    EnumChildWindows(top, [](HWND child, LPARAM lp) -> BOOL {
        Ctx* c = (Ctx*)lp;
        wchar_t t[256]{};
        GetWindowTextW(child, t, 256);
        if (wcscmp(t, c->cap) == 0) {
            RECT r{};
            GetWindowRect(child, &r);
            c->w = r.right - r.left;
            c->h = r.bottom - r.top;
            c->found = true;
        }
        return TRUE;
    }, (LPARAM)&ctx);
    if (ctx.found) { *outW = ctx.w; *outH = ctx.h; }
    return ctx.found;
}

int main() {
    {
        std::printf("=== grid span overlap ===\n");
        Application app;

        auto grid = std::make_unique<Grid>();
        auto a = std::make_unique<Button>(Button::Options{ .text = L"A span2 at 0,0" });
        auto b = std::make_unique<Button>(Button::Options{ .text = L"B at 1,0" });
        grid->columns.push_back({});
        grid->columns.push_back({});
        grid->rows.push_back({});
        grid->rows.push_back({});
        grid->attach(*a, 0, 0, 2, 1);   // A covers columns 0 AND 1
        grid->attach(*b, 1, 0, 1, 1);   // B claims a cell A already covers
        grid->Add(std::move(a));
        grid->Add(std::move(b));

        auto root = std::make_unique<VStack>();
        root->Add(std::move(grid));
        Window w;
        w.title = L"grid overlap";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        long aw = 0, ah = 0, bw = 0, bh = 0;
        const bool aFound = childSize(w.hwnd(), L"A span2 at 0,0", &aw, &ah);
        const bool bFound = childSize(w.hwnd(), L"B at 1,0", &bw, &bh);

        check(aFound, "the spanning widget has a native window");
        check(bFound, "the overlapping widget has a native window");
        // The bug left B at its default 2x2 rect.
        check(bw > 20 && bh > 20,
              "the overlapping widget is laid out with a real size (not the 2x2 default)");
        if (bFound)
            std::printf("       A = %ldx%ld, B = %ldx%ld\n", aw, ah, bw, bh);
    }

    {
        std::printf("=== grid duplicate cell ===\n");
        Application app;

        auto grid = std::make_unique<Grid>();
        auto a = std::make_unique<Button>(Button::Options{ .text = L"A first" });
        auto b = std::make_unique<Button>(Button::Options{ .text = L"B second" });
        grid->columns.push_back({});
        grid->rows.push_back({});
        grid->attach(*a, 0, 0, 1, 1);
        grid->attach(*b, 0, 0, 1, 1);   // same cell
        grid->Add(std::move(a));
        grid->Add(std::move(b));

        auto root = std::make_unique<VStack>();
        root->Add(std::move(grid));
        Window w;
        w.title = L"grid duplicate";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        long aw = 0, ah = 0, bw = 0, bh = 0;
        const bool aFound = childSize(w.hwnd(), L"A first", &aw, &ah);
        const bool bFound = childSize(w.hwnd(), L"B second", &bw, &bh);
        check(aFound, "the first claimant is laid out");
        check(bFound, "the second claimant is laid out");
        check(bw > 20 && bh > 20,
              "the second claimant is not dropped (it moves to a free cell)");
        if (bFound)
            std::printf("       A = %ldx%ld, B = %ldx%ld\n", aw, ah, bw, bh);
    }

    {
        std::printf("=== grid full ===\n");
        Application app;

        auto grid = std::make_unique<Grid>();
        auto a = std::make_unique<Button>(Button::Options{ .text = L"A fills" });
        grid->columns.push_back({});
        grid->rows.push_back({});
        grid->attach(*a, 0, 0, 1, 1);
        grid->Add(std::move(a));
        // A second widget with no free cell anywhere: the grid is 1x1.
        auto b = std::make_unique<Button>(Button::Options{ .text = L"B nowhere" });
        grid->attach(*b, 0, 0, 1, 1);
        grid->Add(std::move(b));

        auto root = std::make_unique<VStack>();
        root->Add(std::move(grid));
        Window w;
        w.title = L"grid full";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        // The point is that this does not crash or corrupt the layout.
        long aw = 0, ah = 0;
        check(childSize(w.hwnd(), L"A fills", &aw, &ah), "the first widget survives");
        check(aw > 20, "the first widget has a real width");
    }

    std::printf("\n%s\n", failures == 0 ? "all checks passed" : "SOME CHECKS FAILED");
    return failures == 0 ? 0 : 1;
}
