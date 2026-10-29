// Is a body that was REPLACED at runtime laid out correctly?
//
// The windows are created (see probe_container_replace), but a window at
// (0,0) with no size is not a laid-out window. The replacement has to go
// through the layout pass, not just the creation pass.
//
// This checks the GEOMETRY: the new label has to sit inside its
// container's body region, not at the origin.
//
// It also checks the AUTOMATIC case: a plain `app.syncAll(...)` — what a
// user does after changing the model — has to lay the new body out too.
// The replacement is discovered DURING the sync pass, so the pass that
// found it has already run the layout; the body has to be laid out by the
// pass that follows.

#include "../gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

static std::unique_ptr<Widget> MakeBody(const std::wstring& label) {
    auto body = std::make_unique<VStack>();
    auto lbl = std::make_unique<Label>();
    lbl->text = label;
    body->Add(std::move(lbl));
    return body;
}

// The window rect of a widget, in physical pixels.
static void RectOf(HWND h, long& x, long& y, long& w, long& hgt) {
    RECT r{};
    GetWindowRect(h, &r);
    x = r.left; y = r.top;
    w = r.right - r.left;
    hgt = r.bottom - r.top;
}

int main() {
    Application app;

    // ── GroupBox_::body ────────────────────────────────────────────────
    {
        std::printf("GroupBox_::body\n");
        auto gb = std::make_unique<GroupBox_>();
        gb->title = L"Group";
        gb->body = MakeBody(L"FIRST");

        auto root = std::make_unique<VStack>();
        root->Add(std::move(gb));
        Window w; w.title = L"gb"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<GroupBox_*>(app.windows.back()->root->children[0].get());

        // The first body was laid out at creation time.
        long x0, y0, w0, h0;
        RectOf(v->body->children[0]->hwnd, x0, y0, w0, h0);
        std::printf("      first label rect: (%ld,%ld %ldx%ld)\n", x0, y0, w0, h0);
        check(w0 > 0 && h0 > 0, "the first label has a real size");

        v->body = MakeBody(L"SECOND");

        // The plain sync pass — what a caller does after changing the
        // model. No explicit relayout.
        app.syncAll(*app.windows.back());

        long x1, y1, w1, h1;
        RectOf(v->body->children[0]->hwnd, x1, y1, w1, h1);
        std::printf("      new label rect:   (%ld,%ld %ldx%ld)\n", x1, y1, w1, h1);
        check(w1 > 0 && h1 > 0, "the new label has a real size (it was laid out)");
        check(x1 == x0 && y1 == y0,
              "the new label sits at the same place the old one did");
    }

    // ── TabControl_::tabs[i].body ─────────────────────────────────────
    {
        std::printf("TabControl_::tabs[i].body\n");
        auto tc = std::make_unique<TabControl_>();
        {
            TabPage p; p.title = L"First"; p.body = MakeBody(L"page one");
            tc->tabs.push_back(std::move(p));
        }

        auto root = std::make_unique<VStack>();
        root->Add(std::move(tc));
        Window w; w.title = L"tc"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<TabControl_*>(app.windows.back()->root->children[0].get());

        long x0, y0, w0, h0;
        RectOf(v->tabs[0].body->children[0]->hwnd, x0, y0, w0, h0);

        v->tabs[0].body = MakeBody(L"page two");
        app.syncAll(*app.windows.back());

        long x1, y1, w1, h1;
        RectOf(v->tabs[0].body->children[0]->hwnd, x1, y1, w1, h1);
        std::printf("      first label: (%ld,%ld %ldx%ld)\n", x0, y0, w0, h0);
        std::printf("      new label:   (%ld,%ld %ldx%ld)\n", x1, y1, w1, h1);
        check(w1 > 0 && h1 > 0, "the new page's label has a real size (it was laid out)");
        check(x1 == x0 && y1 == y0,
              "the new page's label sits at the same place the old one did");
    }

    // ── ScrollView_::body ─────────────────────────────────────────────
    {
        std::printf("ScrollView_::body\n");
        auto sv = std::make_unique<ScrollView_>();
        sv->body = MakeBody(L"FIRST");

        auto root = std::make_unique<VStack>();
        root->Add(std::move(sv));
        Window w; w.title = L"sv"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<ScrollView_*>(app.windows.back()->root->children[0].get());

        long x0, y0, w0, h0;
        RectOf(v->body->children[0]->hwnd, x0, y0, w0, h0);
        std::printf("      first label rect: (%ld,%ld %ldx%ld)\n", x0, y0, w0, h0);

        v->body = MakeBody(L"SECOND");
        app.syncAll(*app.windows.back());

        long x1, y1, w1, h1;
        RectOf(v->body->children[0]->hwnd, x1, y1, w1, h1);
        std::printf("      new label rect:   (%ld,%ld %ldx%ld)\n", x1, y1, w1, h1);
        check(w1 > 0 && h1 > 0, "the new label has a real size (it was laid out)");
    }

    // ── Pager_::content ───────────────────────────────────────────────
    {
        std::printf("Pager_::content\n");
        auto pg = std::make_unique<Pager_>();
        pg->content = MakeBody(L"FIRST");

        auto root = std::make_unique<VStack>();
        root->Add(std::move(pg));
        Window w; w.title = L"pg"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<Pager_*>(app.windows.back()->root->children[0].get());

        long x0, y0, w0, h0;
        RectOf(v->content->children[0]->hwnd, x0, y0, w0, h0);
        std::printf("      first label rect: (%ld,%ld %ldx%ld)\n", x0, y0, w0, h0);

        v->content = MakeBody(L"SECOND");
        app.syncAll(*app.windows.back());

        long x1, y1, w1, h1;
        RectOf(v->content->children[0]->hwnd, x1, y1, w1, h1);
        std::printf("      new label rect:   (%ld,%ld %ldx%ld)\n", x1, y1, w1, h1);
        check(w1 > 0 && h1 > 0, "the new label has a real size (it was laid out)");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
