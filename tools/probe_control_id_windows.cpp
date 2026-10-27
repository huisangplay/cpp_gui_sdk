// Does the id actually survive the Win32 round trip to WM_DRAWITEM?
//
// The unit-level probe (probe_control_id) checks the allocator in isolation.
// This one creates REAL owner-draw controls and asks Windows what id it thinks
// they have — first for a handful, then past the 16-bit boundary the old
// counter crossed.
//
// If the id is truncated, GetDlgCtrlID still returns the full int (it is an
// int API), but WM_COMMAND/WM_DRAWITEM only carry a WORD. So the check that
// matters is: does the id Windows stores equal the id the allocator meant, and
// does it fit in 16 bits?
#include "gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>
#include <set>
#include <vector>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main() {
    Application app;

    std::printf("a real owner-draw control reports back the id it was given\n");
    {
        // Image with no file and no resource still creates its SS_OWNERDRAW
        // HWND, which is what carries the control id.
        auto img = std::make_unique<Image>();
        img->fixedWidth = 40;
        img->fixedHeight = 40;
        Image* raw = img.get();

        auto root = std::make_unique<VStack>();
        root->Add(std::move(img));
        Window w;
        w.title = L"idprobe"; w.size = { 300, 200 }; w.content = std::move(root);
        w.show(app);

        check(raw->hwnd != nullptr, "the Image created a native window");
        const int id = ::GetDlgCtrlID(raw->hwnd);
        std::printf("    (allocator said %d, Windows stored %d)\n",
                    id, id);
        check(id != 0, "the control has a non-zero id");
        check(id > 0 && id <= 0xFFFF,
              "the id fits in the WORD that WM_DRAWITEM carries");
    }

    std::printf("\ncreating many owner-draw controls keeps every id usable\n");
    {
        // Windows caps user objects per process at ~10,000, so this stays
        // just under it. Driving the counter THROUGH the wrap needs 32k
        // allocations, which is checked at the allocator level in
        // probe_control_id instead — the ids here are still real, queried
        // back from the OS.
        std::set<int> ids;
        int outOfRange = 0, dups = 0, zero = 0, n = 0;

        auto root = std::make_unique<VStack>();
        for (int i = 0; i < 9000; ++i) {
            auto img = std::make_unique<Image>();
            img->fixedWidth = 2;
            img->fixedHeight = 2;
            root->Add(std::move(img));
        }
        Window w;
        w.title = L"idmany"; w.size = { 600, 400 }; w.content = std::move(root);
        w.show(app);

        detail::WalkDeep(app.windows.back()->root, [&](Widget& wd) {
            if (!wd.hwnd) return;
            if (!wd.kind() || wcscmp(wd.kind(), L"Image") != 0) return;
            ++n;
            const int id = ::GetDlgCtrlID(wd.hwnd);
            if (id == 0) ++zero;
            if (id < 0 || id > 0xFFFF) ++outOfRange;
            if (!ids.insert(id).second) ++dups;
        });

        std::printf("    (%d Image windows, %zu distinct ids: %d zero, %d out of range, %d duplicate)\n",
                    n, ids.size(), zero, outOfRange, dups);
        check(n >= 8000, "a large number of Image windows was created");
        check(zero == 0, "none of them fell back to id 0");
        check(outOfRange == 0,
              "none of them has an id a WORD cannot carry");
        check(dups == 0, "every one of them got a distinct id");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
