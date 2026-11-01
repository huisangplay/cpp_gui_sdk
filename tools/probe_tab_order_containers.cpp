// Bug probe: the Tab traversal reaches the controls that live inside the
// SDK's CONTAINERS.
//
// The traversal is rooted at the top-level window and walks it with
// GetNextDlgTabItem(), which only descends into a child that carries
// WS_EX_CONTROLPARENT. Every SDK container is a real HWND, so every one
// of them needs the bit:
//
//   * GroupBox       — a BUTTON
//   * ScrollView     — a STATIC viewport
//   * TabControl     — a SysTabControl32
//   * Rebar          — a RebarWindow32
//   * Pager          — a SysPager
//   * IpAddress      — a STATIC host
//
// A container that is missing the bit does not merely lose its own
// controls from the traversal — the traversal SKIPS the container
// entirely, so the user cannot Tab past it either.
//
// This probe builds one window per container type and checks that the
// control inside it is reachable.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-62s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

void pressTab() {
    HWND focus = ::GetFocus();
    if (!focus) return;
    ::PostMessageW(focus, WM_KEYDOWN, VK_TAB, 0);
    ::PostMessageW(focus, WM_KEYUP,   VK_TAB, 0);
    MSG msg;
    for (int i = 0; i < 150; ++i) {
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        ::Sleep(1);
    }
}

// A window with an Edit BEFORE the container and one AFTER it, plus a
// control inside the container. Tab must reach all three, in order.
template<class MakeContainer>
void scenario(const char* label, MakeContainer make) {
    Application app;
    auto root = std::make_unique<VStack>();

    auto before_h = std::make_unique<Edit>();
    auto* before = before_h.get();
    root->Add(std::move(before_h));

    auto inner_h = std::make_unique<Edit>();
    auto* inner = inner_h.get();

    auto tail_h = std::make_unique<Edit>();
    auto* tail = tail_h.get();

    auto container = make(std::unique_ptr<Widget>(inner_h.release()));
    root->Add(std::move(container));
    root->Add(std::move(tail_h));

    Window w;
    w.title = L"container tab";
    w.size  = { 400, 320 };
    w.content = std::move(root);
    w.show(app);

    std::printf("\n=== %s ===\n", label);

    // The Edit inside the container is the one that matters: reach it.
    ::SetFocus(before->hwnd);
    pressTab();
    check(::GetFocus() == inner->hwnd,
          "Tab reaches the control INSIDE the container");
    pressTab();
    check(::GetFocus() == tail->hwnd,
          "Tab steps OUT of the container to the control after it");
}
} // namespace

int main() {
    // ── a GroupBox ──────────────────────────────────────────────────────
    scenario("GroupBox", [](std::unique_ptr<Widget> inner) {
        auto gb = std::make_unique<GroupBox_>();
        auto body = std::make_unique<VStack>();
        body->Add(std::move(inner));
        gb->body = std::move(body);
        return std::unique_ptr<Widget>(gb.release());
    });

    // ── a ScrollView ────────────────────────────────────────────────────
    scenario("ScrollView", [](std::unique_ptr<Widget> inner) {
        auto sv = std::make_unique<ScrollView_>();
        auto body = std::make_unique<VStack>();
        body->Add(std::move(inner));
        sv->body = std::move(body);
        return std::unique_ptr<Widget>(sv.release());
    });

    // ── a TabControl ────────────────────────────────────────────────────
    scenario("TabControl", [](std::unique_ptr<Widget> inner) {
        auto tc = std::make_unique<TabControl_>();
        TabPage page;
        page.title = L"Page";
        page.body = std::move(inner);
        tc->tabs.push_back(std::move(page));
        return std::unique_ptr<Widget>(tc.release());
    });

    std::printf("\n%s\n", failures ? "FAILURES" : "all checks passed");
    return failures ? 1 : 0;
}
