// Probe: a dropped file path must arrive COMPLETE, not one character short.
//
// The SDK answers WM_DROPFILES by asking DragQueryFileW for each path's
// length and then copying the path into a buffer of exactly that size:
//
//     const UINT len = DragQueryFileW(hdrop, i, nullptr, 0);
//     if (len == 0) continue;
//     std::wstring path((size_t)len, L'\0');
//     if (DragQueryFileW(hdrop, i, &path[0], len))
//         paths.emplace_back(std::move(path));
//
// DragQueryFileW(hdrop, i, nullptr, 0) returns the path length EXCLUDING
// the terminator, but the copy call copies at most `cchFile` characters
// INCLUDING the terminator. A buffer of exactly `len` characters therefore
// holds only `len - 1` real characters: the LAST character of every dropped
// path is silently truncated.
//
//     "C:\foo.txt"          -> "C:\foo.tx"
//     "C:\report 2024.csv"  -> "C:\report 2024.cs"
//
// The dropped file then does not exist, so a handler that opens it fails
// with "file not found" — for a path that the user really did drop.
//
// The probe builds a real DROPFILES payload, posts WM_DROPFILES to the SDK's
// window and checks that the handler receives the exact paths.
#include "gui.hpp"
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

// MinGW's headers do not declare the DROPFILES layout (only ENDROPFILES,
// the rich-edit notification). The shell's own definition is stable ABI.
#ifndef DROPFILES_DEFINED_HERE
#define DROPFILES_DEFINED_HERE
typedef struct _DROPFILES_probe {
    DWORD  pFiles;   // offset of the file list, in bytes
    POINT  pt;       // drop point, in screen coordinates
    BOOL   fNC;      // non-client area drop
    BOOL   fWide;    // TRUE = the file list is UTF-16
} DROPFILES_probe;
#endif

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// Build a real HDROP carrying `files`, the way the shell builds one.
HDROP MakeDrop(const std::vector<std::wstring>& files) {
    DWORD headerSize = sizeof(DROPFILES_probe);
    DWORD listSize = 0;
    for (const auto& f : files)
        listSize += (DWORD)((f.size() + 1) * sizeof(wchar_t));
    HDROP h = (HDROP)GlobalAlloc(GHND | GMEM_ZEROINIT, headerSize + listSize);
    if (!h) return nullptr;
    DROPFILES_probe* p = (DROPFILES_probe*)GlobalLock(h);
    p->pFiles = headerSize;
    p->pt.x = 0;
    p->pt.y = 0;
    p->fNC = FALSE;
    p->fWide = TRUE;
    wchar_t* dst = (wchar_t*)((BYTE*)p + headerSize);
    for (const auto& f : files) {
        std::memcpy(dst, f.c_str(), (f.size() + 1) * sizeof(wchar_t));
        dst += f.size() + 1;
    }
    GlobalUnlock(h);
    return h;
}
} // namespace

int main() {
    Application app;

    auto root = std::make_unique<VStack>();
    auto edit = std::make_unique<Edit>();
    Edit* target = edit.get();
    target->acceptFiles = true;
    root->Add(std::move(edit));

    std::vector<std::wstring> received;
    target->onDropFiles.connect([&](const std::vector<std::wstring>& paths) {
        received = paths;
    });

    Window window;
    window.title = L"probe_drop_files";
    window.size = { 700, 300 };
    window.content = std::move(root);
    window.show(app);

    if (!target->hwnd) { std::printf("no edit hwnd\n"); return 1; }

    // The paths the user "dragged in". The first one ends in a character
    // that truncation would eat; the others exercise spaces and a long
    // name.
    const std::vector<std::wstring> dropped = {
        L"C:\\Users\\Test\\document.txt",
        L"C:\\Program Files\\My App\\read me.md",
        L"C:\\a-very-long-directory-name-that-keeps-going\\and-going\\final.txt",
    };

    HDROP hdrop = MakeDrop(dropped);
    if (!hdrop) { std::printf("could not build the drop payload\n"); return 1; }

    // Post the message so the SDK's window proc handles it.
    ::PostMessageW(target->hwnd, WM_DROPFILES, (WPARAM)hdrop, 0);

    // Let the message loop drain it.
    for (int i = 0; i < 50 && received.empty(); ++i) {
        MSG msg;
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        ::Sleep(10);
    }

    std::printf("  dropped %d path(s)\n", (int)dropped.size());
    std::printf("  received %d path(s)\n", (int)received.size());
    for (const auto& p : received)
        std::printf("    received: '%ls'\n", p.c_str());

    check(received.size() == dropped.size(),
          "the handler receives EVERY dropped path");
    check(!received.empty() && received[0] == dropped[0],
          "the first path arrives COMPLETE (no truncated last char)");
    if (received.size() == dropped.size()) {
        bool allEqual = true;
        for (size_t i = 0; i < dropped.size(); ++i)
            if (received[i] != dropped[i]) allEqual = false;
        check(allEqual, "every path matches exactly, byte for byte");
    }

    // The same check on the raw API: the length query must agree with the
    // number of characters the copy actually produces.
    HDROP h2 = MakeDrop(dropped);
    if (h2) {
        const UINT n = ::DragQueryFileW(h2, 0xFFFFFFFF, nullptr, 0);
        bool lengthsAgree = true;
        for (UINT i = 0; i < n; ++i) {
            const UINT need = ::DragQueryFileW(h2, i, nullptr, 0);
            std::wstring buf((size_t)need + 1, L'\0');
            const UINT got = ::DragQueryFileW(h2, i, &buf[0], (UINT)buf.size());
            if (got != need || buf.compare(0, need, dropped[i]) != 0)
                lengthsAgree = false;
        }
        check(lengthsAgree,
              "DragQueryFileW length query agrees with the copy");
        ::DragFinish(h2);
    }

    ::GlobalFree(hdrop);

    // ---- the context menu must still work ------------------------------
    //
    // WM_CONTEXTMENU is delivered to the CHILD control, and the stock
    // classes forward it to their parent on their own — so it reaches the
    // SDK's dispatcher without any help. This check guards against a
    // future change to the drop-forwarding subclass breaking that path
    // (the two share the same forwarding mechanism).
    //
    // The Edit is the interesting case: the stock EDIT class does NOT
    // forward WM_CONTEXTMENU — it shows its own built-in spelling /
    // clipboard menu — so the SDK has to forward it itself. Before the
    // fix, `onContextMenu` was silently dead on every text field.
    int ctxFired = 0;
    double ctxX = -1, ctxY = -1;
    target->onContextMenu.connect([&](const ClickEvent& e) {
        ++ctxFired;
        ctxX = e.screenPos.x;
        ctxY = e.screenPos.y;
    });
    ::SendMessageW(target->hwnd, WM_CONTEXTMENU, (WPARAM)target->hwnd, MAKELPARAM(40, 50));
    check(ctxFired == 1, "a right-click on the Edit fires onContextMenu");
    check(ctxX == 40 && ctxY == 50,
          "the context-menu position is reported in screen coordinates");

    // A widget WITHOUT a handler must not swallow the message: the stock
    // Edit menu is supposed to appear. The subclass only forwards when a
    // handler is wired, so the message has to reach DefSubclassProc
    // untouched. That path is modal (it shows a real menu), so it is not
    // exercised here — but the FORWARD must not have happened, which is
    // what the count check above would catch if it had.

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
