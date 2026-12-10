// ============================================================================
//  01_controls — every basic control, wired up.
//
//  Purpose: eyeball that each control renders with the modern (ComCtl32 v6)
//  visual style, sizes itself to its content, and reports its events.
//
//  What to look for:
//    * every control is visible and none overlap
//    * the combo drops down with room for its list
//    * the IP address shows four separate, readable fields
//    * the password field masks its content; the spin control only accepts
//      digits
//    * the primary button is drawn as the default button
//    * clicking anything updates the status bar at the bottom
//
//  This is the "catalog" sample: it exists to give you one place where
//  every leaf widget of the SDK is visible at once, so a rendering problem
//  can be attributed to a specific control instead of "somewhere in the
//  app".
// ============================================================================

#include "gui.hpp"

#include <cstdarg>
#include <cstdio>

namespace {

std::wstring Format(const wchar_t* fmt, ...) {
    wchar_t buf[512]{};
    va_list args;
    va_start(args, fmt);
    vswprintf(buf, 512, fmt, args);
    va_end(args);
    return buf;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    using namespace gui;

    Application app{ ApplicationOptions{ .density = Density::Comfortable } };
    Observable<std::wstring> selectedDate{L"2026-12-09"};

    // ── Status bar (an "overlay": pinned to the bottom of the window) ──────
    auto status = std::make_unique<Statusbar>(Statusbar::Options{
        .parts = {
            { L"Ready", 300.0 },
            { L"",      -1.0  },   // -1 = takes the remaining width
        },
    });
    Statusbar* statusPtr = status.get();

    // ── Root layout ───────────────────────────────────────────────────────
    auto root = std::make_unique<VStack>();
    root->spacing     = 8;
    root->paddingLeft = root->paddingRight = 10;
    root->paddingTop  = root->paddingBottom = 10;

    auto dateDemo = std::make_unique<HStack>();
    dateDemo->Add(Label{Label::Options{.text = L"日期选择（点箭头展开日历）"}},
        DateTimePicker{DateTimePicker::Options{
            .kind_ = DateTimePicker::Kind::Date,
            .customFormat = L"yyyy-MM-dd",
            .bindValue = &selectedDate,
        }},
        Edit{Edit::Options{.readOnly = true, .bindText = &selectedDate}});
    root->Add(std::move(dateDemo));

    // ---- Row 1: text-ish controls ---------------------------------------
    auto labels = std::make_unique<HStack>();
    labels->spacing = 8;

    labels->Add(Label{ Label::Options{ .text = L"Plain label" } });
    labels->Add(Label{ Label::Options{ .text = L"Centred", .align = Align::Center } });
    labels->Add(Label{ Label::Options{ .text = L"Warning:", .icon = StockIcon::Warning } });
    labels->Add(Label{ Label::Options{
        .text    = L"a link",
        .link    = true,
        .linkUrl = L"https://example.com",
    } });
    root->Add(std::move(labels));

    // ---- Row 2: buttons --------------------------------------------------
    auto buttons = std::make_unique<HStack>();
    buttons->spacing = 8;

    auto plain = std::make_unique<Button>(Button::Options{ .text = L"Normal" });
    auto primary = std::make_unique<Button>(Button::Options{
        .common  = { .tooltip = L"the default button" },
        .text    = L"Primary",
        .primary = true,
    });
    auto disabled = std::make_unique<Button>(Button::Options{ .text = L"Disabled" });
    disabled->enabled = false;

    // Keep raw pointers: the unique_ptrs are moved into the tree below, but
    // the callbacks still need to reach the widgets.
    Button* plainPtr   = plain.get();
    Button* primaryPtr = primary.get();

    buttons->Add(std::move(plain));
    buttons->Add(std::move(primary));
    buttons->Add(std::move(disabled));
    root->Add(std::move(buttons));

    // ---- Row 3: text entry ----------------------------------------------
    auto edits = std::make_unique<HStack>();
    edits->spacing = 8;

    auto plainEdit = std::make_unique<Edit>(Edit::Options{
        .text        = L"type here",
        .placeholder = L"placeholder",
    });
    auto passwordEdit = std::make_unique<Edit>(Edit::Options{
        .text     = L"secret",
        .password = true,
    });
    auto numberEdit = std::make_unique<Edit>(Edit::Options{
        .placeholder = L"numbers only",
        .number      = true,
        .spin        = true,
        .minValue    = 0,
        .maxValue    = 100,
    });

    edits->Add(std::move(plainEdit));
    edits->Add(std::move(passwordEdit));
    edits->Add(std::move(numberEdit));
    root->Add(std::move(edits));

    // ---- Row 4: choices ---------------------------------------------------
    auto choices = std::make_unique<HStack>();
    choices->spacing = 8;

    auto combo = std::make_unique<ComboBox>(ComboBox::Options{
        .items         = { L"Alpha", L"Beta", L"Gamma" },
        .selectedIndex = 0,
    });
    ComboBox* comboPtr = combo.get();

    auto listBox = std::make_unique<ListBox>(ListBox::Options{
        .items         = { L"One", L"Two", L"Three" },
        .selectedIndex = 1,
    });
    listBox->fixedWidth = 140;

    choices->Add(std::move(combo));
    choices->Add(std::move(listBox));
    root->Add(std::move(choices));

    // ---- Row 5: checkboxes and radios -------------------------------------
    auto flags = std::make_unique<HStack>();
    flags->spacing = 12;

    auto check = std::make_unique<Checkbox>(Checkbox::Options{
        .text    = L"Checkbox",
        .checked = true,
    });
    Checkbox* checkPtr = check.get();

    auto tri = std::make_unique<Checkbox>(Checkbox::Options{
        .text       = L"Tristate",
        .triState   = true,
        .checkState = 2,
    });
    Checkbox* triPtr = tri.get();

    flags->Add(std::move(check));
    flags->Add(std::move(tri));
    root->Add(std::move(flags));

    auto radios = std::make_unique<HStack>();
    radios->spacing = 12;
    radios->Add(Radio{ Radio::Options{ .text = L"Option A", .checked = true, .groupStart = true } });
    radios->Add(Radio{ Radio::Options{ .text = L"Option B" } });
    radios->Add(Radio{ Radio::Options{ .text = L"Option C" } });
    root->Add(std::move(radios));

    // ---- Row 6: specialised inputs ---------------------------------------
    auto inputs = std::make_unique<HStack>();
    inputs->spacing = 8;

    auto ip = std::make_unique<IpAddress>(IpAddress::Options{
        .a = 192, .b = 168, .c = 1, .d = 42,
    });
    IpAddress* ipPtr = ip.get();

    auto date = std::make_unique<DateTime>(DateTime::Options{
        .kind_ = DateTimePicker::Kind::Date,
    });
    DateTime* datePtr = date.get();

    auto hotkey = std::make_unique<Hotkey>(Hotkey::Options{
        .modifiers = HOTKEYF_CONTROL,
        .vkey     = 'S',
    });

    auto calendar = std::make_unique<MonthCalendar>(MonthCalendar::Options{});

    inputs->Add(std::move(ip));
    inputs->Add(std::move(date));
    inputs->Add(std::move(hotkey));
    inputs->Add(std::move(calendar));
    root->Add(std::move(inputs));

    // ---- Row 7: sliders and progress -------------------------------------
    auto sliders = std::make_unique<HStack>();
    sliders->spacing = 8;
    // The slider is 32 DIPs tall and the progress bar 18. Left top-aligned
    // they looked like they belonged to different rows, so the pair is
    // centred against each other.
    sliders->align = Align::Center;

    auto slider = std::make_unique<Slider>(Slider::Options{
        .minValue = 0,
        .maxValue = 100,
        .value    = 35,
    });
    slider->fixedWidth = 200;
    Slider* sliderPtr = slider.get();

    auto progress = std::make_unique<Progress>(Progress::Options{
        .minValue = 0,
        .maxValue = 100,
        .value    = 35,
    });
    progress->fixedWidth = 200;

    sliders->Add(std::move(slider));
    sliders->Add(std::move(progress));
    root->Add(std::move(sliders));

    // ---- Row 8: a framed group --------------------------------------------
    auto group = std::make_unique<GroupBox>(GroupBox::Options{ .title = L"GroupBox" });
    auto groupBody = std::make_unique<HStack>();
    groupBody->spacing = 8;
    groupBody->Add(Button{ Button::Options{ .text = L"In group" } });
    groupBody->Add(Label{ Label::Options{ .text = L"also in the group" } });
    group->body = std::move(groupBody);
    root->Add(std::move(group));

    // ---- Wiring: report events in the status bar --------------------------
    int clickCount = 0;

    plainPtr->onClick.connect([statusPtr, &clickCount](const ClickEvent&) {
        clickCount += 1;
        statusPtr->SetPartText(0, Format(L"Clicked %d time(s)", clickCount));
    });
    primaryPtr->onClick.connect([statusPtr](const ClickEvent&) {
        statusPtr->SetPartText(0, L"Primary clicked");
    });
    checkPtr->onChange.connect([statusPtr, checkPtr](const ChangeEvent&) {
        statusPtr->SetPartText(0, Format(L"Checkbox = %s", checkPtr->checked ? L"on" : L"off"));
    });
    triPtr->onChange.connect([statusPtr, triPtr](const ChangeEvent&) {
        // A tristate checkbox has three states, so the raw state is more
        // informative than the bool view of it.
        static const wchar_t* names[] = { L"unchecked", L"checked", L"indeterminate" };
        int s = triPtr->checkState;
        statusPtr->SetPartText(0, Format(L"Tristate = %s",
                                         (s >= 0 && s <= 2) ? names[s] : L"?"));
    });
    ipPtr->onChange.connect([statusPtr, ipPtr](const ChangeEvent&) {
        statusPtr->SetPartText(0, Format(L"IP = %d.%d.%d.%d",
                                         ipPtr->a, ipPtr->b, ipPtr->c, ipPtr->d));
    });
    comboPtr->onSelect.connect([statusPtr](const SelectEvent& e) {
        statusPtr->SetPartText(0, Format(L"Combo selection = %d", e.index));
    });
    sliderPtr->onChange.connect([statusPtr, sliderPtr](const ChangeEvent&) {
        statusPtr->SetPartText(0, Format(L"Slider = %d", sliderPtr->value));
    });
    datePtr->onChange.connect([statusPtr](const ChangeEvent&) {
        statusPtr->SetPartText(0, L"Date changed");
    });

    auto confirm = std::make_unique<Button>(Button::Options{.text = L"消息与确认对话框"});
    confirm->onClick.connect([statusPtr](const ClickEvent&) {
        HWND owner = ::GetAncestor(statusPtr->hwnd, GA_ROOT);
        auto result = Confirm(L"是否继续操作？", owner);
        statusPtr->SetPartText(0, result == MessageResult::Yes ? L"已确认" : L"未确认");
        if (result == MessageResult::Yes)
            ShowMessage({owner, L"操作结果", L"操作已确认。", MessageIcon::Information, MessageButtons::OK});
    });
    root->Add(std::move(confirm));

    // Native dialogs through a reusable path field (open / save / folder).
    for (auto mode : { FilePickerMode::Open, FilePickerMode::Save, FilePickerMode::Folder }) {
        auto picker = std::make_unique<FilePicker>(FilePicker::Options{
            .placeholder = mode == FilePickerMode::Folder ? L"选择输出目录" : L"输入路径或点击浏览…",
            .mode = mode,
            .dialog = FileDialogOptions{
                .title = mode == FilePickerMode::Open ? L"打开文件" :
                         mode == FilePickerMode::Save ? L"保存文件" : L"选择文件夹",
                .defaultExtension = L"txt",
                .filters = {{L"文本文件", L"*.txt"}, {L"所有文件", L"*.*"}},
            },
        });
        auto* ptr = picker.get();
        picker->onChange.connect([ptr, statusPtr](const ChangeEvent&) {
            statusPtr->SetPartText(0, ptr->GetPath());
        });
        picker->onError.connect([ptr, statusPtr](const ChangeEvent&) {
            statusPtr->SetPartText(0, Format(L"文件对话框错误：0x%08lX", (unsigned long)ptr->lastResult.error));
        });
        root->Add(Label{Label::Options{.text = mode == FilePickerMode::Open ? L"打开文件" :
            mode == FilePickerMode::Save ? L"保存文件" : L"输出目录"}}, std::move(picker));
    }

    auto advanced = std::make_unique<CollapsibleGroup>(CollapsibleGroup::Options{.title = L"高级选项"});
    advanced->Body().Add(Edit{Edit::Options{.placeholder = L"折叠后保留输入内容"}},
                     Checkbox{Checkbox::Options{.text = L"启用高级功能"}});
    root->Add(std::move(advanced));
    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"01 — Controls";
    // Scroll the catalog so all controls retain their natural row height.
    window.size    = { 900, 800 };
    auto scroll = std::make_unique<ScrollView_>();
    scroll->body = std::move(root);
    window.content = std::move(scroll);
    window.overlays.push_back(std::move(status));

    window.show(app);
    TrayIcon tray;
    HWND host = app.windows.back()->hwnd;
    MenuItem showItem{L"显示窗口"};
    showItem.onClick.connect([host](const ClickEvent&) {
        ::ShowWindow(host, SW_RESTORE); ::SetForegroundWindow(host);
    });
    tray.menu.push_back(std::move(showItem));
    MenuItem exitItem{L"退出"};
    exitItem.onClick.connect([host](const ClickEvent&) { ::PostMessageW(host, WM_CLOSE, 0, 0); });
    tray.menu.push_back(std::move(exitItem));
    tray.onDoubleClick.connect([host](const ClickEvent&) {
        ::ShowWindow(host, SW_RESTORE); ::SetForegroundWindow(host);
    });
    if (!tray.Show(nullptr, L"GUI SDK 控件示例", host)) statusPtr->SetPartText(0, L"托盘图标创建失败");
    return app.Run();
}
