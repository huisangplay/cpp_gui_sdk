// Functional probe: ListView::FindRowInColumn.
//
// LVM_GETITEMTEXT copies the subitem text into the caller's buffer and
// RETURNS the number of characters copied. The SDK used to build its
// comparison string with the buffer's FULL capacity (cchTextMax) instead
// of that return value, so the string included uninitialised stack bytes
// after the real text. Two failures followed:
//
//   * a match could be MISSED, because a stray NUL in the garbage ended
//     the string before the searched-for text;
//   * a match could be reported with no text present at all, because the
//     garbage was compared.
//
// The getter now uses the returned character count.
#include "gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
} // namespace

int main() {
    Application app;

    auto lv = std::make_unique<ListView>();
    lv->columns.push_back({ L"ID"   });
    lv->columns.push_back({ L"Name" });
    lv->items = {
        { { L"1", L"alpha"  } },
        { { L"2", L"beta"   } },
        { { L"3", L"gamma"  } },
    };

    Window window;
    window.title = L"probe_findrow";
    window.size = { 640, 400 };
    auto root = std::make_unique<VStack>();
    root->Add(std::move(lv));
    window.content = std::move(root);
    window.show(app);

    ListView* p = nullptr;
    for (auto& w : app.windows) {
        detail::WalkDeep(w->root, [&](Widget& c) {
            if (c.kind() && wcscmp(c.kind(), L"ListView") == 0) p = static_cast<ListView*>(&c);
        });
        break;
    }
    if (!p) { std::printf("widget not found\n"); return 1; }

    // Exercise the getter repeatedly. LVM_GETITEMTEXT copies the subitem
    // text and NUL-terminates it; the SDK must build its comparison string
    // from the RETURNED character count, not from the buffer's full
    // capacity (cchTextMax). Reading the full capacity pulls in
    // uninitialised stack bytes, which is undefined behaviour and can both
    // hide a real match and invent a phantom one.
    bool correct = true;
    for (int rep = 0; rep < 200; ++rep) {
        if (p->FindRowInColumn(1, L"beta")  != 1) correct = false;
        if (p->FindRowInColumn(1, L"gamma") != 2) correct = false;
        if (p->FindRowInColumn(1, L"alpha") != 0) correct = false;
        if (p->FindRowInColumn(0, L"3")     != 2) correct = false;
        // A substring that is NOT present must never match.
        if (p->FindRowInColumn(1, L"zzz")   != -1) correct = false;
    }
    check(correct, "FindRowInColumn finds the right rows, never a phantom");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
