// Probe: the Toolbar_ button-state setters vs. the native command ids.
//
// Two separate defects live in this corner of the SDK.
//
// (1) ADDRESSING. The SDK derives every button's command id from its
//     POSITION in the button list:
//
//         b.idCommand = 3000 + i;          // Toolbar_::RebuildButtons
//
//     and the WM_COMMAND handler maps an id back with `id - 3000`. But the
//     state setters hand the native control the POSITION:
//
//         SendMessageW(hwnd, TB_ENABLEBUTTON, (WPARAM)index, ...);
//
//     TB_ENABLEBUTTON / TB_HIDEBUTTON / TB_CHECKBUTTON / TB_PRESSBUTTON all
//     address a button by COMMAND ID. With ids in the 3000 range, index 0/1/2
//     name no button at all, so every one of these calls is a no-op. The
//     setters still update the MODEL (EnableButton / HideButton do), so the
//     change only shows up after something else forces a rebuild — which is
//     why the defect hides in a screenshot: the intent is recorded, it just
//     never reaches the window.
//
// (2) THE STATE FLAGS THEMSELVES. Toolbar_::RebuildButtons builds fsState as
//
//         b.fsState = TBSTATE_ENABLED;
//         if (!enabled) b.fsState |= TBSTATE_DISABLED;
//
//     The real Win32 values are  CHECKED 0x01, PRESSED 0x02, ENABLED 0x04,
//     HIDDEN 0x08, INDETERMINATE 0x10. There is NO TBSTATE_DISABLED: a
//     disabled button is one with TBSTATE_ENABLED CLEARED. The SDK defines
//     TBSTATE_DISABLED as 0x04 — which IS TBSTATE_ENABLED — so the "disabled"
//     branch ORs the enabled bit onto a flag that is already set and changes
//     nothing. Every button is created, and stays, enabled.
//
// The probe reads the state back with TB_GETSTATE BY COMMAND ID, which is the
// control's own answer to "what will this button look like".
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
// The Win32 values, restated here so the probe does not inherit the SDK's
// own (wrong) fallback macros.
constexpr UINT kChecked = 0x01, kPressed = 0x02, kEnabled = 0x04, kHidden = 0x08;
}

int main() {
    Application app;

    auto bar = std::make_unique<Toolbar>();
    bar->buttons.push_back(ToolbarButton{ StockIcon::None, L"One", {} });
    bar->buttons.push_back(ToolbarButton{ StockIcon::None, L"Two", {} });
    bar->buttons.push_back(ToolbarButton{ StockIcon::None, L"Three", {} });
    Toolbar* tb = bar.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::make_unique<Label>(Label::Options{ .text = L"body" }));

    Window window;
    window.title = L"probe_toolbar_state";
    window.size = { 800, 400 };
    window.content = std::move(root);
    window.overlays.push_back(std::move(bar));
    window.show(app);

    if (!tb->hwnd) { std::printf("no toolbar\n"); return 1; }

    const int idBase = 3000;
    auto stateOfId = [&](int id) -> UINT {
        return (UINT)::SendMessageW(tb->hwnd, TB_GETSTATE, (WPARAM)id, 0);
    };
    auto state = [&](int i) -> UINT { return stateOfId(idBase + i); };

    check(tb->ButtonCount() == 3, "three native buttons were created");
    check((state(0) & kEnabled) != 0, "button 0 starts enabled");

    // Precondition for every check below: the control addresses buttons by
    // COMMAND ID, so a bare index must NOT resolve.
    const UINT byIndex = stateOfId(0);
    std::printf("  TB_GETSTATE(3000) = 0x%02X,  TB_GETSTATE(0) = 0x%08X\n",
                state(0), byIndex);
    check(byIndex == (UINT)-1,
          "the native control addresses buttons by COMMAND ID, not index");

    // ── EnableButton ────────────────────────────────────────────────────
    tb->EnableButton(1, false);
    const UINT s1 = state(1);
    std::printf("  after EnableButton(1,false): state = 0x%02X\n", s1);
    check((s1 & kEnabled) == 0, "EnableButton(index,false) disables that button");

    tb->EnableButton(1, true);
    check((state(1) & kEnabled) != 0, "EnableButton(index,true) re-enables it");

    // ── HideButton ──────────────────────────────────────────────────────
    tb->HideButton(1, true);
    const UINT s1h = state(1);
    std::printf("  after HideButton(1,true):    state = 0x%02X\n", s1h);
    check((s1h & kHidden) != 0, "HideButton(index,true) hides that button");
    tb->HideButton(1, false);

    // ── CheckButton / PressButton ───────────────────────────────────────
    tb->CheckButton(2, true);
    const UINT s2 = state(2);
    std::printf("  after CheckButton(2,true):   state = 0x%02X\n", s2);
    check((s2 & kChecked) != 0, "CheckButton(index,true) checks that button");

    tb->PressButton(2, true);
    const UINT s2p = state(2);
    std::printf("  after PressButton(2,true):   state = 0x%02X\n", s2p);
    check((s2p & kPressed) != 0, "PressButton(index,true) presses that button");

    // ── a DISABLED button must not come out enabled ─────────────────────
    //
    // This is defect (2) on its own: it does not go through any setter, it
    // only asks RebuildButtons to honour the model.
    {
        auto bar2 = std::make_unique<Toolbar>();
        ToolbarButton dead{ StockIcon::None, L"Dead", {} };
        dead.enabled = false;
        bar2->buttons.push_back(dead);
        Toolbar* tb2 = bar2.get();
        Window w2;
        w2.title = L"probe_toolbar_state_2";
        w2.size = { 400, 200 };
        w2.overlays.push_back(std::move(bar2));
        w2.show(app);
        if (tb2->hwnd) {
            const UINT d = (UINT)::SendMessageW(tb2->hwnd, TB_GETSTATE, (WPARAM)idBase, 0);
            std::printf("  enabled=false at creation:   state = 0x%02X\n", d);
            check((d & kEnabled) == 0,
                  "a button declared disabled is created disabled");
        }
    }

    // ── the model must survive a rebuild ────────────────────────────────
    //
    // Inserting a button rebuilds every native button from the model, so any
    // state that lives only in the native control is lost at that moment.
    tb->HideButton(1, false);
    tb->EnableButton(0, false);
    tb->CheckButton(0, true);
    tb->InsertButton(0, ToolbarButton{ StockIcon::None, L"Zero", {} });
    // Index 0 is the new button; the old "One" is now index 1, id 3001.
    const UINT moved = state(1);
    std::printf("  the moved button after a rebuild: state = 0x%02X\n", moved);
    check((moved & kEnabled) == 0, "model's enabled state survives a rebuild");
    check((moved & kChecked) != 0, "model's checked state survives a rebuild");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
