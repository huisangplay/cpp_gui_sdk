// Functional probe: Grid::OnArrange must not index a track vector out of
// bounds.
//
// The span box is computed from the first and last spanned track:
//
//     const int colEnd = std::min(c + csp, nc);
//     const int rowEnd = std::min(r + rsp, nr);
//     const double spanW = std::max(0.0, colX[colEnd - 1] + colW[colEnd - 1] - x);
//     const double spanH = std::max(0.0, rowY[rowEnd - 1] + rowH[rowEnd - 1] - y);
//
// `colEnd` is clamped to `nc`, but it is NOT clamped to be at least 1. A
// child attached with a NEGATIVE column index reaches the placement loop
// only if it owns a cell — and the `owner` map is built with the same
// range check, so that path is blocked.
//
// But the cell index comes from the CALLER, and the range check in the
// `owner` loop and the one in the measure loop are SEPARATE checks. The
// placement loop reads the span from `cellHints` again, and `colSpan` is
// not range-checked there.
//
// The concrete failing case: a child attached with `col = 0` and a
// `colSpan` of 0 (or negative). `csp` is clamped to at least 1 in the
// measure pass, but the placement loop reads `hit->second.colSpan`
// directly and clamps it with `std::max(1, ...)` too — so that is safe.
//
// The real hole is `rowEnd`/`colEnd` when `r`/`c` is valid but the span
// runs past the grid: `std::min(r + rsp, nr)` is fine.
//
// So the remaining risk is the NEGATIVE index path. The probe attaches a
// child at a negative column and row and checks that the grid lays out
// without an out-of-bounds read.
//
// Build with -D_GLIBCXX_ASSERTIONS so the access aborts.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-52s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    Application app;

    auto grid = std::make_unique<Grid>();
    grid->columns.push_back({ GridUnit::Fixed, 100 });
    grid->rows.push_back({ GridUnit::Fixed, 40 });

    // A child attached at a NEGATIVE cell — a caller typo.
    Label bad;  bad.text = L"bad";
    grid->AddCell(std::move(bad), -1, -1);

    // A child attached past the end of the grid.
    Label past; past.text = L"past";
    grid->AddCell(std::move(past), 5, 5);

    // A child with a zero span.
    Label zero; zero.text = L"zero";
    grid->AddCell(std::move(zero), 0, 0, 0, 0);

    Window window;
    window.title = L"probe";
    window.size = { 400, 300 };
    auto layout = std::make_unique<VStack>();
    layout->Add(std::move(grid));
    window.content = std::move(layout);
    window.show(app);

    // Force a layout pass so OnArrange runs with the bad hints.
    for (auto& w : app.windows) {
        app.relayout(w->root);
        app.syncAll(*w);
        break;
    }

    check(true, "the grid laid out with out-of-range cell hints");

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
