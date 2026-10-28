// Checks that TabControl's public `selectedIndex` reaches the native
// control on a sync pass (DESIGN.md §12 — a one-directional OnSync turns
// half of a model's values into write-only fields).
//
// The tab selection is more than the strip highlight: the selected page's
// body has to become visible and the other pages' bodies have to be
// hidden. That is the part a user actually sees, so it is checked too.
//
// Also checked: the push is idempotent, a programmatic change fires no
// signal (DESIGN.md §3.6), and an out-of-range index is clamped.
#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static void check(bool ok, const char* name) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", name);
    if (!ok) ++g_fail;
}

int main() {
    Application app;

    std::printf("TabControl: a directly assigned selectedIndex reaches the control\n");
    {
        int selects = 0;
        auto tab = std::make_unique<TabControl_>();

        auto body1 = std::make_unique<VStack>();
        body1->Add(std::make_unique<Label>(Label::Options{ .text = L"page one" }));
        tab->tabs.push_back(TabPage{ L"One", std::move(body1) });

        auto body2 = std::make_unique<VStack>();
        body2->Add(std::make_unique<Label>(Label::Options{ .text = L"page two" }));
        tab->tabs.push_back(TabPage{ L"Two", std::move(body2) });

        tab->selectedIndex = 0;
        tab->onSelect.connect([&](const SelectEvent&) { ++selects; });

        auto root = std::make_unique<VStack>();
        root->Add(std::move(tab));
        Window w; w.title = L"tab-index"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* tc = dynamic_cast<TabControl_*>(app.windows.back()->root->children[0].get());
        if (!tc) { check(false, "tabcontrol found"); }
        else {
            LRESULT cur = ::SendMessageW(tc->hwnd, TCM_GETCURSEL, 0, 0);
            check(cur == 0, "the first tab is selected initially");

            tc->selectedIndex = 1;
            app.syncAll(*app.windows.back());
            cur = ::SendMessageW(tc->hwnd, TCM_GETCURSEL, 0, 0);
            check(cur == 1, "selectedIndex=1 reaches the native control");
            check(tc->selectedIndex == 1, "the model keeps the selection");
            check(selects == 0, "a programmatic change fires no onSelect");

            // The BODY of the selected page has to be visible, and the
            // other page's body has to be hidden — that is what the user
            // actually sees.
            auto* label1 = tc->tabs[0].body->children[0].get();
            auto* label2 = tc->tabs[1].body->children[0].get();
            check(label2->hwnd && ::IsWindowVisible(label2->hwnd),
                  "the selected page's body is visible");
            check(label1->hwnd && !::IsWindowVisible(label1->hwnd),
                  "the other page's body is hidden");

            // Idempotence: syncing again must not move anything.
            app.syncAll(*app.windows.back());
            cur = ::SendMessageW(tc->hwnd, TCM_GETCURSEL, 0, 0);
            check(cur == 1, "the selection survives repeated syncs");
            check(label2->hwnd && ::IsWindowVisible(label2->hwnd),
                  "the selected page's body is still visible");
            check(label1->hwnd && !::IsWindowVisible(label1->hwnd),
                  "the other page's body is still hidden");
        }
    }

    std::printf("\nTabControl: an out-of-range index is clamped\n");
    {
        auto tab = std::make_unique<TabControl_>();
        auto body1 = std::make_unique<VStack>();
        body1->Add(std::make_unique<Label>(Label::Options{ .text = L"one" }));
        tab->tabs.push_back(TabPage{ L"One", std::move(body1) });
        auto body2 = std::make_unique<VStack>();
        body2->Add(std::make_unique<Label>(Label::Options{ .text = L"two" }));
        tab->tabs.push_back(TabPage{ L"Two", std::move(body2) });

        auto root = std::make_unique<VStack>();
        root->Add(std::move(tab));
        Window w; w.title = L"tab-clamp"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* tc = dynamic_cast<TabControl_*>(app.windows.back()->root->children[0].get());
        if (!tc) { check(false, "tabcontrol found"); }
        else {
            tc->selectedIndex = 99;      // a tab that does not exist
            app.syncAll(*app.windows.back());
            LRESULT cur = ::SendMessageW(tc->hwnd, TCM_GETCURSEL, 0, 0);
            check(cur >= 0 && cur < (LRESULT)tc->tabs.size(),
                  "the native index points at a real tab");
            check(tc->selectedIndex == cur,
                  "the model agrees with the native index");
        }
    }

    if (g_fail == 0) std::printf("\nall checks passed\n");
    else std::printf("\n%d checks FAILED\n", g_fail);
    return g_fail ? 1 : 0;
}
