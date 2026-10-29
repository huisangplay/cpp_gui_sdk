// Style-bit fields — the ones that are written into the window style at
// CREATION time and never again.
//
// A style bit cannot be pushed like a value: there is no "set the
// checkbox" message for it. The only way to change one after the control
// exists is to rewrite the style with SetWindowLong + SWP_FRAMECHANGED.
// So the question for each of these fields is: does the SDK do that, or is
// the field write-only?
//
// IMPORTANT — the checks compare the EXACT type bits, not a single flag.
//
// Several of these constants OVERLAP, so a naive `(style & FLAG) != 0`
// gives a false PASS:
//
//   BS_AUTO3STATE = 0x11, BS_AUTOCHECKBOX = 0x03  -> 0x03 & 0x11 = 0x01
//   CBS_DROPDOWNLIST = 0x03, CBS_DROPDOWN = 0x02  -> 0x02 & 0x03 = 0x02
//
// A control that stayed a plain checkbox would test as "tri-state set".
// So the type field is masked out and compared against the exact value.
#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static void check(bool ok, const char* name) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", name);
    if (!ok) ++g_fail;
}

static DWORD styleOf(HWND h) { return (DWORD)::GetWindowLongW(h, GWL_STYLE); }

// Compare the type bits (the low nibble for the common controls) against
// an exact expected value.
static void checkType(DWORD style, DWORD typeMask, DWORD expected,
                      const char* name) {
    DWORD actual = style & typeMask;
    std::printf("    (type bits = 0x%lx, expected 0x%lx)\n",
                (long)actual, (long)expected);
    check(actual == expected, name);
}

