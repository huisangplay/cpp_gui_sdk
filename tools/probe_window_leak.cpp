// Does every window the SDK creates actually get destroyed?
//
// The SDK creates a lot of native windows: the top-level ones, plus a
// viewport and a scrollbar for a ScrollView, plus a host window for a
// container body, plus the tabs' bodies, plus the combo box's edit, plus
// the Edit's spin control.
//
// A window that is created and never destroyed is a USER-object leak
// AND a leak of everything parented to it — the child controls, the
// tooltips, the fonts.
//
// The check: run a lot of create/destroy cycles, then enumerate every
// top-level window that belongs to THIS PROCESS and count them. The
// number has to be back to where it started.
//
// The enumeration is done from the inside, so it sees the windows that
// are still alive even though nobody holds a handle to them.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <vector>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

// The windows found by the last enumeration.
static std::vector<HWND> g_found;
static std::vector<HWND> g_top;

// Is this one of the SYSTEM's own helper windows?
//
// Windows creates a few of these for every process that touches GDI+ or
// the IME, and they are NOT the SDK's to destroy:
//
//   "GDI+ Hook Window Class"  — the GDI+ window for the process
//   "IME"                    — the input method's helper window
//   "Default IME"            — ditto
//   "MSCTFIME UI"            — the IME's UI frame
//
// Counting them as a leak would make this probe report a failure that
// is not the SDK's fault, and would train the reader to ignore it.
static bool IsSystemWindow(HWND h) {
    wchar_t cls[64]{};
    if (!::GetClassNameW(h, cls, 64)) return true;
    return wcscmp(cls, L"GDI+ Hook Window Class") == 0 ||
           wcscmp(cls, L"IME") == 0 ||
           wcscmp(cls, L"Default IME") == 0 ||
           wcscmp(cls, L"MSCTFIME UI") == 0;
}

// Every top-level window of this process.
static void EnumTop() {
    g_top.clear();
    ::EnumWindows([](HWND h, LPARAM) -> BOOL {
        DWORD pid = 0;
        ::GetWindowThreadProcessId(h, &pid);
        if (pid == ::GetCurrentProcessId() && !IsSystemWindow(h)) g_top.push_back(h);
        return TRUE;
    }, 0);
}

// Every window (at any depth) of this process.
static void EnumAll() {
    g_found.clear();
    ::EnumWindows([](HWND h, LPARAM) -> BOOL {
        DWORD pid = 0;
        ::GetWindowThreadProcessId(h, &pid);
        if (pid == ::GetCurrentProcessId()) {
            if (!IsSystemWindow(h)) g_found.push_back(h);
            ::EnumChildWindows(h, [](HWND ch, LPARAM) -> BOOL {
                if (!IsSystemWindow(ch)) g_found.push_back(ch);
                return TRUE;
            }, 0);
        }
        return TRUE;
    }, 0);
}

int main() {
    Application app;

    EnumTop(); const size_t topBefore = g_top.size();
    EnumAll(); const size_t allBefore = g_found.size();
    std::printf("windows before: %zu top-level, %zu total\n", topBefore, allBefore);

    // ── 1. plain windows ────────────────────────────────────────────────
    for (int i = 0; i < 20; ++i) {
        auto root = std::make_unique<VStack>();
        root->Add(std::make_unique<Label>(Label::Options{ .text = L"x" }));
        Window w;
        w.title = L"plain";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());
        ::SendMessageW(w.hwnd(), WM_CLOSE, 0, 0);
    }

    // ── 2. windows with a ScrollView ────────────────────────────────────
    //
    // A ScrollView owns no window of its own: it has a viewport and a
    // scrollbar, both parented to the ScrollView's parent. Those two are
    // the easiest to forget — nothing in the generic walk owns them.
    for (int i = 0; i < 20; ++i) {
        auto sv = std::make_unique<ScrollView>();
        sv->fixedHeight = 100;
        sv->body = std::make_unique<VStack>();
        sv->body->Add(std::make_unique<Label>(Label::Options{ .text = L"y" }));
        auto root = std::make_unique<VStack>();
        root->Add(std::move(sv));
        Window w;
        w.title = L"scrollview";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());
        ::SendMessageW(w.hwnd(), WM_CLOSE, 0, 0);
    }

    // ── 3. windows with a TabControl ────────────────────────────────────
    //
    // A TabControl has a host window for the page bodies, and each page
    // body has its own set of controls.
    for (int i = 0; i < 20; ++i) {
        auto tc = std::make_unique<TabControl>();
        TabPage page;
        page.title = L"one";
        page.body = std::make_unique<VStack>();
        page.body->Add(std::make_unique<Label>(Label::Options{ .text = L"z" }));
        tc->tabs.push_back(std::move(page));
        auto root = std::make_unique<VStack>();
        root->Add(std::move(tc));
        Window w;
        w.title = L"tabs";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());
        ::SendMessageW(w.hwnd(), WM_CLOSE, 0, 0);
    }

    // ── 4. windows with a GroupBox ──────────────────────────────────────
    for (int i = 0; i < 20; ++i) {
        auto gb = std::make_unique<GroupBox>();
        gb->title = L"group";
        gb->body = std::make_unique<VStack>();
        gb->body->Add(std::make_unique<Label>(Label::Options{ .text = L"g" }));
        auto root = std::make_unique<VStack>();
        root->Add(std::move(gb));
        Window w;
        w.title = L"groupbox";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());
        ::SendMessageW(w.hwnd(), WM_CLOSE, 0, 0);
    }

    // ── 5. an Edit with a spin control ──────────────────────────────────
    //
    // The UpDown is created as a child of the EDIT, so it dies with it —
    // but only if the Edit really is destroyed.
    for (int i = 0; i < 20; ++i) {
        auto ed = std::make_unique<Edit>();
        ed->spin = true;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(ed));
        Window w;
        w.title = L"spin";
        w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);
        app.syncAll(*app.windows.front());
        ::SendMessageW(w.hwnd(), WM_CLOSE, 0, 0);
    }

    // Give the WM_CLOSE messages a moment to be processed.
    MSG msg;
    while (::PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
        ::TranslateMessage(&msg);
        ::DispatchMessage(&msg);
    }

    EnumTop(); const size_t topAfter = g_top.size();
    EnumAll(); const size_t allAfter = g_found.size();
    std::printf("windows after:  %zu top-level, %zu total\n", topAfter, allAfter);

    check(topAfter <= topBefore,
          "every top-level window was destroyed");
    check(allAfter <= allBefore,
          "every child window was destroyed with its parent");

    if (allAfter > allBefore) {
        std::printf("    %zu window(s) survived\n", allAfter - allBefore);
        for (HWND h : g_found) {
            wchar_t cls[64]{};
            ::GetClassNameW(h, cls, 64);
            std::printf("      %p class=%ls\n", (void*)h, cls);
        }
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
