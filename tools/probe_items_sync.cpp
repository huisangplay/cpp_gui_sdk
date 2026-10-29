// The item-list fields — ComboBox.items, ListBox.items, ListView.items —
// assigned directly after the widget exists.
//
// For a "value" field the rule is clear (DESIGN.md §12: the model says it,
// the control shows it). For a COLLECTION field the question is whether the
// SDK treats direct assignment as a model change at all, or whether the
// AddItem/RemoveItem API is the only path.
//
// The answer has to be "both": the model is the source of truth, so a
// direct assignment reaches the control — and it does so WITHOUT throwing
// away the rest of the model's state (the selection).
//
// These three widgets share one shape: the native control is diffed against
// the model in place, the common head/tail is left alone, and only the
// changed middle is deleted and re-inserted. A full rebuild per sync would
// drop the selection the model holds.
#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static void check(bool ok, const char* name) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", name);
    if (!ok) ++g_fail;
}

// ── ComboBox ───────────────────────────────────────────────────────────────
static void comboBox() {
    std::printf("ComboBox: items assigned directly after creation\n");
    Application app;

    auto c = std::make_unique<ComboBox_>();
    auto root = std::make_unique<VStack>();
    root->Add(std::move(c));
    Window w; w.title = L"combo-items"; w.size = { 300, 200 };
    w.content = std::move(root);
    w.show(app);

    auto* cb = dynamic_cast<ComboBox_*>(app.windows.back()->root->children[0].get());
    if (!cb) { check(false, "combobox found"); return; }

    cb->items = { L"alpha", L"beta", L"gamma" };
    app.syncAll(*app.windows.back());

    LRESULT n = ::SendMessageW(cb->hwnd, CB_GETCOUNT, 0, 0);
    std::printf("    (CB_GETCOUNT -> %d)\n", (int)n);
    check(n == 3, "3 items reach the control");
    check(cb->GetItemText(1) == L"beta", "the middle item is the right one");

    // An in-place edit — one string replaced, the rest untouched.
    cb->items[1] = L"BETA";
    app.syncAll(*app.windows.back());
    check(cb->GetItemText(1) == L"BETA", "an edited item reaches the control");
    check(cb->GetItemText(0) == L"alpha", "the item before it is untouched");
    check(cb->GetItemText(2) == L"gamma", "the item after it is untouched");
    check((int)::SendMessageW(cb->hwnd, CB_GETCOUNT, 0, 0) == 3,
          "an in-place edit does not change the item count");

    // A shorter list — the tail is removed.
    cb->items = { L"alpha", L"BETA" };
    app.syncAll(*app.windows.back());
    check((int)::SendMessageW(cb->hwnd, CB_GETCOUNT, 0, 0) == 2,
          "a shorter list reaches the control");
    check(cb->GetItemText(1) == L"BETA", "the surviving item is the right one");

    // A sync pass is idempotent — no duplication, no drift.
    for (int i = 0; i < 5; ++i) app.syncAll(*app.windows.back());
    check((int)::SendMessageW(cb->hwnd, CB_GETCOUNT, 0, 0) == 2,
          "repeated syncs do not duplicate items");
    check(cb->GetItemText(1) == L"BETA", "repeated syncs do not corrupt items");
}

// ── ListBox ────────────────────────────────────────────────────────────────
static void listBox() {
    std::printf("\nListBox: items assigned directly after creation\n");
    Application app;

    auto c = std::make_unique<ListBox_>();
    auto root = std::make_unique<VStack>();
    root->Add(std::move(c));
    Window w; w.title = L"list-items"; w.size = { 300, 200 };
    w.content = std::move(root);
    w.show(app);

    auto* lb = dynamic_cast<ListBox_*>(app.windows.back()->root->children[0].get());
    if (!lb) { check(false, "listbox found"); return; }

    lb->items = { L"one", L"two" };
    app.syncAll(*app.windows.back());

    LRESULT n = ::SendMessageW(lb->hwnd, LB_GETCOUNT, 0, 0);
    std::printf("    (LB_GETCOUNT -> %d)\n", (int)n);
    check(n == 2, "2 items reach the control");
    check(lb->GetItemText(1) == L"two", "the second item is the right one");

    lb->items[0] = L"ONE";
    app.syncAll(*app.windows.back());
    check(lb->GetItemText(0) == L"ONE", "an edited item reaches the control");
    check(lb->GetItemText(1) == L"two", "the other item is untouched");

    lb->items = { L"ONE" };
    app.syncAll(*app.windows.back());
    check((int)::SendMessageW(lb->hwnd, LB_GETCOUNT, 0, 0) == 1,
          "a shorter list reaches the control");

    for (int i = 0; i < 5; ++i) app.syncAll(*app.windows.back());
    check((int)::SendMessageW(lb->hwnd, LB_GETCOUNT, 0, 0) == 1,
          "repeated syncs do not duplicate items");
}

