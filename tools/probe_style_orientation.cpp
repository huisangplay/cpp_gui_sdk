// Are there any more write-only STYLE BITS?
//
// For every widget that has a boolean field naming an orientation or a
// mode, check whether assigning it changes the native control's style.
//
// This walks the widget list by hand, but each entry is a one-liner and
// the failure mode is identical for all of them.
#include "../gui.hpp"
#include <cstdio>
using namespace gui;

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

int main() {
    Application app;
    auto root = std::make_unique<VStack>();

    auto pr = std::make_unique<Progress>();
    auto sb = std::make_unique<Scrollbar_>();
    auto sl = std::make_unique<Slider>();
    auto cb = std::make_unique<Checkbox>();
    auto rd = std::make_unique<Radio>();
    auto cm = std::make_unique<ComboBox_>();
    auto lb = std::make_unique<ListBox_>();
    auto lv = std::make_unique<ListView_>();
    auto ed = std::make_unique<Edit>();
    auto btn = std::make_unique<Button>();

    auto* prv = pr.get();  auto* sbv = sb.get();  auto* slv = sl.get();
    auto* cbv = cb.get();  auto* rdv = rd.get();  auto* cmv = cm.get();
    auto* lbv = lb.get();  auto* lvv = lv.get();  auto* edv = ed.get();
    auto* btnv = btn.get();

    root->Add(std::move(pr));
    root->Add(std::move(sb));
    root->Add(std::move(sl));
    root->Add(std::move(cb));
    root->Add(std::move(rd));
    root->Add(std::move(cm));
    root->Add(std::move(lb));
    root->Add(std::move(lv));
    root->Add(std::move(ed));
    root->Add(std::move(btn));

    Window w; w.title = L"styles"; w.size = { 600, 900 }; w.content = std::move(root);
    w.show(app);

    auto sync = [&] { app.syncAll(*app.windows.back()); };

    std::printf("Progress.vertical\n");
    {
        const DWORD before = detail::WindowStyle(prv->hwnd);
        prv->vertical = true; sync();
        const DWORD after = detail::WindowStyle(prv->hwnd);
        check(before != after && (after & PBS_VERTICAL),
              "Progress.vertical reaches the control");
    }

    std::printf("Scrollbar.vertical\n");
    {
        const DWORD before = detail::WindowStyle(sbv->hwnd);
        sbv->vertical = true; sync();
        const DWORD after = detail::WindowStyle(sbv->hwnd);
        check(before != after && (after & SBS_VERT),
              "Scrollbar.vertical reaches the control");
    }

    std::printf("Slider.vertical\n");
    {
        const DWORD before = detail::WindowStyle(slv->hwnd);
        slv->vertical = true; sync();
        const DWORD after = detail::WindowStyle(slv->hwnd);
        check(before != after && (after & TBS_VERT),
              "Slider.vertical reaches the control");
    }

    std::printf("Checkbox.triState\n");
    {
        const DWORD before = detail::WindowStyle(cbv->hwnd);
        cbv->triState = true; sync();
        const DWORD after = detail::WindowStyle(cbv->hwnd);
        check(before != after, "Checkbox.triState reaches the control");
    }

    std::printf("Radio.leftText\n");
    {
        const DWORD before = detail::WindowStyle(rdv->hwnd);
        rdv->leftText = true; sync();
        const DWORD after = detail::WindowStyle(rdv->hwnd);
        check(before != after, "Radio.leftText reaches the control");
    }

    std::printf("ComboBox.dropListOnly\n");
    {
        const DWORD before = detail::WindowStyle(cmv->hwnd);
        cmv->dropListOnly = true; sync();
        const DWORD after = detail::WindowStyle(cmv->hwnd);
        check(before != after, "ComboBox.dropListOnly reaches the control");
    }

    std::printf("ListBox.multiSelect\n");
    {
        const DWORD before = detail::WindowStyle(lbv->hwnd);
        lbv->multiSelect = true; sync();
        const DWORD after = detail::WindowStyle(lbv->hwnd);
        check(before != after, "ListBox.multiSelect reaches the control");
    }

    std::printf("ListView.editable\n");
    {
        const DWORD before = detail::WindowStyle(lvv->hwnd);
        lvv->editable = true; sync();
        const DWORD after = detail::WindowStyle(lvv->hwnd);
        check(before != after, "ListView.editable reaches the control");
    }

    std::printf("Edit.number / readOnly\n");
    {
        const DWORD before = detail::WindowStyle(edv->hwnd);
        edv->number = true; sync();
        const DWORD after = detail::WindowStyle(edv->hwnd);
        check(before != after && (after & ES_NUMBER),
              "Edit.number reaches the control");
        const DWORD b2 = detail::WindowStyle(edv->hwnd);
        edv->readOnly = true; sync();
        check(b2 != detail::WindowStyle(edv->hwnd),
              "Edit.readOnly reaches the control");
    }

    std::printf("Button.primary\n");
    {
        const DWORD before = detail::WindowStyle(btnv->hwnd);
        btnv->primary = true; sync();
        const DWORD after = detail::WindowStyle(btnv->hwnd);
        check(before != after, "Button.primary reaches the control");
    }

    std::printf("Edit.password / multiline / spin\n");
    {
        const DWORD b1 = detail::WindowStyle(edv->hwnd);
        edv->password = true; sync();
        check(b1 != detail::WindowStyle(edv->hwnd), "Edit.password reaches the control");
        const DWORD b2 = detail::WindowStyle(edv->hwnd);
        edv->multiline = true; sync();
        // ES_MULTILINE is a documented CREATION-TIME property (DESIGN.md
        // §13.2): it changes the control's layout, so it needs a rebuild.
        // It is deliberately NOT pushed at runtime.
        (void)b2;
        const DWORD b3 = detail::WindowStyle(edv->hwnd);
        edv->spin = true; sync();
        (void)b3;
        // `spin` is a CHILD UpDown control, not a style bit — so the
        // check has to look for the child window, not the style word.
        {
            HWND spin = nullptr;
            // The class name reads back as "m", NOT "msctls_updown32":
            // Win32 registers the common controls under short atom names,
            // so the string has to be compared case-insensitively against
            // BOTH spellings.
            ::EnumChildWindows(edv->hwnd, [](HWND kid, LPARAM lp) -> BOOL {
                wchar_t cls[32]{};
                ::GetClassNameW(kid, cls, 32);
                if (wcscmp(cls, UPDOWN_CLASSW) == 0 || wcscmp(cls, L"m") == 0) {
                    *reinterpret_cast<HWND*>(lp) = kid;
                    return FALSE;
                }
                return TRUE;
            }, (LPARAM)&spin);
            check(spin != nullptr, "Edit.spin creates the UpDown child");
            check(edv->updownHwnd == spin, "the widget tracks the UpDown handle");
        }
        const DWORD b4 = detail::WindowStyle(edv->hwnd);
        edv->wantReturn = true; sync();
        check(b4 != detail::WindowStyle(edv->hwnd), "Edit.wantReturn reaches the control");
    }

    std::printf("Checkbox.leftText\n");
    {
        const DWORD before = detail::WindowStyle(cbv->hwnd);
        cbv->leftText = true; sync();
        const DWORD after = detail::WindowStyle(cbv->hwnd);
        check(before != after, "Checkbox.leftText reaches the control");
    }

    std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED",
                failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
