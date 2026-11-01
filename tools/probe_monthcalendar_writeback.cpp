// Contract probe: the MonthCalendar's model write-back.
//
// `SetSelectionText()` sets `value` / `valueEnd` and then writes the
// model back with `GetSelectionText()`. But `GetSelectionText()` reads
// the SELECTION FROM THE NATIVE CONTROL, and the control is updated
// AFTER the write-back:
//
//     value = from;
//     valueEnd = to;
//     if (bindValue) bindValue->set_if_different(GetSelectionText());  // <- OLD
//     if (!hwnd) return;
//     ::SendMessageW(hwnd, MCM_SETCURSEL, 0, (LPARAM)&value);         // <- NEW
//
// So the model received the selection the control had BEFORE the call,
// not the one that was just requested. A bound model and the control
// disagreed until something else corrected them.
//
// The same shape is in `SetSelection()`.
//
// The probe binds a model, sets a selection, and checks what the model
// holds.
#include "gui.hpp"
#include <cstdio>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}
SYSTEMTIME MakeDate(WORD y, WORD m, WORD d) {
    SYSTEMTIME st{};
    st.wYear = y; st.wMonth = m; st.wDay = d;
    return st;
}
} // namespace

int main() {
    Application app;

    // ---- 1. A bound model must hold the selection that was set ---------
    {
        Observable<std::wstring> model;
        auto cal = std::make_unique<MonthCalendar>();
        cal->bind(&model);
        MonthCalendar* p = cal.get();

        auto root = std::make_unique<VStack>();
        root->Add(std::move(cal));
        Window w;
        w.title = L"probe_monthcalendar_writeback";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        p->SetSelectionText(L"2024-06-15");
        std::printf("   model after SetSelectionText: \"%ls\"\n", model.get().c_str());
        check(model.get() == L"2024-06-15",
              "the model holds the selection that was set");

        // The control must agree with the model.
        SYSTEMTIME from{}, to{};
        p->GetSelection(from, to);
        std::printf("   control holds: %04u-%02u-%02u\n",
                    (unsigned)from.wYear, (unsigned)from.wMonth, (unsigned)from.wDay);
        check(from.wYear == 2024 && from.wMonth == 6 && from.wDay == 15,
              "the control holds the selection that was set");
    }

    // ---- 2. The same for the SYSTEMTIME setter ------------------------
    {
        Observable<std::wstring> model;
        auto cal = std::make_unique<MonthCalendar>();
        cal->bind(&model);
        MonthCalendar* p = cal.get();

        auto root = std::make_unique<VStack>();
        root->Add(std::move(cal));
        Window w;
        w.title = L"probe_monthcalendar_writeback2";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        p->SetSelection(MakeDate(2023, 3, 9));
        std::printf("   model after SetSelection: \"%ls\"\n", model.get().c_str());
        check(model.get() == L"2023-03-09",
              "the model holds the selection SetSelection() made");
    }

    // ---- 3. A multi-select range ---------------------------------------
    {
        Observable<std::wstring> model;
        auto cal = std::make_unique<MonthCalendar>();
        cal->multiSelect = true;
        cal->bind(&model);
        MonthCalendar* p = cal.get();

        auto root = std::make_unique<VStack>();
        root->Add(std::move(cal));
        Window w;
        w.title = L"probe_monthcalendar_writeback3";
        w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        p->SetSelectionText(L"2024-06-15 .. 2024-06-20");
        std::printf("   model after range set: \"%ls\"\n", model.get().c_str());
        check(model.get() == L"2024-06-15 .. 2024-06-20",
              "the model holds the range that was set");
    }

    std::printf("\n%s\n", failures ? "DEFECTS PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
