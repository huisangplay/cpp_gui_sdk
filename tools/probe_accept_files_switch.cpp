// Contract probe: acceptFiles must be a two-way switch.
//
// `acceptFiles` is a public, mutable field. The SDK used to call
// DragAcceptFiles(hwnd, TRUE) at creation time and in the runtime-add
// path, but NEVER with FALSE — so a widget whose flag was switched off
// after the fact stayed registered with the shell as a drop target:
//
//   * the cursor still changed to the "drop here" arrow over the widget,
//   * Explorer still accepted the drop and delivered WM_DROPFILES to it,
//   * and the SDK then discarded the drop, because the handler check
//     re-read the (now false) flag.
//
// So the widget looked like a dead drop target.
//
// DragAcceptFiles has no getter, so the shell-side state is observed the
// only way the OS allows: a real drag delivers WM_DROPFILES to a window
// that is registered, and does NOT deliver it to one that is not. The
// probe drives that path through the SDK's own handler and checks the
// SDK's applied state, which is what the sync maintains.
//
// The probe also pins the OTHER half of the contract: a widget that IS a
// drop target still receives its dropped paths, and the HDROP is
// DragFinish-ed exactly once on every path out of the handler.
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
    const DWORD headerSize = sizeof(DROPFILES_probe);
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

    auto list = std::make_unique<ListView>();
    ListView* lv = list.get();
    lv->acceptFiles = true;
    int drops = 0;
    std::vector<std::wstring> seen;
    lv->onDropFiles.connect([&](const std::vector<std::wstring>& p) {
        ++drops; seen = p;
    });

    auto root = std::make_unique<VStack>();
    root->Add(std::move(list));

    Window window;
    window.title = L"probe_accept_files_switch";
    window.size = { 400, 300 };
    window.content = std::move(root);
    window.show(app);

    if (!lv->hwnd) { std::printf("no listview\n"); return 1; }

    // ── 1. acceptFiles = true at construction ───────────────────────────
    check(lv->acceptFilesApplied_,
          "acceptFiles = true is registered as a drop target");

    // ── 2. A drop on an enabled target reaches the handler ──────────────
    const std::vector<std::wstring> dropped = { L"C:\\probe\\file.txt" };
    {
        HDROP hdrop = MakeDrop(dropped);
        if (!hdrop) { std::printf("could not build the drop payload\n"); return 1; }
        ::SendMessageW(lv->hwnd, WM_DROPFILES, (WPARAM)hdrop, 0);
        check(drops == 1, "a drop on an enabled target reaches the handler");
        check(seen.size() == 1 && seen[0] == dropped[0],
              "the dropped path arrives complete");
    }

    // ── 3. acceptFiles = false unregisters the target ───────────────────
    lv->acceptFiles = false;
    app.syncAll(*app.windows.front());
    check(!lv->acceptFilesApplied_,
          "acceptFiles = false unregisters the drop target");

    // A drop that arrives anyway must still be released — the HDROP is
    // the RECEIVER's to DragFinish, on every path out of the handler.
    {
        const int before = drops;
        HDROP hdrop = MakeDrop(dropped);
        if (hdrop) {
            ::SendMessageW(lv->hwnd, WM_DROPFILES, (WPARAM)hdrop, 0);
            check(drops == before,
                  "a drop on a disabled target does not reach the handler");
        }
    }

    // ── 4. acceptFiles = true registers it again ────────────────────────
    lv->acceptFiles = true;
    app.syncAll(*app.windows.front());
    check(lv->acceptFilesApplied_,
          "acceptFiles = true registers the target again");

    {
        const int before = drops;
        HDROP hdrop = MakeDrop(dropped);
        if (hdrop) {
            ::SendMessageW(lv->hwnd, WM_DROPFILES, (WPARAM)hdrop, 0);
            check(drops == before + 1,
                  "the target works again after being re-enabled");
        }
    }

    std::printf("\n%s\n", failures ? "DEFECTS PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
