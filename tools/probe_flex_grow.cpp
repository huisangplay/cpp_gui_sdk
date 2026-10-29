// Does a caller's setFlexGrow() hint survive a layout pass?
//
// The layout engine distributes leftover space proportionally to the
// children's grow hints:
//
//   extra = freeSpace * (child->growX_ / totalGrow);
//
// So a child only receives any of the leftover space if its growX_ is
// positive. The hint is set by the CALLER via setFlexGrow().
//
// But every widget's OnMeasure used to start with:
//
//   growX_ = 0; growY_ = 0;
//
// which is the widget's own DEFAULT ("I don't want to stretch") — but it
// ran unconditionally, so it also WIPED the caller's hint. By the time
// the parent stack's arrange pass read growX_, the caller's request was
// already gone: the widget got none of the leftover space, and the
// request vanished without a trace.
//
// The fix splits the two:
//   * callerGrowX_  — what the CALLER asked for. Never overwritten.
//   * defaultGrowX_ — what the WIDGET wants. Set by its OnMeasure.
//   * growX_         — the EFFECTIVE hint: the larger of the two.
//
// So the tests are:
//   1. a caller's setFlexGrow() survives the layout pass;
//   2. the widget actually RECEIVES the leftover space;
//   3. the widget's own default still works (a Button with expandWidth
//      still expands) — the fix must not break the defaults;
//   4. the ratio is honoured (1 : 3 gives about three times as much).

#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <cmath>
#include <memory>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    Application app;

    std::printf("a caller's setFlexGrow survives the layout pass\n");
    {
        auto root = std::make_unique<HStack>();
        auto a = std::make_unique<Label>();
        a->text = L"a";
        a->setFlexGrow(2.0);
        Label* ra = a.get();
        root->Add(std::move(a));

        Window w; w.title = L"grow"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);

        std::printf("    growX_ after layout = %g (expected 2)\n", ra->growX_);
        check(std::fabs(ra->growX_ - 2.0) < 0.001,
              "the caller's grow hint survived the layout pass");
    }

    std::printf("\nthe widget actually receives the leftover space\n");
    {
        auto root = std::make_unique<HStack>();
        auto a = std::make_unique<Label>();
        a->text = L"a";
        auto b = std::make_unique<Label>();
        b->text = L"b";
        a->setFlexGrow(1.0);
        Label* ra = a.get();
        Label* rb = b.get();
        root->Add(std::move(a), std::move(b));

        Window w; w.title = L"grow2"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);

        std::printf("    a: %.1f wide (grow %.0f)\n", ra->bounds_.w, ra->growX_);
        std::printf("    b: %.1f wide (grow %.0f)\n", rb->bounds_.w, rb->growX_);

        // The row is 400 DIPs wide. 'a' asked to grow, 'b' did not, so 'a'
        // takes the leftover space and 'b' stays at its natural width.
        check(ra->bounds_.w > rb->bounds_.w,
              "the child that asked to grow is wider than the one that did not");
        check(rb->growX_ == 0,
              "the child that did not ask to grow has no hint");
    }

    std::printf("\nthe ratio is honoured (1 : 3)\n");
    {
        auto root = std::make_unique<HStack>();
        auto a = std::make_unique<Label>();
        a->text = L"a";
        auto b = std::make_unique<Label>();
        b->text = L"b";
        a->setFlexGrow(1.0);
        b->setFlexGrow(3.0);
        Label* ra = a.get();
        Label* rb = b.get();
        root->Add(std::move(a), std::move(b));

        Window w; w.title = L"grow3"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);

        const double extraA = ra->bounds_.w - ra->prefW_;
        const double extraB = rb->bounds_.w - rb->prefW_;
        std::printf("    a: %.1f wide (extra %.1f)\n", ra->bounds_.w, extraA);
        std::printf("    b: %.1f wide (extra %.1f)\n", rb->bounds_.w, extraB);
        check(extraB > extraA * 2.5,
              "the 3 : 1 child got roughly three times the extra space");
    }

    std::printf("\nthe widget's OWN default still works\n");
    {
        auto root = std::make_unique<HStack>();
        auto b = std::make_unique<Button>();
        b->text = L"ok";
        b->expandWidth = true;
        Button* rb = b.get();
        root->Add(std::move(b));

        Window w; w.title = L"expand"; w.size = { 400, 300 }; w.content = std::move(root);
        w.show(app);

        std::printf("    growX_ after layout = %g (expected 1)\n", rb->growX_);
        check(std::fabs(rb->growX_ - 1.0) < 0.001,
              "a Button with expandWidth still expands");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
