// Where does the SECOND layout pass come from?
//
// Adding a widget to a live tree measures it TWICE. The SDK is supposed
// to run ONE layout pass per batch (detail::BeginBatch / EndBatch).
//
// So: count the measures with the batch machinery DISABLED, and then
// with it enabled, and print where the extra one comes from.
//
// The suspicion is that `relayout` runs `layoutRoot` and then `syncAll`,
// and the sync pass triggers something that lays out again — or that the
// window's own WM_SIZE handler runs a layout while the batch is still
// open.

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

    auto root = std::make_unique<VStack>();
    Window w; w.title = L"batch"; w.size = { 600, 400 }; w.content = std::move(root);
    w.show(app);
    auto* stack = dynamic_cast<VStack*>(app.windows.back()->root);

    // A widget that is ALREADY in the tree, to see whether the extra pass
    // re-measures the WHOLE tree or just the new widget.
    auto probe = std::make_unique<CountingWidget>();
    CountingWidget* rp = probe.get();
    stack->Add(std::move(probe));

    std::printf("after adding the probe: probe measured %d times\n", rp->measures);

    rp->measures = 0;
    app.layoutRoot(*app.windows.back());
    std::printf("one explicit layoutRoot: probe measured %d times\n", rp->measures);

    rp->measures = 0;
    app.syncAll(*app.windows.back());
    std::printf("one explicit syncAll: probe measured %d times\n", rp->measures);

    rp->measures = 0;
    app.relayout(stack);
    std::printf("one explicit relayout: probe measured %d times\n", rp->measures);

    // Now add a second widget and watch.
    rp->measures = 0;
    auto a = std::make_unique<CountingWidget>();
    CountingWidget* ra = a.get();
    stack->Add(std::move(a));
    std::printf("after Add: probe=%d, new=%d\n", rp->measures, ra->measures);
    check(ra->measures == 1, "the new widget is measured once");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
