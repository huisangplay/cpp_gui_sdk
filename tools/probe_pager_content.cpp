// probe_pager_content — the Pager's content must still be laid out, exactly
// once, after removing the duplicated arrange.
//
// Pager is a body-owning container like GroupBox / TabControl / ScrollView, so
// Application::layoutRoot's container-body pass is the single authority for its
// content rectangle. Pager_::OnArrange ALSO arranged its content, with the same
// rect — so the layout was correct but every content subtree was measured twice
// per frame, and the comment in layoutRoot ("Pager_::OnArrange does not lay it
// out itself") was simply false.
//
// Deleting the duplicate is only safe if the body pass really does cover Pager.
// This probe proves it from the outside: it arranges a real window and checks
// that the content widgets ended up at the size the Pager's client area implies,
// not at whatever they measured themselves to be.
#include "gui.hpp"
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

    std::printf("a Pager's content is laid out to fill it\n");

    // Content with a wide natural preference, so "was it arranged" is
    // observable: if nothing arranged it, it keeps its preferred size.
    auto content = std::make_unique<VStack>();
    auto* inner = new Label(Label::Options{ .text = L"pager content" });
    content->Add(std::unique_ptr<Label>(inner));

    auto pager = std::make_unique<Pager>();
    pager->fixedWidth = 300;
    pager->fixedHeight = 150;
    Pager_* rawPager = pager.get();
    pager->content = std::move(content);

    auto root = std::make_unique<VStack>();
    root->Add(std::move(pager));

    Window w;
    w.title = L"pager"; w.size = { 500, 300 }; w.content = std::move(root);
    w.show(app);

    app.layoutRoot(*app.windows.front());

    check(rawPager->hwnd != nullptr, "the Pager created its native window");
    check(rawPager->content != nullptr, "the Pager kept its content");

    if (rawPager->content) {
        Widget& c = *rawPager->content;
        std::printf("    (pager bounds %.1fx%.1f, content bounds %.1fx%.1f at %.1f,%.1f)\n",
                    rawPager->bounds_.w, rawPager->bounds_.h,
                    c.bounds_.w, c.bounds_.h, c.bounds_.x, c.bounds_.y);

        check(c.bounds_.w > 0 && c.bounds_.h > 0,
              "the content has a non-empty rect");
        // The body pass hands the content the Pager's full bounds, at the
        // Pager's local origin.
        check(std::fabs(c.bounds_.x) < 0.001 && std::fabs(c.bounds_.y) < 0.001,
              "the content sits at the Pager's local origin");
        check(std::fabs(c.bounds_.w - rawPager->bounds_.w) < 0.001 &&
              std::fabs(c.bounds_.h - rawPager->bounds_.h) < 0.001,
              "the content fills the Pager's bounds");
    }

    std::printf("\nthe content's own children are arranged too\n");
    {
        int placed = 0, total = 0;
        if (rawPager->content) {
            detail::WalkDeep(rawPager->content.get(), [&](Widget& wd) {
                ++total;
                if (wd.bounds_.w > 0 || wd.hwnd) ++placed;
            });
        }
        std::printf("    (%d of %d content widgets have geometry)\n", placed, total);
        check(total > 1, "the content has a subtree, not a single node");
        check(placed == total, "every widget in the content subtree was arranged");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
