// Does the body's CONTENT actually change when the body is replaced at
// runtime?
//
// The window COUNT was already right before the fix — the OLD window was
// still there, showing the OLD content, and the new body had no window at
// all. So the count alone is not a sufficient check.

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

// The text of the single child window of `parent`.
static std::wstring ChildText(HWND parent) {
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

static std::unique_ptr<Widget> MakeBody(const std::wstring& label) {
    auto body = std::make_unique<VStack>();
    auto lbl = std::make_unique<Label>();
    lbl->text = label;
    body->Add(std::move(lbl));
    return body;
}

// A tab page with a labelled body.
static TabPage MakePage(const std::wstring& title, const std::wstring& label) {
    TabPage p;
    p.title = title;
    p.body = MakeBody(label);
    return p;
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

        check(ChildText(v->hwnd) == L"FIRST",
              "the group box shows the first body");

        v->body = MakeBody(L"SECOND");
        app.syncAll(*app.windows.back());
        check(ChildText(v->hwnd) == L"SECOND",
              "the group box shows the NEW body after the replacement");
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

        check(ChildText(v->viewport) == L"FIRST",
              "the scroll view shows the first body");

        v->body = MakeBody(L"SECOND");
        app.syncAll(*app.windows.back());
        check(ChildText(v->viewport) == L"SECOND",
              "the scroll view shows the NEW body after the replacement");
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

        check(ChildText(v->hwnd) == L"FIRST",
              "the pager shows the first content");

        v->content = MakeBody(L"SECOND");
        app.syncAll(*app.windows.back());
        check(ChildText(v->hwnd) == L"SECOND",
              "the pager shows the NEW content after the replacement");
        check(v->content->children[0]->hwnd != nullptr,
              "the new content's label has a native window");
    }

    // Replacing a SINGLE tab's body must work too — the strip does not
    // change, so the strip-rebuild path does not run.
    {
        std::printf("TabControl_::tabs[i].body\n");
        auto tc = std::make_unique<TabControl_>();
        tc->tabs.push_back(MakePage(L"First", L"page one"));

        auto root = std::make_unique<VStack>();
        root->Add(std::move(tc));
        Window w; w.title = L"tc"; w.size = { 500, 300 }; w.content = std::move(root);
        w.show(app);
        auto* v = dynamic_cast<TabControl_*>(app.windows.back()->root->children[0].get());

        check(ChildText(v->hwnd) == L"page one",
              "the tab shows the first page");

        // Replace ONLY the body, keeping the title.
        v->tabs[0].title = L"First";
        v->tabs[0].body = MakeBody(L"page two");
        app.syncAll(*app.windows.back());

        check((int)::SendMessageW(v->hwnd, TCM_GETITEMCOUNT, 0, 0) == 1,
              "the strip still has one tab");
        check(ChildText(v->hwnd) == L"page two",
              "the tab shows the NEW body");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
