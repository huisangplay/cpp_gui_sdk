// Edge cases for the collection-field sync.
//
// The in-place diff compares the native control against the model and
// rebuilds the part that differs. That is only safe if EVERY way the
// native control can legitimately diverge from the model is handled.
//
// These are the three that can:
//   1. a ListView row that SHRINKS — the native row keeps stale cells;
//   2. ComboBox::Dir / ListBox::Dir — they fill the native control from
//      the disk without touching the model;
//   3. ListView::SortItems — it reorders the native rows only, on purpose.
//
// For each, the question is the same: does a later sync pass throw the
// native state away?
#include "../gui.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>

using namespace gui;

static int g_fail = 0;
static void check(bool ok, const char* name) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", name);
    if (!ok) ++g_fail;
}

// Read one cell of a list view row back from the native control.
static std::wstring readCell(ListView_* lv, int row, int col) {
    wchar_t buf[256]{};
    LVITEMW it{};
    it.iSubItem = col;
    it.cchTextMax = 256;
    it.pszText = buf;
    ::SendMessageW(lv->hwnd, LVM_GETITEMTEXTW, row, (LPARAM)&it);
    return buf;
}

// ── 1. a row that narrows ──────────────────────────────────────────────────
static void narrowedRow() {
    std::printf("ListView: a row that shrinks drops its stale cells\n");
    Application app;

    auto lv = std::make_unique<ListView_>();
    lv->columns.push_back(ListViewColumn{ L"A", 80 });
    lv->columns.push_back(ListViewColumn{ L"B", 80 });
    lv->columns.push_back(ListViewColumn{ L"C", 80 });
    auto root = std::make_unique<VStack>();
    root->Add(std::move(lv));
    Window w; w.title = L"lv-narrow"; w.size = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());
    if (!v) { check(false, "listview found"); return; }

    // Three cells.
    v->items = { ListViewRow{{ L"x", L"y", L"z" }} };
    app.syncAll(*app.windows.back());
    check(readCell(v, 0, 2) == L"z", "the third cell is there");

    // The row narrows to two cells.
    v->items = { ListViewRow{{ L"x", L"y" }} };
    app.syncAll(*app.windows.back());

    std::wprintf(L"    (row 0 now has %d cells in the model)\n",
                 (int)v->items[0].cells.size());
    check(readCell(v, 0, 2).empty(),
          "the stale third cell is gone from the control");
}

// ── 2. Dir() fills the native control from the disk ───────────────────────
static void dirFillsNative() {
    std::printf("\nComboBox: a Dir() listing survives a sync pass\n");
    Application app;

    auto c = std::make_unique<ComboBox_>();
    auto root = std::make_unique<VStack>();
    root->Add(std::move(c));
    Window w; w.title = L"combo-dir"; w.size = { 300, 200 };
    w.content = std::move(root);
    w.show(app);

    auto* cb = dynamic_cast<ComboBox_*>(app.windows.back()->root->children[0].get());
    if (!cb) { check(false, "combobox found"); return; }

    // A directory with three files in it.
    const auto dir = std::filesystem::temp_directory_path() / L"gui_sdk_probe_dir";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    for (const wchar_t* n : { L"a.txt", L"b.txt", L"c.txt" }) {
        std::ofstream f(dir / n);
        f << "x";
    }

    cb->Dir(0, dir.wstring() + L"\\*");
    const int afterDir = cb->GetItemCount();
    std::printf("    (CB_GETCOUNT right after Dir -> %d)\n", afterDir);
    check(afterDir == 3, "Dir() filled the native control");

    app.syncAll(*app.windows.back());
    const int afterSync = cb->GetItemCount();
    std::printf("    (CB_GETCOUNT after a sync -> %d)\n", afterSync);
    check(afterSync == afterDir, "a sync pass does not wipe the listing");
}

// ── 3. SortItems reorders the native rows only ────────────────────────────
static int byDescendingData(LPARAM a, LPARAM b, LPARAM) {
    return (int)(b - a);
}

static void nativeSort() {
    std::printf("\nListView: a native sort survives a sync pass\n");
    Application app;

    auto lv = std::make_unique<ListView_>();
    lv->columns.push_back(ListViewColumn{ L"Name", 150 });
    auto root = std::make_unique<VStack>();
    root->Add(std::move(lv));
    Window w; w.title = L"lv-sort"; w.size = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());
    if (!v) { check(false, "listview found"); return; }

    v->items = { ListViewRow{{ L"b" }}, ListViewRow{{ L"a" }} };
    app.syncAll(*app.windows.back());
    check(readCell(v, 0, 0) == L"b", "the first row is 'b' to begin with");

    // Sort the NATIVE rows only, descending by the item data. The model is
    // deliberately left alone — that is what SortItems documents.
    v->SetItemData(0, 0);
    v->SetItemData(1, 1);
    v->SortItems(byDescendingData);
    check(readCell(v, 0, 0) == L"a", "the native sort took effect");

    app.syncAll(*app.windows.back());
    std::wprintf(L"    (row 0 after a sync: %ls)\n", readCell(v, 0, 0).c_str());
    check(readCell(v, 0, 0) == L"a", "a sync pass does not undo the sort");
}

int main() {
    narrowedRow();
    dirFillsNative();
    nativeSort();

    if (g_fail == 0) std::printf("\nall checks passed\n");
    else std::printf("\n%d checks FAILED\n", g_fail);
    return g_fail ? 1 : 0;
}
