// Probe: does the SDK's radio-group MODEL match the NATIVE grouping?
//
// The SDK decides a radio's group in the MODEL, from the `groupStart`
// FIELD (Radio::ClearSiblingsInGroup / Radio::IsGroupStart):
//
//   "a radio with `groupStart` starts a new group, and the group runs
//    until the NEXT radio with `groupStart`. A run of radios with no
//    `groupStart` at all is one implicit group."
//
// Win32 groups the radio buttons by the WS_GROUP STYLE BIT, which the
// SDK only ever sets on the radios that carry `groupStart` explicitly
// (Radio::OnCreate).
//
// The two rules have to agree, or the screen and the model disagree
// about what is selected.
//
// The layouts below are the ones where they can differ:
//
//   L1.  A, B, C(groupStart)
//        model: {A,B} and {C}      native: ?
//   L2.  A, B(groupStart), C
//        model: {A} and {B,C}      native: ?
//   L3.  A(groupStart), B, C(groupStart)
//        model: {A,B} and {C}      native: ?
//   L4.  A, B, C  (no groupStart at all)
//        model: {A,B,C}            native: ?
//
// The test: click the FIRST radio, then the one that starts the second
// group. If the native control puts them in DIFFERENT groups, the
// second click leaves the first one checked; if it puts them in the SAME
// group, the second click unchecks the first.
//
// Then compare that with the MODEL, which the SDK updates itself.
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

    // ------------------------------------------------------------------
    std::printf("=== L1. A, B, C(groupStart) ===\n");
    {
        Window window;
        window.title = L"L1";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        Observable<bool> o[3] = { Observable<bool>(false), Observable<bool>(false),
                                  Observable<bool>(false) };
        Radio* r[3] = { nullptr, nullptr, nullptr };
        const wchar_t* names[3] = { L"A", L"B", L"C" };
        for (int i = 0; i < 3; ++i) {
            r[i] = new Radio(Radio::Options{ .text = names[i],
                                             .groupStart = (i == 2),
                                             .bindValue = &o[i] });
            root->Add(std::unique_ptr<Radio>(r[i]));
        }
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        std::printf("  WS_GROUP bits: %d %d %d\n",
            (int)((::GetWindowLongW(r[0]->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(r[1]->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(r[2]->hwnd, GWL_STYLE) & WS_GROUP) != 0));

        // Click A, then C.
        ::SendMessageW(r[0]->hwnd, BM_CLICK, 0, 0);
        Pump(200);
        ::SendMessageW(r[2]->hwnd, BM_CLICK, 0, 0);
        Pump(300);

        std::printf("  native: a=%d b=%d c=%d\n",
            (int)NativeChecked(r[0]->hwnd), (int)NativeChecked(r[1]->hwnd),
            (int)NativeChecked(r[2]->hwnd));
        std::printf("  model:  a=%d b=%d c=%d\n",
            (int)o[0].get(), (int)o[1].get(), (int)o[2].get());

        // The model says {A,B} and {C} — two groups. So clicking C must
        // leave A checked, and the model must agree.
        check(NativeChecked(r[0]->hwnd),
              "NATIVE: A is still checked after C was clicked");
        check(o[0].get(), "MODEL: A's model still says selected");
        check(!o[2].get() || o[0].get(),
              "MODEL: at most the two group leaders can be selected");
        // The decisive one: the model and the screen must AGREE.
        check((int)o[0].get() == (int)NativeChecked(r[0]->hwnd),
              "the model agrees with the screen about A");
        check((int)o[2].get() == (int)NativeChecked(r[2]->hwnd),
              "the model agrees with the screen about C");
    }

    // ------------------------------------------------------------------
    std::printf("\n=== L2. A, B(groupStart), C ===\n");
    {
        Window window;
        window.title = L"L2";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        Observable<bool> o[3] = { Observable<bool>(false), Observable<bool>(false),
                                  Observable<bool>(false) };
        Radio* r[3] = { nullptr, nullptr, nullptr };
        const wchar_t* names[3] = { L"A", L"B", L"C" };
        for (int i = 0; i < 3; ++i) {
            r[i] = new Radio(Radio::Options{ .text = names[i],
                                             .groupStart = (i == 1),
                                             .bindValue = &o[i] });
            root->Add(std::unique_ptr<Radio>(r[i]));
        }
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        std::printf("  WS_GROUP bits: %d %d %d\n",
            (int)((::GetWindowLongW(r[0]->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(r[1]->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(r[2]->hwnd, GWL_STYLE) & WS_GROUP) != 0));

        ::SendMessageW(r[0]->hwnd, BM_CLICK, 0, 0);
        Pump(200);
        ::SendMessageW(r[1]->hwnd, BM_CLICK, 0, 0);
        Pump(300);

        std::printf("  native: a=%d b=%d c=%d\n",
            (int)NativeChecked(r[0]->hwnd), (int)NativeChecked(r[1]->hwnd),
            (int)NativeChecked(r[2]->hwnd));
        std::printf("  model:  a=%d b=%d c=%d\n",
            (int)o[0].get(), (int)o[1].get(), (int)o[2].get());

        // The model says {A} and {B,C} — two groups. So clicking B must
        // leave A checked.
        check(NativeChecked(r[0]->hwnd),
              "NATIVE: A is still checked after B was clicked");
        check((int)o[0].get() == (int)NativeChecked(r[0]->hwnd),
              "the model agrees with the screen about A");
        check((int)o[1].get() == (int)NativeChecked(r[1]->hwnd),
              "the model agrees with the screen about B");
    }

    // ------------------------------------------------------------------
    std::printf("\n=== L3. A(groupStart), B, C(groupStart) ===\n");
    {
        Window window;
        window.title = L"L3";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        Observable<bool> o[3] = { Observable<bool>(false), Observable<bool>(false),
                                  Observable<bool>(false) };
        Radio* r[3] = { nullptr, nullptr, nullptr };
        const wchar_t* names[3] = { L"A", L"B", L"C" };
        for (int i = 0; i < 3; ++i) {
            r[i] = new Radio(Radio::Options{ .text = names[i],
                                             .groupStart = (i == 0 || i == 2),
                                             .bindValue = &o[i] });
            root->Add(std::unique_ptr<Radio>(r[i]));
        }
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        std::printf("  WS_GROUP bits: %d %d %d\n",
            (int)((::GetWindowLongW(r[0]->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(r[1]->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(r[2]->hwnd, GWL_STYLE) & WS_GROUP) != 0));

        ::SendMessageW(r[0]->hwnd, BM_CLICK, 0, 0);
        Pump(200);
        ::SendMessageW(r[2]->hwnd, BM_CLICK, 0, 0);
        Pump(300);

        std::printf("  native: a=%d b=%d c=%d\n",
            (int)NativeChecked(r[0]->hwnd), (int)NativeChecked(r[1]->hwnd),
            (int)NativeChecked(r[2]->hwnd));
        std::printf("  model:  a=%d b=%d c=%d\n",
            (int)o[0].get(), (int)o[1].get(), (int)o[2].get());

        check(NativeChecked(r[0]->hwnd) && NativeChecked(r[2]->hwnd),
              "NATIVE: A and C are both checked — two groups");
        check((int)o[0].get() == (int)NativeChecked(r[0]->hwnd),
              "the model agrees with the screen about A");
        check((int)o[2].get() == (int)NativeChecked(r[2]->hwnd),
              "the model agrees with the screen about C");
    }

    // ------------------------------------------------------------------
    std::printf("\n=== L4. A, B, C (no groupStart at all) ===\n");
    {
        Window window;
        window.title = L"L4";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        Observable<bool> o[3] = { Observable<bool>(false), Observable<bool>(false),
                                  Observable<bool>(false) };
        Radio* r[3] = { nullptr, nullptr, nullptr };
        const wchar_t* names[3] = { L"A", L"B", L"C" };
        for (int i = 0; i < 3; ++i) {
            r[i] = new Radio(Radio::Options{ .text = names[i], .bindValue = &o[i] });
            root->Add(std::unique_ptr<Radio>(r[i]));
        }
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        std::printf("  WS_GROUP bits: %d %d %d\n",
            (int)((::GetWindowLongW(r[0]->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(r[1]->hwnd, GWL_STYLE) & WS_GROUP) != 0),
            (int)((::GetWindowLongW(r[2]->hwnd, GWL_STYLE) & WS_GROUP) != 0));

        ::SendMessageW(r[0]->hwnd, BM_CLICK, 0, 0);
        Pump(200);
        ::SendMessageW(r[2]->hwnd, BM_CLICK, 0, 0);
        Pump(300);

        std::printf("  native: a=%d b=%d c=%d\n",
            (int)NativeChecked(r[0]->hwnd), (int)NativeChecked(r[1]->hwnd),
            (int)NativeChecked(r[2]->hwnd));
        std::printf("  model:  a=%d b=%d c=%d\n",
            (int)o[0].get(), (int)o[1].get(), (int)o[2].get());

        check((int)o[0].get() == (int)NativeChecked(r[0]->hwnd),
              "the model agrees with the screen about A");
        check((int)o[2].get() == (int)NativeChecked(r[2]->hwnd),
              "the model agrees with the screen about C");
    }

    std::printf("\n%s (%d failure(s))\n",
                failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
