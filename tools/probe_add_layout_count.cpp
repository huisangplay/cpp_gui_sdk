// How many LAYOUT passes does adding a widget at runtime trigger?
//
// The SDK batches layout: `Add(a, b, c)` should trigger ONE layout pass,
// not three.
//
// The batching guard is `detail::g_batchDepth` / `g_batchParent`:
// `BeginBatch()` / `EndBatch()` bracket the adds, and `EndBatch()` runs
// `OnChildrenAdded(parent)` — the single layout pass — when the depth
// returns to zero.
//
// So the question is: does `Add(std::unique_ptr<Widget>)` — the overload
// that takes an already-built pointer — respect the batch, and does it
// trigger ONE layout pass?
//
// The count is observable: a widget whose OnMeasure counts how often it
// was measured. One layout pass measures it once.

#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

// A widget that records how often it is measured.
struct CountingWidget : Widget {
    int measures = 0;
    const wchar_t* kind() const override { return L"CountingWidget"; }
    Size OnMeasure(Size avail) override {
        ++measures;
        prefW_ = 40; prefH_ = 30;
        minW_ = prefW_; minH_ = prefH_;
        (void)avail;
        return { prefW_, prefH_ };
    }
    void OnArrange(Rect f) override { bounds_ = f; }
    void OnCreate(HWND, HINSTANCE) override {}
    void OnSync() override {}
};

int main() {
    Application app;

    // ── Add(a, b, c) — the variadic overload ───────────────────────────
    std::printf("Add(a, b, c) on a live tree\n");
    {
        auto root = std::make_unique<VStack>();
        Window w; w.title = L"batch"; w.size = { 600, 400 }; w.content = std::move(root);
        w.show(app);
        auto* stack = dynamic_cast<VStack*>(app.windows.back()->root);

        // Add three widgets that all report their measurements.
        auto a = std::make_unique<CountingWidget>();
        auto b = std::make_unique<CountingWidget>();
        auto c = std::make_unique<CountingWidget>();
        CountingWidget* ra = a.get();
        CountingWidget* rb = b.get();
        CountingWidget* rc = c.get();
        stack->Add(std::move(a), std::move(b), std::move(c));

        std::printf("    (measures: a=%d b=%d c=%d)\n", ra->measures, rb->measures, rc->measures);
        // One layout pass measures each widget once.
        check(ra->measures == 1 && rb->measures == 1 && rc->measures == 1,
              "Add(a, b, c) runs exactly ONE layout pass");
    }

    // ── Add(std::unique_ptr<Widget>) — the pointer overload ───────────
    std::printf("Add(std::unique_ptr<Widget>) on a live tree\n");
    {
        auto root = std::make_unique<VStack>();
        Window w; w.title = L"single"; w.size = { 600, 400 }; w.content = std::move(root);
        w.show(app);
        auto* stack = dynamic_cast<VStack*>(app.windows.back()->root);

        auto a = std::make_unique<CountingWidget>();
        CountingWidget* ra = a.get();
        std::unique_ptr<Widget> up = std::move(a);
        stack->Add(std::move(up));

        std::printf("    (measures: a=%d)\n", ra->measures);
        check(ra->measures == 1,
              "Add(unique_ptr) runs exactly ONE layout pass");
    }

    // ── Add(a) — a single variadic argument ───────────────────────────
    std::printf("Add(a) on a live tree\n");
    {
        auto root = std::make_unique<VStack>();
        Window w; w.title = L"one"; w.size = { 600, 400 }; w.content = std::move(root);
        w.show(app);
        auto* stack = dynamic_cast<VStack*>(app.windows.back()->root);

        auto a = std::make_unique<CountingWidget>();
        CountingWidget* ra = a.get();
        stack->Add(std::move(a));

        std::printf("    (measures: a=%d)\n", ra->measures);
        check(ra->measures == 1, "Add(a) runs exactly ONE layout pass");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
