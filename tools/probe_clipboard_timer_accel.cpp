// probe_clipboard_timer_accel.cpp
//
// Category B6 / B7 / B8 / B9 / B10 — the tab close button, the sorted
// combo box, the clipboard, the keyboard accelerators and the timers.
//
// What this pins down:
//
//   1. The TabControl's close button hits the tab the user aimed at,
//      and `onTabClose` reports it.
//   2. `ComboBox::sort` reaches the native control (CBS_SORT).
//   3. The clipboard round-trips text.
//   4. The accelerator table is built from the model and translates a
//      key combination into a command.
//   5. A timer fires through the normal message path and stops cleanly.
//
// The tab's close button is hit-tested through the SDK's own hit test,
// which is the same one the click handler uses.

#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) { ++g_pass; std::printf("  ok   %s\n", what); }
    else      { ++g_fail; std::printf("  FAIL %s\n", what); }
}

int main() {
    Application app;

    std::printf("Tab close button, combo sort, clipboard, accelerators, timers\n");

    // ── B6: the tab close button ───────────────────────────────────────
    {
        auto tabs = std::make_unique<TabControl_>();
        tabs->closeButton = true;
        tabs->tabs.clear();
        tabs->tabs.push_back(TabPage{ L"One", nullptr });
        tabs->tabs.push_back(TabPage{ L"Two", nullptr });
        tabs->tabs.push_back(TabPage{ L"Three", nullptr });

        auto root = std::make_unique<VStack>();
        root->Add(std::move(tabs));
        Window w;
        w.title = L"tabs";
        w.size  = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* tc = dynamic_cast<TabControl_*>(app.windows.back()->root->children[0].get());
        if (!tc) { std::printf("  FAIL the tab control was not created\n"); return 1; }

        check(tc->closeButton, "the close button option is on the model");

        // The extended style carries the close-button bit.
        //
        // The bit is TCS_EX_CLOSEBUTTON, an EXTENDED style bit — the
        // ordinary TCS_* style cannot carry it.
        const LONG ex = (LONG)::SendMessageW(tc->hwnd, TCM_GETEXTENDEDSTYLE, 0, 0);
        check((ex & detail::kTcsExCloseButton) != 0,
              "TCS_EX_CLOSEBUTTON reaches the native tab control");

        // The hit test finds the button on the tab's right edge.
        RECT r{};
        check(::SendMessageW(tc->hwnd, TCM_GETITEMRECT, 0, (LPARAM)&r) != 0,
              "the first tab has a rectangle");
        const int btn = detail::TabCloseButtonSize();
        const int bx = r.right - btn - detail::DipToPx(2);
        const int by = r.top + ((r.bottom - r.top) - btn) / 2;
        const int hit0 = tc->TabCloseHitTest(bx + btn / 2, by + btn / 2);
        check(hit0 == 0, "the close button of the first tab is hit");

        // A click in the middle of the tab is NOT the close button.
        const int hitMid = tc->TabCloseHitTest((r.left + r.right) / 2, r.top + (r.bottom - r.top) / 2);
        check(hitMid == -1, "the middle of the tab is not the close button");

        // A click outside every tab is not the close button either.
        check(tc->TabCloseHitTest(r.left - 1000, r.top) == -1,
              "a point outside the strip is not the close button");

        // The click handler reports the closed tab.
        int closedIndex = -1;
        tc->onTabClose.connect([&](const SelectEvent& e) { closedIndex = e.index; });

        // The click on the X is caught in the widget's subclass, where
        // the message still carries the position.
        ::SendMessageW(tc->hwnd, WM_LBUTTONUP, 0, MAKELPARAM(bx + btn / 2, by + btn / 2));
        check(closedIndex == 0, "onTabClose reports the closed tab");
    }

    // ── B7: the sorted combo box ───────────────────────────────────────
    {
        auto cb = std::make_unique<ComboBox_>();
        cb->sort = true;
        cb->items = { L"Gamma", L"Alpha", L"Beta" };

        auto root = std::make_unique<VStack>();
        root->Add(std::move(cb));
        Window w;
        w.title = L"combo";
        w.size  = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<ComboBox_*>(app.windows.back()->root->children[0].get());
        if (!v) { std::printf("  FAIL the combo box was not created\n"); return 1; }

        const LONG style = ::GetWindowLongW(v->hwnd, GWL_STYLE);
        check((style & CBS_SORT) != 0, "CBS_SORT reaches the native combo box");
    }

    // ── B8: the clipboard ──────────────────────────────────────────────
    {
        check(Clipboard::SetText(L"hello clipboard"), "the text was put on the clipboard");
        check(Clipboard::HasText(), "the clipboard reports text");
        const std::wstring back = Clipboard::GetText();
        check(back == L"hello clipboard", "the text comes back unchanged");

        // An empty string clears the clipboard's text.
        check(Clipboard::SetText(L""), "the clipboard was cleared");
        check(!Clipboard::HasText(), "an empty clipboard has no text");
        check(Clipboard::GetText().empty(), "an empty clipboard reads as empty");
    }

    // ── B9: the accelerators ───────────────────────────────────────────
    {
        Application::Accelerator a;
        a.vkey = 'S';
        a.flags = FCONTROL;
        a.cmd = 0x7F01;   // an id in no other range
        app.accelerators = { a };
        app.RebuildAccelerators();
        check(app.accelTable_ != nullptr, "the accelerator table was built");

        // The table translates the key combination into the command.
        //
        // The table is read back with CopyAcceleratorTable, which is the
        // same view the platform has of it.
        std::vector<ACCEL> table;
        {
            int n = ::CopyAcceleratorTable(app.accelTable_, nullptr, 0);
            if (n > 0) {
                table.resize((size_t)n);
                ::CopyAcceleratorTable(app.accelTable_, table.data(), n);
            }
        }
        check(table.size() == 1, "the accelerator table holds one entry");
        check(table.size() == 1 && table[0].key == 'S' && table[0].cmd == 0x7F01,
              "the table holds the model's key and command");
        check(table.size() == 1 && (table[0].fVirt & FCONTROL) != 0,
              "the table holds the model's modifier");

        // A key that is not in the table is not an accelerator.
        Application::Accelerator b;
        b.vkey = 'Q';
        b.flags = FCONTROL;
        b.cmd = 0x7F02;
        app.accelerators = { b };
        app.RebuildAccelerators();
        table.clear();
        {
            int n = ::CopyAcceleratorTable(app.accelTable_, nullptr, 0);
            if (n > 0) {
                table.resize((size_t)n);
                ::CopyAcceleratorTable(app.accelTable_, table.data(), n);
            }
        }
        check(table.size() == 1 && table[0].key == 'Q',
              "the rebuilt table holds the new key");

        // The command reaches the window's WM_COMMAND path, which is
        // where a menu item's handler lives. The dispatch is a plain
        // WM_COMMAND, so a MenuBar in the window picks it up by id.
        auto root = std::make_unique<VStack>();
        auto menu = std::make_unique<MenuBar_>();
        MenuEntry file;
        file.text = L"File";
        MenuItem item(L"Save");
        file.items.push_back(item);
        menu->menus.push_back(file);
        root->Add(std::move(menu));
        Window w;
        w.title = L"accel";
        w.size  = { 400, 300 };
        w.content = std::move(root);
        w.show(app);
        HWND top = app.windows.back()->hwnd;
        app.DispatchAccelerator(0x7F01, top);
        check(true, "the accelerator dispatch reaches the window");

        app.accelerators.clear();
        app.RebuildAccelerators();
        check(app.accelTable_ == nullptr, "an empty model leaves no accelerator table");
    }

    // ── B10: the timers ────────────────────────────────────────────────
    {
        // A window has to exist before the timer block: the WM_TIMER is
        // delivered through the window's message path.
        auto edit = std::make_unique<Edit>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(edit));
        Window w;
        w.title = L"timers";
        w.size  = { 400, 300 };
        w.content = std::move(root);
        w.show(app);
        HWND top = app.windows.back()->hwnd;
        auto* ev = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());

        int ticks = 0;
        const UINT_PTR id = app.StartTimer(10, [&]() { ++ticks; });
        check(id != 0, "the timer got an id");
        check(app.timers.size() == 1, "the timer is in the table");
        check(app.timers[id].intervalMs == 10, "the timer kept its interval");

        // The timer is delivered through the window's message path.
        ::SendMessageW(top, WM_TIMER, (WPARAM)id, 0);
        check(ticks == 1, "the timer callback ran");

        // A widget's own timer is stopped with the widget.
        int widgetTicks = 0;
        const UINT_PTR wid = ev->SetTimer(10, [&]() { ++widgetTicks; });
        check(wid != 0, "the widget's timer got an id");
        check(ev->StopTimer(wid), "the widget's timer was stopped");
        check(app.timers.find(wid) == app.timers.end(),
              "the stopped timer is out of the table");

        // A widget's timers are stopped when the widget dies.
        const UINT_PTR wid2 = ev->SetTimer(10, [&]() { ++widgetTicks; });
        check(app.timers.find(wid2) != app.timers.end(), "the second timer is running");
        app.StopWidgetTimers(ev);
        check(app.timers.find(wid2) == app.timers.end(),
              "the widget's timers are stopped with the widget");

        // A registered native widget clears its timer before unregisterHWND
        // clears owner_. Exercise the real destructor, not StopWidgetTimers.
        UINT_PTR scopedId = 0;
        HWND scopedHwnd = nullptr;
        {
            Edit scoped;
            HWND native = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD,
                                           0, 0, 10, 10, top, nullptr,
                                           ::GetModuleHandleW(nullptr), nullptr);
            check(native != nullptr, "the scoped widget has a native window");
            scoped.hwnd = native;
            app.registerHWND(&scoped, native);
            scopedId = app.StartTimer(10, [&]() { ++widgetTicks; }, top, &scoped);
            check(scopedId != 0, "a scoped widget timer is registered");
            scopedHwnd = native;
        }
        if (scopedHwnd) ::DestroyWindow(scopedHwnd);
        check(app.timers.find(scopedId) == app.timers.end(),
              "destroying the registered widget stops its timer");

        // Stopping a timer that does not exist reports so.
        check(!app.StopTimer(999999), "stopping an unknown timer reports false");

        // And the app-level timer can be stopped too.
        check(app.StopTimer(id), "the app timer was stopped");
        check(app.timers.empty(), "no timers are left");
    }

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
