// Two model fields that the sync pass never pushes into the native
// control.
//
// The field scanner (probe_field_scanner.cpp) sweeps the WIDGETS, but
// it does not cover the two container-shaped model fields:
//
//   * TreeView_::roots      — the tree's nodes
//   * ListView_::columns    — the list view's columns
//
// Both are public vectors, both are set through Options, and both are
// documented as part of the model (DESIGN.md §3.6: the model and the
// native control must agree in BOTH directions).
//
// The pattern is already established for the sibling fields: ComboBox_
// and ListBox_ keep an `itemsPushed_` snapshot and diff the model
// against it in OnSync. Neither of these two has anything like that.
//
// The check is deliberately concrete: assign the field, sync, and ask
// the NATIVE control what it has.
//
//   * a tree's node count is TVM_GETCOUNT;
//   * a list view's column count is LVM_GETCOLUMNCOUNT.

#include "../gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

// LVM_GETCOLUMNCOUNT is LVM_FIRST + 118. Older MinGW commctrl.h headers
// do not define it, so it is spelled out here.
#ifndef LVM_GETCOLUMNCOUNT
#define LVM_GETCOLUMNCOUNT (LVM_FIRST + 118)
#endif

// The column count of a native list view.
//
// There is NO LVM_GETCOLUMNCOUNT message — sending one crashes the
// control. The column count lives in the list view's HEADER control,
// which is a real child window; HDM_GETITEMCOUNT on it is the answer.
static int NativeColumnCount(HWND lv) {
    HWND hdr = (HWND)::SendMessageW(lv, LVM_GETHEADER, 0, 0);
    if (!hdr) return -1;
    return (int)::SendMessageW(hdr, HDM_GETITEMCOUNT, 0, 0);
}

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

int main() {
    Application app;

    // ── TreeView_::roots ───────────────────────────────────────────────
    {
        std::printf("TreeView_::roots\n");
        auto tv = std::make_unique<TreeView_>();
        {
            TreeNode root;
            root.text = L"first";
            tv->roots.push_back(root);
        }
        auto root = std::make_unique<VStack>();
        root->Add(std::move(tv));
        Window w; w.title = L"tv"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<TreeView_*>(app.windows.back()->root->children[0].get());

        const int before = (int)::SendMessageW(v->hwnd, TVM_GETCOUNT, 0, 0);
        check(before == 1, "the tree starts with the one node from the model");

        // Assign a NEW set of roots — three nodes instead of one.
        {
            std::vector<TreeNode> fresh;
            for (int i = 0; i < 3; ++i) {
                TreeNode n;
                n.text = L"node" + std::to_wstring(i);
                fresh.push_back(n);
            }
            v->roots = fresh;
        }
        app.syncAll(*app.windows.back());

        const int after = (int)::SendMessageW(v->hwnd, TVM_GETCOUNT, 0, 0);
        std::printf("      native node count: %d -> %d\n", before, after);
        check(after == 3,
              "assigning `roots` reaches the native tree (TVM_GETCOUNT == 3)");

        // The TEXT has to come across too — a count alone would pass
        // even if every node were blank.
        HTREEITEM first = (HTREEITEM)::SendMessageW(v->hwnd, TVM_GETNEXTITEM,
            TVGN_ROOT, 0);
        wchar_t buf[128]{};
        if (first) {
            TVITEMW it{};
            it.mask = TVIF_TEXT;
            it.hItem = first;
            it.pszText = buf;
            it.cchTextMax = 128;
            ::SendMessageW(v->hwnd, TVM_GETITEMW, 0, (LPARAM)&it);
        }
        check(wcscmp(buf, L"node0") == 0,
              "the first native node carries the model's text");
        if (buf[0]) std::printf("      (first node text = %ls)\n", buf);
    }

    // ── ListView_::columns ─────────────────────────────────────────────
    {
        std::printf("ListView_::columns\n");
        auto lv = std::make_unique<ListView_>();
        {
            ListViewColumn c;
            c.text = L"Name";
            c.width = 100;
            lv->columns.push_back(c);
        }
        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());

        const int before = NativeColumnCount(v->hwnd);
        check(before == 1, "the list view starts with the one column from the model");

        // Assign a NEW set of columns — three instead of one.
        {
            std::vector<ListViewColumn> fresh;
            for (int i = 0; i < 3; ++i) {
                ListViewColumn c;
                c.text = L"Col" + std::to_wstring(i);
                c.width = 80;
                fresh.push_back(c);
            }
            v->columns = fresh;
        }
        app.syncAll(*app.windows.back());

        const int after = NativeColumnCount(v->hwnd);
        std::printf("      native column count: %d -> %d\n", before, after);
        check(after == 3,
              "assigning `columns` reaches the native list view "
              "(the header reports 3 columns)");

        // And the header TEXT has to come across.
        wchar_t buf[128]{};
        LVCOLUMNW lc{};
        lc.mask = LVCF_TEXT;
        lc.pszText = buf;
        lc.cchTextMax = 128;
        ::SendMessageW(v->hwnd, LVM_GETCOLUMNW, 0, (LPARAM)&lc);
        check(wcscmp(buf, L"Col0") == 0,
              "the first native column carries the model's text");
        if (buf[0]) std::printf("      (first column text = %ls)\n", buf);
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
