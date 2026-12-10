#include "../gui.hpp"
#include <cstdio>
using namespace gui;
static int failures = 0;
static void check(bool ok, const char* text) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", text);
    if (!ok) ++failures;
}
static bool acceptDialog = false;
static unsigned attempts = 0;
static BOOL CALLBACK closeDialog(HWND hwnd, LPARAM) {
    wchar_t cls[64]{};
    ::GetClassNameW(hwnd, cls, 64);
    if (std::wstring(cls) == L"#32770" && ::IsWindowVisible(hwnd))
        ::PostMessageW(hwnd, WM_COMMAND, acceptDialog && attempts < 5 ? IDOK : IDCANCEL, 0);
    return TRUE;
}
static void CALLBACK driveDialog(HWND, UINT, UINT_PTR, DWORD) {
    ++attempts;
    ::EnumThreadWindows(::GetCurrentThreadId(), closeDialog, 0);
}
int main() {
    Application app;
    Observable<std::wstring> path{L"initial.txt"};
    FilePicker::Options options;
    options.bindPath = &path;
    auto picker = std::make_unique<FilePicker>(options);
    auto* p = picker.get();
    check(p->GetPath() == L"initial.txt", "initial model binding");
    p->SetPath(L"中文路径.txt");
    check(path.get() == L"中文路径.txt", "programmatic changes write back");
    Widget& generic = *p;
    generic.SetValue(std::wstring(L"generic.txt"));
    check(generic.GetValueText() == L"generic.txt" && path.get() == L"generic.txt",
          "generic value API reads and writes the bound path");
    int changes = 0;
    p->onChange.connect([&](const ChangeEvent& e) { if (e.sender == p) ++changes; });
    Window w;
    w.size = {500, 160};
    w.content = std::move(picker);
    w.show(app);
    check(p->PathEdit().hwnd != nullptr, "composite edit created");
    ::SetWindowTextW(p->PathEdit().hwnd, L"typed.txt");
    check(p->GetPath() == L"typed.txt" && path.get() == L"typed.txt", "typing updates path and model");
    check(changes == 1, "typing emits one event with picker sender");
    p->SetReadOnly(true);
    check((::GetWindowLongPtrW(p->PathEdit().hwnd, GWL_STYLE) & ES_READONLY) != 0, "readonly applied");
    for (int width : {240, 420, 700}) {
        ::SetWindowPos(app.windows.back()->hwnd, nullptr, 0, 0, width, 160, SWP_NOMOVE | SWP_NOZORDER);
        app.syncAll(*app.windows.back());
        RECT edit{}, button{};
        ::GetWindowRect(p->PathEdit().hwnd, &edit);
        ::GetWindowRect(p->children[1]->hwnd, &button);
        check(edit.right <= button.left && edit.bottom > edit.top && button.right > button.left,
              "resized layout preserves gap and positive dimensions");
    }
    FileDialogOptions invalid;
    invalid.initialDirectory = L"Z:\\__missing_filepicker_directory__";
    auto result = OpenFile(invalid);
    check(result.status == FileDialogStatus::Error && FAILED(result.error) && result.paths.empty(),
          "dialog setup failures are distinct from cancellation");
    FileDialogOptions native;
    native.owner = app.windows.back()->hwnd;
    UINT_PTR timer = ::SetTimer(nullptr, 0, 150, driveDialog);
    check(timer != 0, "modal dialog driver timer created");
    if (timer) {
        auto cancelled = OpenFile(native);
        check(cancelled.status == FileDialogStatus::Cancelled && cancelled.paths.empty(), "native cancellation result");
        acceptDialog = true;
        native.fileName = L"C:\\Windows\\win.ini";
        attempts = 0;
        auto opened = OpenFile(native);
        check(opened.accepted() && opened.paths.size() == 1, "native open accepts existing file");
        attempts = 0;
        auto multiple = OpenFiles(native);
        check(multiple.accepted() && multiple.paths.size() == 1, "multi-selection dialog returns paths");
        p->mode = FilePickerMode::Open;
        p->dialog.fileName = L"C:\\Windows\\win.ini";
        attempts = 0;
        const int before = changes;
        p->Browse();
        check(p->lastResult.accepted() && p->GetPath() == path.get() && changes == before + 1,
              "picker browsing updates model and emits exactly one event");
        acceptDialog = false;
        const std::wstring selected = p->GetPath();
        p->Browse();
        check(p->lastResult.status == FileDialogStatus::Cancelled && p->GetPath() == selected && changes == before + 1,
              "picker cancellation preserves path and emits no change");
        acceptDialog = true;
        native.fileName = L"filepicker_incremental_check.txt";
        native.initialDirectory = L"C:\\Windows\\Temp";
        attempts = 0;
        auto saved = SaveFile(native);
        check(saved.accepted(), "native save returns destination without writing file");
        native.fileName.clear(); native.initialDirectory = L"C:\\Windows";
        attempts = 0;
        auto folder = SelectFolder(native);
        check(folder.accepted() && folder.paths.size() == 1, "native folder selection");
        ::KillTimer(nullptr, timer);
    }
    return failures ? 1 : 0;
}
