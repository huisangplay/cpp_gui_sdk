// Checks that the checked state of Checkbox and Radio is a TWO-WAY model
// field: assigning it directly and syncing must reach the native control
// (DESIGN.md §12 — a one-directional OnSync turns half of a model's
// values into write-only fields).
//
// Also checks the properties a fix like this can easily break:
//   * a sync pass is idempotent (no repeated native writes),
//   * a programmatic change fires NO signal (DESIGN.md §3.6),
//   * the radio group stays mutually exclusive in the MODEL as well as on
//     screen, and two groups do not cancel each other.
#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static void check(bool ok, const char* name) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", name);
    if (!ok) ++g_fail;
}

static int CheckState(HWND h) {
    LRESULT c = ::SendMessageW(h, BM_GETCHECK, 0, 0);
    return c == BST_CHECKED ? 1 : (c == BST_INDETERMINATE ? 2 : 0);
}

int main() {
    Application app;

    std::printf("Checkbox: the model reaches the control\n");
    {
        int changes = 0;
        auto c = std::make_unique<Checkbox>();
        c->onChange.connect([&](const ChangeEvent&) { ++changes; });
        auto root = std::make_unique<VStack>();
        root->Add(std::move(c));
        Window w; w.title = L"check-field"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* cb = dynamic_cast<Checkbox*>(app.windows.back()->root->children[0].get());
        if (!cb) { check(false, "checkbox found"); }
        else {
            cb->checked = true;
            cb->checkState = 1;
            app.syncAll(*app.windows.back());
            check(CheckState(cb->hwnd) == 1, "checked=true is pushed on sync");

            cb->checked = false;
            cb->checkState = 0;
            app.syncAll(*app.windows.back());
            check(CheckState(cb->hwnd) == 0, "checked=false is pushed on sync");

            check(changes == 0, "a programmatic change fires no onChange");
        }
    }

    std::printf("\nCheckbox: an indeterminate state needs triState\n");
    {
        auto c = std::make_unique<Checkbox>();       // NOT tri-state
        auto root = std::make_unique<VStack>();
        root->Add(std::move(c));
        Window w; w.title = L"check-tri"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* cb = dynamic_cast<Checkbox*>(app.windows.back()->root->children[0].get());
        if (!cb) { check(false, "checkbox found"); }
        else {
            cb->checkState = 2;                       // indeterminate
            app.syncAll(*app.windows.back());
            check(CheckState(cb->hwnd) == 0,
                  "a plain checkbox cannot show indeterminate — it stays unchecked");
            check(cb->checkState == 0,
                  "the model says unchecked too (no disagreement with the screen)");
        }
    }

    std::printf("\nCheckbox: a tri-state box shows indeterminate\n");
    {
        auto c = std::make_unique<Checkbox>();
        c->triState = true;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(c));
        Window w; w.title = L"check-tri2"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* cb = dynamic_cast<Checkbox*>(app.windows.back()->root->children[0].get());
        if (!cb) { check(false, "checkbox found"); }
        else {
            cb->checkState = 2;
            app.syncAll(*app.windows.back());
            check(CheckState(cb->hwnd) == 2, "indeterminate reaches the control");
            check(cb->checkState == 2, "the model keeps the indeterminate state");
            check(cb->checked == false, "the derived bool view is false");
        }
    }

    std::printf("\nRadio: the model reaches the control\n");
    {
        int changes = 0;
        auto r = std::make_unique<Radio>();
        r->onChange.connect([&](const ChangeEvent&) { ++changes; });
        auto root = std::make_unique<VStack>();
        root->Add(std::move(r));
        Window w; w.title = L"radio-field"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* rd = dynamic_cast<Radio*>(app.windows.back()->root->children[0].get());
        if (!rd) { check(false, "radio found"); }
        else {
            rd->checked = true;
            app.syncAll(*app.windows.back());
            check(CheckState(rd->hwnd) == 1, "checked=true is pushed on sync");

            rd->checked = false;
            app.syncAll(*app.windows.back());
            check(CheckState(rd->hwnd) == 0, "checked=false is pushed on sync");

            check(changes == 0, "a programmatic change fires no onChange");
        }
    }

    std::printf("\nRadio: the group stays exclusive in the model too\n");
    {
        auto a = std::make_unique<Radio>();
        auto b = std::make_unique<Radio>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(a));
        root->Add(std::move(b));
        Window w; w.title = L"radio-excl"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* ra = dynamic_cast<Radio*>(app.windows.back()->root->children[0].get());
        auto* rb = dynamic_cast<Radio*>(app.windows.back()->root->children[1].get());
        if (!ra || !rb) { check(false, "radios found"); }
        else {
            ra->checked = true;
            app.syncAll(*app.windows.back());
            check(CheckState(ra->hwnd) == 1, "A is selected on screen");
            check(CheckState(rb->hwnd) == 0, "B is cleared on screen");
            check(rb->checked == false, "B's MODEL is cleared too");

            rb->checked = true;
            app.syncAll(*app.windows.back());
            check(CheckState(rb->hwnd) == 1, "B is selected on screen");
            check(CheckState(ra->hwnd) == 0, "A is cleared on screen");
            check(ra->checked == false, "A's MODEL is cleared too");
        }
    }

    std::printf("\nRadio: two groups do not cancel each other\n");
    {
        auto a = std::make_unique<Radio>();
        auto b = std::make_unique<Radio>();
        auto c = std::make_unique<Radio>();
        c->groupStart = true;
        auto root = std::make_unique<VStack>();
        root->Add(std::move(a));
        root->Add(std::move(b));
        root->Add(std::move(c));
        Window w; w.title = L"radio-groups"; w.size = { 300, 240 };
        w.content = std::move(root);
        w.show(app);

        auto* ra = dynamic_cast<Radio*>(app.windows.back()->root->children[0].get());
        auto* rb = dynamic_cast<Radio*>(app.windows.back()->root->children[1].get());
        auto* rc = dynamic_cast<Radio*>(app.windows.back()->root->children[2].get());
        if (!ra || !rb || !rc) { check(false, "radios found"); }
        else {
            ra->checked = true;
            rc->checked = true;
            app.syncAll(*app.windows.back());
            check(CheckState(ra->hwnd) == 1, "A (group 1) is selected");
            check(CheckState(rc->hwnd) == 1, "C (group 2) is selected");
            check(rb->checked == false, "B (group 1, other radio) is not selected");
            check(rc->checked == true, "C's model is not cancelled by group 1");
        }
    }

    std::printf("\nA user click still updates the model of the sibling\n");
    {
        auto a = std::make_unique<Radio>();
        auto b = std::make_unique<Radio>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(a));
        root->Add(std::move(b));
        Window w; w.title = L"radio-userclick"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* ra = dynamic_cast<Radio*>(app.windows.back()->root->children[0].get());
        auto* rb = dynamic_cast<Radio*>(app.windows.back()->root->children[1].get());
        if (!ra || !rb) { check(false, "radios found"); }
        else {
            // Simulate the user clicking B: the control checks B and
            // clears A on screen. The SDK's WM_COMMAND handler updates the
            // models of both.
            ::SendMessageW(rb->hwnd, BM_CLICK, 0, 0);
            check(rb->checked == true, "B's model says selected");
            check(ra->checked == false, "A's model says not selected");
        }
    }

    std::printf("\nThe selection survives WHICHER radio syncs first\n");
    {
        // The sync order of two radios in a group is not fixed — it depends
        // on the tree walk. If the OLD radio syncs first and pushes its
        // (now stale) state, the NEW selection would be lost. This checks
        // that the result does not depend on the order.
        auto a = std::make_unique<Radio>();
        auto b = std::make_unique<Radio>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(a));
        root->Add(std::move(b));
        Window w; w.title = L"radio-order2"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* ra = dynamic_cast<Radio*>(app.windows.back()->root->children[0].get());
        auto* rb = dynamic_cast<Radio*>(app.windows.back()->root->children[1].get());
        if (!ra || !rb) { check(false, "radios found"); }
        else {
            ra->checked = true;
            app.syncAll(*app.windows.back());
            check(CheckState(ra->hwnd) == 1, "A is selected first");

            // Now select B and sync ONLY A first, then B — the order that
            // would lose the new selection if the old radio pushed first.
            rb->checked = true;
            ra->OnSync();
            rb->OnSync();
            check(CheckState(rb->hwnd) == 1, "B stays selected (A synced first)");
            check(CheckState(ra->hwnd) == 0, "A is cleared (B synced second)");
        }
    }

    std::printf("\nA sync pass is idempotent\n");
    {
        auto c = std::make_unique<Checkbox>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(c));
        Window w; w.title = L"check-idem"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* cb = dynamic_cast<Checkbox*>(app.windows.back()->root->children[0].get());
        if (!cb) { check(false, "checkbox found"); }
        else {
            cb->checked = true;
            app.syncAll(*app.windows.back());
            // The model and the control now agree; syncing again must not
            // change anything (the native state is read back, compared and
            // left alone).
            app.syncAll(*app.windows.back());
            app.syncAll(*app.windows.back());
            check(CheckState(cb->hwnd) == 1, "the state survives repeated syncs");
            check(cb->checked == true, "the model survives repeated syncs");
        }
    }

    if (g_fail == 0) std::printf("\nall checks passed\n");
    else std::printf("\n%d checks FAILED\n", g_fail);
    return g_fail ? 1 : 0;
}
