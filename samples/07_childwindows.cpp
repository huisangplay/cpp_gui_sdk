// ============================================================================
//  07_childwindows — containers that own native windows, and widgets that
//  appear AFTER the window is already on screen.
//
//  Purpose: exercise the two parts of the SDK that are easy to get wrong.
//
//  (1) CONTAINERS THAT OWN A NATIVE WINDOW
//      GroupBox, TabControl, ScrollView, Rebar and Pager each create a real
//      HWND and parent their body to it, so the body is clipped by the
//      container and moves with it. A pure layout container (VStack, HStack,
//      Grid) owns no window at all — its children live in whatever window
//      the stack itself lives in. The sample nests all of them.
//
//  (2) RUNTIME ADDITIONS
//      A widget added to a live tree never went through the creation pass
//      that runs at WM_CREATE time, so it has no native window of its own
//      until the SDK creates it on the spot. The sample adds widgets after
//      the window is up, and they must appear, be clickable and take part
//      in the layout.
//
//  What to look for:
//    * the nested GroupBox's frame and title are drawn by the OS, and the
//      inner GroupBox sits inside the outer one, clipped by it
//    * the Rebar's bands can be dragged, resized and maximised; the band
//      widget follows the band
//    * the Pager shows its content inside a real scroll-slot control
//    * clicking "Add a row" adds a REAL button: it appears immediately,
//      it is laid out with the others, and clicking it fires its handler
//    * clicking "Add to the GroupBox" adds a widget INSIDE the group box,
//      not next to it
//    * clicking "Remove" takes the last added widget away again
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

    // ── Status bar ────────────────────────────────────────────────────────
    auto status = std::make_unique<Statusbar>(Statusbar::Options{
        .parts = {
            { L"Ready", 460.0 },
            { L"",      -1.0  },
        },
    });
    Statusbar* statusPtr = status.get();
    auto report = [statusPtr](const std::wstring& what) {
        statusPtr->SetPartText(0, what);
    };

    // ══════════════════════════════════════════════════════════════════════
    //  The Rebar — a real toolbar host, docked to the top of the window
    // ══════════════════════════════════════════════════════════════════════
    //
    // A Rebar owns its bands, and each band owns ONE child widget. The band
    // sizes are in DIPs, like every other size in the SDK.
    auto rebar = std::make_unique<Rebar>();
    rebar->fixedHeight = 64;

    {
        RebarBand band;
        band.title  = L"Tools";
        band.child  = std::make_unique<Toolbar>();
        band.minWidth   = 200;
        band.minHeight  = 32;
        band.initialCx  = 340;
        rebar->bands.push_back(std::move(band));
    }
    {
        RebarBand band;
        band.title  = L"Info";
        band.child  = std::make_unique<Label>(Label::Options{
            .text = L"a label living inside a rebar band",
        });
        band.minWidth  = 160;
        band.initialCx = 220;
        rebar->bands.push_back(std::move(band));
    }

    // ══════════════════════════════════════════════════════════════════════
    //  Root layout
    // ══════════════════════════════════════════════════════════════════════
    auto root = std::make_unique<VStack>();
    root->spacing     = 8;
    root->paddingLeft = root->paddingRight = 10;
    root->paddingTop  = root->paddingBottom = 10;

    // ══════════════════════════════════════════════════════════════════════
    //  Part 1 — nested GroupBoxes
    // ══════════════════════════════════════════════════════════════════════
    //
    // A GroupBox's body is parented to the GroupBox's OWN window, so the
    // body is clipped by the group frame. Nesting works because the inner
    // GroupBox is created inside the outer GroupBox's window.
    auto outer = std::make_unique<GroupBox>(GroupBox::Options{
        .title = L"Outer group",
    });
    outer->fixedHeight = 190;

    auto outerBody = std::make_unique<VStack>();
    outerBody->spacing = 6;

    outerBody->Add(Label{ Label::Options{ .text = L"The outer group owns a native BUTTON window." } });

    auto inner = std::make_unique<GroupBox>(GroupBox::Options{
        .title = L"Inner group (nested)",
    });
    inner->fixedHeight = 110;

    auto innerBody = std::make_unique<HStack>();
    innerBody->spacing = 8;
    innerBody->Add(Label{ Label::Options{ .text = L"clipped by both frames" } });
    innerBody->Add(Button{ Button::Options{ .text = L"Button" } });
    inner->body = std::move(innerBody);
    outerBody->Add(std::move(inner));

    outer->body = std::move(outerBody);
    root->Add(std::move(outer));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 2 — a Pager
    // ══════════════════════════════════════════════════════════════════════
    //
    // A Pager is a real scroll-slot control (WC_PAGESCROLLERW). Its
    // content fills the pager's client area.
    auto pager = std::make_unique<Pager>(Pager::Options{
        .horizontal = true,
    });
    pager->fixedHeight = 90;

    {
        auto content = std::make_unique<HStack>();
        content->spacing = 8;
        content->Add(Label{ Label::Options{ .text = L"pager content" } });
        content->Add(Button{ Button::Options{ .text = L"in the pager" } });
        pager->content = std::move(content);
    }
    root->Add(std::move(pager));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 3 — runtime widget addition
    // ══════════════════════════════════════════════════════════════════════
    //
    // `hostStack` is an ordinary VStack that is already on screen when the
    // buttons below are pressed. Adding to it triggers the runtime
    // creation path: the SDK creates the native window, then runs a
    // layout + sync pass so the new widget is measured and positioned.
    auto hostStack = std::make_unique<VStack>();
    hostStack->spacing = 6;
    hostStack->fixedHeight = 120;

    // The stack starts with ONE child, so the "remove" button has
    // something to remove from the very beginning.
    hostStack->Add(Label{ Label::Options{ .text = L"row 0 (built before the window was shown)" } });

    // A raw pointer for the lambdas: the unique_ptr is moved into the tree
    // below, and a lambda cannot capture a unique_ptr by value.
    VStack* hostPtr = hostStack.get();

    auto addBtn = std::make_unique<Button>(Button::Options{ .text = L"Add a row" });
    addBtn->onClick.connect([hostPtr, report](const ClickEvent&) {
        // A fresh widget, created AFTER the window is up. The SDK gives it
        // a native window on the spot and lays it out with the others.
        auto row = std::make_unique<HStack>();
        row->spacing = 6;
        row->Add(Label{ Label::Options{
            .text = Format(L"row %d (added at runtime)", (int)hostPtr->children.size()),
        } });
        auto b = std::make_unique<Button>(Button::Options{ .text = L"I am clickable" });
        b->onClick.connect([report](const ClickEvent&) {
            report(L"Runtime button: clicked");
        });
        row->Add(std::move(b));
        hostPtr->Add(std::move(row));
        report(Format(L"Added a row — the stack now has %d children",
                      (int)hostPtr->children.size()));
    });

    auto removeBtn = std::make_unique<Button>(Button::Options{ .text = L"Remove the last row" });
    removeBtn->onClick.connect([hostPtr, report](const ClickEvent&) {
        if (hostPtr->children.size() <= 1) {
            report(L"Nothing to remove — the original row stays");
            return;
        }
        // Removing a child frees its native window too: the widget's
        // destructor unregisters its HWND from the Application.
        hostPtr->children.pop_back();
        // Ask for a layout pass so the remaining rows move up.
        hostPtr->requestRelayout();
        report(Format(L"Removed a row — the stack now has %d children",
                      (int)hostPtr->children.size()));
    });

    auto groupTarget = std::make_unique<GroupBox>(GroupBox::Options{
        .title = L"Runtime target",
    });
    groupTarget->fixedHeight = 100;
    {
        auto gbBody = std::make_unique<VStack>();
        gbBody->spacing = 4;
        gbBody->Add(Label{ Label::Options{ .text = L"this box is the target for runtime adds" } });
        groupTarget->body = std::move(gbBody);
    }
    GroupBox* groupPtr = groupTarget.get();

    auto addToGroupBtn = std::make_unique<Button>(Button::Options{ .text = L"Add inside the GroupBox" });
    addToGroupBtn->onClick.connect([groupPtr, report](const ClickEvent&) {
        auto l = std::make_unique<Label>(Label::Options{
            .text = L"added inside the group box",
        });
        groupPtr->body->Add(std::move(l));
        report(L"Added a label inside the GroupBox");
    });

    auto runtimeButtons = std::make_unique<HStack>();
    runtimeButtons->spacing = 8;
    runtimeButtons->Add(std::move(addBtn));
    runtimeButtons->Add(std::move(removeBtn));
    runtimeButtons->Add(std::move(addToGroupBtn));

    root->Add(Label{ Label::Options{ .text = L"Runtime additions:" } });
    root->Add(std::move(runtimeButtons));
    root->Add(std::move(hostStack));
    root->Add(std::move(groupTarget));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"07 — Child windows & runtime";
    window.size    = { 940, 760 };
    window.minWidth  = 620;
    window.minHeight = 520;
    window.content = std::move(root);
    // The Rebar is a shell extra: it is docked to the top of the window,
    // above the content, and the content area shrinks to make room for it.
    window.extras.push_back(std::move(rebar));
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
