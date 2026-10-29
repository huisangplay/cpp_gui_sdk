// Replacing TabControl_::tabs must not leave the OLD bodies' windows behind.
//
// A tab body is a widget tree whose windows live UNDER the tab control's
// own hwnd. The Application owns those windows and destroys them at
// teardown, so a body that is DISCARDED leaves its windows behind: they
// stay in the window tree and stay VISIBLE, floating over whatever
// replaced them.
//
// Replacing `tabs` wholesale is exactly that case — the old TabPage
// objects (and their bodies) are destroyed by the vector assignment, but
// their windows survived.
//
// Measured before the fix: after replacing one tab with three, the tab
// control had FOUR visible child windows instead of three, and the old
// page's label was still on screen.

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

// Every child window of the tab control, and how many of them are visible.
struct ChildStats { int total = 0; int visible = 0; };
static ChildStats CountChildren(HWND parent) {
    ChildStats st;
    ::EnumChildWindows(parent, [](HWND h, LPARAM lp) -> BOOL {
        auto* s = reinterpret_cast<ChildStats*>(lp);
        ++s->total;
        if (IsWindowVisible(h)) ++s->visible;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&st));
    return st;
}

static TabPage MakePage(const std::wstring& title, const std::wstring& label) {
    TabPage p;
    p.title = title;
    auto body = std::make_unique<VStack>();
    auto lbl = std::make_unique<Label>();
    lbl->text = label;
    body->Add(std::move(lbl));
    p.body = std::move(body);
    return p;
}

int main() {
    Application app;

    auto tc = std::make_unique<TabControl_>();
    tc->tabs.push_back(MakePage(L"First", L"page one"));

    auto root = std::make_unique<VStack>();
    root->Add(std::move(tc));
    Window w; w.title = L"tc"; w.size = { 500, 300 }; w.content = std::move(root);
    w.show(app);
    auto* v = dynamic_cast<TabControl_*>(app.windows.back()->root->children[0].get());

    const ChildStats before = CountChildren(v->hwnd);
    check(before.total == 1,
          "the tab control has one child window (the first page's label)");
    check(before.visible == 1,
          "the first page's label is visible");

    // Replace the tabs wholesale: three instead of one.
    {
        std::vector<TabPage> fresh;
        for (int i = 0; i < 3; ++i) {
            fresh.push_back(MakePage(L"Tab" + std::to_wstring(i),
                                     L"page " + std::to_wstring(i)));
        }
        v->tabs = std::move(fresh);
    }
    app.syncAll(*app.windows.back());

    check((int)::SendMessageW(v->hwnd, TCM_GETITEMCOUNT, 0, 0) == 3,
          "the native strip has the three new tabs");

    const ChildStats after = CountChildren(v->hwnd);
    std::printf("      children: %d (was %d), visible: %d\n",
                after.total, before.total, after.visible);
    check(after.total == 3,
          "the tab control has exactly one child window per new page "
          "(the old page's window was destroyed)");
    check(after.visible == 1,
          "only the SELECTED page's label is visible");

    // The old page's window must be gone, not merely hidden.
    {
        // The old label's HWND is not reachable any more, so the check is
        // on the COUNT: three pages, three windows, no leftovers.
        check(after.total == 3,
              "no orphaned window is left behind by the replaced page");
    }

    // Removing a tab must remove its window too.
    v->RemoveTab(1);
    app.syncAll(*app.windows.back());
    {
        const ChildStats s = CountChildren(v->hwnd);
        std::printf("      children after RemoveTab: %d\n", s.total);
        check(s.total == 2,
              "removing a tab removes its body's window");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
