// The ListView row diff — does it splice the RIGHT rows?
//
// The sync pass pushes the model's `items` into the native list view by
// finding the longest common PREFIX and SUFFIX and replacing only the
// middle. That is correct only if the head and the tail are compared
// against the SAME indices on both sides.
//
// The suspicion: the tail scan walks the model BACKWARDS from
// items.size()-1 and the native list BACKWARDS from nativeCount-1, but it
// compares the model's cell text against the native cell text at the SAME
// model index — so once the head is non-zero, the two indices are off by
// the head's length and the diff compares unrelated rows.
//
// The test: a list whose first row changed AND whose last row changed
// must end up with the right text in every row. A list whose first row
// changed but whose last row did NOT must keep the last row's text.

#include "../gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

// Read a cell back from the native list view.
//
// LVM_GETITEMTEXTW is the documented way to read a SUB-item — LVM_GETITEMW
// does not fill iSubItem reliably.
static std::wstring ReadCell(HWND lv, int row, int col) {
    wchar_t buf[256] = {};
    LVITEMW li{};
    li.mask = LVIF_TEXT;
    li.iSubItem = col;
    li.pszText = buf;
    li.cchTextMax = 255;
    const LRESULT copied =
        ::SendMessageW(lv, LVM_GETITEMTEXTW, (WPARAM)row, (LPARAM)&li);
    if (copied < 0) return L"<read failed>";
    return buf;
}

int main() {
    Application app;

    // ── Case 1: the FIRST row changed, the last did not ────────────────
    {
        std::printf("Case 1: first row changed, last row unchanged\n");
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"C", 120 });
        lv->items.push_back(ListViewRow{ { L"A" } });
        lv->items.push_back(ListViewRow{ { L"B" } });
        lv->items.push_back(ListViewRow{ { L"C" } });

        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv1"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());

        // Change the FIRST row only.
        v->items[0].cells[0] = L"AAA";
        app.syncAll(*app.windows.back());

        check(ReadCell(v->hwnd, 0, 0) == L"AAA", "row 0 shows the new text");
        check(ReadCell(v->hwnd, 1, 0) == L"B",   "row 1 kept its text");
        check(ReadCell(v->hwnd, 2, 0) == L"C",   "row 2 kept its text");
    }

    // ── Case 2: the LAST row changed, the first did not ─────────────────
    {
        std::printf("Case 2: last row changed, first row unchanged\n");
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"C", 120 });
        lv->items.push_back(ListViewRow{ { L"A" } });
        lv->items.push_back(ListViewRow{ { L"B" } });
        lv->items.push_back(ListViewRow{ { L"C" } });

        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv2"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());

        v->items[2].cells[0] = L"CCC";
        app.syncAll(*app.windows.back());

        check(ReadCell(v->hwnd, 0, 0) == L"A",   "row 0 kept its text");
        check(ReadCell(v->hwnd, 1, 0) == L"B",   "row 1 kept its text");
        check(ReadCell(v->hwnd, 2, 0) == L"CCC", "row 2 shows the new text");
    }

    // ── Case 3: the MIDDLE row changed ──────────────────────────────────
    {
        std::printf("Case 3: middle row changed\n");
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"C", 120 });
        lv->items.push_back(ListViewRow{ { L"A" } });
        lv->items.push_back(ListViewRow{ { L"B" } });
        lv->items.push_back(ListViewRow{ { L"C" } });

        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv3"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());

        v->items[1].cells[0] = L"BBB";
        app.syncAll(*app.windows.back());

        check(ReadCell(v->hwnd, 0, 0) == L"A",   "row 0 kept its text");
        check(ReadCell(v->hwnd, 1, 0) == L"BBB", "row 1 shows the new text");
        check(ReadCell(v->hwnd, 2, 0) == L"C",   "row 2 kept its text");
    }

    // ── Case 4: a row is INSERTED in the middle ─────────────────────────
    {
        std::printf("Case 4: a row inserted in the middle\n");
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"C", 120 });
        lv->items.push_back(ListViewRow{ { L"A" } });
        lv->items.push_back(ListViewRow{ { L"C" } });

        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv4"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());

        v->items.insert(v->items.begin() + 1, ListViewRow{ { L"B" } });
        app.syncAll(*app.windows.back());

        check(ReadCell(v->hwnd, 0, 0) == L"A", "row 0 kept its text");
        check(ReadCell(v->hwnd, 1, 0) == L"B", "row 1 is the inserted row");
        check(ReadCell(v->hwnd, 2, 0) == L"C", "row 2 kept its text");
    }

    // ── Case 5: a row is REMOVED from the middle ────────────────────────
    {
        std::printf("Case 5: a row removed from the middle\n");
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"C", 120 });
        lv->items.push_back(ListViewRow{ { L"A" } });
        lv->items.push_back(ListViewRow{ { L"B" } });
        lv->items.push_back(ListViewRow{ { L"C" } });

        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv5"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());

        v->items.erase(v->items.begin() + 1);
        app.syncAll(*app.windows.back());

        check(ReadCell(v->hwnd, 0, 0) == L"A", "row 0 kept its text");
        check(ReadCell(v->hwnd, 1, 0) == L"C", "row 1 is the row that moved up");
    }

    // ── Case 6: the FIRST row changes AND the LAST row changes ──────────
    {
        std::printf("Case 6: first and last rows both changed\n");
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"C", 120 });
        lv->items.push_back(ListViewRow{ { L"A" } });
        lv->items.push_back(ListViewRow{ { L"B" } });
        lv->items.push_back(ListViewRow{ { L"C" } });

        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv6"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());

        v->items[0].cells[0] = L"AAA";
        v->items[2].cells[0] = L"CCC";
        app.syncAll(*app.windows.back());

        check(ReadCell(v->hwnd, 0, 0) == L"AAA", "row 0 shows the new text");
        check(ReadCell(v->hwnd, 1, 0) == L"B",   "row 1 kept its text");
        check(ReadCell(v->hwnd, 2, 0) == L"CCC", "row 2 shows the new text");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
