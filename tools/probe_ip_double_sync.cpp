// Probe: the IpAddress's four Edit fields are synced TWICE per pass.
//
// IpAddress_ pushes its private HStack (the four Edits + three dots) into its
// own `children` vector, so Application::syncAll's walk reaches them. But
// IpAddress_::OnSync ALSO walks the row itself:
//
//     if (auto* row = detail::ipCompositeRow[this])
//         detail::Walk(row, [](Widget& w) { w.OnSync(); });
//
// So every field gets OnSync -> SetWindowPosDip twice per sync pass. This is
// the exact defect class the WalkDeepSync / GroupBox / Pager fixes in this
// change set address, but the composite was missed.
//
// The double sync is measured from the outside: a WM_WINDOWPOSCHANGING
// counter installed on one of the Edit HWNDs.
#include "gui.hpp"
#include <commctrl.h>
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-56s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

struct Count { int n = 0; };

LRESULT CALLBACK PosSpy(HWND h, UINT m, WPARAM w, LPARAM l,
                        UINT_PTR, DWORD_PTR ref) {
    if (m == WM_WINDOWPOSCHANGING) ++reinterpret_cast<Count*>(ref)->n;
    return DefSubclassProc(h, m, w, l);
}
}

int main() {
    Application app;

    auto ip = std::make_unique<IpAddress>();
    IpAddress_* ipp = ip.get();

    Window window;
    window.title = L"probe_ip_double_sync";
    window.size = { 500, 300 };
    window.content = std::move(ip);
    window.show(app);

    for (auto& w : app.windows) {
        if (!w->root) continue;
        app.relayout(w->root);
        break;
    }

    // Find the four Edit HWNDs under the composite.
    HWND firstEdit = nullptr;
    detail::Walk(ipp, [&](Widget& cw) {
        if (!firstEdit && wcscmp(cw.kind(), L"Edit") == 0 && cw.hwnd) firstEdit = cw.hwnd;
    });
    check(firstEdit != nullptr, "the composite has Edit fields");

    Count c;
    SetWindowSubclass(firstEdit, PosSpy, 1, reinterpret_cast<DWORD_PTR>(&c));

    // ONE sync pass, measured from the outside.
    for (auto& w : app.windows) {
        if (!w->root) continue;
        c.n = 0;
        app.syncAll(*w);
        break;
    }
    RemoveWindowSubclass(firstEdit, PosSpy, 1);

    std::printf("one sync pass produced %d SetWindowPos calls on one IP field\n", c.n);
    check(c.n <= 1, "an IP field is positioned once per sync pass");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
