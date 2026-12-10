#include "../gui.hpp"
#include <cstdio>
using namespace gui;
static int failed = 0;
static void check(bool value, const char* name) {
    std::printf("[%s] %s\n", value ? "PASS" : "FAIL", name);
    if (!value) ++failed;
}
static BOOL CALLBACK answer(HWND h, LPARAM) {
    wchar_t cls[40]{}; ::GetClassNameW(h, cls, 40);
    if (std::wstring(cls) == L"#32770") ::PostMessageW(h, WM_COMMAND, IDNO, 0);
    return TRUE;
}
static void CALLBACK timerProc(HWND, UINT, UINT_PTR, DWORD) {
    ::EnumThreadWindows(::GetCurrentThreadId(), answer, 0);
}
int main() {
    Application app;
    auto splitter = std::make_unique<Splitter>();
    auto* s = splitter.get();
    auto left = std::make_unique<VStack>();
    auto* stack = left.get();
    left->Add(Button{Button::Options{.text=L"One"}}, Button{Button::Options{.text=L"Two"}});
    s->Add(std::move(left), Label{Label::Options{.text=L"Right"}});
    Window window; window.size = {600, 320}; window.content = std::move(splitter);
    window.show(app);
    check(s->children[0]->hwnd != nullptr, "splitter handle created");
    check(s->bounds_.x == 16 && s->bounds_.y == 16, "default window inset is 16 DIP");
    check(stack->children[1]->bounds_.y - stack->children[0]->bounds_.bottom() >= 7.9, "default row gap is 8 DIP");
    for (bool horizontal : {true, false}) {
        s->horizontal = horizontal;
        for (double length : {4.0, 100.0, 400.0}) {
            s->OnMeasure({length, length});
            s->OnArrange({16, 16, length, length});
            Rect a=s->children[1]->bounds_, b=s->children[2]->bounds_, grip=s->children[0]->bounds_;
            check(a.w >= 0 && a.h >= 0 && b.w >= 0 && b.h >= 0, "small/large panes have nonnegative dimensions");
            check(horizontal ? a.right() <= grip.x && grip.right() <= b.x :
                a.bottom() <= grip.y && grip.bottom() <= b.y, "panes do not overlap handle");
            if (length >= 100) {
                check(horizontal ? grip.x - a.right() == 8 && b.x - grip.right() == 8 :
                    grip.y - a.bottom() == 8 && b.y - grip.bottom() == 8,
                    "both sides of handle reserve density spacing");
            }
        }
    }
    s->horizontal = true;
    app.layoutRoot(*app.windows.back()); app.syncAll(*app.windows.back());
    double before = s->ratio;
    ::SendMessageW(s->children[0]->hwnd, WM_KEYDOWN, VK_RIGHT, 0);
    check(s->ratio > before, "keyboard adjusts ratio");
    // Real pointer hit testing must reach the grip, even when a pane's
    // fixed-width control extends beyond the pane's allocated width.
    stack->children[0]->fixedWidth = 900;
    app.layoutRoot(*app.windows.back()); app.syncAll(*app.windows.back());
    RECT hitRect{}; ::GetWindowRect(s->children[0]->hwnd, &hitRect);
    POINT hit{(hitRect.left + hitRect.right) / 2, (hitRect.top + hitRect.bottom) / 2};
    check(::WindowFromPoint(hit) == s->children[0]->hwnd, "real pointer hit reaches grip above overflowing pane controls");
    POINT oldCursor{}; ::GetCursorPos(&oldCursor);
    RECT grip{}; ::GetWindowRect(s->children[0]->hwnd, &grip);
    ::SendMessageW(s->children[0]->hwnd, WM_LBUTTONDOWN, MK_LBUTTON, 0);
    check(::GetCapture() == s->children[0]->hwnd, "drag captures mouse");
    ::SetCursorPos(grip.left + 40, grip.top + 4);
    before = s->ratio;
    RECT beforeDrag{}; ::GetWindowRect(s->children[0]->hwnd, &beforeDrag);
    {
        // Child subclass messages must use their own window's DPI, even when
        // another window left a different scale on this thread.
        detail::DpiScaleScope otherWindowScale(3.0);
        ::SendMessageW(s->children[0]->hwnd, WM_MOUSEMOVE, MK_LBUTTON, 0);
    }
    check(s->ratio > before, "mouse drag adjusts ratio at the owning window DPI");
    RECT afterDrag{}; ::GetWindowRect(s->children[0]->hwnd, &afterDrag);
    check(afterDrag.left > beforeDrag.left, "mouse drag moves actual native grip window");
    RECT pane{}; ::GetWindowRect(stack->children[1]->hwnd, &pane);
    check(pane.right <= afterDrag.left, "native pane controls follow dragged boundary");
    ::SendMessageW(s->children[0]->hwnd, WM_LBUTTONUP, 0, 0);
    check(::GetCapture() != s->children[0]->hwnd, "drag releases capture");
    ::SetCursorPos(oldCursor.x, oldCursor.y);
    for (double value : {0.3, 0.7, 0.4, 0.6}) {
        s->SetRatio(value);
        check(!::GetUpdateRect(::GetParent(s->children[0]->hwnd), nullptr, FALSE) &&
              !::GetUpdateRect(s->children[0]->hwnd, nullptr, FALSE) &&
              !::GetUpdateRect(stack->children[0]->hwnd, nullptr, FALSE),
              "continuous split moves complete parent and child repaint synchronously");
    }
    s->SetRatio(2); check(s->ratio == 1, "ratio clamps to range");
    window.contentPadding = 0; app.layoutRoot(*app.windows.back());
    check(s->bounds_.x == 0 && s->bounds_.y == 0, "edge-to-edge opt-out");
    Splitter pinned(Splitter::Options{.common={.fixedWidth=240,.fixedHeight=120}});
    pinned.Add(Label{}, Label{});
    Size pinnedSize=pinned.OnMeasure({800,600});
    check(pinnedSize.w == 240 && pinnedSize.h == 120,"splitter honors fixed dimensions when measured");
    check(pinned.prefW_ == 240 && pinned.prefH_ == 120,"splitter publishes preferred dimensions for parent layout");
    HStack row; row.Add(Button{}, Button{}); row.OnMeasure({500,100}); row.OnArrange({0,0,500,100});
    check(row.children[1]->bounds_.x - row.children[0]->bounds_.right() >= 7.9, "default horizontal gap");
    row.spacing=0; row.OnMeasure({500,100}); row.OnArrange({0,0,500,100});
    check(row.children[1]->bounds_.x == row.children[0]->bounds_.right(), "explicit zero gap retained");
    UINT_PTR timer = ::SetTimer(nullptr,0,100,timerProc);
    check(timer != 0, "confirmation driver created");
    if (timer) {
        check(Confirm(L"Incremental confirmation test", app.windows.back()->hwnd) == MessageResult::No,
              "confirmation returns explicit No result");
        ::KillTimer(nullptr,timer);
    }
    return failed ? 1 : 0;
}
