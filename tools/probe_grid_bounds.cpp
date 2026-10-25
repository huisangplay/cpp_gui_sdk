// Regression probe: a Grid cell index outside the grid must not corrupt
// memory.
//
// Grid::attach() takes the cell indices from the caller, so an index past
// the end of the grid — or a negative one — is a caller error the SDK has
// to survive. Before the fix, Grid::OnMeasure wrote colMin[negative][row]
// for a negative index: an out-of-bounds write on a std::vector.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

int main() {
    Grid grid;
    grid.columns = { GridLength{}, GridLength{} };   // 2 columns
    grid.rows    = { GridLength{} };                  // 1 row

    // A negative row index.
    auto a = std::make_unique<Label>(Label::Options{ .text = L"negative row" });
    Label* pa = a.get();
    grid.Add(std::move(a));
    grid.attach(*pa, 0, -1);

    // A row index past the end.
    auto b = std::make_unique<Label>(Label::Options{ .text = L"row past end" });
    Label* pb = b.get();
    grid.Add(std::move(b));
    grid.attach(*pb, 0, 5);

    // A column index past the end.
    auto c = std::make_unique<Label>(Label::Options{ .text = L"col past end" });
    Label* pc = c.get();
    grid.Add(std::move(c));
    grid.attach(*pc, 9, 0);

    // A wildly out-of-range index.
    auto d = std::make_unique<Label>(Label::Options{ .text = L"wild" });
    Label* pd = d.get();
    grid.Add(std::move(d));
    grid.attach(*pd, -100, -100);

    // Measure and arrange. Before the fix this wrote out of bounds.
    Size sz = grid.OnMeasure({ 400, 300 });
    grid.OnArrange({ 0, 0, 400, 300 });

    std::printf("grid measured %dx%d — no crash\n", (int)sz.w, (int)sz.h);
    return 0;
}
