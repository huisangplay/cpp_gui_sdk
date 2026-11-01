// Bug-hunt probe #10: a radio group works BEFORE the window exists.
//
// `Radio::ClearSiblingsInGroup` finds its siblings by walking the
// native child windows of `parentHwnd`:
//
//     for (HWND ch = GetWindow(parentHwnd, GW_CHILD); ch; ...)
//
// `parentHwnd` is only set in `OnCreate`, so before the window is
// created the group cannot be found and the helper returns at once.
// The mutexing therefore does not happen at all:
//
//     Radio a(...), b(...);        // not yet created
//     a.SetChecked(true);
//     b.SetChecked(true);
//     a.checked == true   b.checked == true   <- both!
//
// The model is wrong too: both bound models say "selected".
//
// This matters because the SDK's own construction path builds the
// radios, binds them and applies the model's value — all before the
// window exists. So an application that sets the initial selection
// from the model ends up with every radio in the group checked.
//
// The questions:
//
//   AQ. Two un-created radios in a group are mutually exclusive.
//   AR. The models agree with the fields.
//   AT. A created group is still exclusive (the control case).
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-72s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
}
} // namespace

int main() {
    Application app;

    std::printf("=== AQ. un-created radios in a group are mutually exclusive ===\n");
    {
        // The radios live in a container but the window does not exist
        // yet — so `parentHwnd` is still null on every radio, and the
        // group has to be found through the WIDGET tree.
        VStack stack;
        Observable<bool> aObs(false), bObs(false);
        auto* a = new Radio(Radio::Options{ .text = L"A", .bindValue = &aObs });
        auto* b = new Radio(Radio::Options{ .text = L"B", .bindValue = &bObs });
        stack.Add(a);
        stack.Add(b);

        a->SetChecked(true);
        b->SetChecked(true);
        std::printf("  a.checked=%d b.checked=%d\n", (int)a->checked, (int)b->checked);
        check(a->checked == false, "the first radio was cleared");
        check(b->checked == true,  "the second radio is selected");
    }

    std::printf("\n=== AR. the models agree with the fields ===\n");
    {
        VStack stack;
        Observable<bool> aObs(false), bObs(false);
        auto* a = new Radio(Radio::Options{ .text = L"A", .bindValue = &aObs });
        auto* b = new Radio(Radio::Options{ .text = L"B", .bindValue = &bObs });
        stack.Add(a);
        stack.Add(b);

        a->SetChecked(true);
        b->SetChecked(true);
        std::printf("  a.model=%d b.model=%d | a.checked=%d b.checked=%d\n",
                    (int)aObs.get(), (int)bObs.get(),
                    (int)a->checked, (int)b->checked);
        check(aObs.get() == false, "the first radio's model was cleared");
        check(bObs.get() == true,  "the second radio's model says selected");
    }

    std::printf("\n=== AT. a CREATED group is still exclusive ===\n");
    {
        Window window;
        window.title = L"radio";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        Observable<bool> aObs(false), bObs(false);
        auto* ra = new Radio(Radio::Options{ .text = L"A", .bindValue = &aObs });
        auto* rb = new Radio(Radio::Options{ .text = L"B", .bindValue = &bObs });
        root->Add(std::unique_ptr<Radio>(ra));
        root->Add(std::unique_ptr<Radio>(rb));
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        ra->SetChecked(true);
        rb->SetChecked(true);
        std::printf("  a.model=%d b.model=%d | a.checked=%d b.checked=%d\n",
                    (int)aObs.get(), (int)bObs.get(),
                    (int)ra->checked, (int)rb->checked);
        check(ra->checked == false, "the first radio was cleared");
        check(rb->checked == true,  "the second radio is selected");
        check(aObs.get() == false, "the first radio's model was cleared");
        check(bObs.get() == true,  "the second radio's model says selected");
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
