// Bug probe: Edit's character limit.
//
// `Edit::OnSync` only pushes the limit when `maxChars > 0`:
//
//     if (maxChars > 0) { EM_LIMITTEXT(maxChars); }
//
// So a limit that is LIFTED (5 -> 0, i.e. "no limit") is never pushed —
// the control keeps the old 5-character cap forever.
//
// The comment in gui.hpp says:
//
//     EM_SETLIMITTEXT with 0 means "no limit" in the model, but Win32
//     reads 0 as "cap at zero characters" — so 0 is skipped rather
//     than pushed.
//
// That claim has to be MEASURED: if Win32 actually treats 0 as
// "unlimited", then skipping the push is a bug in the other direction
// too, and the fix is to push 0 and verify.
//
// What is checked:
//   1. EM_LIMITTEXT with 0 — does the field become unusable (0 chars)
//      or does it become unlimited?
//   2. A limit that is LIFTED (5 -> 0) never reaches the control.
//   3. A limit that is LOWERED (5 -> 2) reaches the control.
//   4. The model's `maxChars` field itself is what the caller reads.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-70s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

int limitOf(HWND h) {
    return h ? (int)::SendMessageW(h, EM_GETLIMITTEXT, 0, 0) : -1;
}
} // namespace

int main() {
    Application app;

    std::printf("=== 1. what does EM_LIMITTEXT do with 0? ===\n");
    {
        auto e = std::make_unique<Edit>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(e));
        Window w; w.title = L"limit0"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* ed = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());
        if (!ed) { check(false, "edit found"); }
        else {
            const int before = limitOf(ed->hwnd);
            ::SendMessageW(ed->hwnd, EM_LIMITTEXT, 0, 0);
            const int afterZero = limitOf(ed->hwnd);

            // Can the field still hold text?
            ::SetWindowTextW(ed->hwnd, L"hello");
            const bool canType = ::GetWindowTextLengthW(ed->hwnd) > 0;

            std::printf("  default limit=%d  after LIMITTEXT(0)=%d  textAccepted=%d\n",
                        before, afterZero, (int)canType);

            // A field that accepts zero characters reports a limit of 0
            // and cannot hold anything. A field that is unlimited reports
            // the 0x7FFFFFFE-ish default and can hold text.
            check(canType, "EM_LIMITTEXT(0) does NOT lock the field");
            check(afterZero > 0, "EM_LIMITTEXT(0) leaves a usable limit");
        }
    }

    std::printf("\n=== 2. lifting the limit (5 -> 0) reaches the control ===\n");
    {
        auto e = std::make_unique<Edit>();
        e->maxChars = 5;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(e));
        Window w; w.title = L"lift"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* ed = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());
        if (!ed) { check(false, "edit found"); }
        else {
            app.syncAll(*app.windows.back());
            check(limitOf(ed->hwnd) == 5, "the limit of 5 was pushed");

            // Lift the limit: the model now says "no limit".
            ed->maxChars = 0;
            app.syncAll(*app.windows.back());
            const int after = limitOf(ed->hwnd);
            std::printf("  limit after lifting = %d\n", after);
            check(after != 5, "lifting the limit reaches the control");
        }
    }

    std::printf("\n=== 3. lowering the limit reaches the control ===\n");
    {
        auto e = std::make_unique<Edit>();
        e->maxChars = 5;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(e));
        Window w; w.title = L"lower"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* ed = dynamic_cast<Edit*>(app.windows.back()->root->children[0].get());
        if (!ed) { check(false, "edit found"); }
        else {
            ed->maxChars = 2;
            app.syncAll(*app.windows.back());
            check(limitOf(ed->hwnd) == 2, "the limit of 2 was pushed");
        }
    }

    if (failures == 0) std::printf("\nall checks passed\n");
    else std::printf("\n%d checks FAILED\n", failures);
    return failures ? 1 : 0;
}
