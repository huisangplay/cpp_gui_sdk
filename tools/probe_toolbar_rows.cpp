// Probe: Toolbar_::SetRows / GetRows.
//
// TB_SETROWS is documented as:
//
//     wParam = MAKELPARAM(rowCount, fResize)
//     lParam = pointer to a RECT that specifies the new BOUNDING RECTANGLE
//              of the toolbar
//
// The SDK passes `(LPARAM)&rows`, where `rows` is a single local int. The
// control therefore reads a 16-byte RECT out of a 4-byte object — the other
// three fields are whatever happens to sit next to it on the stack. That is a
// stack overread (UB) and it feeds the control a garbage rectangle.
//
// What the API can be checked on:
//   * the row count the control reports back;
//   * whether the call is stable (repeatable) — a garbage rect shows up as a
//     different answer from one call to the next.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
}

int main() {
    Application app;

    auto bar = std::make_unique<Toolbar>();
    for (int i = 0; i < 6; ++i)
        bar->buttons.push_back(ToolbarButton{ StockIcon::None, L"B", {} });
    Toolbar* tb = bar.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::make_unique<Label>(Label::Options{ .text = L"body" }));

    Window window;
    window.title = L"probe_toolbar_rows";
    window.size = { 900, 500 };
    window.content = std::move(root);
    window.overlays.push_back(std::move(bar));
    window.show(app);

    if (!tb->hwnd) { std::printf("no toolbar\n"); return 1; }

    std::printf("  initial rows = %d\n", tb->GetRows());
    check(tb->GetRows() == 1, "a flat toolbar starts on one row");

    tb->SetRows(2);
    const int r2 = tb->GetRows();
    std::printf("  after SetRows(2): rows = %d\n", r2);
    check(r2 == 2, "SetRows(2) puts the toolbar on two rows");

    tb->SetRows(3);
    std::printf("  after SetRows(3): rows = %d\n", tb->GetRows());
    check(tb->GetRows() == 3, "SetRows(3) puts the toolbar on three rows");

    tb->SetRows(1);
    std::printf("  after SetRows(1): rows = %d\n", tb->GetRows());
    check(tb->GetRows() == 1, "SetRows(1) returns to a single row");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
