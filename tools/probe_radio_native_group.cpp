// Probe: does the SDK's radio-group MODEL agree with Win32's?
//
// The SDK decides which radios belong to the same group in ONE place:
//
//   * the MODEL side — `Radio::ClearSiblingsInGroup` walks the sibling
//     radios and treats "a radio with `groupStart` starts a new group,
//     and the group runs until the NEXT radio with `groupStart`" as the
//     rule;
//   * the NATIVE side — Win32 groups radio buttons itself, and it does
//     so by its OWN rule: "a group is a radio button with WS_GROUP plus
//     the following radio buttons that do NOT have WS_GROUP, up to the
//     next radio button that has WS_GROUP".
//
// The two rules have to agree, or the SCREEN and the MODEL disagree:
//
//   * the user clicks radio A -> Win32 unchecks its NATIVE group;
//   * the SDK clears its MODEL group;
//   * if the two groups differ, one radio shows as selected while the
//     model says it is not (or the other way round).
//
// The case that matters is the one the SDK builds by default: a run of
// radios where NONE of them carries `groupStart`. The SDK calls that an
// IMPLICIT group (all of them). Win32, on the other hand, has no
// WS_GROUP radio to anchor the first group — so the question is what
// Win32 actually does.
//
// The probe measures it directly:
//   1. create two adjacent radios with NO WS_GROUP on either;
//   2. click the first one;
//   3. read back the NATIVE checked state of BOTH.
//
// Then the same with a WS_GROUP radio in front, and with two separate
// groups.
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

bool HasGroup(HWND h) {
    return h && (::GetWindowLongW(h, GWL_STYLE) & WS_GROUP) != 0;
}
} // namespace

int main() {
    Application app;

    std::printf("=== 1. two radios, NEITHER with groupStart ===\n");
    {
        Window window;
        window.title = L"implicit group";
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

        std::printf("  ra has WS_GROUP=%d  rb has WS_GROUP=%d\n",
                    (int)HasGroup(ra->hwnd), (int)HasGroup(rb->hwnd));

        // The user clicks A.
        ::SendMessageW(ra->hwnd, BM_CLICK, 0, 0);
        Pump(200);

        std::printf("  native: a=%d b=%d | model: a=%d b=%d\n",
                    (int)NativeChecked(ra->hwnd), (int)NativeChecked(rb->hwnd),
                    (int)aObs.get(), (int)bObs.get());

        // The MODEL says the two radios are one group (an implicit group),
        // so exactly ONE of them may be checked.
        check((int)aObs.get() + (int)bObs.get() <= 1,
              "the model holds at most one checked radio");
        check((int)ra->checked + (int)rb->checked <= 1,
              "the fields hold at most one checked radio");

        // The SCREEN must agree: exactly one native radio checked.
        const int nativeChecked = (int)NativeChecked(ra->hwnd) +
                                  (int)NativeChecked(rb->hwnd);
        std::printf("  native checked count = %d\n", nativeChecked);
        check(nativeChecked <= 1,
              "NATIVE: at most one radio is drawn as checked");
    }

    std::printf("\n=== 2. the SDK's model group vs Win32's native group ===\n");
    {
        // Two groups: {A, B} and {C, D}. The SDK's rule says A and C
        // carry `groupStart`, so B belongs to A and D belongs to C.
        Window window;
        window.title = L"two groups";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        Observable<bool> o[4] = { Observable<bool>(false), Observable<bool>(false),
                                  Observable<bool>(false), Observable<bool>(false) };
        Radio* r[4] = { nullptr, nullptr, nullptr, nullptr };
        const wchar_t* names[4] = { L"A", L"B", L"C", L"D" };
        for (int i = 0; i < 4; ++i) {
            r[i] = new Radio(Radio::Options{
                .text = names[i],
                .groupStart = (i == 0 || i == 2),
                .bindValue = &o[i] });
            root->Add(std::unique_ptr<Radio>(r[i]));
        }
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        for (int i = 0; i < 4; ++i)
            std::printf("  r%d WS_GROUP=%d\n", i, (int)HasGroup(r[i]->hwnd));

        // Click A, then C. Both must stay checked — they are in
        // DIFFERENT groups.
        ::SendMessageW(r[0]->hwnd, BM_CLICK, 0, 0);
        Pump(150);
        ::SendMessageW(r[2]->hwnd, BM_CLICK, 0, 0);
        Pump(200);

        std::printf("  native: a=%d b=%d c=%d d=%d\n",
                    (int)NativeChecked(r[0]->hwnd), (int)NativeChecked(r[1]->hwnd),
                    (int)NativeChecked(r[2]->hwnd), (int)NativeChecked(r[3]->hwnd));
        std::printf("  model:  a=%d b=%d c=%d d=%d\n",
                    (int)o[0].get(), (int)o[1].get(), (int)o[2].get(), (int)o[3].get());

        check(NativeChecked(r[0]->hwnd), "NATIVE: A is still checked");
        check(NativeChecked(r[2]->hwnd), "NATIVE: C is still checked");
        check(o[0].get() && o[2].get(), "the model holds both group starts");
        check(!o[1].get() && !o[3].get(), "the model holds neither sibling");
    }

    std::printf("\n=== 3. clicking B clears A (same group) ===\n");
    {
        Window window;
        window.title = L"same group";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        Observable<bool> aObs(false), bObs(false);
        auto* ra = new Radio(Radio::Options{ .text = L"A", .groupStart = true,
                                            .bindValue = &aObs });
        auto* rb = new Radio(Radio::Options{ .text = L"B", .bindValue = &bObs });
        root->Add(std::unique_ptr<Radio>(ra));
        root->Add(std::unique_ptr<Radio>(rb));
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        ::SendMessageW(ra->hwnd, BM_CLICK, 0, 0);
        Pump(150);
        ::SendMessageW(rb->hwnd, BM_CLICK, 0, 0);
        Pump(200);

        std::printf("  native: a=%d b=%d | model: a=%d b=%d\n",
                    (int)NativeChecked(ra->hwnd), (int)NativeChecked(rb->hwnd),
                    (int)aObs.get(), (int)bObs.get());
        check(!NativeChecked(ra->hwnd), "NATIVE: A was unchecked");
        check(NativeChecked(rb->hwnd), "NATIVE: B is checked");
        check(!aObs.get() && bObs.get(), "the model agrees with the screen");
    }

    std::printf("\n%s (%d failure(s))\n",
                failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
