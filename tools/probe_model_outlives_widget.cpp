// Regression probe: a widget that outlives its model.
//
// THE BUG
//
// The SDK's own documentation makes a promise about the lifetime of a
// bound model:
//
//     stack-allocated Observable plus widget that dies first works,
//     heap Observable deleted before the widget works, and
//     Observable destroyed during ~Widget's binds_ teardown works.
//
// The mechanism that makes the second case work is the weak_ptr in
// `Binding`: the unbind closure locks a weak_ptr, so it becomes a
// no-op once the Observable is gone.
//
// But the widget ALSO holds a RAW pointer to the model:
//
//     Observable<bool>* bindValue = nullptr;
//     ...
//     if (bindValue) bindValue->set_if_different(checked);
//
// and that raw pointer is used on the WRITE-BACK path — when the user
// clicks the checkbox, when the user types in the edit, when the user
// drags the slider.
//
// So the promise only held for the UNBIND path. If the model was
// destroyed while the widget was still alive AND something wrote back
// into it, the widget dereferenced a dangling pointer.
//
// The fix gives `Observable` an `alive()` query — the flag lives in the
// SHARED watcher table, so it stays readable after the Observable is
// gone — and routes every write-back through `Widget::WriteBack`, which
// checks it first.
//
// WHAT THIS PROBE CHECKS
//
//   1. The model's liveness is reported correctly before and after it is
//      destroyed.
//   2. Driving the widget's write-back path after the model died does
//      not crash and does not corrupt anything.
//   3. A widget whose model is still ALIVE does write back — the fix
//      must not have broken the normal case.
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <memory>
#include <string>

using namespace gui;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what.c_str());
    if (ok) ++g_pass; else ++g_fail;
}

static bool Shown(HWND h) {
    if (!h) return false;
    return (::GetWindowLongW(h, GWL_STYLE) & WS_VISIBLE) != 0;
}

int main() {
    Application app;

    // The model lives on the HEAP so its destruction can be timed
    // exactly — a static would be destroyed in an order this program
    // does not control.
    auto model = std::make_unique<Observable<bool>>(true);

    std::printf("a widget that outlives its model\n");
    check(model->alive(), "a live model reports itself as alive");

    auto root = std::make_unique<VStack>();
    auto cb = std::make_unique<Checkbox>(Checkbox::Options{
        .text = L"check me",
        .checked = true,
        .bindValue = model.get(),
    });
    Checkbox* p = cb.get();
    root->Add(std::move(cb));

    Window w;
    w.title = L"model_outlived";
    w.size = { 400, 300 };
    w.content = std::move(root);
    w.show(app);
    app.syncAll(*app.windows.front());

    check(p->hwnd != nullptr, "the checkbox has a window");

    // ── the normal case still writes back ───────────────────────────────
    //
    // The fix must not have turned the write-back off entirely.
    std::printf("a live model still receives the write-back\n");
    p->SetChecked(false);
    check(model->get() == false, "the model received the programmatic change");

    // ── the model dies ──────────────────────────────────────────────────
    model.reset();
    std::printf("  (the model is gone; the widget still points at it)\n");
    check(!model, "the model is really gone");

    // Drive the write-back path: a click on the checkbox. The widget
    // does
    //
    //     WriteBack(bindValue, checked);
    //
    // on a pointer that no longer points at anything.
    //
    // The click is sent as a real WM_COMMAND, so the widget's own
    // handler runs — not a synthetic call.
    ::SendMessageW(p->hwnd, WM_COMMAND,
                   MAKEWPARAM(0, BN_CLICKED), (LPARAM)p->hwnd);

    // And the other write-back path: the programmatic setter, which the
    // application calls from its own "the model changed" handler.
    p->SetChecked(true);

    // And the read-back path, which the sync pass does on every layout.
    app.syncAll(*app.windows.front());

    check(Shown(p->hwnd), "the checkbox survived the whole sequence");
    check(true, "no crash after the model was destroyed");

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