// ── ListView ───────────────────────────────────────────────────────────────
static void listView() {
    std::printf("\nListView: items assigned directly after creation\n");
    Application app;

    auto lv = std::make_unique<ListView_>();
    lv->columns.push_back(ListViewColumn{ L"Name", 150 });
    auto root = std::make_unique<VStack>();
    root->Add(std::move(lv));
    Window w; w.title = L"lv-items"; w.size = { 400, 300 };
    w.content = std::move(root);
    w.show(app);

    auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());
    if (!v) { check(false, "listview found"); return; }

    v->items = { ListViewRow{{ L"a" }}, ListViewRow{{ L"b" }} };
    app.syncAll(*app.windows.back());

    LRESULT n = ::SendMessageW(v->hwnd, LVM_GETITEMCOUNT, 0, 0);
    std::printf("    (LVM_GETITEMCOUNT -> %d)\n", (int)n);
    check(n == 2, "2 rows reach the control");

    // The cell text comes back through LVM_GETITEMTEXT — the same read path
    // the SDK's own FindRowInColumn uses.
    wchar_t buf[64]{};
    LVITEMW it{};
    it.iSubItem = 0;
    it.cchTextMax = 64;
    it.pszText = buf;
    ::SendMessageW(v->hwnd, LVM_GETITEMTEXTW, 1, (LPARAM)&it);
    check(std::wstring(buf) == L"b", "the second row has the right text");

    // An in-place edit — one cell replaced.
    v->items[1].cells[0] = L"B";
    app.syncAll(*app.windows.back());
    buf[0] = L'\0';
    ::SendMessageW(v->hwnd, LVM_GETITEMTEXTW, 1, (LPARAM)&it);
    check(std::wstring(buf) == L"B", "an edited cell reaches the control");
    buf[0] = L'\0';
    ::SendMessageW(v->hwnd, LVM_GETITEMTEXTW, 0, (LPARAM)&it);
    check(std::wstring(buf) == L"a", "the other row is untouched");

    // A shorter list — the tail row is removed.
    v->items = { ListViewRow{{ L"a" }} };
    app.syncAll(*app.windows.back());
    check((int)::SendMessageW(v->hwnd, LVM_GETITEMCOUNT, 0, 0) == 1,
          "a shorter list reaches the control");

    for (int i = 0; i < 5; ++i) app.syncAll(*app.windows.back());
    check((int)::SendMessageW(v->hwnd, LVM_GETITEMCOUNT, 0, 0) == 1,
          "repeated syncs do not duplicate rows");
}

// ── the selection survives the splice ──────────────────────────────────────
//
// This is the reason the diff is done IN PLACE. Rebuilding the control from
// scratch would drop the selection, and the model would then push a stale
// index into a control that no longer has that row.
static void selectionSurvives() {
    std::printf("\nComboBox: the selection survives an items change\n");
    Application app;

    auto c = std::make_unique<ComboBox_>();
    auto root = std::make_unique<VStack>();
    root->Add(std::move(c));
    Window w; w.title = L"combo-sel"; w.size = { 300, 200 };
    w.content = std::move(root);
    w.show(app);

    auto* cb = dynamic_cast<ComboBox_*>(app.windows.back()->root->children[0].get());
    if (!cb) { check(false, "combobox found"); return; }

    cb->items = { L"a", L"b", L"c" };
    cb->selectedIndex = 2;
    app.syncAll(*app.windows.back());
    check(cb->GetSelectedIndex() == 2, "the model selection is applied");

    // An in-place edit of an EARLIER item must not move the cursor.
    cb->items[0] = L"A";
    app.syncAll(*app.windows.back());
    check(cb->GetSelectedIndex() == 2,
          "editing an earlier item does not move the selection");

    // Growing the list must not move it either.
    cb->items = { L"A", L"b", L"c", L"d" };
    app.syncAll(*app.windows.back());
    check(cb->GetSelectedIndex() == 2,
          "growing the list does not move the selection");

    std::printf("\nListBox: the selection survives an items change\n");
    Application app2;

    auto c2 = std::make_unique<ListBox_>();
    auto root2 = std::make_unique<VStack>();
    root2->Add(std::move(c2));
    Window w2; w2.title = L"list-sel"; w2.size = { 300, 200 };
    w2.content = std::move(root2);
    w2.show(app2);

    auto* lb = dynamic_cast<ListBox_*>(app2.windows.back()->root->children[0].get());
    if (!lb) { check(false, "listbox found"); return; }

    lb->items = { L"a", L"b", L"c" };
    lb->selectedIndex = 2;
    app2.syncAll(*app2.windows.back());
    check(lb->GetSelectedIndex() == 2, "the model selection is applied");

    lb->items[0] = L"A";
    app2.syncAll(*app2.windows.back());
    check(lb->GetSelectedIndex() == 2,
          "editing an earlier item does not move the selection");

    std::printf("\nListView: the selection survives an items change\n");
    Application app3;

    auto lv = std::make_unique<ListView_>();
    lv->columns.push_back(ListViewColumn{ L"Name", 150 });
    auto root3 = std::make_unique<VStack>();
    root3->Add(std::move(lv));
    Window w3; w3.title = L"lv-sel"; w3.size = { 400, 300 };
    w3.content = std::move(root3);
    w3.show(app3);

    auto* v = dynamic_cast<ListView_*>(app3.windows.back()->root->children[0].get());
    if (!v) { check(false, "listview found"); return; }

    v->items = { ListViewRow{{ L"a" }}, ListViewRow{{ L"b" }}, ListViewRow{{ L"c" }} };
    v->selectedIndex = 2;
    app3.syncAll(*app3.windows.back());
    check(v->GetSelectedIndex() == 2, "the model selection is applied");

    v->items[0].cells[0] = L"A";
    app3.syncAll(*app3.windows.back());
    check(v->GetSelectedIndex() == 2,
          "editing an earlier row does not move the selection");
}

int main() {
    comboBox();
    listBox();
    listView();
    selectionSurvives();

    if (g_fail == 0) std::printf("\nall checks passed\n");
    else std::printf("\n%d checks FAILED\n", g_fail);
    return g_fail ? 1 : 0;
}
