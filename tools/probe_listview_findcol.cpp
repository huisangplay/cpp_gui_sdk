// Probe: ListView_::FindRowInColumn must find a row whose cell text is
// LONGER than the buffer the SDK reads it into.
//
// FindRowInColumn walks the rows and reads each subitem's text with
// LVM_GETITEMTEXTW into a FIXED 512-wchar buffer. A cell whose text is
// longer than 512 characters is truncated, so a search for a string that
// only appears past the cut is reported as "not found" — while the same
// string IS in the model and IS visible in the control.
//
// The defect is invisible for ordinary cell text (a few dozen characters),
// which is why it survives testing.
//
// The probe stores a long cell and searches for a substring that lies
// BEYOND the 512-character cut, then checks that the row is found.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    Application app;

    // A cell whose text is longer than the SDK's 512-wchar read buffer.
    const std::wstring filler(600, L'x');
    const std::wstring needle = L"NEEDLE";
    const std::wstring longCell = filler + needle + L"-tail";

    auto lv = std::make_unique<ListView>();
    lv->columns.push_back({ L"Name", 120 });
    lv->columns.push_back({ L"Notes", 200 });
    {
        ListViewRow r;
        r.cells.push_back(L"row zero");
        r.cells.push_back(L"short note");
        lv->items.push_back(r);
    }
    {
        ListViewRow r;
        r.cells.push_back(L"row one");
        r.cells.push_back(longCell);
        lv->items.push_back(r);
    }
    ListView* list = lv.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::move(lv));

    Window window;
    window.title = L"probe_listview_findcol";
    window.size = { 900, 400 };
    window.content = std::move(root);
    window.show(app);

    if (!list->hwnd) { std::printf("no listview\n"); return 1; }
    check(list->GetItemCount() == 2, "two rows were created");

    // A search that fits in the buffer must work (the baseline).
    const int shortHit = list->FindRowInColumn(1, L"short note");
    std::printf("  FindRowInColumn(1, \"short note\") = %d\n", shortHit);
    check(shortHit == 0, "a short cell is found");

    // The needle sits at offset 600 — past the 512-character cut.
    const int longHit = list->FindRowInColumn(1, needle);
    std::printf("  FindRowInColumn(1, \"%ls\") = %d  (cell length %d)\n",
                needle.c_str(), longHit, (int)longCell.size());
    check(longHit == 1, "a needle beyond the 512-char cut is still found");

    // The whole cell must be findable too.
    const int wholeHit = list->FindRowInColumn(1, longCell);
    std::printf("  FindRowInColumn(1, <whole cell>) = %d\n", wholeHit);
    check(wholeHit == 1, "the whole long cell is findable");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
