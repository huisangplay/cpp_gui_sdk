// Probe: `Radio::groupStart` is read by the MODEL at runtime, so the
// NATIVE side has to follow it too.
//
// The SDK has two sources of truth for "which radios are in the same
// group":
//
//   * the MODEL side — `Radio::ClearSiblingsInGroup` and
//     `Radio::IsGroupStart` read the `groupStart` FIELD, live, on every
//     call;
//   * the NATIVE side — Win32 groups the radio buttons by the WS_GROUP
//     style bit.
//
// `groupStart` is a public, mutable field (like `ComboBox_::sort` or
// `ListBox_::multiSelect`), so it can be changed after the control
// exists — and then the two sides have to agree about where the groups
// are.
//
// The scenario:
//
//   A, B, C — none carries `groupStart`, so the SDK's model calls them
//   ONE implicit group {A, B, C}, and Win32 puts them in one group too.
//
//   The app then sets `B->groupStart = true`.
//
//   * the MODEL now says: {A} and {B, C} — two groups;
//   * the NATIVE side has to say the same, or Win32 unchecks A when the
//     user clicks B (A and B still share one native group) while the
//     model keeps A selected.
//
// The native side CAN follow: Win32 honours a RUNTIME change of the
// WS_GROUP bit (measured against raw Win32 — the grouping changes as
// soon as the style is updated, no re-creation needed), so `Radio::OnSync`
// applies the bit from the model's group start.
//
// Note the API: `RequestSync` is the model -> control path. `RequestLayout`
// only MEASURES and ARRANGES; the native control is updated by the
// separate SYNC pass (see the note in probe_binding_bugs.cpp). Both take
// a ROOT widget — passing a moved-from unique_ptr does nothing.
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

bool NativeChecked(HWND h) {
    return h && ::SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
}
} // namespace

int main() {
    Application app;

    std::printf("=== flipping `groupStart` at runtime ===\n");
    {
        Window window;
        window.title = L"group flip";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        Observable<bool> aObs(false), bObs(false), cObs(false);
        auto* ra = new Radio(Radio::Options{ .text = L"A", .bindValue = &aObs });
        auto* rb = new Radio(Radio::Options{ .text = L"B", .bindValue = &bObs });
        auto* rc = new Radio(Radio::Options{ .text = L"C", .bindValue = &cObs });
        root->Add(std::unique_ptr<Radio>(ra));
        root->Add(std::unique_ptr<Radio>(rb));
        root->Add(std::unique_ptr<Radio>(rc));
        // Keep a raw pointer: `root` is moved into the window below, and a
        // moved-from unique_ptr is null — `RequestSync(nullptr)` would look
        // up no window and silently do nothing.
        VStack* rootPtr = root.get();
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        std::printf("  before: WS_GROUP a=%d b=%d c=%d\n",
            (int)((::GetWindowLongW(ra->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(rb->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(rc->hwnd, GWL_STYLE) & WS_GROUP) != 0));

        // The app splits the group at runtime.
        //
        // `RequestSync` is the model -> control path (a separate SYNC pass
        // from the layout pass — see the note in probe_binding_bugs.cpp).
        rb->groupStart = true;
        app.RequestSync(rootPtr);
        Pump(300);

        std::printf("  after:  WS_GROUP a=%d b=%d c=%d\n",
            (int)((::GetWindowLongW(ra->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(rb->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(rc->hwnd, GWL_STYLE) & WS_GROUP) != 0));

        // The user clicks A first, then B.
        ::SendMessageW(ra->hwnd, BM_CLICK, 0, 0);
        Pump(200);
        ::SendMessageW(rb->hwnd, BM_CLICK, 0, 0);
        Pump(300);

        std::printf("  native: a=%d b=%d c=%d\n",
                    (int)NativeChecked(ra->hwnd), (int)NativeChecked(rb->hwnd),
                    (int)NativeChecked(rc->hwnd));
        std::printf("  field:  a=%d b=%d c=%d\n",
                    (int)ra->checked, (int)rb->checked, (int)rc->checked);
        std::printf("  model:  a=%d b=%d c=%d\n",
                    (int)aObs.get(), (int)bObs.get(), (int)cObs.get());

        // The MODEL must agree with the SCREEN.
        //
        // After the split the model says TWO groups: {A} and {B, C}. So
        // one radio per GROUP may be checked — A and B can both be, and C
        // must not be (it shares a group with B).
        //
        // (The old expectation was "at most one checked radio" at all,
        // which was written for the BUGGY behaviour — the native side
        // still had one group, so clicking B cleared A. With the native
        // side following the model, A and B are in different groups and
        // both stay checked.)
        check((int)aObs.get() + (int)bObs.get() + (int)cObs.get() <= 2,
              "the model holds at most one checked radio per group");
        check((int)ra->checked + (int)rb->checked + (int)rc->checked <= 2,
              "the fields hold at most one checked radio per group");
        // The two groups are {A} and {B, C}: A and B are both selected,
        // and C — which shares B's group — is not.
        check(aObs.get() == true && bObs.get() == true,
              "the model keeps one selection in EACH group");
        check(cObs.get() == false,
              "the model clears C — it shares a group with B");

        // And the field must agree with the model's own value.
        check(ra->checked == aObs.get(), "A's field agrees with A's model");
        check(rb->checked == bObs.get(), "B's field agrees with B's model");
        check(rc->checked == cObs.get(), "C's field agrees with C's model");
    }

    std::printf("\n=== the native group must follow the model's group ===\n");
    {
        // Same setup, but the question is asked directly: after the
        // runtime split, does the NATIVE control agree that A is in a
        // different group from B?
        Window window;
        window.title = L"group flip 2";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        auto* ra = new Radio(Radio::Options{ .text = L"A" });
        auto* rb = new Radio(Radio::Options{ .text = L"B" });
        root->Add(std::unique_ptr<Radio>(ra));
        root->Add(std::unique_ptr<Radio>(rb));
        VStack* rootPtr = root.get();
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        rb->groupStart = true;
        app.RequestSync(rootPtr);
        Pump(300);

        // The model says A and B are in DIFFERENT groups now — so
        // clicking A must NOT uncheck B natively.
        ::SendMessageW(ra->hwnd, BM_CLICK, 0, 0);
        Pump(150);
        ::SendMessageW(rb->hwnd, BM_CLICK, 0, 0);
        Pump(150);
        ::SendMessageW(ra->hwnd, BM_CLICK, 0, 0);
        Pump(300);

        std::printf("  native: a=%d b=%d | field: a=%d b=%d\n",
                    (int)NativeChecked(ra->hwnd), (int)NativeChecked(rb->hwnd),
                    (int)ra->checked, (int)rb->checked);

        check(NativeChecked(ra->hwnd) && NativeChecked(rb->hwnd),
              "NATIVE: A and B are independent groups — both stay checked");
        check(ra->checked && rb->checked,
              "the fields agree that both are checked");
    }

    std::printf("\n%s (%d failure(s))\n",
                failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
