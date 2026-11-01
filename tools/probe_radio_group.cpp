// Bug-hunt probe #4: radio groups and model agreement.
//
// A radio group has TWO representations: the native Win32 radio buttons
// and the SDK's `checked` field on each Radio. Win32 clears the
// siblings when the USER clicks; a programmatic change has to be
// cleared explicitly.
//
// `ClearSiblingsInGroup` does that — but it writes the sibling's
// `checked` field DIRECTLY. That means:
//
//   * the sibling's BOUND MODEL is never told, so the model still says
//     "this radio is selected" while the screen shows it unselected.
//
// That is the same class of defect as the stale-selection bug: the
// model and the screen disagree.
//
// The questions:
//
//   U. Does clicking one radio clear the other radios' MODELS?
//   V. Does a programmatic change clear the other radios' models?
//   W. Does the group boundary work (two independent groups)?
//   X. Does a bound radio that is cleared programmatically update its
//      model?
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-70s %s\n", what, ok ? "ok" : "FAILED");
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

// Click a native button by sending it a BM_CLICK.
void Click(HWND h) {
    ::SendMessageW(h, BM_CLICK, 0, 0);
}
} // namespace

int main() {
    Application app;

    std::printf("=== U. clicking one radio clears the other radios' models ===\n");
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
        Pump(400);

        // The user clicks B FIRST, then A.
        //
        // This is the case that matters: B's model is now true, and
        // clicking A has to take B back to false — in the field AND in
        // the model. A handler that clears only the field leaves the two
        // halves disagreeing.
        Click(rb->hwnd);
        Pump(200);
        check(bObs.get() == true, "the first click selected B");

        Click(ra->hwnd);
        Pump(200);

        std::printf("  a.model=%d b.model=%d | a.checked=%d b.checked=%d\n",
                    (int)aObs.get(), (int)bObs.get(),
                    (int)ra->checked, (int)rb->checked);
        check(aObs.get() == true, "the clicked radio's model says selected");
        check(ra->checked == true, "the clicked radio's field says selected");
        check(rb->checked == false, "the sibling's field says unselected");

        // The sibling's MODEL has to follow. This is the bug under test.
        check(bObs.get() == false,
              "the sibling's MODEL says unselected");
    }

    std::printf("\n=== V. a programmatic change clears the other radios' models ===\n");
    {
        Window window;
        window.title = L"radio2";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        Observable<bool> aObs(false), bObs(false);
        auto* ra = new Radio(Radio::Options{ .text = L"A", .bindValue = &aObs });
        auto* rb = new Radio(Radio::Options{ .text = L"B", .bindValue = &bObs });
        root->Add(std::unique_ptr<Radio>(ra));
        root->Add(std::unique_ptr<Radio>(rb));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        // The app moves the selection in code: B first (so B's model
        // becomes true), then A.
        rb->SetChecked(true);
        Pump(200);
        check(bObs.get() == true, "the first programmatic select picked B");

        ra->SetChecked(true);
        Pump(200);

        std::printf("  a.model=%d b.model=%d | a.checked=%d b.checked=%d\n",
                    (int)aObs.get(), (int)bObs.get(),
                    (int)ra->checked, (int)rb->checked);
        check(rb->checked == true || ra->checked == true, "one radio is selected");
        check(ra->checked == true, "the selected radio's field says selected");
        check(rb->checked == false, "the sibling's field says unselected");
        check(bObs.get() == false,
              "the sibling's MODEL says unselected");
        check(aObs.get() == true, "the selected radio's model says selected");
    }

    std::printf("\n=== W. two independent groups do not cancel each other ===\n");
    {
        Window window;
        window.title = L"groups";
        window.size = { 400, 300 };
        auto root = std::make_unique<VStack>();

        Observable<bool> mObs(false), fObs(false), yObs(false), nObs(false);
        auto* m = new Radio(Radio::Options{ .text = L"Male", .groupStart = true,
                                            .bindValue = &mObs });
        auto* f = new Radio(Radio::Options{ .text = L"Female", .bindValue = &fObs });
        auto* y = new Radio(Radio::Options{ .text = L"Yes", .groupStart = true,
                                            .bindValue = &yObs });
        auto* n = new Radio(Radio::Options{ .text = L"No", .bindValue = &nObs });
        root->Add(std::unique_ptr<Radio>(m));
        root->Add(std::unique_ptr<Radio>(f));
        root->Add(std::unique_ptr<Radio>(y));
        root->Add(std::unique_ptr<Radio>(n));
        window.content = std::move(root);
        window.show(app);
        Pump(400);

        // Pick "Female" and "No" — two different groups, both must stay.
        //
        // The order matters: picking "Female" first makes her model
        // true, and then picking "Male" has to clear it WITHOUT touching
        // the second group.
        f->SetChecked(true);
        Pump(200);
        check(fObs.get() == true, "the first pick selected Female");

        m->SetChecked(true);
        Pump(200);
        n->SetChecked(true);
        Pump(200);

        std::printf("  m=%d f=%d y=%d n=%d\n", (int)mObs.get(), (int)fObs.get(),
                    (int)yObs.get(), (int)nObs.get());
        // Group 1 holds "Male" (Female was cleared by it).
        // Group 2 holds "No" ("Yes" was cleared by it).
        check(mObs.get() == true, "group 1 keeps its selection");
        check(nObs.get() == true, "group 2 keeps its selection");
        check(fObs.get() == false, "group 1's other radio is clear");
        check(yObs.get() == false, "group 2's other radio is clear");
        check(m->checked == true && f->checked == false,
              "group 1's fields agree");
        check(n->checked == true && y->checked == false,
              "group 2's fields agree");
    }

    std::printf("\n=== X. a bound radio that is cleared updates its model ===\n");
    {
        Observable<bool> obs(true);
        Radio r(Radio::Options{ .text = L"R", .bindValue = &obs });
        // The binding applies the model's value, so the radio starts
        // checked.
        check(r.checked == true, "the radio starts checked, from the model");
        // The app clears it in code.
        r.SetChecked(false);
        check(obs.get() == false,
              "clearing a bound radio reaches the model");
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
