// Probe: an in-place TreeView rename must be read back COMPLETELY.
//
// TVN_ENDLABELEDIT does not carry the new text in a usable form — the
// control has already committed it to the item — so the SDK reads the
// item's label back out and copies it into the model:
//
//     wchar_t buf[512]{};
//     TVITEMW it{}; it.pszText = buf; it.cchTextMax = 512;
//     if (TreeView_GetItem(hwnd, &it)) SetNodeText(index, buf);
//
// TVM_GETITEM copies at most cchTextMax-1 characters. For a label longer
// than 511 the model therefore ends up holding a TRUNCATED string — a
// different value from the one the user typed, silently, with no error.
// This is the TreeView instance of the rule in DESIGN.md §15: the read
// buffer must be grown until the text fits, never fixed.
//
// TreeView has no "how long is this text" message, so the only signal is
// the read itself: a result that fills the buffer to the last slot may
// have been cut. The probe exercises exactly that boundary — a label far
// longer than 512, and one that lands right at 511 (the old limit, where
// the defect starts).
//
// The second half checks the opposite failure mode: a user who CLEARS a
// label commits an empty string, and that must reach the model like any
// other edit. A read-back helper that reports "empty" and "failed" the
// same way would drop it.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// Overwrite the item's native label, the way the in-place editor would.
void SetNativeLabel(HWND hTv, HTREEITEM item, const std::wstring& text) {
    TVITEMW it{};
    it.hItem = item;
    it.mask  = TVIF_TEXT;
    it.pszText = const_cast<wchar_t*>(text.c_str());
    ::SendMessageW(hTv, TVM_SETITEM, 0, (LPARAM)&it);
}

// Deliver the notification the control would send after the user finishes
// an in-place rename. It goes to the TOP-LEVEL window, which is where the
// Application's wndproc routes WM_NOTIFY by nm->hwndFrom.
void SendEndLabelEdit(HWND top, HWND hTv, HTREEITEM item) {
    NMTREEVIEWW ntv{};
    ntv.hdr.hwndFrom = hTv;
    ntv.hdr.idFrom   = 0;
    ntv.hdr.code     = TVN_ENDLABELEDIT;
    ntv.itemNew.hItem  = item;
    ntv.itemNew.mask   = TVIF_TEXT | TVIF_HANDLE;
    ::SendMessageW(top, WM_NOTIFY, 0, (LPARAM)&ntv);
}
} // namespace

int main() {
    Application app;

    TreeNode r0; r0.text = L"alpha";
    TreeNode r1; r1.text = L"beta";
    auto tv = std::make_unique<TreeView>(TreeView::Options{});
    tv->roots    = { r0, r1 };
    tv->editable = true;
    TreeView* tree = tv.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::move(tv));

    Window window;
    window.title   = L"probe_treeview_long_label";
    window.size    = { 700, 500 };
    window.content = std::move(root);
    window.show(app);

    if (!tree->hwnd) { std::printf("no treeview\n"); return 1; }
    HWND top = GetParent(tree->hwnd);
    if (!top) { std::printf("no top-level window\n"); return 1; }

    HTREEITEM first = tree->GetRoot();
    if (!first) { std::printf("no root item\n"); return 1; }

    // ---- 1. A label far longer than the old 512-wchar buffer ------------
    const std::wstring longName(800, L'L');
    SetNativeLabel(tree->hwnd, first, longName);
    SendEndLabelEdit(top, tree->hwnd, first);

    const std::wstring got1 = tree->GetNodeText(0);
    std::printf("  typed %d chars, model holds %d\n",
                (int)longName.size(), (int)got1.size());
    check(got1.size() == longName.size(),
          "a long rename is read back at FULL length");
    check(got1 == longName, "the long rename is byte-for-byte the typed text");

    // ---- 2. The old buffer's boundary: exactly 511 / 512 / 513 ----------
    for (size_t len : { (size_t)511, (size_t)512, (size_t)513, (size_t)1024 }) {
        const std::wstring name(len, L'z');
        SetNativeLabel(tree->hwnd, first, name);
        SendEndLabelEdit(top, tree->hwnd, first);
        const std::wstring got = tree->GetNodeText(0);
        char what[96];
        std::snprintf(what, sizeof(what),
                      "a %d-char rename round-trips exactly", (int)len);
        check(got == name, what);
    }

    // ---- 3. Clearing the label must reach the model --------------------
    SetNativeLabel(tree->hwnd, first, L"");
    SendEndLabelEdit(top, tree->hwnd, first);
    const std::wstring cleared = tree->GetNodeText(0);
    std::printf("  model after clearing = %d chars\n", (int)cleared.size());
    check(cleared.empty(), "clearing a label empties the model node");

    // ---- 4. The model and the control agree after all of the above -----
    const std::wstring back = tree->GetNodeText(0);
    check(back.empty(), "model still matches the control after the reads");

    // ---- 5. A normal short rename still works --------------------------
    SetNativeLabel(tree->hwnd, first, L"renamed");
    SendEndLabelEdit(top, tree->hwnd, first);
    check(tree->GetNodeText(0) == L"renamed", "a short rename still lands");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
