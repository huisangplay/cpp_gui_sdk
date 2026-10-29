// Every container that OWNS a child widget tree must handle the tree being
// REPLACED at runtime.
//
// The Application owns the native windows and destroys them at teardown, so
// a body that is DISCARDED leaves its windows behind: they stay in the
// window tree and stay VISIBLE, floating over whatever replaced them.
//
// And the creation pass only runs once (at WM_CREATE time), so a body
// ASSIGNED later has no native window at all and never appears.
//
// Measured before the fix (a GroupBox whose body was replaced at runtime):
//
//     children of the group box: 1 -> 1
//     the surviving window still said "FIRST"
//     the model label's hwnd was null
//
// — the old page was still on screen and the new one was never shown.
//
// This probe walks EVERY container that owns a child tree and checks the
// same two things: the old window is gone, and the new content is what is
// on screen.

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

// The text of the first child window of `parent` ("" if there is none).
static std::wstring FirstChildText(HWND parent) {
    std::wstring out;
    ::EnumChildWindows(parent, [](HWND h, LPARAM lp) -> BOOL {
        auto* s = reinterpret_cast<std::wstring*>(lp);
        wchar_t buf[256] = {};
        GetWindowTextW(h, buf, 256);
        if (s->empty()) *s = buf;
        return FALSE;   // first child only
    }, reinterpret_cast<LPARAM>(&out));
    return out;
}

static int ChildCount(HWND parent) {
    int n = 0;
    ::EnumChildWindows(parent, [](HWND, LPARAM lp) -> BOOL {
        ++*reinterpret_cast<int*>(lp);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&n));
    return n;
}

static std::unique_ptr<Widget> MakeBody(const std::wstring& label) {
    auto body = std::make_unique<VStack>();
    auto lbl = std::make_unique<Label>();
    lbl->text = label;
    body->Add(std::move(lbl));
    return body;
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

        check(FirstChildText(v->hwnd) == L"FIRST",
              "the group box shows the first body");

        v->body = MakeBody(L"SECOND");
        app.syncAll(*app.windows.back());
        check(FirstChildText(v->hwnd) == L"SECOND",
              "the group box shows the NEW body after the replacement");
        check(ChildCount(v->hwnd) == 1,
              "the old body's window was destroyed (no orphan)");
        check(v->body->children[0]->hwnd != nullptr,
              "the new body's label has a native window");
    }

    // ── ScrollView_::body ──────────────────────────────────────────────
    {
        std::printf("ScrollView_::body\n");
        auto sv = std::make_unique<ScrollView_>();
        sv->body = MakeBody(L"FIRST");

        auto root = std::make_unique<VStack>();
        root->Add(std::move(sv));
        Window w; w.title = L"sv"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<ScrollView_*>(app.windows.back()->root->children[0].get());

        check(FirstChildText(v->viewport) == L"FIRST",
              "the scroll view shows the first body");

        v->body = MakeBody(L"SECOND");
        app.syncAll(*app.windows.back());
        check(FirstChildText(v->viewport) == L"SECOND",
              "the scroll view shows the NEW body after the replacement");
        check(ChildCount(v->viewport) == 1,
              "the old body's window was destroyed (no orphan)");
        check(v->body->children[0]->hwnd != nullptr,
              "the new body's label has a native window");
    }

    // ── Pager_::content ────────────────────────────────────────────────
    {
        std::printf("Pager_::content\n");
        auto pg = std::make_unique<Pager_>();
        pg->content = MakeBody(L"FIRST");

        auto root = std::make_unique<VStack>();
        root->Add(std::move(pg));
        Window w; w.title = L"pg"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<Pager_*>(app.windows.back()->root->children[0].get());

        check(FirstChildText(v->hwnd) == L"FIRST",
              "the pager shows the first content");

        v->content = MakeBody(L"SECOND");
        app.syncAll(*app.windows.back());
        check(FirstChildText(v->hwnd) == L"SECOND",
              "the pager shows the NEW content after the replacement");
        check(ChildCount(v->hwnd) == 1,
              "the old content's window was destroyed (no orphan)");
        check(v->content->children[0]->hwnd != nullptr,
              "the new content's label has a native window");
    }

    // ── TabControl_::tabs (the whole vector) ──────────────────────────
    {
        std::printf("TabControl_::tabs\n");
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

        check(ChildCount(v->hwnd) == 1,
              "the tab control has one child window (the first page)");

        {
            std::vector<TabPage> fresh;
            for (int i = 0; i < 3; ++i) {
                TabPage p;
                p.title = L"Tab" + std::to_wstring(i);
                p.body = MakeBody(L"page " + std::to_wstring(i));
                fresh.push_back(std::move(p));
            }
            v->tabs = std::move(fresh);
        }
        app.syncAll(*app.windows.back());

        check((int)::SendMessageW(v->hwnd, TCM_GETITEMCOUNT, 0, 0) == 3,
              "the native strip has the three new tabs");
        check(ChildCount(v->hwnd) == 3,
              "one child window per new page — the old page's window is gone");
    }

    // ── TabControl_::tabs[i].body (a single page) ─────────────────────
    {
        std::printf("TabControl_::tabs[i].body\n");
        auto tc = std::make_unique<TabControl_>();
        {
            TabPage p; p.title = L"First"; p.body = MakeBody(L"page one");
            tc->tabs.push_back(std::move(p));
        }

        auto root = std::make_unique<VStack>();
        root->Add(std::move(tc));
        Window w; w.title = L"tc2"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<TabControl_*>(app.windows.back()->root->children[0].get());

        check(FirstChildText(v->hwnd) == L"page one",
              "the tab shows the first page");

        // Replace ONLY the body, keeping the title — the strip does not
        // change, so the strip-rebuild path does not run.
        v->tabs[0].body = MakeBody(L"page two");
        app.syncAll(*app.windows.back());

        check((int)::SendMessageW(v->hwnd, TCM_GETITEMCOUNT, 0, 0) == 1,
              "the strip still has one tab");
        check(FirstChildText(v->hwnd) == L"page two",
              "the tab shows the NEW body");
        check(ChildCount(v->hwnd) == 1,
              "the old page's window was destroyed (no orphan)");
    }

    // ── Rebar_::bands ──────────────────────────────────────────────────
    {
        std::printf("Rebar_::bands\n");
        auto rb = std::make_unique<Rebar_>();
        {
            RebarBand b; b.title = L"One";
            auto lbl = std::make_unique<Label>(); lbl->text = L"first";
            b.child = std::move(lbl);
            rb->bands.push_back(std::move(b));
        }

        auto root = std::make_unique<VStack>();
        root->Add(std::move(rb));
        Window w; w.title = L"rb"; w.size = { 600, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<Rebar_*>(app.windows.back()->root->children[0].get());

        check(ChildCount(v->hwnd) == 1,
              "the rebar has one child window (the band's label)");

        {
            std::vector<RebarBand> fresh;
            for (int i = 0; i < 2; ++i) {
                RebarBand b;
                b.title = L"Band" + std::to_wstring(i);
                auto lbl = std::make_unique<Label>();
                lbl->text = L"band " + std::to_wstring(i);
                b.child = std::move(lbl);
                fresh.push_back(std::move(b));
            }
            v->bands = std::move(fresh);
        }
        app.syncAll(*app.windows.back());

        check((int)::SendMessageW(v->hwnd, RB_GETBANDCOUNT, 0, 0) == 2,
              "the native rebar has the two new bands");
        check(ChildCount(v->hwnd) == 2,
              "one child window per band — the old band's window is gone");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
