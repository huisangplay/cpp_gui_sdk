// Audit probe: does the GENERIC entry point behave the SAME as the
// specific one, for EVERY widget that has a value?
//
// `Widget::SetValue` promises one thing: it is the generic spelling of
// the widget's own setter. That means two rules have to hold for every
// widget:
//
//   1. it reaches the same state the specific setter reaches, and
//   2. it writes back into a bound model exactly like the specific
//      setter does.
//
// This probe checks both for EVERY widget that overrides `SetValue`.
//
// A widget that gets rule 2 wrong is the worst kind of bug: the code
// reads as if the model owns the value, but the model silently keeps a
// stale value while the screen shows the new one — and the next sync
// pass pushes the stale value BACK, so the change vanishes.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>
#include <string>

using namespace gui;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what.c_str());
    if (ok) ++g_pass; else ++g_fail;
}

static void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        ::Sleep(10);
    }
}

int main() {
    Application app;

    // ── Label ──────────────────────────────────────────────────────────
    // A Label is a READ-ONLY MIRROR (DESIGN.md §5.2): it shows the model
    // but never writes to it, because it has no user input. So the
    // generic spelling changes the LABEL and leaves the MODEL alone —
    // the same rule the specific `Label::SetText` follows.
    std::printf("Label (a read-only mirror)\n");
    {
        Observable<std::wstring> model(L"");
        auto root = std::make_unique<VStack>();
        auto* lbl = new Label(Label::Options{ .text = L"start" });
        lbl->bind(&model);
        root->Add(std::unique_ptr<Label>(lbl));
        Window w;
        w.title = L"label";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        Pump(100);

        Widget* g = lbl;
        g->SetValue(L"written");
        check(lbl->text == L"written", "SetValue(text) changed the label");
        check(model.get().empty(),
              "the read-only mirror did not write to the model");
    }

    // ── Edit ──────────────────────────────────────────────────────────
    std::printf("Edit\n");
    {
        Observable<std::wstring> model(L"");
        auto root = std::make_unique<VStack>();
        auto* edt = new Edit(Edit::Options{ .text = L"start" });
        edt->bind(&model);
        root->Add(std::unique_ptr<Edit>(edt));
        Window w;
        w.title = L"edit";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        Pump(100);

        Widget* g = edt;
        g->SetValue(L"written");
        check(model.get() == L"written",
              "SetValue(text) wrote the bound text model back");
    }

    // ── ComboBox ──────────────────────────────────────────────────────
    // A combo binds a TEXT model that names an item by its caption.
    std::printf("ComboBox\n");
    {
        Observable<std::wstring> model(L"");
        auto root = std::make_unique<VStack>();
        auto* cb = new ComboBox(ComboBox::Options{
            .items = { L"one", L"two", L"three" }, .bindText = &model });
        root->Add(std::unique_ptr<ComboBox>(cb));
        Window w;
        w.title = L"combo";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        Pump(100);

        Widget* g = cb;
        g->SetValue(L"two");
        check(cb->GetSelectedIndex() == 1, "SetValue(text) selected the item");
        check(model.get() == L"two",
              "SetValue(text) wrote the bound text model back");
    }

    // ── Hotkey ────────────────────────────────────────────────────────
    std::printf("Hotkey\n");
    {
        Observable<std::wstring> model(L"");
        auto root = std::make_unique<VStack>();
        auto* hk = new Hotkey(Hotkey::Options{ .modifiers = 0x0002, .vkey = 0x4B });
        hk->bind(&model);
        root->Add(std::unique_ptr<Hotkey>(hk));
        Window w;
        w.title = L"hotkey";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        Pump(100);

        Widget* g = hk;
        g->SetValue(L"Ctrl+M");
        check(model.get() == L"Ctrl+M",
              "SetValue(text) wrote the bound text model back");
    }

    // ── IpAddress ─────────────────────────────────────────────────────
    std::printf("IpAddress\n");
    {
        Observable<std::wstring> model(L"");
        auto root = std::make_unique<VStack>();
        auto* ip = new IpAddress(IpAddress::Options{ .a = 1, .b = 2, .c = 3, .d = 4 });
        ip->bind(&model);
        root->Add(std::unique_ptr<IpAddress>(ip));
        Window w;
        w.title = L"ip";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        Pump(100);

        Widget* g = ip;
        g->SetValue(L"10.0.0.1");
        check(model.get() == L"10.0.0.1",
              "SetValue(text) wrote the bound text model back");
    }

    // ── DateTimePicker ────────────────────────────────────────────────
    std::printf("DateTimePicker\n");
    {
        Observable<std::wstring> model(L"");
        auto root = std::make_unique<VStack>();
        auto* dt = new DateTimePicker(DateTimePicker::Options{});
        dt->bind(&model);
        root->Add(std::unique_ptr<DateTimePicker>(dt));
        Window w;
        w.title = L"dt";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        Pump(100);

        Widget* g = dt;
        g->SetValue(L"2026-03-17");
        check(model.get() == L"2026-03-17",
              "SetValue(text) wrote the bound text model back");
    }

    // ── MonthCalendar ─────────────────────────────────────────────────
    std::printf("MonthCalendar\n");
    {
        Observable<std::wstring> model(L"");
        auto root = std::make_unique<VStack>();
        auto* mc = new MonthCalendar(MonthCalendar::Options{});
        mc->bind(&model);
        root->Add(std::unique_ptr<MonthCalendar>(mc));
        Window w;
        w.title = L"mc";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        Pump(100);

        Widget* g = mc;
        g->SetValue(L"2026-03-17");
        check(model.get() == L"2026-03-17",
              "SetValue(text) wrote the bound text model back");
    }

    // ── TreeView ──────────────────────────────────────────────────────
    std::printf("TreeView\n");
    {
        Observable<std::wstring> model(L"");
        auto root = std::make_unique<VStack>();
        auto* tv = new TreeView(TreeView::Options{
            .roots = { TreeNode{ L"root", false, -1, { TreeNode{ L"child" } } } },
            .bindValue = &model });
        root->Add(std::unique_ptr<TreeView>(tv));
        Window w;
        w.title = L"tree";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        Pump(100);

        Widget* g = tv;
        g->SetValue(L"root/child");
        check(!model.get().empty(),
              "SetValue(path) wrote the bound path model back");
    }

    // ── ListBox with MULTI-SELECT ────────────────────────────────────
    // A multi-select list box binds a SET of indices, not one index.
    // The generic spelling can only express ONE index — so how does it
    // behave? It must not silently drop the rest.
    std::printf("ListBox (multi-select)\n");
    {
        Observable<std::vector<int>> model({ 0, 2 });
        auto root = std::make_unique<VStack>();
        auto* lb = new ListBox(ListBox::Options{
            .items = { L"a", L"b", L"c" },
            .multiSelect = true,
            .bindSelection = &model });
        root->Add(std::unique_ptr<ListBox>(lb));
        Window w;
        w.title = L"listbox";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        Pump(150);

        // The model says {0, 2}. The generic entry point sets ONE index.
        Widget* g = lb;
        g->SetValue(1);
        const std::vector<int> now = model.get();
        std::printf("    model after SetValue(1) = {");
        for (size_t i = 0; i < now.size(); ++i)
            std::printf("%s%d", i ? "," : "", now[i]);
        std::printf("}\n");
        // Whatever it does, the MODEL must agree with the CONTROL — that
        // is the invariant. A silent disagreement is the bug.
        const std::vector<int> native = lb->GetSelectedIndices();
        bool agree = native.size() == now.size();
        for (size_t i = 0; agree && i < native.size(); ++i)
            if (native[i] != now[i]) agree = false;
        check(agree, "the model and the control agree after SetValue(int)");
    }

    // ── the generic READ entry point ──────────────────────────────────
    // `SetValue` is only half of the generic contract. A helper that
    // holds a `Widget*` also has to be able to ASK the widget what it
    // holds — otherwise "set it and read it back" needs the concrete
    // type anyway, and the generic spelling only goes one way.
    std::printf("the generic read entry point\n");
    {
        Observable<std::wstring> text(L"");
        Observable<bool>          flag(false);
        Observable<int>           number(0);

        auto root = std::make_unique<VStack>();
        auto* b = new Button(Button::Options{ .text = L"caption" });
        auto* c = new Checkbox(Checkbox::Options{ .text = L"check" });
        auto* s = new Slider(Slider::Options{ .minValue = 0, .maxValue = 100 });
        auto* cb = new ComboBox(ComboBox::Options{ .items = { L"one", L"two" } });
        b->bind(&text);
        c->bind(&flag);
        s->bind(&number);
        root->Add(std::unique_ptr<Button>(b));
        root->Add(std::unique_ptr<Checkbox>(c));
        root->Add(std::unique_ptr<Slider>(s));
        root->Add(std::unique_ptr<ComboBox>(cb));
        Window w;
        w.title = L"get_value";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);
        Pump(150);

        Widget* gb = b;
        gb->SetValue(L"new caption");
        check(gb->GetValueText() == L"new caption",
              "the button reads back its caption");

        Widget* gc = c;
        gc->SetValue(true);
        check(gc->GetValueBool(), "the checkbox reads back its flag");
        check(gc->GetValueText() == L"check",
              "the checkbox reads back its caption too");

        Widget* gs = s;
        gs->SetValue(42);
        check(gs->GetValueInt() == 42, "the slider reads back its number");

        Widget* gcb = cb;
        gcb->SetValue(L"two");
        check(gcb->GetValueText() == L"two",
              "the combo reads back the selected item's caption");
        check(gcb->GetValueInt() == 1,
              "the combo reads back the selected index");

        // A widget with no value of a kind answers with a neutral value
        // rather than failing — the mirror of "a widget that has no such
        // value ignores the set".
        Widget* gb2 = b;
        check(gb2->GetValueInt() == 0,
              "a widget with no number answers 0");
        check(gb2->GetValueBool() == false,
              "a widget with no flag answers false");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