int main() {
    Application app;

    // ── Edit: ES_NUMBER ───────────────────────────────────────────────────
    // ES_NUMBER = 0x2000. It shares no bits with ES_READONLY (0x0800),
    // ES_UPPERCASE (0x0200) or ES_LOWERCASE (0x0400), so the plain flag
    // test is unambiguous here.
    {
        auto e = std::make_unique<Edit>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(e));
        Window w; w.title = L"edit-number"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "edit found"); }
        else {
            v->number = true;
            app.syncAll(*app.windows.back());
            check((styleOf(v->hwnd) & ES_NUMBER) != 0,
                  "Edit.number reaches the control");
        }
    }

    // ── Edit: ES_PASSWORD / ES_UPPERCASE / ES_LOWERCASE ──────────────────
    {
        auto e = std::make_unique<Edit>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(e));
        Window w; w.title = L"edit-misc"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "edit found"); }
        else {
            v->password = true;
            app.syncAll(*app.windows.back());
            check((styleOf(v->hwnd) & ES_PASSWORD) != 0,
                  "Edit.password reaches the control");
        }
    }

    // ── Checkbox: triState (BS_AUTO3STATE) ────────────────────────────────
    // The type bits are checked EXACTLY — BS_AUTOCHECKBOX (0x03) would
    // otherwise pass a naive flag test for BS_AUTO3STATE (0x11).
    {
        auto c = std::make_unique<Checkbox>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(c));
        Window w; w.title = L"cb-tri"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<Checkbox*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "checkbox found"); }
        else {
            DWORD before = styleOf(v->hwnd);
            checkType(before, BS_TYPEMASK, BS_AUTOCHECKBOX,
                      "a plain checkbox starts as BS_AUTOCHECKBOX");
            v->triState = true;
            app.syncAll(*app.windows.back());
            DWORD after = styleOf(v->hwnd);
            checkType(after, BS_TYPEMASK, BS_AUTO3STATE,
                      "Checkbox.triState reaches the control");
        }
    }

    // ── ComboBox: dropListOnly (CBS_DROPDOWNLIST) ─────────────────────────
    // CBS_DROPDOWN = 0x02 shares bits with CBS_DROPDOWNLIST = 0x03, so
    // the type bits are compared exactly.
    {
        auto c = std::make_unique<ComboBox_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(c));
        Window w; w.title = L"cb-drop"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<ComboBox_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "combobox found"); }
        else {
            DWORD before = styleOf(v->hwnd);
            checkType(before, 0x03, CBS_DROPDOWN,
                      "a combo starts as CBS_DROPDOWN");
            v->dropListOnly = true;
            app.syncAll(*app.windows.back());
            checkType(styleOf(v->hwnd), 0x03, CBS_DROPDOWNLIST,
                      "ComboBox.dropListOnly reaches the control");
        }
    }

    // ── ListBox: multiSelect (LBS_EXTENDEDSEL) ────────────────────────────
    {
        auto l = std::make_unique<ListBox_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(l));
        Window w; w.title = L"lb-multi"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<ListBox_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "listbox found"); }
        else {
            v->multiSelect = true;
            app.syncAll(*app.windows.back());
            check((styleOf(v->hwnd) & LBS_EXTENDEDSEL) != 0,
                  "ListBox.multiSelect reaches the control");
        }
    }

    // ── ListView: editable (LVS_EDITLABELS) ───────────────────────────────
    {
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"Name", 150 });
        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv-edit"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "listview found"); }
        else {
            v->editable = true;
            app.syncAll(*app.windows.back());
            check((styleOf(v->hwnd) & LVS_EDITLABELS) != 0,
                  "ListView.editable reaches the control");
        }
    }

    // ── Slider: noThumb (TBS_NOTHUMB) ────────────────────────────────────
    {
        auto s = std::make_unique<Slider>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(s));
        Window w; w.title = L"sl-nothumb"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<Slider*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "slider found"); }
        else {
            v->noThumb = true;
            app.syncAll(*app.windows.back());
            check((styleOf(v->hwnd) & TBS_NOTHUMB) != 0,
                  "Slider.noThumb reaches the control");
        }
    }

    // ── TabControl: vertical (TCS_VERTICAL) ──────────────────────────────
    {
        auto t = std::make_unique<TabControl_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(t));
        Window w; w.title = L"tc-vert"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<TabControl_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "tabcontrol found"); }
        else {
            v->vertical = true;
            app.syncAll(*app.windows.back());
            check((styleOf(v->hwnd) & TCS_VERTICAL) != 0,
                  "TabControl.vertical reaches the control");
        }
    }

    // ── Button: primary (BS_DEFPUSHBUTTON) ────────────────────────────────
    {
        auto b = std::make_unique<Button>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(b));
        Window w; w.title = L"btn-primary"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<Button*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "button found"); }
        else {
            checkType(styleOf(v->hwnd), BS_TYPEMASK, BS_PUSHBUTTON,
                      "a button starts as BS_PUSHBUTTON");
            v->primary = true;
            app.syncAll(*app.windows.back());
            checkType(styleOf(v->hwnd), BS_TYPEMASK, BS_DEFPUSHBUTTON,
                      "Button.primary reaches the control");
        }
    }

    // ── TreeView: editable (TVS_EDITLABELS) ──────────────────────────────
    {
        auto tv = std::make_unique<TreeView_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(tv));
        Window w; w.title = L"tv-edit"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<TreeView_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "treeview found"); }
        else {
            v->editable = true;
            app.syncAll(*app.windows.back());
            check((styleOf(v->hwnd) & TVS_EDITLABELS) != 0,
                  "TreeView.editable reaches the control");
        }
    }

    // ── Label: align (SS_RIGHT) ───────────────────────────────────────────
    {
        auto l = std::make_unique<Label>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(l));
        Window w; w.title = L"label-align"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<Label*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "label found"); }
        else {
            v->align = Align::Right;
            app.syncAll(*app.windows.back());
            check((styleOf(v->hwnd) & SS_RIGHT) != 0,
                  "Label.align reaches the control");
        }
    }

    if (g_fail == 0) std::printf("\nall checks passed\n");
    else std::printf("\n%d checks FAILED\n", g_fail);
    return g_fail ? 1 : 0;
}
