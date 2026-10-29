// gui.hpp — header-only modern C++ Win32 GUI SDK.
//
// A single header containing both the public API and its implementation.
//
// Usage:
//   #include "gui.hpp"
//   using namespace gui;
//
//   Application app;
//
//   Window window;
//   window.title = L"Demo";
//   window.size  = { 800, 600 };
//
//   auto v = std::make_unique<VStack>();
//   v->Add(Label{ Label::Options{ .text = L"Hello" } });
//
//   Button btn{ Button::Options{ .text = L"Click me" } };
//   btn.onClick.connect([](const ClickEvent& e){
//       MessageBoxW(nullptr, L"hi", L"x", 0);
//   });
//   v->Add(std::move(btn));
//
//   window.content = std::move(v);
//
//   window.show(app);
//   return app.Run();
//
// Layout of this file:
//   1. Public API  — types, widgets, events, containers.
//   2. Implementation — the Win32 code behind every declaration above.

#pragma once

#ifndef GUI_HPP
#define GUI_HPP

// RichEdit control version and API family must be set BEFORE <windows.h>
// is pulled in, because <richedit.h> gates CHARFORMAT2W and MSFTEDIT_CLASS
// behind these. Default _RICHEDIT_VER is 0x0800 in MinGW, but we want the
// 0x0400-era byte values for SendMessage calls.
#ifndef _RICHEDIT_VER
#  define _RICHEDIT_VER 0x0400
#endif
#ifndef WINAPI_FAMILY
#  define WINAPI_FAMILY WINAPI_FAMILY_DESKTOP_APP
#endif
#ifndef _RICHEDIT_
#define _RICHEDIT_
#endif

// Windows headers — we define WIN32_LEAN_AND_MEAN and NOMINMAX ourselves.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// CRITICAL: force the Unicode (wide) Win32 API surface.
//
// Every string in this SDK is a std::wstring and every native call is the
// "...W" variant (CreateWindowExW, SetWindowTextW, SendMessageW, ...). But
// the generic class-name macros that the SDK passes to those W functions —
// TOOLTIPS_CLASS, UPDOWN_CLASS, TRACKBAR_CLASS, PROGRESS_CLASS,
// STATUSCLASSNAMEW, WC_TABCONTROLW, ... — expand to char* when UNICODE is
// not defined, because each one is `L"##name` under UNICODE and `"##name`
// otherwise. Linking then fails to even compile with:
//
//   error: cannot convert 'const char*' to 'LPCWSTR'
//   (in CreateWindowExW(0, TOOLTIPS_CLASS, ...), LoadImageW(...,
//    IDC_ARROW, ...), ListView_SetItemText(...), etc.)
//
// A header-only SDK cannot depend on the consumer passing -DUNICODE on the
// command line, so the header establishes the invariant itself — before
// <windows.h> is first pulled in. This must come AFTER any user-provided
// UNICODE/_UNICODE decision, hence the #ifndef guards: an explicit
// -DUNICODE=0 / -D_ANSI_CODEPAGE by the consumer still wins and we honour
// it.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
// RichEdit — _RICHEDIT_ and _RICHEDIT_VER are defined at the top of this
// file (must happen before any <windows.h> include). See comment there.
// Common controls v6
#ifndef _WIN32_IE
#define _WIN32_IE 0x0700
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0603
#endif

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
// Undef the guard macro set at the top of this file so richedit.h's body
// is processed (not silently skipped). This must happen *after* the other
// Windows headers that may also gate on _RICHEDIT_.
#ifdef _RICHEDIT_
#  undef _RICHEDIT_
#endif
#include <richedit.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <shlwapi.h>
// GDI+ for DPI-aware Image rendering (supports PNG/JPEG/BMP with scaling)
#include <gdiplus.h>
#include <prsht.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

// FR_MATCHCASE lives in <commdlg.h>, which the SDK does not pull in.
// The value is part of the documented Win32 API, so define it here when
// the header was not included.
#ifndef FR_MATCHCASE
#  define FR_MATCHCASE 0x00000004
#endif

// MSVC accepts `#pragma comment(lib, ...)`. GCC and Clang both warn
// about unknown pragmas, so wrap each one in a GCC/Clang-specific
// `_Pragma("GCC diagnostic ignored ...")` block. On MSVC the literal
// `#pragma comment` is preserved so the linker still auto-resolves
// comctl32.lib etc.
// clang-format off
#ifndef __GNUC__
#  pragma comment(lib, "comctl32.lib")
#  pragma comment(lib, "user32.lib")
#  pragma comment(lib, "gdi32.lib")
#  pragma comment(lib, "advapi32.lib")
#  pragma comment(lib, "shell32.lib")
#  pragma comment(lib, "shlwapi.lib")
#  pragma comment(lib, "uxtheme.lib")
#else
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wunknown-pragmas"
#  pragma comment(lib, "comctl32.lib")
#  pragma comment(lib, "user32.lib")
#  pragma comment(lib, "gdi32.lib")
#  pragma comment(lib, "advapi32.lib")
#  pragma comment(lib, "shell32.lib")
#  pragma comment(lib, "shlwapi.lib")
#  pragma comment(lib, "uxtheme.lib")
#  pragma GCC diagnostic pop
#endif
// clang-format on

namespace gui {

// ───────────────────── basic types ─────────────────────

struct Point { double x = 0, y = 0; };
struct Size  { double w = 0, h = 0; };
struct Rect  { double x = 0, y = 0, w = 0, h = 0;
               Rect() = default;
               Rect(double X, double Y, double W, double H) : x(X), y(Y), w(W), h(H) {}
               double right()  const { return x + w; }
               double bottom() const { return y + h; } };

enum class Align { Left, Center, Right, Stretch };
enum class StockIcon { None, Info, Warning, Error, App, Question, Search, Print, Undo, Redo, Cut, Copy, Paste, Delete };

// ───────────────────── options & density ─────────────────────
//
// Every widget can be configured two ways: by assigning to its public
// fields, or by handing it an `Options` struct. The second form exists
// because the fields are numerous, a long run of `w->x = ...` assignments
// is easy to get wrong, and an `Options` struct can be shared between two
// widgets. `Options` is an aggregate, so it supports C++20 designated
// initializers:
//
//   gui::Button b{ gui::Button::Options{ .text = L"OK", .primary = true } };
//
// The widget types themselves are NOT aggregates — `Widget` owns virtual
// functions, so `gui::Button b{ .text = L"OK" }` does not compile. The
// `Options` struct is the supported replacement.
//
// RULES FOR AN `Options` STRUCT
// -----------------------------
// It must stay a COPYABLE aggregate, so it may not own a widget:
//
//   gui::GroupBox g{ gui::GroupBox::Options{ .title = L"Info" } };
//   g.body = std::make_unique<gui::VStack>();   // assigned after
//
// This applies to `ScrollView_::body`, `Pager_::content`,
// `TabControl_::tabs`, `Rebar_::bands` and `RichEdit_::runs`.
//
// It must not shadow a base-class field. `Widget` declares `fixedWidth` /
// `fixedHeight` as `int`; a derived widget that re-declares them SHADOWS
// the base field, so `Options::common.fixedWidth` is written to the base
// while the derived `OnMeasure` reads the shadowing one — and the
// requested size is silently dropped. Always use the inherited field.

// The properties every widget understands.
//
// Each widget exposes a nested `Options` struct that embeds one of these
// as `common`, plus the fields specific to that widget:
//
//   gui::Button b{ gui::Button::Options{ .common = { .fixedWidth = 120 },
//                                         .text = L"OK" } };
struct WidgetOptions {
    // Hard size constraints. 0 = size to content.
    //
    // The unit is user-DIP (96-DPI units) unless `physicalSize` is set,
    // in which case the values are raw physical pixels.
    int  fixedWidth  = 0;
    int  fixedHeight = 0;
    bool visible = true;
    bool enabled = true;
    // Flexbox ratio for the leftover space on each axis. 0 = do not grow.
    // `flexGrow` is the X axis, `flexGrowY` the Y axis.
    double flexGrow  = 0.0;
    double flexGrowY = 0.0;
    std::wstring tooltip;
    // Accept files dropped from Explorer (WM_DROPFILES).
    bool acceptFiles = false;
    // Interpret fixedWidth / fixedHeight as raw physical pixels instead of
    // user-DIPs. See Widget::physicalSize.
    bool physicalSize = false;
};

// Layout density — the default gap between siblings and the default
// inset of a container.
//
// A container leaves `spacing` / `padding*` at the sentinel value -1
// ("inherit"), and the application resolves those to the metrics of its
// configured density. Assigning an explicit value (including 0) always
// wins, so "I want no gap" is still expressible.
enum class Density { Compact, Comfortable, Spacious };

struct DensityMetrics {
    double spacing    = 8;    // gap between siblings
    double padding    = 10;   // container inset
    double rowHeight  = 24;   // default height of a button-like control
    double fieldWidth = 180;  // default width of a text input
    double listWidth  = 200;  // default width of a list / tree
    double indent     = 16;   // nested indent
    double buttonWidth = 75;  // default (minimum) width of a button
};

inline DensityMetrics MetricsFor(Density d) {
    switch (d) {
        case Density::Compact:    return { 6,  6, 22, 160, 180, 12, 70 };
        case Density::Spacious:   return { 12, 16, 28, 220, 240, 20, 90 };
        case Density::Comfortable:
        default:                   return { 8, 10, 24, 180, 200, 16, 75 };
    }
}

// Sentinel meaning "take the application default".
inline constexpr double kInherit = -1.0;

// Resolve a spacing / padding value that may be the `kInherit` sentinel.
//
// A negative value means "use the application's density metric"; a
// non-negative value is taken literally (so 0 really does mean "no gap").
//
// The widgets' own fields default to 0, so a layout that never mentions
// spacing is unaffected by the density system. Opting in is explicit:
// `stack.spacing = gui::kInherit;`.
inline double ResolveMetric(double value, double densityDefault) {
    return value < 0 ? densityDefault : value;
}

// The density metrics of the running Application, or the built-in
// Comfortable defaults when no Application exists yet.
//
// Needs the current Application pointer, so it is declared here and
// defined in the implementation section below.
const DensityMetrics& ActiveMetrics();

// ───────────────────── application options ─────────────────────

// The font every widget renders with. The defaults reproduce the SDK's
// historical behaviour (9pt Segoe UI, the Windows 10/11 UI font).
struct FontOptions {
    std::wstring family = L"Segoe UI";   // empty = let GDI pick
    int  sizePt   = 9;                   // point size
    int  weight   = FW_NORMAL;           // LOGFONT lfWeight
    bool italic   = false;
    bool antialias = true;               // CLEARTYPE_QUALITY when true
};

// Application-wide configuration.
//
// Passed to the Application constructor:
//
//   gui::Application app{ gui::ApplicationOptions{ .density = gui::Density::Compact } };
//
// Everything here has a sensible default, so `gui::Application app;` keeps
// working exactly as before.
struct ApplicationOptions {
    FontOptions font{};
    // Spacing / padding / control sizes used by every widget that does not
    // pin its own size.
    Density density = Density::Comfortable;
    // Opt out of Per-Monitor-V2 DPI awareness (useful for tools that embed
    // the SDK in a host process that owns the DPI context).
    bool perMonitorDpi = true;
    // Register the common controls and enable visual styles.
    bool visualStyles = true;
    // The window's background colour.
    //
    // Every child control that paints text asks its parent for a brush via
    // WM_CTLCOLOR*. If the parent answers with a mismatched brush, the
    // text sits on a visible rectangle of the wrong colour — the classic
    // "grey box behind the label" artefact. The SDK answers every
    // WM_CTLCOLOR* with this colour, so text, checkboxes, radio buttons
    // and group boxes all blend into the window surface.
    //
    // This is a plain RGB value (use RGB(r,g,b)), NOT a COLOR_* system
    // colour index: COLOR_WINDOW is the index 5, and passing it straight
    // to CreateSolidBrush would paint the window near-black.
    COLORREF background = RGB(255, 255, 255);
    // The colour used for the text of controls that paint their own
    // captions (static text, checkbox / radio captions, group-box titles).
    COLORREF textColor = RGB(0, 0, 0);
    // The colour of a scroll bar's TRACK — the band the thumb travels
    // along, i.e. everything in the bar that is NOT the thumb and NOT an
    // arrow button.
    //
    // A Win32 scroll bar paints its track with the brush the parent
    // returns for WM_CTLCOLORSCROLLBAR, while the thumb and the arrow
    // buttons use the system button colours. Answering that message with
    // the window background therefore leaves the track white and only the
    // thumb grey — a half-grey scroll bar whose movable range reads as
    // part of the content behind it. This colour makes the whole movable
    // range one surface, so the thumb is clearly seen as a slider ON a
    // track rather than as a stray grey rectangle.
    //
    // The default is the system scroll bar track colour (COLOR_SCROLLBAR,
    // a light neutral grey). It is deliberately a little darker than the
    // thumb (COLOR_BTNFACE, F0F0F0) so the thumb stays legible as a
    // raised slider ON the track. Set it to match a dark application
    // background if the app is dark-themed.
    COLORREF scrollTrackColor = RGB(240, 240, 240);
};

// ───────────────────── events ─────────────────────

struct Widget;        // fwd
struct Application;   // fwd — Widget keeps a back-pointer to its owner
struct Window;        // fwd — Application::Win points back at the Window that
                      // created it, so its record can be removed on teardown

namespace detail {
    // DPI scale factor. User code specifies all sizes in 96-DPI DIPs
    // (e.g. win.size = {1280, 720}, tabs.fixedWidth = 1240). At runtime we
    // compute the actual DPI of the top-level HWND and store a scale factor
    // here. The window-create path uses this to convert user DIPs to
    // physical pixels before calling CreateWindowExW. Widget bounds and
    // SetWindowPos calls also multiply by this factor. GetClientRect results
    // are divided by this factor before being passed to OnMeasure, so the
    // layout code keeps thinking in user DIPs.
    //
    // It lives next to the widget declarations so that the inline widget
    // bodies can convert sizes too — a control whose Win32 API takes
    // pixels must not be handed a raw DIP value.
    //
    // thread_local so per-thread window creation does not race when the user
    // uses worker threads. Window procedures run on their creating thread in
    // Win32, which is the natural granularity.
    //
    // This value is the scale of the window CURRENTLY being laid out, synced
    // or messaged — not a process-wide constant. Two windows on monitors of
    // different DPI coexist happily because every entry point that touches a
    // window's tree installs that window's own scale for the duration (see
    // DpiScaleScope below); between such scopes the value is only the last
    // window's scale, so nothing may cache it across a call.
    inline thread_local double g_dpiScale = 1.0;

    // The two conversions the SDK needs. Every DIP -> pixel and
    // pixel -> DIP boundary in the code goes through these, so the
    // rounding rule is stated once instead of at every call site.
    //
    // The scale is clamped to a sane minimum: a zero or negative scale
    // would make every conversion divide by zero or collapse every
    // control to zero size.
    inline double Scale() { return g_dpiScale > 0.25 ? g_dpiScale : 1.0; }

    // Install `scale` as the thread's DPI scale for the enclosing block and
    // restore the previous value on the way out.
    //
    // Why this exists: `g_dpiScale` used to be set ONLY by Window::show and by
    // WM_DPICHANGED, i.e. it described "the last window that happened to
    // change DPI". Every subsequent layout/sync/message pass on ANY window
    // then used that one scale. With two windows on monitors of different DPI
    // — the normal case on a laptop plus an external screen — the window on
    // the sparser monitor was laid out with the denser monitor's multiplier,
    // so its controls came out the wrong physical size and its DIP<->px
    // round-trips disagreed with each other.
    //
    // A scoped install is the minimal correct fix: the layout engine and all
    // the widget OnSync/OnArrange/OnWin32Message code keep reading
    // detail::Scale() exactly as before (no signature churn through hundreds
    // of call sites), but the value they read is always the one belonging to
    // the window being processed.
    //
    // Re-entrancy: nesting is fine because each scope restores the value it
    // found. That matters for WM_DPICHANGED, which changes the scale and then
    // re-enters layout+sync from inside its own handler.
    struct DpiScaleScope {
        double prev;
        explicit DpiScaleScope(double scale)
            : prev(g_dpiScale) {
            g_dpiScale = (scale > 0.25) ? scale : 1.0;
        }
        ~DpiScaleScope() { g_dpiScale = prev; }
        DpiScaleScope(const DpiScaleScope&) = delete;
        DpiScaleScope& operator=(const DpiScaleScope&) = delete;
    };

    // DIP -> physical pixels (for Win32 APIs that take pixels).
    inline int DipToPx(double dip) {
        return (int)std::lround(dip * Scale());
    }
    // Physical pixels -> DIP (for values read back from Win32).
    inline double PxToDip(double px) {
        return px / Scale();
    }

    // A control-ID allocator, for the owner-draw controls.
    //
    // Win32 delivers WM_DRAWITEM to the PARENT of an owner-draw control and
    // puts the control's ID in the message's wParam. An ID of 0 — which is
    // what CreateWindowExW hands out when hMenu is nullptr — makes wParam
    // useless for telling several owner-draw controls apart.
    //
    // The IDs only have to be unique among the siblings of one parent, so a
    // plain counter is enough. thread_local for the same reason
    // g_dpiScale is: widgets may be created on a worker thread, and each
    // thread has its own window tree.
    //
    // The base is 0x8000 to stay clear of the ranges the SDK already uses
    // for WM_COMMAND dispatch: StatusBar 100-200, Toolbar 3000+, MenuBar
    // 5000+. A control id of 0 is reserved by Win32 (it means "no id"),
    // which is exactly the value that broke owner-draw before.
    //
    // The counter WRAPS, and the wrap is load-bearing:
    //
    // WM_COMMAND and WM_DRAWITEM carry the id in wParam's LOWORD, so an id
    // above 0xFFFF is truncated before the dispatcher ever sees it — two
    // different Image widgets would then look like the same id and only one
    // of them would draw. A raw incrementing counter crosses 0xFFFF after
    // ~32k Images: measured, 40000 allocations produced 12233 ids outside
    // the 16-bit window. Wrapping inside 0x8000..0xFFFF keeps every id
    // representable forever. Reuse is safe because Win32 only requires
    // uniqueness among SIBLINGS, and reaching the wrap takes 32k live
    // owner-draw controls in one window.
    inline thread_local int g_nextControlId = 0x8000;
    inline int NextControlId() {
        // 0x8000..0xFFFF inclusive is (0xFFFF - 0x8000 + 1) = 0x8000 ids.
        if (g_nextControlId < 0x8000 || g_nextControlId >= 0xFFFF)
            g_nextControlId = 0x8000;
        return ++g_nextControlId;
    }

    // Keeping a model's selection index in step with an insertion or a
    // removal. ComboBox, ListBox and ListView all keep the same shape of
    // model — an index into a list of items — so the adjustment is the same
    // for all three.
    //
    // Inserting at `at` shifts every item from `at` onwards down by one, so
    // the selected item moves from `sel` to `sel + 1` when it sits at or
    // after the insertion point. Leaving the index alone would silently
    // re-point the model at a DIFFERENT item — and because OnSync pushes
    // the model back into the native control, the visible selection would
    // snap to that other item.
    inline int ShiftSelectionAfterInsert(int sel, int at) {
        return (sel >= at) ? sel + 1 : sel;
    }

    // Removing the item at `at` shifts every later item down by one, so a
    // selection at `at + 1` becomes `at`. Leaving the index alone would
    // silently re-point the model at a DIFFERENT item.
    //
    // When the SELECTED item itself is removed, the index stays put and now
    // refers to the item that slid up into its place, so the selection
    // follows its neighbour. If the removed item was the last one, the
    // selection moves to the new last item.
    inline int ShiftSelectionAfterRemove(int sel, int at, int countAfter) {
        if (sel >= countAfter) return countAfter - 1;
        if (sel > at)     return sel - 1;
        return sel;
    }

    // A DIP rectangle converted to physical pixels, ready to be handed to
    // CreateWindowExW (which takes x, y, w, h as four separate ints).
    //
    // Every widget's OnCreate needs this, so the conversion is stated
    // once here instead of being repeated at each call site — where a
    // forgotten scale factor on ONE axis produces a widget that is
    // correctly sized but misplaced.
    struct RectPx { int x = 0, y = 0, w = 0, h = 0; };

    // Convert by rounding the two EDGES of the rectangle, never `x` and `w`
    // separately.
    //
    // Rounding position and size independently breaks the invariant that
    // makes a layout look right: that a child's right edge lands on exactly
    // the pixel where the next child's left edge starts. The layout places
    // siblings exactly adjacent in DIPs, so the edges agree in doubles — but
    // `lround(x*s) + lround(w*s)` is not always `lround((x+w)*s)`.
    //
    // Measured at 225% scale, a row of zero-spacing children:
    //
    //     child[3]  x=30 w=14   ->  lround(30*2.25)=68, lround(14*2.25)=32
    //                               so its right edge rendered at 68+32=100
    //     child[4]  x=44        ->  lround(44*2.25)=99
    //
    // i.e. child[3] claimed one pixel that child[4] also started on, so the
    // two overlapped by 1px. Rounding the edges instead gives 68..99 and
    // 99..113: seamless. With a gap of one pixel instead of an overlap the
    // symptom is a hairline of the parent's background showing through.
    //
    // Both cases show up at the ordinary Windows laptop settings (125%,
    // 150%, 175%, 225%) on any layout with fractional DIP positions, so the
    // conversion is done once, here, for every widget.
    inline RectPx ToPx(const Rect& r) {
        const int x0 = DipToPx(r.x);
        const int y0 = DipToPx(r.y);
        const int x1 = DipToPx(r.x + std::max(1.0, r.w));
        const int y1 = DipToPx(r.y + std::max(1.0, r.h));
        // The edge difference can still be 0 at a tiny scale (a 0.4 DIP
        // widget rounds both edges to the same pixel). Win32 treats a zero
        // extent as "no size", so clamp to 1 — a widget with a positive DIP
        // size must be visible.
        RectPx p{ x0, y0, x1 - x0, y1 - y0 };
        if (p.w < 1) p.w = 1;
        if (p.h < 1) p.h = 1;
        return p;
    }

    // The window's current caption, or an empty string.
    //
    // GetWindowTextW TRUNCATES: it copies at most `n` characters INCLUDING
    // the terminator. A fixed-size buffer therefore compares only the
    // first n-1 characters of the real caption, so for a longer caption
    // the comparison never matches and the caller rewrites the text on
    // every single sync pass — defeating the whole point of the
    // "did it change?" check (the redundant SetWindowTextW invalidates
    // the old caption's ink rectangle, and the SDK goes to a lot of
    // trouble to avoid that).
    //
    // The length is asked for first, so the buffer is always big enough.
    // That also means the full text limit of the control is respected —
    // Edit's ~30 KB and RichEdit's 64 KB both come back whole.
    inline std::wstring WindowCaption(HWND h) {
        if (!h) return {};
        const int len = ::GetWindowTextLengthW(h);
        if (len <= 0) return {};
        std::wstring s((size_t)len + 1, L'\0');
        const int got = ::GetWindowTextW(h, &s[0], (int)s.size());
        if (got <= 0) return {};
        s.resize((size_t)got);
        return s;
    }

    // True when the window's caption differs from `want` — i.e. when the
    // caller should write it. Uses the length-accurate read above.
    inline bool CaptionNeedsUpdate(HWND h, const std::wstring& want) {
        return WindowCaption(h) != want;
    }

    // The file paths carried by a DROPFILES payload.
    //
    // DragQueryFileW's length query (a null buffer, size 0) returns the
    // path length EXCLUDING the terminator, while the copy call copies at
    // most `cchFile` characters INCLUDING it. A buffer of exactly `len`
    // characters therefore holds only `len - 1` real characters, and the
    // LAST character of every path is silently truncated:
    //
    //     "C:\foo.txt"  ->  "C:\foo.tx"
    //
    // The dropped file then does not exist, so a handler that opens it
    // fails with "file not found" — for a path the user really did drop.
    // The terminator has to fit, so the buffer is len + 1 and the string
    // is trimmed back to the number of characters actually copied.
    inline std::vector<std::wstring> DropFilePaths(HDROP hdrop) {
        std::vector<std::wstring> paths;
        if (!hdrop) return paths;
        const UINT n = ::DragQueryFileW(hdrop, 0xFFFFFFFF, nullptr, 0);
        paths.reserve(n);
        for (UINT i = 0; i < n; ++i) {
            const UINT len = ::DragQueryFileW(hdrop, i, nullptr, 0);
            if (len == 0) continue;
            std::wstring path((size_t)len + 1, L'\0');
            const UINT got = ::DragQueryFileW(hdrop, i, &path[0], (UINT)path.size());
            if (got == 0) continue;
            path.resize((size_t)got);
            paths.emplace_back(std::move(path));
        }
        return paths;
    }

    // Notifies the owning Application that `child` was added to `parent`.
    //
    // When the parent is already on screen the new child needs a native
    // window of its own: the creation pass that runs when a window is
    // shown has already been and gone by then. Without this hook the
    // widget would be measured and arranged (so it took up space) but no
    // HWND would ever be created for it, so it would be invisible and
    // receive no events.
    //
    // This creates the child on the spot, parented to the right window.
    //
    // Needs the complete Application type, so it is declared here and
    // defined in the implementation section below.
    inline void OnChildAdded(Widget* parent, Widget* child);

    // Runs a single layout + sync pass for the window `parent` lives in.
    //
    // Called once per batch of added widgets so that `Add(a, b, c)` does
    // not trigger three full measure/arrange/sync passes over the window.
    inline void OnChildrenAdded(Widget* parent);

    // Layout batching.
    //
    // Adding N widgets to a live tree would otherwise run N complete
    // layout passes over the whole window — an O(N²) cost for what is
    // logically one change. These two calls bracket a batch so that only
    // the last one relayouts.
    inline int  g_batchDepth   = 0;
    inline Widget* g_batchParent = nullptr;

    inline void BeginBatch() { ++g_batchDepth; }
    inline void EndBatch() {
        if (g_batchDepth <= 0) return;
        if (--g_batchDepth > 0) return;
        Widget* p = g_batchParent;
        g_batchParent = nullptr;
        if (p) OnChildrenAdded(p);
    }
}

// ───────────────────── Event types ─────────────────────
// All event types carry a Widget* sender, making callbacks stateless —
// the Widget pointer lets you identify the source without relying on
// lambda captures. Signal<T> provides one-to-many observer semantics.
//
// Usage:
//   Button btn; btn.onClick.connect([](const ClickEvent& e) {
//       e.sender->...   // Widget* to the button
//   });
//   // or with a free function:
//   void OnBtnClick(const gui::ClickEvent& e) { ... }
//   btn.onClick.connect(OnBtnClick);

// The modifier keys that were held down when an event was produced.
//
// The values ARE the Win32 MK_* bits, so a handler can test them with the
// constants the platform already defines:
//
//     if (e.modifiers & MK_CONTROL) { /* Ctrl was held */ }
//
// They are spelled out here because the SDK did not define its own
// constants for this, which left the field awkward to use in practice — the
// only way to test it was to write the raw number.
//
// MK_MENU is 0x4000, which does not fit in a byte — that is why the
// modifier field is a uint16_t and not a uint8_t. MinGW's winuser.h does
// not define MK_MENU at all (the Windows SDK's own headers do), so the
// value is written out here; it is the same number either way.
enum Modifier : uint16_t {
    ModifierLeft    = 0x0001,   // MK_LBUTTON
    ModifierRight   = 0x0002,   // MK_RBUTTON
    ModifierShift   = 0x0004,   // MK_SHIFT
    ModifierControl = 0x0008,   // MK_CONTROL
    ModifierMiddle  = 0x0010,   // MK_MBUTTON
    ModifierAlt     = 0x4000,   // MK_MENU
};

struct ClickEvent  { Widget* sender = nullptr; Point screenPos{}; uint16_t modifiers = 0; };
struct ChangeEvent { Widget* sender = nullptr; };
struct SelectEvent { Widget* sender = nullptr; int index = -1; int subIndex = -1; };
struct ScrollEvent { Widget* sender = nullptr; int value = 0; int code = 0; };

// Signal: one-to-many observer. connect() accepts any callable (lambda,
// std::bind, or raw function pointer). emit() fires all handlers.
//
// emit() iterates by index against the live vector rather than taking a
// heap snapshot. It is still re-entrancy safe: the handler count is latched
// before the loop (so handlers connected during dispatch don't fire for the
// in-flight event) and the bounds are re-checked on every step (so a handler
// that calls disconnect() and shrinks the vector ends the loop instead of
// reading freed storage). Since disconnect() is all-or-nothing, there is no
// case where surviving handlers shift down mid-loop. This removes one
// allocation plus one std::function copy per handler from every click,
// keystroke and scroll event.
template<class T> struct Signal {
    std::vector<std::function<void(const T&)>> handlers;
    template<class F> void connect(F&& f) {
        handlers.emplace_back(std::forward<F>(f));
    }
    void emit(const T& ev) const {
        const size_t n = handlers.size();
        for (size_t i = 0; i < n; ++i) {
            if (i >= handlers.size()) break;   // cleared during dispatch
            if (handlers[i]) handlers[i](ev);
        }
    }
    bool empty() const { return handlers.empty(); }
    void disconnect() { handlers.clear(); }
};

namespace detail {
    // The modifier keys held down at the moment of a click.
    //
    // Every event source in the SDK reports the state this way — the
    // button's BN_CLICKED, the toolbar's command, a link's NM_CLICK, a
    // menu item's command. None of those messages carries the modifier
    // state itself:
    //
    //   * A WM_COMMAND carries the notification code and the command id,
    //     not the key state.
    //   * A menu command carries no position and no key state at all.
    //
    // GetKeyState is therefore the one source that works for all of them.
    // It reports the keys as they are WHILE the message is being
    // dispatched, which is exactly the state the user was in when they
    // triggered the event — the notification is dispatched synchronously
    // from the mouse message, before the user can release a key.
    //
    // The MK_* bits are used verbatim, so `Modifier::ModifierControl` is
    // MK_CONTROL and a handler can also compare against the Win32
    // constants directly.
    inline uint16_t CurrentModifiers() {
        uint16_t m = 0;
        if (::GetKeyState(VK_SHIFT)   & 0x8000) m |= ModifierShift;
        if (::GetKeyState(VK_CONTROL) & 0x8000) m |= ModifierControl;
        if (::GetKeyState(VK_MENU)    & 0x8000) m |= ModifierAlt;
        if (::GetKeyState(VK_LBUTTON) & 0x8000) m |= ModifierLeft;
        if (::GetKeyState(VK_RBUTTON) & 0x8000) m |= ModifierRight;
        if (::GetKeyState(VK_MBUTTON) & 0x8000) m |= ModifierMiddle;
        return m;
    }

    // The modifiers carried by a mouse message's key-state word.
    //
    // A mouse message puts the Shift / Control / Alt state at the instant
    // the event was generated into the HIGH word of wParam. The values are
    // the MK_* constants.
    //
    // MinGW's winuser.h does not define MK_MENU (the Windows SDK's own
    // headers do), so the ALT bit is spelled out here rather than relying
    // on the header — the same value either way.
    inline uint16_t ModifiersFromKeyState(WPARAM keyState) {
        const UINT ks = (UINT)HIWORD(keyState);
        uint16_t m = 0;
        if (ks & MK_SHIFT)   m |= ModifierShift;
        if (ks & MK_CONTROL) m |= ModifierControl;
        if (ks & ModifierAlt) m |= ModifierAlt;    // MK_MENU
        return m;
    }
}

// ───────────────────── Observable<T> ─────────────────────
//
// Wraps a value of type T and lets widgets (or free functions) subscribe
// to changes. Subscribers receive the new value via `notify()` whenever
// it has changed, then `Widget::watch()` keeps their connection alive
// for the widget's lifetime (see Binding below). Use `silent_set()` if
// the change came from a widget already being driven by this Observable
// — otherwise the watcher fires and re-emits a redundant update.

template<class T>
class Observable {
    T value_{};
public:
    // Watcher slot table. Stored as a parallel pair of vectors so that:
    //
    //   1. notify() can snapshot the watcher closures cheaply (one vector
    //      copy, not a whole unordered_map bucket rehash).
    //   2. disconnect(id) is O(1) by id. It marks the slot empty so
    //      future notifies skip it without having to shift the others.
    //   3. weak_ptr handles see a stable storage address — important
    //      because Widget::watch stores a weak_ptr to this WatcherMap so
    //      a Binding's unbind can no-op safely after ~Observable.
    //
    // The orphaned flag is set in ~Observable so any unbind that runs
    // after the Observable died becomes a no-op instead of touching freed
    // memory.
    struct WatcherMap {
        std::vector<std::function<void(const T&)>> slots;
        std::vector<bool> alive;
        bool orphaned = false;
    };
    std::shared_ptr<WatcherMap> shared_ = std::make_shared<WatcherMap>();

    Observable() = default;
    explicit Observable(T v) : value_(std::move(v)) {}

    // ── Copy ──────────────────────────────────────────────────────────────
    //
    // A copy gets a FRESH, EMPTY watcher table; the watchers stay with the
    // Observable they were registered on.
    //
    // The default copy constructor would SHARE `shared_`, and that is a
    // landmine in two separate ways:
    //
    //  1. ~Observable() clears the shared table. So destroying the original
    //     silently orphaned the copy: the copy kept its value but stopped
    //     notifying, and any `Binding` still holding a weak_ptr to that
    //     table would later write `alive[id]` into an EMPTY vector — a heap
    //     write out of bounds.
    //
    //  2. Two Observables that share a table have independent VALUES but a
    //     shared set of watchers, so `a.set(1)` would fire watchers that
    //     were registered against `b`. That is not what "a copy of the
    //     value" means.
    //
    // Independent tables make the destruction of one Observable harmless to
    // every other, which is the property the weak_ptr design exists for.
    Observable(const Observable& o) : value_(o.value_) {}
    Observable& operator=(const Observable& o) {
        if (this != &o) {
            value_ = o.value_;
            // A table of our own. The old table's watchers stay with it —
            // they were registered against that Observable, not against us.
            shared_ = std::make_shared<WatcherMap>();
        }
        return *this;
    }

    // ── Move ──────────────────────────────────────────────────────────────
    //
    // The watcher table moves WITH the value, so the watchers registered
    // against the moved-from Observable keep working — they now belong to
    // the moved-to one. The moved-from Observable gets a fresh empty table
    // so it stays usable instead of dereferencing a null shared_ptr.
    Observable(Observable&& o) : value_(std::move(o.value_)) {
        shared_ = std::move(o.shared_);
        if (!shared_) shared_ = std::make_shared<WatcherMap>();
        o.shared_ = std::make_shared<WatcherMap>();
    }
    Observable& operator=(Observable&& o) {
        if (this != &o) {
            value_ = std::move(o.value_);
            shared_ = std::move(o.shared_);
            if (!shared_) shared_ = std::make_shared<WatcherMap>();
            o.shared_ = std::make_shared<WatcherMap>();
        }
        return *this;
    }

    ~Observable() {
        if (shared_) {
            // Mark the table orphaned so any unbind that runs later is a
            // harmless no-op, and so a stray notify() does nothing.
            //
            // The vectors are deliberately NOT cleared here. Clearing them
            // would make every surviving `Binding`'s unbind index into an
            // empty vector:
            //
            //     sp->alive[id] = false;   // id >= alive.size()
            //     sp->slots[id] = nullptr;
            //
            // which is a heap write past the end of both vectors. The
            // table object is kept alive by the shared_ptr, so a Binding's
            // weak_ptr can still lock it long after the Observable died.
            //
            // Leaving the vectors intact keeps every slot index valid, so
            // the unbind's write stays in bounds. The closures are released
            // just as promptly anyway: the table dies with the last
            // shared_ptr, which is this Observable's.
            shared_->orphaned = true;
        }
    }

    const T& get() const { return value_; }
    T& ref() { return value_; }

    // Always set and always notify watchers.
    void set(const T& v) { value_ = v; notify(); }
    void set(T&& v) { value_ = std::move(v); notify(); }
    // Set and notify only if the value actually changed.
    void set_if_different(const T& v) { if (value_ == v) return; value_ = v; notify(); }
    void set_if_different(T&& v) { if (value_ == v) return; value_ = std::move(v); notify(); }
    // Update without notifying.
    void silent_set(const T& v) { value_ = v; }
    void silent_set(T&& v) { value_ = std::move(v); }

    // Add a watcher and return its connection id. Used by Widget::watch so
    // the returned Binding knows which slot to clear on destruction.
    //
    // The id IS the slot index — returning the true index keeps the
    // disconnect() bookkeeping aligned with the slots vector.
    template<class F>
    int connect(F&& w) {
        shared_->slots.push_back(std::forward<F>(w));
        shared_->alive.push_back(true);
        return (int)shared_->slots.size() - 1;
    }
    void disconnect(int id) {
        if (shared_->orphaned) return;   // Observable already destroyed — no-op
        if (id < 0) return;
        // Both vectors are indexed, so BOTH have to be in range. They are
        // kept the same length by connect(), but a defensive check on each
        // keeps a mismatch from turning into an out-of-bounds write.
        if (id < (int)shared_->alive.size()) shared_->alive[id] = false;
        if (id < (int)shared_->slots.size()) shared_->slots[id] = nullptr;
    }

    // Snapshot the watcher closures before iterating. A watcher that
    // disconnects or re-enters notify() during its execution would otherwise
    // mutate the storage the loop is reading (UB on resize / clear).
    //
    // Only `slots` is copied. `alive` is read through the shared_ptr, so a
    // handler that disconnects itself during this same notify() is honoured
    // immediately (its slot is skipped) — without paying for a second
    // vector allocation on every set().
    //
    // TWO things have to be kept alive across the loop, and both used to
    // dangle:
    //
    //   * The WatcherMap. A watcher is allowed to destroy the Observable it
    //     is watching — deleting the Observable releases its `shared_`, so
    //     `shared_->alive[i]` in the next iteration read freed memory.
    //     Holding a local copy of the shared_ptr keeps the map alive until
    //     the loop is done, and the map's own `orphaned` flag then makes the
    //     remaining slots no-ops.
    //
    //   * The VALUE. The handlers are called with `value_`, which lives in
    //     the Observable. If a handler destroys the Observable, every later
    //     handler would be handed a reference to a destroyed object. The
    //     value is copied into a local first, so the reference stays valid
    //     for the whole dispatch.
    void notify() {
        if (shared_->orphaned) return;
        // Keep the map alive for the duration of the dispatch.
        std::shared_ptr<WatcherMap> map = shared_;
        std::vector<std::function<void(const T&)>> snap = map->slots;
        // Keep the value alive for the duration of the dispatch.
        //
        // The handlers are called with a reference to the Observable's own
        // value, so a handler that destroys the Observable would leave every
        // LATER handler holding a reference to a destroyed object. Copying the
        // value into a local keeps the reference valid for the whole
        // dispatch.
        //
        // A move-only T cannot be copied, so the copy is conditional — for
        // those the value is passed by reference as before.
        if constexpr (std::is_copy_constructible_v<T>) {
            T v = value_;
            for (size_t i = 0; i < snap.size(); ++i) {
                // `alive` is range-checked before every access: a watcher
                // is allowed to disconnect itself (or another slot) during
                // this same notify(), and the slot table is only guaranteed
                // to be in range for the indices that existed when the
                // snapshot was taken.
                if (i >= map->alive.size()) break;
                if (map->alive[i] && snap[i]) snap[i](v);
            }
        } else {
            for (size_t i = 0; i < snap.size(); ++i) {
                if (i >= map->alive.size()) break;
                if (map->alive[i] && snap[i]) snap[i](value_);
            }
        }
    }
};

// ───────────────────── Binding ─────────────────────

// Each binding registered with a widget owns an Observable watcher and
// removes it on destruction. This avoids the dangling-watcher problem
// when widgets outlive their parent (or vice versa).
//
// Widget::watch() captures a std::weak_ptr to the Observable's internal
// WatcherMap instead of the Observable itself. If the Observable is
// destroyed first, the weak_ptr expires and ~Binding's unbind becomes a
// harmless no-op. No ordering requirement between Observable and Widget
// lifetimes remains — stack-allocated Observable plus widget that dies
// first works, heap Observable deleted before the widget works, and
// Observable destroyed during ~Widget's binds_ teardown works.

struct Binding {
    std::function<void()> unbind;   // removes the watcher
    ~Binding() { if (unbind) unbind(); }
    Binding() = default;
    Binding(const Binding&) = delete;
    Binding& operator=(const Binding&) = delete;
    Binding(Binding&& o) noexcept : unbind(std::move(o.unbind)) { o.unbind = nullptr; }
    Binding& operator=(Binding&& o) noexcept {
        // Swap rather than calling `o.unbind()`: `o.unbind` has already
        // been moved-from (or, in the self-move case, is actually our own
        // callable). Swap is correct in all cases.
        if (this != &o) std::swap(unbind, o.unbind);
        return *this;
    }
};

namespace detail {

// The native windows a container's body owns.
//
// A container's content lives in a dedicated field (GroupBox::body, a
// TabControl's page bodies, ScrollView::body, Pager::content) rather than
// in `children`, so a body REPLACED at runtime needs its windows handled
// explicitly. Two things have to happen, and the SDK can only find out
// that they are needed by COMPARING the body against the last one seen:
//
//   1. the OLD body's windows must be destroyed. They are children of the
//      container's own window, and the Application only destroys them at
//      teardown — so they survive as orphans: still in the window tree,
//      still on screen, never routed again.
//   2. the NEW body's windows must be CREATED. The creation pass runs at
//      WM_CREATE time, which is long over, so a body assigned later has no
//      native window at all and never appears.
//
// Measured before the fix (a GroupBox whose body was replaced at runtime):
//
//     children of the group box: 1 -> 1
//     the surviving window still said "FIRST"
//     the model label's hwnd was null
//
// — the old page was still on screen and the new one was never shown.
struct BodyWindowRecord {
    // The body the recorded windows belong to. A different pointer means
    // the body was replaced and the old windows have to go.
    Widget* body = nullptr;
    // The windows the body owns.
    std::vector<HWND> wins;
    // The native window the body's windows are parented to.
    HWND host = nullptr;
};

} // namespace detail

// ───────────────────── Widget base ─────────────────────
//
// All widgets are public-data aggregates for designated-initializer syntax,
// but they need virtual functions to support OnMeasure/OnArrange/OnCreate/etc.
// The trick: Widget is abstract (has virtuals), but the *concrete* subclasses
// (Button, Edit, VStack, ...) do NOT add their own virtuals and are aggregates.
// Designated-initializer syntax (Button{ .text=... }) is allowed on aggregates
// even when the base is polymorphic (C++20).
//
// Children are stored as std::vector<std::unique_ptr<Widget>>; we expose
// Add(...) helpers (variadic) for ergonomic construction.

struct Widget {
    // geometry / layout
    Rect bounds_{};
    double minW_ = 0, minH_ = 0;
    double prefW_ = 0, prefH_ = 0;
    // The flex-grow HINT the caller asked for.
    //
    // This is the CALLER's value, not the widget's own opinion. Every
    // widget's OnMeasure used to start with `growX_ = 0; growY_ = 0;` —
    // which silently DISCARDED a caller's `setFlexGrow(2)`. The hint was
    // gone by the time the parent stack's arrange pass read it, so the
    // widget never got any of the leftover space, and the caller's request
    // vanished without a trace.
    //
    // The widget's own default (a Button that wants to expand, a stack
    // that wants all the width) lives in `defaultGrowX_` /
    // `defaultGrowY_`, and the effective hint is the LARGER of the two:
    // the caller asked for at least this much, and the widget wants at
    // least that much.
    //
    // `growX_` / `growY_` remain the EFFECTIVE values the layout engine
    // reads, so no reader has to know about the distinction.
    double growX_ = 0, growY_ = 0;
    // The widget's own default hint, set by its OnMeasure. Never
    // overwrites a caller-set value.
    double defaultGrowX_ = 0, defaultGrowY_ = 0;
    // The hint the CALLER asked for. `setFlexGrow` writes here, and the
    // widget's OnMeasure can never overwrite it — that was the bug.
    double callerGrowX_ = 0, callerGrowY_ = 0;

    // Hard size constraints, in user-DIPs (96-DPI units). 0 = size to content.
    //
    // The layout engine has to distinguish two different situations when a
    // stack overflows its box:
    //   * a widget that merely measured to some height — it can be squeezed
    //     freely, it never promised the caller a size; versus
    //   * a widget whose author wrote `fixedHeight = 120` — an explicit
    //     request that should be honoured if at all possible.
    //
    // The distinction only exists because these fields live on the base
    // class. Since every OnMeasure also sets minH_ = prefH_, a shrink pass
    // has a zero-sized pool to shrink from, so stacks would overflow their
    // parent and paint straight over whatever was laid out below them.
    //
    // Callers are unaffected: `w->fixedHeight = 120` still compiles and
    // means the same thing. There is exactly one source of truth.
    int  fixedWidth  = 0;
    int  fixedHeight = 0;

    // common
    bool visible = true;
    // Tracks the visibility that was last pushed down to the native HWND.
    // SyncPosAndEnable() compares it against `visible` and only calls
    // ShowWindow when the state actually changed. Without this cache every
    // sync would re-issue ShowWindow(SW_SHOW) on every widget, which fought
    // the TabControl's own show/hide pass and made hidden tab bodies
    // flicker on each layout.
    bool visibleApplied_ = true;
    bool enabled = true;
    std::wstring tooltip;
    int cursor = 0;  // OCR_* res index, e.g. IDC_HAND=32649; 0=default
    // Per-widget drop target via Shell file drop (WM_DROPFILES).
    // Common use: ListBox / ListView / Edit drag a file from Explorer in.
    // Only file-system objects are supported — this is the legacy Shell
    // drag-drop, not OLE drag-drop, so it cannot carry arbitrary
    // payloads (a dragged text selection, a custom COM data object, or
    // anything that is not a file on disk).
    bool acceptFiles = false;
    // Tracks the drop-target state that was last pushed down to the native
    // HWND with DragAcceptFiles.
    //
    // `acceptFiles` is a public, mutable field, so it can be turned on AND
    // off after the widget exists. The old code only ever called
    // DragAcceptFiles(hwnd, TRUE) — at creation time and in the runtime-add
    // path — and never with FALSE, so switching the flag off at runtime left
    // the control registered as a drop target: the cursor still changed to
    // the "drop here" arrow and Explorer still accepted drops, but the SDK
    // discarded them because the handler check re-read the (now false)
    // flag. The widget looked like a dead drop target.
    //
    // The cache makes the sync cheap and idempotent, the same way
    // `visibleApplied_` does for visibility.
    bool acceptFilesApplied_ = false;
    Signal<std::vector<std::wstring>> onDropFiles;
    // Enable per-widget context menu (right-click). The system fires
    // WM_CONTEXTMENU whenever the user right-clicks on the widget; if a
    // handler is wired the SDK will emit `onContextMenu` with the screen
    // position. If the handler is empty the SDK still calls the standard
    // Edit/SysLink context-menu (Windows default).
    Signal<ClickEvent> onContextMenu;
    // When true, this widget's fixedWidth/fixedHeight are treated as
    // PHYSICAL pixels and do NOT participate in user-DIP scaling.
    // Default false keeps the usual user-DIP semantics.
    //
    // This applies to EVERY widget, containers included — the conversion
    // happens in fixedWidthDip() / fixedHeightDip() below, so no widget
    // has to special-case it.
    bool physicalSize = false;

    // The pinned size expressed in user-DIPs — the unit the layout engine
    // works in.
    //
    // `fixedWidth` / `fixedHeight` hold physical pixels when
    // `physicalSize` is true and user-DIPs otherwise. Every measurement
    // path must read the size through these accessors: reading the raw
    // fields would mix the two units and hand a control a size that is
    // scaled twice (or not at all).
    //
    // 0 means "no pinned size" and is returned as-is so the caller's
    // "size to content" fallback still applies.
    double fixedWidthDip() const {
        if (fixedWidth <= 0) return 0.0;
        return physicalSize ? detail::PxToDip((double)fixedWidth) : (double)fixedWidth;
    }
    double fixedHeightDip() const {
        if (fixedHeight <= 0) return 0.0;
        return physicalSize ? detail::PxToDip((double)fixedHeight) : (double)fixedHeight;
    }
    // Flexbox-style sizing hints. `flexGrow` > 0 means "take the leftover
    // space in the parent stack". The public API accepts the CSS-style
    // ratio (any positive number distributes by ratio vs an even split
    // among growing siblings) and the layout engine distributes the free
    // space proportionally:
    //   extra = freeSpace * (c->growX_ / totalGrow);
    //
    // `flexGrowY` is the same hint for the vertical axis.
    //
    // The hint is stored separately from the widget's own default (see
    // `defaultGrowX_`), so the widget's OnMeasure cannot overwrite it.
    // The EFFECTIVE hint — what the layout engine reads — is the larger of
    // the two.
    void setFlexGrow(double v) {
        if (v < 0) v = 0;
        callerGrowX_ = v;
        growX_ = std::max(v, defaultGrowX_);
    }
    void setFlexGrowY(double v) {
        if (v < 0) v = 0;
        callerGrowY_ = v;
        growY_ = std::max(v, defaultGrowY_);
    }

    // Called by a widget's OnMeasure to publish its OWN default hint.
    //
    // The caller's hint wins when it is larger; the widget's default is
    // used when the caller said nothing. So a Button that wants to expand
    // still expands, and a Label the caller told to grow still grows.
    void applyDefaultGrow(double x, double y) {
        defaultGrowX_ = x < 0 ? 0 : x;
        defaultGrowY_ = y < 0 ? 0 : y;
        growX_ = std::max(callerGrowX_, defaultGrowX_);
        growY_ = std::max(callerGrowY_, defaultGrowY_);
    }

    // Apply the properties every widget understands.
    //
    // Called by each widget's `Options` constructor, so that
    // `Button b{ Button::Options{ .common = { .fixedWidth = 120 } } }`
    // and `b.fixedWidth = 120;` end up in exactly the same state.
    //
    // The fixed sizes are applied only when they are positive: 0 means
    // "size to content", which is also the widget's default, so applying
    // it unconditionally would wipe a size the caller had set before
    // handing over the options.
    void applyCommon(const WidgetOptions& o) {
        if (o.fixedWidth  > 0) fixedWidth  = o.fixedWidth;
        if (o.fixedHeight > 0) fixedHeight = o.fixedHeight;
        visible  = o.visible;
        enabled  = o.enabled;
        if (o.flexGrow  > 0) setFlexGrow(o.flexGrow);
        if (o.flexGrowY > 0) setFlexGrowY(o.flexGrowY);
        if (!o.tooltip.empty()) tooltip = o.tooltip;
        acceptFiles = o.acceptFiles;
        physicalSize = o.physicalSize;
    }
    // container
    std::vector<std::unique_ptr<Widget>> children;
    // active bindings (added via bind() / watch())
    std::vector<Binding> binds_;
    // HWND handle — set by App::Run when creating; not stored by user.
    HWND hwnd = nullptr;
    // HWND of the widget that owns this widget's HWND. Set by every
    // OnCreate that takes a parent HWND. Used by Radio to enumerate
    // sibling Buttons in the same group, and lets any code ask "who
    // owns this control?" without traversing the unique_ptr children
    // vector.
    HWND parentHwnd = nullptr;

    // The native window this widget's CHILDREN must be parented to.
    //
    // This is not the same as `parentHwnd` (which is the window this
    // widget itself lives in). It answers a different question: where do
    // the children go?
    //
    //   * A container that owns a native window (GroupBox, TabControl,
    //     Rebar, Pager) hosts its body widgets inside ITSELF, so they are
    //     clipped by it and move with it.
    //   * A pure layout container (VStack, HStack, Grid) has no native
    //     window, so its children live in the same window the container
    //     itself lives in.
    //
    // Recording it at creation time is what lets a widget added to an
    // already-visible container be parented to exactly the same window
    // as one that was there from the start.
    HWND hostHwnd_ = nullptr;
    // Set once `parentHwnd` has been recorded by whichever pass created
    // the widget. The creation passes meet the same widget more than once
    // (a container creates its own body subtree, and the generic walk
    // reaches it afterwards) — this flag makes the FIRST pass the
    // authoritative one, so the second does not overwrite the parent with
    // a less accurate one.
    bool  hostSet_ = false;

    // The top-level window (HWND) this widget's tree belongs to, or nullptr
    // before the widget has been created.
    //
    // This exists so per-window work can be reached from a widget without
    // searching for it. `Application::relayout(Widget*)` used to answer
    // "which window owns this widget?" by walking EVERY window's tree with
    // WalkDeep until it found a matching address — O(windows x widgets) per
    // call, and it runs on every content change (a Label's text, a
    // checkbox's state). Recording the top-level HWND at creation time turns
    // the search into an O(windows) comparison of handles.
    //
    // A Win* would be tighter, but `Application::Win` is a nested type that
    // cannot be named here; HWND is the stable identity across the two, and
    // the Win objects are found by that handle.
    HWND  topHwnd_ = nullptr;

    // The box this widget was LAST measured against, when it is the BODY
    // of a container.
    //
    // A container's body is measured twice per layout pass: once in the
    // container's own OnMeasure (against the box the parent OFFERED), and
    // once in the arrange pass (against the box the body is actually
    // PLACED in). The second measurement is the one that has to win — see
    // §4.8.2 — but it is only needed when the two boxes DIFFER.
    //
    // Without this record, a body whose container is at its natural size
    // (a Pager at the top level of a window, say) was measured twice
    // against the SAME box, which is exactly the duplicate measurement
    // §4.8.1 forbids.
    //
    // The record is scoped to ONE layout pass (`measuredBoxPass_`), because
    // a body has to be re-measured on every pass: its CONTENT can change
    // without its box changing at all.
    //
    // `measuredBoxValid_` distinguishes "never measured" from "measured
    // against a zero-sized box".
    Rect  measuredBox_{};
    unsigned measuredBoxPass_ = 0;
    bool  measuredBoxValid_ = false;

    // The HWND this widget was registered under, or nullptr if it was never
    // registered.
    //
    // This is NOT always `hwnd`. A widget with no native window of its own can
    // register a child window instead — ScrollView owns no HWND and registers
    // its scrollbar `bar` so WM_VSCROLL can be routed back to it. The
    // destructor has to unregister THAT handle, because `hwnd` is null for
    // such a widget and `if (owner_ && hwnd)` would skip it, leaving a
    // dangling Widget* in the Application's maps. That dangling entry then
    // gets walked by ~Application, which writes through it — heap corruption.
    HWND  registeredHwnd_ = nullptr;

    // The Application this widget's HWND was registered with, or nullptr
    // for a widget that was never shown.
    //
    // The destructor uses it to unregister the HWND. Without that, a
    // widget that is destroyed while its native window is still alive
    // leaves a dangling `Widget*` in the Application's HWND map, and the
    // next message that arrives for that window is dispatched to freed
    // memory.
    //
    // That is not a hypothetical: the `Window` owns the widget tree and
    // the `Application` owns the native windows, and the two are declared
    // in the opposite order far more often than not —
    //
    //     Application app;
    //     Window      window;      // destroyed FIRST
    //
    // so the whole tree is freed while the top-level HWND (and every
    // child HWND) is still there.
    Application* owner_ = nullptr;

    Widget() = default;
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;
    Widget(Widget&&) noexcept = default;
    Widget& operator=(Widget&&) noexcept = default;
    // Needs the complete Application type to call unregisterHWND(),
    // so it is defined in the implementation section below.
    virtual ~Widget();

    // Add variadic children. Returns *this for fluent usage.
    // Supports:
    //   Add(Button{}, Label{})       — aggregate init (W = Button, Label)
    //   Add(std::move(myBtn))        — W = unique_ptr<Button>, move it in
    //   Add(std::move(myWidget))     — W = unique_ptr<Widget>, move it in
    //   Add(new Button())            — raw pointer, container takes ownership
    //
    // When W is already a unique_ptr, do NOT make_unique<W> again
    // (that creates unique_ptr<unique_ptr<T>>). Just std::move the unique_ptr.
    // The C++17 fold expression over AddOne keeps the instantiation count
    // flat regardless of how many children are added.
    template<class W>
    void AddOne(W&& w) {
        using D = std::decay_t<W>;
        Widget* added = nullptr;
        if constexpr (std::is_pointer_v<D>) {
            // Raw pointer — the container takes ownership.
            if (w) {
                added = w;
                children.push_back(std::unique_ptr<Widget>(w));
            }
        } else if constexpr (std::is_base_of_v<Widget, D>) {
            auto up = std::make_unique<D>(std::forward<W>(w));
            added = up.get();
            children.push_back(std::move(up));
        } else {
            // Already a unique_ptr<Widget> (or convertible to one).
            added = w.get();
            children.push_back(std::forward<W>(w));
        }
        // The new child may need a native window of its own if this
        // container is already on screen — see detail::OnChildAdded.
        if (added) detail::OnChildAdded(this, added);
    }
    template<class W, class... Ws>
    Widget& Add(W&& w, Ws&&... ws) {
        // One layout pass for the whole batch, not one per child.
        detail::BeginBatch();
        detail::g_batchParent = this;
        AddOne(std::forward<W>(w));
        (AddOne(std::forward<Ws>(ws)), ...);
        detail::EndBatch();
        return *this;
    }
    // Add from rvalue unique_ptr
    Widget& Add(std::unique_ptr<Widget> w) {
        if (w) {
            Widget* added = w.get();
            children.push_back(std::move(w));
            detail::OnChildAdded(this, added);
            detail::BeginBatch();
            detail::g_batchParent = this;
            detail::EndBatch();
        }
        return *this;
    }

    // Register a watcher on an Observable. When `apply` runs it should update
    // the widget from the new value. Returns *this for fluent chaining.
    // The watcher is auto-removed when the widget is destroyed.
    //
    // `apply` is a template parameter (not a std::function) so a plain
    // lambda can be passed without an explicit conversion — the same
    // ergonomics as Signal::connect.
    //
    // The unbind closure captures a weak_ptr to the Observable's internal
    // WatcherMap rather than the Observable* itself. If the Observable
    // dies before this Widget, the weak_ptr expires and ~Binding's unbind
    // is a no-op instead of a use-after-free.
    //
    // `apply` is called ONCE, immediately, with the Observable's CURRENT
    // value — the widget is brought into sync with the model at bind time,
    // not only when the model changes later.
    //
    // Without that initial call, a widget bound to an Observable that
    // already held a value started out showing nothing: a Label watching
    // an Observable<string> that held "selected: (nothing selected)" was
    // blank until the model changed for the first time, and a read-only
    // Checkbox mirror of a bool Observable that held `true` rendered
    // unchecked. A binding that does not reflect the value it is bound to
    // is not a binding.
    template<class T, class F>
    Widget& watch(Observable<T>* obs, F&& apply) {
        if (!obs) return *this;
        // Take a STRONG reference to the watcher table before the
        // caller's callback runs. The callback is the caller's own code
        // and is free to destroy the Observable — "the model is gone, so
        // tear the view down" is a perfectly reasonable thing for it to
        // do. After that, `obs` is a dangling pointer and reading
        // `obs->shared_` or `obs->get()` is a use-after-free.
        //
        // The old code read `obs->shared_` again AFTER invoking the
        // callback, which is exactly the use-after-free.
        auto map = obs->shared_;

        // Copy the current value BEFORE the callback runs, for the same
        // reason: the value has to stay valid for the duration of the
        // call even if the callback destroys the Observable that holds it.
        //
        // A move-only T cannot be copied, so it is passed by reference —
        // that is the caller's own value, and the caller is the one who
        // destroyed it.
        if constexpr (std::is_copy_constructible_v<T>) {
            T current = obs->get();
            int id = obs->connect(std::forward<F>(apply));
            // Apply the current value so the widget starts in sync. The
            // closure that was just stored is invoked directly — keeping a
            // second copy of the caller's lambda just for this one call
            // would duplicate the caller's captured state.
            if (id >= 0 && id < (int)map->slots.size() && map->slots[id]) {
                map->slots[id](current);
            }
            binds_.push_back(MakeBinding<T>(map, id));
            return *this;
        } else {
            int id = obs->connect(std::forward<F>(apply));
            if (id >= 0 && id < (int)map->slots.size() && map->slots[id]) {
                map->slots[id](obs->get());
            }
            binds_.push_back(MakeBinding<T>(map, id));
            return *this;
        }
    }

    // Builds the Binding that removes a watcher slot when the widget dies.
    //
    // The slot index has to stay valid for the whole lifetime of the
    // binding, so the unbind checks it against the table's current size
    // before every write:
    //
    //     sp->alive[id] = false;
    //     sp->slots[id] = nullptr;
    //
    // Writing past the end of either vector is a heap corruption. The
    // table can be emptied out from under the binding — ~Observable used
    // to clear the vectors — and a table that was rebuilt leaves `id`
    // pointing past the end.
    template<class T>
    static Binding MakeBinding(const std::shared_ptr<typename Observable<T>::WatcherMap>& map, int id) {
        std::weak_ptr<typename Observable<T>::WatcherMap> weak = map;
        Binding b;
        b.unbind = [weak, id] {
            if (auto sp = weak.lock()) {
                if (id < 0) return;
                if (id < (int)sp->alive.size()) sp->alive[id] = false;
                if (id < (int)sp->slots.size()) sp->slots[id] = nullptr;
            }
        };
        return b;
    }

    // Convenience: bind a read-only mirror. `apply` is called when obs changes.
    // User can also write back to obs manually with obs->set(...).
    template<class T, class Apply>
    Widget& bind(Observable<T>* obs, Apply&& apply) {
        return watch(obs, std::forward<Apply>(apply));
    }

    // Shared OnSync body: position the HWND at `bounds_`, flip the
    // enabled state, and apply `visible`. Subclasses call this from their
    // own OnSync after handling any extra Win32 messages their control
    // needs (TBM_SETPOS, PBM_SETPOS, etc.).
    //
    // A widget that cannot call this — because it positions a window other
    // than itself — MUST call SyncOwnVisibility() instead. Skipping both
    // silently drops the `visible` flag.
    void SyncPosAndEnable();

    // Pushes this widget's own `visible` flag onto its native window,
    // through the `visibleApplied_` cache. Split out of SyncPosAndEnable so
    // composites that place their OWN host window still honour `visible`.
    void SyncOwnVisibility();

    // Pushes this widget's own `acceptFiles` flag onto its native window,
    // through the `acceptFilesApplied_` cache.
    //
    // Called from SyncPosAndEnable, so every widget that syncs gets the
    // drop-target state right — including the flip from true to false,
    // which the creation-time DragAcceptFiles(hwnd, TRUE) call could
    // never express.
    void SyncAcceptFiles();
    void SyncInvalidate();

    // Re-run measure + arrange + sync for the window this widget lives in.
    //
    // Needed whenever a widget's *content* changes in a way that affects
    // its size. A Label's width is measured from its text, so setting
    // new text leaves the control at the width the OLD text needed —
    // the new text is then clipped. The same applies to any widget whose
    // OnMeasure depends on its content (Label, Checkbox, Radio, ...).
    //
    // This is a no-op when the widget is not in a live tree yet.
    void requestRelayout();

    // Replace a caption-style widget's text: update the model, push the
    // new caption to the native control, and re-run the layout.
    //
    // Button, Checkbox and Radio all measure their width from their
    // caption, so a changed caption needs a layout pass — otherwise the
    // control keeps the width the OLD caption needed and the new one is
    // clipped. Label does the same, but pushes its caption in OnSync
    // instead of here, so it does not use this helper.
    //
    // The model is the caller's own `text` field, passed by reference so
    // the helper does not need to know which widget owns it.
    void SetCaptionText(std::wstring& model, const std::wstring& s) {
        if (model == s) return;
        model = s;
        if (hwnd) {
            ::SetWindowTextW(hwnd, s.c_str());
            requestRelayout();
        }
    }

    // Virtual hooks
    virtual const wchar_t* kind() const = 0;
    virtual Size OnMeasure(Size available);   // returns desired size for this widget
    virtual void  OnArrange(Rect final);      // places children + stores bounds
    virtual void  OnCreate(HWND parent, HINSTANCE hInst);  // creates the HWND; default: no-op (container)
    virtual void  OnSync();                              // pushes state into HWND; default: no-op
    // OnAfterSync runs *after* every widget's OnSync (per WalkDeep
    // pass). Containers use it to apply final visibility/layout that
    // might otherwise be clobbered by descendant OnSync calls.
    virtual void  OnAfterSync();
    virtual LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l);  // returns -1 if not handled

    // Apply the `visible` state to the native window(s) this widget owns.
    //
    // The default implementation toggles the widget's OWN HWND. A widget
    // that owns MORE than one native window — or none at all — overrides
    // this to cover every window it is responsible for. The ScrollView is
    // the case that matters: it has no HWND of its own, only a clipping
    // `viewport` and a `bar` (the scrollbar), so the default
    // implementation would do nothing for it.
    //
    // This hook exists because a container that hides its body (the
    // TabControl switching pages) has to hide every native window that
    // body owns — including the ones that belong to no widget at all.
    // Otherwise the hidden page's scrollbar keeps floating on top of the
    // newly selected page.
    virtual void ApplyVisible(bool show);

    // Type-safe downcast. `as<T>()` is a fast static_cast — the SDK
    // guarantees all virtual dispatch happens through the correct derived
    // pointer. `dyn<T>()` is the runtime-checked variant: use it when
    // a Widget* arrives from a generic source (e.g. lookup-by-hwnd) and
    // the actual type is uncertain. `dyn<T>()` returns nullptr on mismatch.
    template<class T> T& as() { return *static_cast<T*>(this); }
    template<class T> const T& as() const { return *static_cast<const T*>(this); }
    template<class T> T* dyn() { return dynamic_cast<T*>(this); }
    template<class T> const T* dyn() const { return dynamic_cast<const T*>(this); }
};

// ───────────────────── helpers ─────────────────────

// Note: there is deliberately no DpiPx() helper.
//
// Every layout value in this SDK is expressed in DIPs already. The
// single conversion to physical pixels happens once, in OnSync, where
// SyncPosAndEnable() multiplies bounds_ by detail::g_dpiScale before
// calling SetWindowPos. A DpiPx() helper would make every metric read
// as if it were being DPI-scaled when it is not.
//
// The raw numbers below are the DIP values, full stop. Font heights still
// need the real dpi (see MakeDefaultFont) because HFONT creation is the
// one place that speaks physical pixels.
inline HFONT  MakeDefaultFont(int dpi) {
    return CreateFontW(-MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH|FF_SWISS, L"Segoe UI");
}

// Same font, but built from a FontOptions description.
//
// The height is derived from the point size the way GDI expects it
// (negative = character height, so the request is honoured at the given
// DPI rather than being rounded to whole pixels).
inline HFONT MakeFont(const FontOptions& f, int dpi) {
    const int quality = f.antialias ? CLEARTYPE_QUALITY : ANTIALIASED_QUALITY;
    LPCWSTR face = f.family.empty() ? L"Segoe UI" : f.family.c_str();
    return CreateFontW(-MulDiv(f.sizePt, dpi, 72), 0, 0, 0, f.weight,
        f.italic ? TRUE : FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        quality, DEFAULT_PITCH | FF_SWISS, face);
}

namespace detail {
    // The gap / inset / alignment settings shared by every stack container.
    //
    // VStack and HStack both expose the same set, and both used to copy the
    // fields out of their Options struct one at a time — a block of six
    // assignments duplicated in two places. The values are gathered here
    // once so the two containers cannot drift apart.
    //
    // The Options structs themselves stay FLAT on purpose: GCC's designated
    // initialisers cannot name a base-class member, so sharing the fields
    // through inheritance would break `VStack::Options{ .spacing = 4 }` for
    // every existing caller.
    struct StackOptions {
        double spacing = 0;
        double paddingLeft = 0;
        double paddingTop = 0;
        double paddingRight = 0;
        double paddingBottom = 0;
        Align align = Align::Stretch;
    };

    // Copy the shared stack settings onto a container.
    //
    // `T` is anything with the six matching members — VStack and HStack
    // both qualify.
    template<class T>
    void ApplyStackOptions(T& target, const StackOptions& o) {
        target.spacing      = o.spacing;
        target.paddingLeft  = o.paddingLeft;
        target.paddingTop   = o.paddingTop;
        target.paddingRight = o.paddingRight;
        target.paddingBottom= o.paddingBottom;
        target.align        = o.align;
    }
}

// The child sizes a container measured in its MEASURE pass, kept so the
// ARRANGE pass can reuse them.
//
// A container has two phases: Measure asks each child how big it wants to
// be, Arrange gives each child its final rect. The arrange pass needs
// the children's sizes (to compute the shrink budget), and the obvious
// way to get them is to measure the children AGAIN.
//
// But the two passes offer DIFFERENT available sizes:
//
//     measure:  { availW, availH - totalFixedH }   <- what is left AFTER
//                                                      the children before
//     arrange:  { innerW, remaining }                <- the FULL box
//
// So a child that sizes itself relative to the box it is offered (one
// that reports a fraction of its height, one that wraps) gets TWO
// different answers — and the arrange answer wins, because that is the
// one that positions the child. The measure answer is what the container
// used to compute its OWN preferred size, so the two can disagree.
//
// Measured (a VStack with two children that report half the height they
// are offered):
//
//     child 0: offered 365.0 in the measure pass, 365.0 in the arrange pass
//     child 1: offered 182.5 in the measure pass, 365.0 in the arrange pass
//
// So the sizes are cached here, and the arrange pass reuses them — the
// same trick the Grid uses for its cell resolution (see
// detail::ResolveGridCells) and for its track sizing (GridSizer::Resolve):
// ONE resolution, read by both passes, so the two passes cannot describe
// two different layouts.
//
// The cache records the CHILD POINTERS as well as the sizes, so it is
// discarded when the child list changed under it — a child added, removed
// or replaced between the two passes must not be answered with a stale
// size.
namespace detail {

struct ChildSizeCache {
    // The children the sizes belong to, in child order. A hidden child
    // gets a {0,0} size.
    std::vector<Widget*> widgets;
    std::vector<Size> sizes;
    // False before the first measure pass, and after the cache has been
    // found to describe a different child list.
    bool valid = false;

    // The cache describes `children` exactly when it was filled from the
    // same children in the same order. Comparing the POINTERS (not just
    // the count) catches a replace-in-place, which keeps the count the
    // same but changes the child.
    bool Matches(const std::vector<std::unique_ptr<Widget>>& children) const {
        if (!valid || widgets.size() != children.size()) return false;
        for (size_t i = 0; i < widgets.size(); ++i)
            if (widgets[i] != children[i].get()) return false;
        return true;
    }
};

// Record the sizes the measure pass computed for `children`.
//
// `sizes` must have one entry per child, in child order.
inline void CacheChildSizes(const std::vector<std::unique_ptr<Widget>>& children,
                            const std::vector<Size>& sizes,
                            ChildSizeCache& cache) {
    cache.widgets.clear();
    cache.widgets.reserve(children.size());
    for (auto& c : children) cache.widgets.push_back(c.get());
    cache.sizes = sizes;
    cache.valid = true;
}

// The sizes the arrange pass should use.
//
// The cached sizes are reused when the measure pass filled them for the
// CURRENT child list; otherwise the children are measured again against
// `avail` — the box the container was actually given (the tree changed
// under us, or the container was arranged without ever being measured).
inline const std::vector<Size>& ArrangeChildSizes(
        const std::vector<std::unique_ptr<Widget>>& children,
        Size avail,
        std::vector<Size>& scratch,
        ChildSizeCache& cache) {
    if (!cache.Matches(children)) {
        scratch.clear();
        scratch.reserve(children.size());
        for (auto& c : children) {
            if (!c || !c->visible) { scratch.push_back(Size{ 0.0, 0.0 }); continue; }
            scratch.push_back(c->OnMeasure(avail));
        }
        CacheChildSizes(children, scratch, cache);
    }
    return cache.sizes;
}

} // namespace detail

// ───────────────────── concrete widget structs ─────────────────────
//
// IMPORTANT: these structs are public-data aggregates (no user-declared ctor).
// They are inheriting from Widget which has virtuals — that is fine for
// designated-initializer syntax in C++20.

// ===== Layout containers =====

struct VStack : Widget {
    struct Options {
        using WidgetType = VStack;
        WidgetOptions common{};
        double spacing = 0;
        double paddingLeft = 0;
        double paddingTop = 0;
        double paddingRight = 0;
        double paddingBottom = 0;
        Align align = Align::Stretch;
    };

    VStack() = default;
    explicit VStack(const Options& o) {
        applyCommon(o.common);
        detail::ApplyStackOptions(*this, detail::StackOptions{
            o.spacing, o.paddingLeft, o.paddingTop,
            o.paddingRight, o.paddingBottom, o.align });
    }

    double spacing = 0;
    double paddingLeft = 0, paddingTop = 0, paddingRight = 0, paddingBottom = 0;
    Align  align = Align::Stretch;
    // The child sizes measured in the MEASURE pass, reused by the ARRANGE
    // pass so a child is not measured twice against two different available
    // sizes. See detail::ChildSizeCache.
    detail::ChildSizeCache childSizes_;
    const wchar_t* kind() const override { return L"VStack"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
};

struct HStack : Widget {
    struct Options {
        using WidgetType = HStack;
        WidgetOptions common{};
        double spacing = 0;
        double paddingLeft = 0;
        double paddingTop = 0;
        double paddingRight = 0;
        double paddingBottom = 0;
        Align align = Align::Stretch;
        bool wrap = false;
        // Must match the `wrapSpacing` default on the widget itself (8).
        // The two used to disagree — this said 0 while the field said 8 —
        // so `HStack{ Options{} }` came out with a zero gap between
        // wrapped rows while a default-constructed `HStack` had an 8 DIP
        // one. "Not specified" has to mean the same thing either way.
        double wrapSpacing = 8;
    };

    HStack() = default;
    explicit HStack(const Options& o) {
        applyCommon(o.common);
        detail::ApplyStackOptions(*this, detail::StackOptions{
            o.spacing, o.paddingLeft, o.paddingTop,
            o.paddingRight, o.paddingBottom, o.align });
        wrap = o.wrap;
        wrapSpacing = o.wrapSpacing;
    }

    double spacing = 0;
    double paddingLeft = 0, paddingTop = 0, paddingRight = 0, paddingBottom = 0;
    Align  align = Align::Stretch;
    // Flex-wrap support (CSS Flexbox). When wrap=true, children
    // that overflow the available width are wrapped to the next "line".
    // The wrapSpacing field controls the gap between wrapped lines.
    bool  wrap = false;
    double wrapSpacing = 8;   // gap between wrapped rows
    // The child sizes measured in the MEASURE pass, reused by the ARRANGE
    // pass so a child is not measured twice against two different available
    // sizes. See detail::ChildSizeCache.
    detail::ChildSizeCache childSizes_;
    // The wrap ROWS computed in the MEASURE pass, reused by the ARRANGE
    // pass.
    //
    // The row break points are a function of the available width and the
    // child widths. If the arrange pass recomputed them it would use the
    // ARRANGED width — a different number — and could break the rows at
    // different places than the measure pass did. The container's own
    // preferred height (sum of the row heights) would then describe a
    // layout it is not actually showing.
    //
    // Same principle as the Grid's shared cell resolution: ONE answer,
    // read by both passes.
    struct WrapRow {
        double width = 0;      // the row's content width
        double height = 0;     // the tallest child in the row
        std::vector<size_t> indices;   // the children in the row
    };
    std::vector<WrapRow> wrapRows_;
    // The CONTENT width the cached `wrapRows_` were broken at.
    //
    // The rows are a function of the width the stack's CONTENT box has, so
    // the two passes have to agree on that number. The measure pass broke
    // the rows at the width the stack was OFFERED, while the arrange pass
    // places the rows in the PADDED content box — two different numbers
    // whenever the stack has any horizontal padding. The row the measure
    // pass built therefore described a wider box than the one the arrange
    // pass filled, and its last child was laid out PAST the padding.
    //
    // Measured: a 200-DIP wrap stack with 10 DIPs of padding on each side
    // and four 50-DIP children measured one row of 200 DIPs (4 * 50 = 200
    // fits the offered width) — but the content box is only 180 DIPs wide,
    // so the arrange pass put the fourth child at x=160..210, i.e. 20
    // DIPs outside the padded box.
    //
    // The arrange pass now re-breaks the rows when the width it was given
    // differs from the one they were broken at, using the SAME cached child
    // sizes — so the children are still measured exactly once, but the row
    // grouping follows the box the stack actually got.
    double wrapBreakWidth_ = 0.0;
    // The one greedy line-breaking algorithm, shared by the measure and
    // arrange passes.
    //
    // Both passes have to break the rows the SAME way; two copies of this
    // loop are two chances to drift apart. The width and the child sizes
    // are the only inputs, and the arrange pass feeds it the CACHED sizes.
    static std::vector<WrapRow> BreakRows(
        const std::vector<std::unique_ptr<Widget>>& children,
        const std::vector<Size>& sizes,
        double availW, double spacing);
    const wchar_t* kind() const override { return L"HStack"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
};

// ===== Grid layout =====
enum class GridUnit { Auto, Fixed, Fill, Percent };

struct GridLength {
    GridUnit unit = GridUnit::Auto;
    double value = 0;     // Fixed: pixel count; Percent: 0-100; Fill/Star: multiplier (default 1)
};

// Where a grid child sits. Declared at namespace scope (rather than
// nested in Grid) so the shared cell-resolution helper in `detail` can
// name it.
struct GridCellHint { int col = 0, row = 0, colSpan = 1, rowSpan = 1; };

struct Grid : Widget {
    struct Options {
        using WidgetType = Grid;
        WidgetOptions common{};
        std::vector<GridLength> columns = {};
        std::vector<GridLength> rows = {};
        double spacingX = 0;
        double spacingY = 0;
        double paddingLeft = 0;
        double paddingTop = 0;
        double paddingRight = 0;
        double paddingBottom = 0;
    };

    Grid() = default;
    explicit Grid(const Options& o) {
        applyCommon(o.common);
        columns = o.columns;
        rows = o.rows;
        spacingX = o.spacingX;
        spacingY = o.spacingY;
        paddingLeft = o.paddingLeft;
        paddingTop = o.paddingTop;
        paddingRight = o.paddingRight;
        paddingBottom = o.paddingBottom;
    }

    // Columns and rows. Each column/row is described by a GridLength.
    // An empty columns/rows vector means "1 auto column/row".
    std::vector<GridLength> columns;
    std::vector<GridLength> rows;
    double spacingX = 0, spacingY = 0;   // gap between cells
    double paddingLeft = 0, paddingTop = 0, paddingRight = 0, paddingBottom = 0;

    // Grid attaches a per-child layout hint to each widget via an intrusive
    // map. Call grid.attach(child, col, row, colSpan=1, rowSpan=1) after
    // constructing children.
    std::unordered_map<Widget*, GridCellHint> cellHints;

    // The resolved placement of every child.
    //
    // The measure pass and the arrange pass must describe the SAME grid
    // (see detail::ResolveGridCells). They used to resolve the cells
    // separately, and when a span overlapped a neighbour they disagreed:
    // the measure pass sized the row for the requested cell while the
    // arrange pass put the widget in a different one — so the widget
    // landed in a row that had been given no height at all and came out
    // 0 pixels tall.
    //
    // Both passes now read this one member, so they cannot drift apart.
    // It is refreshed at the start of every measure pass — the arrange
    // pass calls OnMeasure first, so the values it reads are the ones the
    // track sizes were computed from.
    struct Placement {
        Widget* widget = nullptr;
        int col = 0, row = 0;         // origin cell
        int colSpan = 1, rowSpan = 1; // how many cells it was given
    };
    std::vector<Placement> placements;

    // The child sizes measured in the MEASURE pass, reused by the ARRANGE
    // pass.
    //
    // The Grid has the same problem the stacks have: the arrange pass
    // needs each child's size (to seed the track minimums), and the
    // obvious way to get it is to measure the children AGAIN. But the two
    // passes are offered different available sizes — the measure pass
    // offers the grid's whole box, the arrange pass offers the box it was
    // actually given — so a child that sizes itself relative to its box
    // gets two different answers, and the two passes describe two
    // different grids.
    //
    // Worse, the two passes seeded the sizer from DIFFERENT numbers: the
    // measure pass used the child's measured PREFERRED size, the arrange
    // pass used the child's declared MINIMUM (`minW_` / `minH_`). For a
    // stack child — whose `minH_` is deliberately 0 so it can be
    // squeezed — that minimum is 0, so the arrange pass sized the track
    // for ZERO content and the child came out 0 pixels tall.
    //
    // So the sizes are measured ONCE and cached, and BOTH passes seed the
    // sizer from the SAME numbers. See detail::ChildSizeCache.
    detail::ChildSizeCache childSizes_;

    // Attach a child to a grid cell. Call after Add(child).
    // col, row: 0-based index. colSpan/rowSpan: how many cells to span.
    void attach(Widget& child, int col, int row, int colSpan = 1, int rowSpan = 1) {
        cellHints[&child] = {col, row, colSpan, rowSpan};
    }
    // Convenience: add + attach in one call.
    template<class W>
    Widget& AddCell(int col, int row, int colSpan = 1, int rowSpan = 1) {
        auto up = std::make_unique<std::decay_t<W>>();
        Widget* ptr = up.get();
        Add(std::move(up));
        attach(*ptr, col, row, colSpan, rowSpan);
        return *ptr;
    }
    // Overload for when widget is pre-constructed
    template<class W>
    Widget& AddCell(W&& w, int col, int row, int colSpan = 1, int rowSpan = 1) {
        Widget* ptr = nullptr;
        if constexpr (std::is_base_of_v<Widget, std::decay_t<W>> && !std::is_pointer_v<std::decay_t<W>>) {
            auto up = std::make_unique<std::decay_t<W>>(std::forward<W>(w));
            ptr = up.get();
            Add(std::move(up));
        } else {
            Add(std::forward<W>(w));
            if (!children.empty()) ptr = children.back().get();
        }
        // A null child (an empty unique_ptr, or a null raw pointer) is
        // simply not attached. Dereferencing it would be undefined
        // behaviour — and the SDK does not use exceptions, so there was
        // nothing to catch the mistake either.
        if (ptr) attach(*ptr, col, row, colSpan, rowSpan);
        // The return value is the ADDED CHILD (unlike Widget::Add, which
        // returns the container).
        //
        // With no child there is nothing to return, and `Widget` is
        // abstract so a dummy instance is not an option either. The grid
        // itself is returned instead: it is a Widget, it is alive for as
        // long as the caller could hold the reference, and its address
        // tells the caller that nothing was added.
        return ptr ? *ptr : static_cast<Widget&>(*this);
    }

    const wchar_t* kind() const override { return L"Grid"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
};

struct GroupBox_ : Widget {  // conflict with BS_GROUPBOX control; we name as GroupBox_
    struct Options {
        using WidgetType = GroupBox_;
        WidgetOptions common{};
        std::wstring title = {};
    };

    GroupBox_() = default;
    explicit GroupBox_(const Options& o) {
        applyCommon(o.common);
        title = o.title;
    }

    std::wstring title;
    std::unique_ptr<Widget> body;
    // The native windows `body` owns — see detail::RefreshBodyWindows.
    //
    // `body` is a PUBLIC field, so it can be replaced at runtime. The
    // creation pass only runs once, at WM_CREATE time, so a body assigned
    // later has no native window at all and never appears; and the OLD
    // body's windows survive the replacement as orphans, still on screen.
    detail::BodyWindowRecord bodyWindows_;
    const wchar_t* kind() const override { return L"GroupBox"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
};
// Public alias:
using GroupBox = GroupBox_;

struct ScrollView_ : Widget {
    struct Options {
        using WidgetType = ScrollView_;
        WidgetOptions common{};
        bool horizontal = false;
    };

    ScrollView_() = default;
    explicit ScrollView_(const Options& o) {
        applyCommon(o.common);
        horizontal = o.horizontal;
    }

    std::unique_ptr<Widget> body;
    // The native windows `body` owns — see detail::RefreshBodyWindows.
    detail::BodyWindowRecord bodyWindows_;
    bool horizontal = false;
    // The viewport height can be pinned the same way as for any other
    // widget, e.g.:
    //   ScrollView sv; sv.fixedHeight = 150;
    //   sv.body.reset(new VStack(/* many children */));

    // ── scrollbar plumbing ──────────────────────────────────────────────
    // `viewport` is a plain STATIC window that hosts the body widgets.
    // It is NOT a scrollbar; it is an ordinary clipping container, so
    // child hit-testing behaves exactly as it does inside a GroupBox.
    //
    // `bar` is the real scrollbar (class L"SCROLLBAR"), sized to the
    // viewport's trailing edge, driven by OnSync from the measured content
    // size. It is a sibling of `viewport`, not its parent, so it can never
    // steal a click aimed at the body.
    HWND viewport = nullptr;
    HWND bar = nullptr;
    double contentW_ = 0, contentH_ = 0;   // measured content size, DIPs
    int  pageW_ = 0, pageH_ = 0;           // viewport size in DIPs
    // Re-entrancy guard: OnSync resizes the bar, which synchronously
    // fires WM_HSCROLL/WM_VSCROLL back into ScrollView::OnWin32Message,
    // which may call scrollBy(), which may call OnSync() again. Without
    // this flag that recurses until the stack blows.
    bool syncing_ = false;
    int  scrollX_ = 0, scrollY_ = 0;       // current scroll offset, DIPs

    // Width of the standard vertical scrollbar in DIPs. Used to size the
    // viewport (which subtracts it from one axis) and the scrollbar
    // sibling. Centralised so OnMeasure / OnCreate / OnSync agree.
    static constexpr double kScrollBarWidth = 16.0;

    // The scrollbar gutter is ALWAYS reserved, on the trailing edge
    // of the scrolling axis, regardless of `horizontal`.
    //
    // The invariant: the viewport occupies the widget minus the gutter,
    // and the bar occupies exactly the gutter. They never overlap.
    //
    // `horizontal` selects the scrolling AXIS, not which side the bar goes
    // on: a vertical ScrollView scrolls top-to-bottom and puts the bar on
    // the right; a horizontal one scrolls left-to-right and puts it at the
    // bottom.
    double gutterW() const { return horizontal ? 0.0 : kScrollBarWidth; }
    double gutterH() const { return horizontal ? kScrollBarWidth : 0.0; }

    // ── scroll step model ───────────────────────────────────────────────
    // How far one arrow click (SB_LINEUP / SB_LINEDOWN) moves the content.
    // 16 DIPs is roughly one text row. It is a named constant so the
    // keyboard/wheel path and the bar path cannot disagree.
    static constexpr int kLineStep = 16;

    // How far one page click (SB_PAGEUP / SB_PAGEDOWN) moves the content.
    // Win32's DefScrollProc advances by 9/10 of the page so consecutive pages
    // overlap by a tenth instead of butting up exactly — that overlap is what
    // lets the user keep their place when paging through a long list.
    // Returns a sane non-zero step even for a degenerate 0-page viewport.
    static int kPageStep(int page) {
        int step = (int)lround((double)page * 0.9);
        if (step < 1) step = 1;
        return step;
    }

    // How far one mouse-wheel notch moves the content. Three lines per notch
    // is the Windows default for scrollbars and list views.
    static constexpr int kWheelStep = 3 * kLineStep;

    // Scroll position API (all offsets in DIPs).
    void scrollTo(double x, double y);
    void scrollBy(double dx, double dy) {
        scrollTo(scrollX_ + dx, scrollY_ + dy);
    }
    double scrollX() const { return scrollX_; }
    double scrollY() const { return scrollY_; }

    // Largest reachable offset on each axis, in whole DIPs. Zero when the
    // content fits inside the viewport (nothing to scroll). OnArrange derives
    // its clamp from this so the clamp and the thumb's travel can never drift.
    //
    // `horizontal` means "this ScrollView scrolls left-to-right", so a
    // HORIZONTAL ScrollView's X axis is the one that can move, and its Y
    // axis can never move at all. A vertical ScrollView scrolls Y, a
    // horizontal one scrolls X, and the other axis is always pinned at 0.
    double maxScrollX() const {
        return horizontal ? std::max(0.0, contentW_ - pageW_) : 0.0;
    }
    double maxScrollY() const {
        return horizontal ? 0.0 : std::max(0.0, contentH_ - pageH_);
    }
    bool scrollableX() const { return horizontal && contentW_ > pageW_; }
    bool scrollableY() const { return !horizontal && contentH_ > pageH_; }

    const wchar_t* kind() const override { return L"ScrollView"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;
    // A ScrollView owns TWO native windows — the clipping `viewport` and
    // the `bar` — and no HWND of its own. The default ApplyVisible would
    // therefore do nothing at all for it, so both windows are toggled here.
    void ApplyVisible(bool show) override;

    // The CONTAINER's opinion of whether this ScrollView should be shown —
    // i.e. "is my tab page the selected one". Defaults to true (no
    // container has an opinion yet).
    //
    // It has to be remembered because OnSync re-applies visibility to its two
    // windows (nothing else can — they are not `hwnd`), and it must re-apply
    // the CONTAINER's answer rather than a blanket `true`. Without the
    // memo, every self-sync of an off-screen ScrollView — scrollTo(), a
    // scrollbar message, an OnArrange-driven sync — re-showed a hidden tab
    // page's viewport and scrollbar over the selected page.
    //
    // ApplyVisible is the authority: it is the only writer, and OnSync feeds
    // the value straight back to it.
    bool containerVisible_ = true;
};
using ScrollView = ScrollView_;

// ===== Basic widgets =====

struct Button : Widget {
    struct Options {
        using WidgetType = Button;
        WidgetOptions common{};
        std::wstring text = {};
        bool primary = false;
        bool expandWidth = false;
        bool expandHeight = false;
    };

    Button() = default;
    explicit Button(const Options& o) {
        applyCommon(o.common);
        text = o.text;
        primary = o.primary;
        expandWidth = o.expandWidth;
        expandHeight = o.expandHeight;
    }

    std::wstring text;
    bool primary = false;     // BS_DEFPUSHBUTTON if true
    bool expandWidth = false;
    bool expandHeight = false;
    Signal<ClickEvent> onClick;
    Observable<std::wstring>* bindText = nullptr;
    const wchar_t* kind() const override { return L"Button"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // Set text + sync to HWND; safe to call before hwnd exists
    void SetText(const std::wstring& s) { SetCaptionText(text, s); }
    Button& bind(Observable<std::wstring>* obs) {
        bindText = obs;
        return static_cast<Button&>(Widget::bind<std::wstring>(obs,
            [this](const std::wstring& s) { SetText(s); }));
    }
};

// ───────────────────── TextEditBase ─────────────────────
//
// The shared base of `Edit` and `RichEdit`.
//
// Both are edit controls: they hold a text, mirror it to a native
// EDIT/RICHEDIT window, and expose the same selection / line / zoom /
// scroll API — all of which is expressed in the SAME EM_* messages.
// Only the creation (window class and styles), the measurement and the
// notification handling differ.
//
// The EM_* API is identical for the plain and the rich variant, which
// is why one base can hold the shared behaviour. The base is
// deliberately NOT part of the public API: it exists so the two
// widgets cannot drift apart.
struct TextEditBase : Widget {
    std::wstring text;
    Signal<ChangeEvent> onChange;
    Observable<std::wstring>* bindText = nullptr;

    // True while the control's text is being pushed INTO the bound
    // Observable, i.e. while the model's echo is still travelling back.
    //
    // The echo arrives as a watcher callback that calls SetText(), and
    // SetText() replaces the whole control text via SetWindowTextW. That
    // wipes the caret position and the selection — the user types one
    // character and the caret jumps back to the start of the field. The
    // flag lets SetText() recognise "this value came from me" and skip
    // the rewrite, so the caret stays where the user put it.
    //
    // It is also honoured by OnSync(): a sync that runs while the model
    // is mid-echo must not rewrite the control either.
    bool applyingModel = false;

    void SetText(const std::wstring& s) {
        text = s;
        if (!hwnd) return;
        // The value already IS what the control shows (it came from the
        // user typing, and we are echoing it back) — rewriting it would
        // only reset the caret for no reason.
        if (applyingModel) return;
        // Preserve the caret and selection across the rewrite.
        //
        // SetWindowTextW replaces the entire text and leaves the caret at
        // the end with no selection. When the text is genuinely changed
        // from outside (a "Rename to Ada" button, say) that is the right
        // behaviour, but it must not happen on the model's echo of the
        // user's own typing.
        ::SetWindowTextW(hwnd, s.c_str());
    }

    // ── selection (EM_SETSEL / EM_GETSEL / EM_REPLACESEL) ──
    void SelectAll() { if (hwnd) { int n = ::GetWindowTextLengthW(hwnd); ::SendMessageW(hwnd, EM_SETSEL, 0, n); } }
    // Clear the selection and put the caret at the end of the text.
    //
    // EM_SETSEL's wParam of -1 does NOT mean "no selection" — it means
    // "start at the end of the text", so EM_SETSEL(-1, 0) selects from the
    // end back to the beginning, i.e. it SELECTS EVERYTHING. That is the
    // opposite of what the name says.
    //
    // The way to have no selection at all is a collapsed caret: start and
    // end at the same position.
    void SelectNone() { if (hwnd) { int n = ::GetWindowTextLengthW(hwnd); ::SendMessageW(hwnd, EM_SETSEL, (WPARAM)n, (LPARAM)n); } }
    void Select(int start, int end) { if (hwnd) ::SendMessageW(hwnd, EM_SETSEL, start, end); }
    // The selection offsets.
    //
    // EM_GETSEL packs the two offsets into the LRESULT as two 16-bit
    // values. LOWORD/HIWORD read them as UNSIGNED, so an offset of -1
    // (Win32's "no selection" marker) would come back as 65535. The
    // casts to (short) put the sign back, so callers get the same numbers
    // they passed to Select().
    int GetSelStart() const { return (int)(short)LOWORD(hwnd ? ::SendMessageW(hwnd, EM_GETSEL, 0, 0) : 0); }
    int GetSelEnd()   const { return (int)(short)HIWORD(hwnd ? ::SendMessageW(hwnd, EM_GETSEL, 0, 0) : 0); }
    void ReplaceSelection(const std::wstring& s) { if (hwnd) ::SendMessageW(hwnd, EM_REPLACESEL, TRUE, (LPARAM)s.c_str()); }

    // ── selected text (EM_GETSELTEXT) ──
    std::wstring GetSelectedText() const {
        std::wstring s; if (!hwnd) return s;
        int n = GetSelEnd() - GetSelStart(); if (n <= 0) return s;
        s.resize(n + 1, L'\0');
        ::SendMessageW(hwnd, EM_GETSELTEXT, 0, (LPARAM)s.data());
        s.pop_back(); return s;
    }
    void HideSelection(bool hide) { if (hwnd) ::SendMessageW(hwnd, EM_HIDESELECTION, hide ? TRUE : FALSE, 1); }

    // ── find (EM_FINDTEXTEXW) ──
    //
    // EM_FINDTEXTEXW is supported by both the plain EDIT and the RichEdit
    // control, so this lives in the shared base.
    struct FindResult { int pos = -1; int length = 0; };
    FindResult Find(const std::wstring& s, bool matchCase = false, int startCp = 0) {
        if (!hwnd) return {};
        FINDTEXTEXW ft{}; ft.chrg.cpMin = startCp; ft.chrg.cpMax = -1;
        ft.lpstrText = (LPWSTR)s.c_str();
        DWORD flags = matchCase ? FR_MATCHCASE : 0;
        LRESULT r = ::SendMessageW(hwnd, EM_FINDTEXTEXW, flags, (LPARAM)&ft);
        if (r == -1) return {};
        return { (int)ft.chrgText.cpMin, (int)(ft.chrgText.cpMax - ft.chrgText.cpMin) };
    }
    int FindNext(const std::wstring& s, bool matchCase = false) {
        int from = GetSelEnd(); if (from <= 0) from = 0;
        return Find(s, matchCase, from).pos;
    }

    // ── line info (EM_GETLINECOUNT / EM_LINEFROMCHAR / ...) ──
    int LineCount() const { return (int)(hwnd ? ::SendMessageW(hwnd, EM_GETLINECOUNT, 0, 0) : 1); }
    int LineFromChar(int charIdx) const { return (int)(hwnd ? ::SendMessageW(hwnd, EM_LINEFROMCHAR, charIdx, 0) : 0); }
    int LineIndex(int line) const { return (int)(hwnd ? ::SendMessageW(hwnd, EM_LINEINDEX, line, 0) : 0); }
    int LineLength(int line) const { int idx = LineIndex(line); return (int)(hwnd ? ::SendMessageW(hwnd, EM_LINELENGTH, idx, 0) : 0); }
    std::wstring GetLine(int line) {
        std::wstring s; if (!hwnd) return s;
        // EM_GETLINE reads its max-length from the first `int` slot of the
        // buffer, and copies at most that many characters. The line's real
        // length is known — EM_LINELENGTH reports it — so the buffer is
        // sized from that instead of a fixed 1024 with a limit of 1023.
        //
        // That off-by-one was real: a multiline EDIT caps a single line at
        // 1024 characters (the control's own model, verified against a RAW
        // Win32 edit with no SDK involved), and the old code asked for 1023
        // — so the last character of every full-length line was silently
        // dropped. No buffer size can raise the control's cap, but the SDK
        // must at least return everything the control HAS.
        //
        // The buffer is a wchar_t array, so the limit is written through
        // memcpy rather than a `*((int*)buf)` cast — the cast breaks both
        // alignment and strict aliasing (and, at only 2-byte wchar_t, would
        // also clobber the neighbouring element on big-endian or misaligned
        // access).
        const int lineLen = LineLength(line);
        size_t cap = (size_t)std::max(1, lineLen) + 2;
        std::vector<wchar_t> buf(cap, L'\0');
        int limit = (int)cap - 1;
        std::memcpy(buf.data(), &limit, sizeof(limit));
        int n = (int)::SendMessageW(hwnd, EM_GETLINE, line, (LPARAM)buf.data());
        if (n < 0) n = 0;
        if ((size_t)n > cap - 1) n = (int)(cap - 1);
        return std::wstring(buf.data(), (size_t)n);
    }

    // ── scroll / zoom / redraw ──
    void ScrollCaret() { if (hwnd) ::SendMessageW(hwnd, EM_SCROLLCARET, 0, 0); }
    void SetZoom(int numer, int denom) { if (hwnd) ::SendMessageW(hwnd, EM_SETZOOM, numer, denom); }
    void DisableZoom() { if (hwnd) ::SendMessageW(hwnd, EM_SETZOOM, 0, 0); }
    void SuspendRedraw() { if (hwnd) ::SendMessageW(hwnd, WM_SETREDRAW, FALSE, 0); }
    void ResumeRedraw() { if (hwnd) { ::SendMessageW(hwnd, WM_SETREDRAW, TRUE, 0); ::InvalidateRect(hwnd, nullptr, TRUE); } }
};

struct Edit : TextEditBase {
    struct Options {
        using WidgetType = Edit;
        WidgetOptions common{};
        std::wstring text = {};
        std::wstring placeholder = {};
        bool password = false;
        bool multiline = false;
        bool wantReturn = false;
        bool readOnly = false;
        bool number = false;
        bool spin = false;
        bool lower = false;
        bool upper = false;
        int maxChars = 0;
        int minValue = 0;
        int maxValue = 100;
        bool expandWidth = false;
    };

    Edit() = default;
    explicit Edit(const Options& o) {
        applyCommon(o.common);
        text = o.text;
        placeholder = o.placeholder;
        password = o.password;
        multiline = o.multiline;
        wantReturn = o.wantReturn;
        readOnly = o.readOnly;
        number = o.number;
        spin = o.spin;
        lower = o.lower;
        upper = o.upper;
        maxChars = o.maxChars;
        minValue = o.minValue;
        maxValue = o.maxValue;
        expandWidth = o.expandWidth;
    }

    std::wstring placeholder;
    bool password = false;
    bool multiline = false;
    bool wantReturn = false;    // ES_WANTRETURN — pass Enter to multiline control (not default button)
    bool readOnly = false;
    bool number = false;
    bool spin = false;
    bool lower = false;
    bool upper = false;
    int  maxChars = 0;          // EM_LIMITTEXT cap; 0 = no limit
    int  minValue = 0, maxValue = 100;  // for spin (UDM_SETRANGE32)
    bool expandWidth = false;   // take the leftover horizontal space
    HWND updownHwnd = nullptr;
    // The spinner's range as it was last pushed. UDM_SETRANGE32 has no
    // getter, so the applied value is cached here to keep a sync pass
    // idempotent — the same reason Slider caches `appliedTickFreq_`.
    int  spinRangeMin_ = 0, spinRangeMax_ = 0;
    bool spinRangeSet_ = false;
    const wchar_t* kind() const override { return L"Edit"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    void SelectFromCursor(int start) { Select(start, -1); }

    // Undo API — EM_CANUNDO / EM_UNDO
    bool CanUndo() const { return hwnd && ::SendMessageW(hwnd, EM_CANUNDO, 0, 0) != 0; }
    void Undo() { if (hwnd) ::SendMessageW(hwnd, EM_UNDO, 0, 0); }
    void EmptyUndoBuffer() { if (hwnd) ::SendMessageW(hwnd, EM_EMPTYUNDOBUFFER, 0, 0); }

    // Runtime property changes
    //
    // The model field is updated too, so a widget that is recreated (or
    // created late) still gets the limit — EM_LIMITTEXT alone would only
    // affect the live HWND.
    void SetMaxLength(int max) {
        maxChars = (max < 0) ? 0 : max;
        if (hwnd) ::SendMessageW(hwnd, EM_LIMITTEXT, maxChars, 0);
    }
    void SetPasswordChar(wchar_t c) { if (hwnd) ::SendMessageW(hwnd, EM_SETPASSWORDCHAR, c, 0); }
    void HidePasswordChar() { SetPasswordChar(0); }
    void SetReadOnly(bool ro) { readOnly = ro; if (hwnd) ::SendMessageW(hwnd, EM_SETREADONLY, ro ? TRUE : FALSE, 0); }

    // Scroll helpers
    void ScrollLines(int lines) { if (hwnd) ::SendMessageW(hwnd, EM_LINESCROLL, 0, lines); }
    void ScrollChars(int chars) { if (hwnd) ::SendMessageW(hwnd, EM_LINESCROLL, chars, 0); }

    // Tab stops for multiline
    void SetTabStops(const std::vector<int>& stops) {
        if (hwnd && !stops.empty())
            ::SendMessageW(hwnd, EM_SETTABSTOPS, (WPARAM)stops.size(), (LPARAM)stops.data());
        else if (hwnd)
            ::SendMessageW(hwnd, EM_SETTABSTOPS, 0, 0);
    }

    Edit& bind(Observable<std::wstring>* obs) {
        bindText = obs;
        return static_cast<Edit&>(Widget::bind<std::wstring>(obs,
            [this](const std::wstring& s) { SetText(s); }));
    }
};

struct Label : Widget {
    struct Options {
        using WidgetType = Label;
        WidgetOptions common{};
        std::wstring text = {};
        Align align = Align::Left;
        StockIcon icon = StockIcon::None;
        bool frameBlackRect = false;
        bool frameEtched = false;
        bool frameBlackFrame = false;
        bool frameEtchedHorz = false;
        bool frameEtchedVert = false;
        bool link = false;
        std::wstring linkUrl = {};
    };

    Label() = default;
    explicit Label(const Options& o) {
        applyCommon(o.common);
        text = o.text;
        align = o.align;
        icon = o.icon;
        frameBlackRect = o.frameBlackRect;
        frameEtched = o.frameEtched;
        frameBlackFrame = o.frameBlackFrame;
        frameEtchedHorz = o.frameEtchedHorz;
        frameEtchedVert = o.frameEtchedVert;
        link = o.link;
        linkUrl = o.linkUrl;
    }

    std::wstring text;
    Align align = Align::Left;
    StockIcon icon = StockIcon::None;
    bool frameBlackRect = false;
    bool frameEtched = false;
    bool frameBlackFrame = false;
    bool frameEtchedHorz = false;
    bool frameEtchedVert = false;
    bool link = false;             // SS_NOTIFY
    std::wstring linkUrl;
    Signal<ClickEvent> onClick;  // for SysLink
    const wchar_t* kind() const override { return L"Label"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    void SetText(const std::wstring& s) {
        if (text == s) return;
        text = s;
        if (!hwnd) return;
        // A Label's width is MEASURED from its text, so the control still
        // has the width the previous text needed. Without a layout pass the
        // new text is clipped — a Label that grew from "" to "selected:
        // Gamma" kept its 8-DIP width and showed only the first two
        // characters.
        //
        // The text itself is pushed to the native control by OnSync(),
        // which is the single place that owns the native caption. Doing it
        // here as well meant TWO SetWindowTextW calls per change — each one
        // invalidating the old ink rectangle — which is what produced the
        // "hole in the middle of the label" artefact: the invalidation from
        // the text change and the one from the resulting resize landed on
        // two offset rectangles, and the characters in the gap between them
        // were never drawn.
        requestRelayout();
    }
    Label& bind(Observable<std::wstring>* obs) {
        return static_cast<Label&>(Widget::bind<std::wstring>(obs,
            [this](const std::wstring& s) { SetText(s); }));
    }
};

// ===== Image (SS_BITMAP / SS_ICON from resource) =====
struct Image : Widget {
    struct Options {
        using WidgetType = Image;
        WidgetOptions common{};
        std::wstring resourceName = {};
        std::wstring filePath = {};
    };

    Image() = default;
    explicit Image(const Options& o) {
        applyCommon(o.common);
        resourceName = o.resourceName;
        filePath = o.filePath;
    }

    std::wstring resourceName;   // e.g. L"IDB_MYBITMAP" — RT_BITMAP resource
    std::wstring filePath;       // alternative: absolute path to PNG/JPEG/BMP file
    // The source that is currently loaded into `gdiImage`.
    //
    // Both source fields are public and mutable, so the source can be
    // pointed at a different file or resource after the widget exists —
    // and the model has to be able to do that (DESIGN.md §3.6).
    //
    // The source is cached here so a sync pass only reloads when the
    // source ACTUALLY changed. Decoding a PNG on every layout pass (a
    // resize, a DPI change, a tab switch) would be needlessly expensive,
    // and the source may not even be loadable — retrying a failed load on
    // every pass would hammer the disk.
    //
    // The cache holds the source that was ATTEMPTED, not one that
    // succeeded: a failed load still has to be remembered, or the widget
    // would retry it forever.
    std::wstring loadedSource_;
    bool     loadedFromFile_ = false;   // the cached source is `filePath`
    // GDI+ Image is owned by a unique_ptr so it auto-deletes when the
    // Image widget is destroyed.
    // Forward-declared in <gdiplus.h> included at the top of gui.hpp.
    std::unique_ptr<Gdiplus::Image> gdiImage;
    const wchar_t* kind() const override { return L"Image"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;

      void SetImage(const std::wstring& path) {
        filePath = path;
        resourceName.clear();
        // An empty path means "clear the image" — it must NOT be handed to
        // Gdiplus::Image::FromFile. That call would fail (and log a GDI+
        // error) for every clear, and it would leave the widget's source
        // path empty, which is indistinguishable from the state where the
        // caller never assigned a source at all.
        if (path.empty()) {
            gdiImage.reset();
            // The cache has to follow the setter, or the next sync pass
            // would see "the source changed" and load the picture again.
            loadedSource_.clear();
            loadedFromFile_ = false;
            if (hwnd) ::InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        Gdiplus::Image* raw = Gdiplus::Image::FromFile(path.c_str());
        if (raw && raw->GetLastStatus() == Gdiplus::Ok) {
            gdiImage.reset(raw);
        } else {
            gdiImage.reset();
            if (raw) delete raw;
        }
        // The cache records the source that was ATTEMPTED, so a path that
        // does not load is not retried on every sync pass.
        loadedSource_ = path;
        loadedFromFile_ = true;
        // The widget keeps its layout box, so the surrounding layout does
        // not move — but the picture itself has to be repainted. The
        // invalidate is what makes the owner-draw control ask its parent
        // for a new WM_DRAWITEM.
        if (hwnd) ::InvalidateRect(hwnd, nullptr, FALSE);
    }
    // Loads a bitmap compiled into the executable as `name` (an RT_BITMAP
    // resource). Defined out of line, after the loader it calls.
    void SetImageResource(const std::wstring& name);

    // Load the source the model currently names, into `gdiImage`.
    //
    // `filePath` wins over `resourceName` (DESIGN.md §6.6). An empty
    // source clears the picture.
    //
    // The caller is responsible for the caching — this always loads.
    void LoadSource();
};

struct Checkbox : Widget {
    struct Options {
        using WidgetType = Checkbox;
        WidgetOptions common{};
        std::wstring text = {};
        bool checked = false;
        bool triState = false;
        bool leftText = false;
        int checkState = 0;
    };

    Checkbox() = default;
    explicit Checkbox(const Options& o) {
        applyCommon(o.common);
        text = o.text;
        checked = o.checked;
        triState = o.triState;
        leftText = o.leftText;
        checkState = o.checkState;
    }

    std::wstring text;
    bool checked = false;
    bool triState = false;
    bool leftText = false;
    // Tristate-aware model field. When triState=true, the
    // user can click into a third "indeterminate" state (depicted as
    // a filled square in the checkbox). The raw state is stored directly:
    // 0=unchecked, 1=checked, 2=indeterminate.
    // `checked` (the bool) is kept as a derived view: it's the
    // convenience accessor that returns true iff state==1.
    int  checkState = 0;
    Signal<ChangeEvent> onChange;
    Observable<bool>* bindValue = nullptr;
    const wchar_t* kind() const override { return L"Checkbox"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    void SetChecked(bool v) {
        checked = v;
        checkState = v ? 1 : 0;     // keep the state field in sync
        if (hwnd) ::SendMessageW(hwnd, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    // Tristate setter. Pass 0 (unchecked), 1 (checked), or 2
    // (indeterminate — only effective when triState=true).
    void SetCheckState(int s) {
        int st = (s < 0 ? 0 : (s > 2 ? 2 : s));
        // When the widget is NOT in tri-state mode, an "indeterminate"
        // request cannot be honoured — the control has no way to show it.
        // The model field must reflect what the control ACTUALLY shows,
        // otherwise the two disagree: the model would say "indeterminate"
        // while the box is plainly unchecked.
        if (st == 2 && !triState) st = 0;
        checkState = st;
        checked = (checkState == 1);
        if (!hwnd) return;
        WORD v = (checkState == 1 ? BST_CHECKED
                : checkState == 2 ? BST_INDETERMINATE
                : BST_UNCHECKED);
        ::SendMessageW(hwnd, BM_SETCHECK, v, 0);
    }
    void SetText(const std::wstring& s) { SetCaptionText(text, s); }
    Checkbox& bind(Observable<bool>* obs) {
        bindValue = obs;
        return static_cast<Checkbox&>(Widget::bind<bool>(obs,
            [this](const bool& v) { SetChecked(v); }));
    }
};

struct Radio : Widget {
    struct Options {
        using WidgetType = Radio;
        WidgetOptions common{};
        std::wstring text = {};
        bool checked = false;
        bool leftText = false;
        bool groupStart = false;
    };

    Radio() = default;
    explicit Radio(const Options& o) {
        applyCommon(o.common);
        text = o.text;
        checked = o.checked;
        leftText = o.leftText;
        groupStart = o.groupStart;
    }

    std::wstring text;
    bool checked = false;
    bool leftText = false;
    bool groupStart = false;       // first in WS_GROUP
    Signal<ChangeEvent> onChange;
    Observable<bool>* bindValue = nullptr;
    const wchar_t* kind() const override { return L"Radio"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // Clear the `checked` flag of every OTHER Radio in this radio's group.
    //
    // The group is the run of Radio siblings between WS_GROUP boundaries:
    // a radio with `groupStart` starts a new group, and the group runs
    // until the NEXT radio with `groupStart`. A run of radios with no
    // `groupStart` at all is one implicit group.
    //
    // Only the MODEL is touched here — the native controls are handled by
    // Win32 itself, which unchecks the siblings when one radio is checked.
    // Keeping the model in step is what stops the screen (one radio
    // selected) and the model (several radios claiming `checked`) from
    // disagreeing.
    void ClearSiblingsInGroup();

    void SetChecked(bool v) {
        checked = v;
        if (hwnd) ::SendMessageW(hwnd, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    void SetText(const std::wstring& s) { SetCaptionText(text, s); }
    Radio& bind(Observable<bool>* obs) {
        bindValue = obs;
        return static_cast<Radio&>(Widget::bind<bool>(obs,
            [this](const bool& v) { SetChecked(v); }));
    }
};

// ===== Inputs =====

struct ComboBox_ : Widget {
    struct Options {
        using WidgetType = ComboBox_;
        WidgetOptions common{};
        std::vector<std::wstring> items = {};
        int selectedIndex = -1;
        bool dropListOnly = false;
        bool simple = false;
    };

    ComboBox_() = default;
    explicit ComboBox_(const Options& o) {
        applyCommon(o.common);
        items = o.items;
        selectedIndex = o.selectedIndex;
        dropListOnly = o.dropListOnly;
        simple = o.simple;
    }

    std::vector<std::wstring> items;
    int selectedIndex = -1;
    bool dropListOnly = false;     // CBS_DROPDOWNLIST
    bool simple = false;           // CBS_SIMPLE
    // A snapshot of `items` as they were when the native list was last
    // pushed.
    //
    // The native drop list is NOT a mirror of the model, and the two are
    // allowed to differ: `Dir()` fills the native list from the disk and
    // deliberately leaves `items` alone. So OnSync cannot rebuild the
    // native list from the model on EVERY pass — that would wipe a Dir()
    // listing on the next layout, and undo a native sort.
    //
    // The trigger is therefore "did the MODEL change", not "do the two
    // differ". Comparing against this snapshot answers exactly that.
    // The SDK's own mutators (AddItem / InsertItem / RemoveItem / Clear)
    // update the model and the native control together, so they change
    // the snapshot's value and the next pass re-checks the two — which
    // then agree, and nothing is rebuilt.
    std::vector<std::wstring> itemsPushed_;
    Signal<SelectEvent> onSelect;
    Observable<std::wstring>* bindText = nullptr;
    const wchar_t* kind() const override { return L"ComboBox"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // Select an item by index.
    //
    // `-1` clears the selection, and any index outside the item list is
    // treated as "no selection" as well — the model must never point at an
    // item that does not exist, because OnSync pushes the model's index
    // back into the control and would highlight an arbitrary row.
    //
    // The native selection is updated immediately so the change is visible
    // without waiting for a sync pass. CB_SETCURSEL does NOT send
    // CBN_SELCHANGE, so this does not fire onSelect — a programmatic
    // change is not a user action.
    void SetSelectedIndex(int i) {
        const bool valid = (i >= 0 && i < (int)items.size());
        selectedIndex = valid ? i : -1;
        if (hwnd) ::SendMessageW(hwnd, CB_SETCURSEL, (WPARAM)selectedIndex, 0);
    }
    // The currently selected index, or -1 when nothing is selected.
    //
    // Reads the NATIVE control when there is one, so the answer is what
    // the user actually sees. Before the control exists the model's value
    // is returned.
    int GetSelectedIndex() const {
        return hwnd ? (int)::SendMessageW(hwnd, CB_GETCURSEL, 0, 0) : selectedIndex;
    }
      void AddItem(const std::wstring& s) {
        items.push_back(s);
        if (hwnd) ::SendMessageW(hwnd, CB_ADDSTRING, 0, (LPARAM)s.c_str());
    }
    void InsertItem(int i, const std::wstring& s) {
        if (i < 0) i = 0;
        if (i > (int)items.size()) i = (int)items.size();
        items.insert(items.begin() + i, s);
        if (hwnd) ::SendMessageW(hwnd, CB_INSERTSTRING, (WPARAM)i, (LPARAM)s.c_str());
        selectedIndex = detail::ShiftSelectionAfterInsert(selectedIndex, i);
    }
    void RemoveItem(int i) {
        if (i < 0 || i >= (int)items.size()) return;
        items.erase(items.begin() + i);
        selectedIndex = detail::ShiftSelectionAfterRemove(selectedIndex, i, (int)items.size());
        if (hwnd) {
            ::SendMessageW(hwnd, CB_DELETESTRING, (WPARAM)i, 0);
            // Push the corrected selection back into the native control.
            // CB_DELETESTRING does not touch the selection, so without
            // this the combo and the model would disagree.
            int want = (selectedIndex >= 0 && selectedIndex < (int)items.size())
                ? selectedIndex : -1;
            ::SendMessageW(hwnd, CB_SETCURSEL, (WPARAM)want, 0);
        }
    }
    void Clear() {
        items.clear();
        selectedIndex = -1;
        if (hwnd) ::SendMessageW(hwnd, CB_RESETCONTENT, 0, 0);
    }
    // Find / select-by-text / dropdown state
    int  FindString(const std::wstring& s, int start = -1) { return hwnd ? (int)::SendMessageW(hwnd, CB_FINDSTRING, (WPARAM)start, (LPARAM)s.c_str()) : -1; }
    int  FindStringExact(const std::wstring& s, int start = -1) { return hwnd ? (int)::SendMessageW(hwnd, CB_FINDSTRINGEXACT, (WPARAM)start, (LPARAM)s.c_str()) : -1; }
    int  SelectString(const std::wstring& s, int start = -1) { return hwnd ? (int)::SendMessageW(hwnd, CB_SELECTSTRING, (WPARAM)start, (LPARAM)s.c_str()) : -1; }
    bool IsDroppedDown() const { return hwnd ? (::SendMessageW(hwnd, CB_GETDROPPEDSTATE, 0, 0) != 0) : false; }
    void ShowDropDown(bool show) { if (hwnd) ::SendMessageW(hwnd, CB_SHOWDROPDOWN, show ? TRUE : FALSE, 0); }
    int  GetItemCount() const { return hwnd ? (int)::SendMessageW(hwnd, CB_GETCOUNT, 0, 0) : 0; }
    // NOTE: CB_GETLBTEXT takes NO buffer size — the control copies the whole
    // string. A fixed local array therefore overflows on an item longer than
    // the array. CB_GETLBTEXTLEN sizes the destination first, so any length
    // is safe.
    std::wstring GetItemText(int i) const {
        if (!hwnd) return {};
        LRESULT n = ::SendMessageW(hwnd, CB_GETLBTEXTLEN, (WPARAM)i, 0);
        if (n < 0) return {};
        std::wstring s((size_t)n + 1, L'\0');
        LRESULT got = ::SendMessageW(hwnd, CB_GETLBTEXT, (WPARAM)i, (LPARAM)&s[0]);
        if (got < 0) return {};
        s.resize((size_t)got);
        return s;
    }
    void SetLimitText(int n) { if (hwnd) ::SendMessageW(hwnd, CB_LIMITTEXT, (WPARAM)n, 0); }
    // Directory browser
    void Dir(int attrs, const std::wstring& pattern) { if (hwnd) ::SendMessageW(hwnd, CB_DIR, (WPARAM)attrs, (LPARAM)pattern.c_str()); }
    ComboBox_& bind(Observable<std::wstring>* obs) {
        bindText = obs;
        return static_cast<ComboBox_&>(Widget::bind<std::wstring>(obs,
            [this](const std::wstring& s) {
                // Use CB_SETCURSEL directly so CBN_SELCHANGE
                // is NOT fired (SetSelectedIndex would fire it and create
                // a loop: apply→CB_SETCURSEL→CBN_SELCHANGE→bind.apply→loop).
                for (size_t i = 0; i < items.size(); ++i) {
                    if (items[i] == s) {
                        selectedIndex = (int)i;
                        if (hwnd) ::SendMessageW(hwnd, CB_SETCURSEL, (WPARAM)i, 0);
                        return;
                    }
                }
                // No match found — clear selection without firing CBN_SELCHANGE.
                selectedIndex = -1;
                if (hwnd) ::SendMessageW(hwnd, CB_SETCURSEL, (WPARAM)-1, 0);
            }));
    }
};
using ComboBox = ComboBox_;

struct ListBox_ : Widget {
    struct Options {
        using WidgetType = ListBox_;
        WidgetOptions common{};
        std::vector<std::wstring> items = {};
        int selectedIndex = -1;
        bool multiSelect = false;
    };

    ListBox_() = default;
    explicit ListBox_(const Options& o) {
        applyCommon(o.common);
        items = o.items;
        selectedIndex = o.selectedIndex;
        multiSelect = o.multiSelect;
    }

    std::vector<std::wstring> items;
    int selectedIndex = -1;
    bool multiSelect = false;
    // A snapshot of `items` as they were when the native list was last
    // pushed — see the same field on ComboBox_ for why the native list is
    // not simply rebuilt from the model on every pass.
    std::vector<std::wstring> itemsPushed_;
    Signal<SelectEvent> onSelect;
    const wchar_t* kind() const override { return L"ListBox"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // Select an item by index.
    //
    // `-1` clears the selection, and any index outside the item list is
    // treated as "no selection" as well — the model must never point at an
    // item that does not exist, because OnSync pushes the model's index
    // back into the control and would highlight an arbitrary row.
    //
    // LB_SETCURSEL does NOT send LBN_SELCHANGE, so this does not fire
    // onSelect — a programmatic change is not a user action.
    void SetSelectedIndex(int i) {
        const bool valid = (i >= 0 && i < (int)items.size());
        selectedIndex = valid ? i : -1;
        if (hwnd) ::SendMessageW(hwnd, LB_SETCURSEL, (WPARAM)selectedIndex, 0);
    }
    // The currently selected index, or -1 when nothing is selected.
    //
    // Reads the NATIVE control when there is one, so the answer is what
    // the user actually sees. Before the control exists the model's value
    // is returned.
    int GetSelectedIndex() const {
        return hwnd ? (int)::SendMessageW(hwnd, LB_GETCURSEL, 0, 0) : selectedIndex;
    }
      void AddItem(const std::wstring& s) {
        items.push_back(s);
        if (hwnd) ::SendMessageW(hwnd, LB_ADDSTRING, 0, (LPARAM)s.c_str());
    }
    void InsertItem(int i, const std::wstring& s) {
        if (i < 0) i = 0;
        if (i > (int)items.size()) i = (int)items.size();
        items.insert(items.begin() + i, s);
        if (hwnd) ::SendMessageW(hwnd, LB_INSERTSTRING, (WPARAM)i, (LPARAM)s.c_str());
        selectedIndex = detail::ShiftSelectionAfterInsert(selectedIndex, i);
    }
    void RemoveItem(int i) {
        if (i < 0 || i >= (int)items.size()) return;
        items.erase(items.begin() + i);
        selectedIndex = detail::ShiftSelectionAfterRemove(selectedIndex, i, (int)items.size());
        if (hwnd) {
            ::SendMessageW(hwnd, LB_DELETESTRING, (WPARAM)i, 0);
            // LB_DELETESTRING does not touch the selection, so push the
            // corrected index back into the native control. A multi-select
            // list box keeps its other selected items; only the caret
            // index is restored here.
            if (selectedIndex >= 0 && selectedIndex < (int)items.size())
                ::SendMessageW(hwnd, LB_SETCURSEL, (WPARAM)selectedIndex, 0);
        }
    }
    void Clear() {
        items.clear();
        selectedIndex = -1;
        if (hwnd) ::SendMessageW(hwnd, LB_RESETCONTENT, 0, 0);
    }
    // Find / select / range selection / item count
    int  FindString(const std::wstring& s, int start = -1) { return hwnd ? (int)::SendMessageW(hwnd, LB_FINDSTRING, (WPARAM)start, (LPARAM)s.c_str()) : -1; }
    int  FindStringExact(const std::wstring& s, int start = -1) { return hwnd ? (int)::SendMessageW(hwnd, LB_FINDSTRINGEXACT, (WPARAM)start, (LPARAM)s.c_str()) : -1; }
    int  SelectString(const std::wstring& s, int start = -1) { return hwnd ? (int)::SendMessageW(hwnd, LB_SELECTSTRING, (WPARAM)start, (LPARAM)s.c_str()) : -1; }
    void SelectRange(int first, int last, bool select = true) { if (hwnd) ::SendMessageW(hwnd, LB_SELITEMRANGE, select ? TRUE : FALSE, MAKELPARAM(first, last)); }
    // Clear the whole selection.
    //
    // LB_SELITEMRANGE (which SelectRange uses) can only turn a RANGE on or
    // off — it is not a "clear everything" operation, and it also does
    // nothing at all on a single-select list box. The message that does
    // clear the entire selection is LB_SETSEL with wParam == FALSE and
    // lParam == -1 (which means "every item").
    //
    // Passing -1 is the documented way to say "all items"; a plain 0 would
    // only clear item 0, which is what made "Clear selection" look like it
    // did nothing.
    //
    // LB_SETSEL is documented as multi-select only, so on a SINGLE-select
    // list box it does nothing. The fallback is LB_SETCURSEL with -1,
    // which is what clears the selection of a single-select list.
    void ClearSelection() {
        if (!hwnd) return;
        if (multiSelect) {
            ::SendMessageW(hwnd, LB_SETSEL, FALSE, (LPARAM)-1);
        } else {
            ::SendMessageW(hwnd, LB_SETCURSEL, (WPARAM)-1, 0);
        }
        selectedIndex = -1;
    }
    bool IsSelected(int i) const { return hwnd ? (::SendMessageW(hwnd, LB_GETSEL, (WPARAM)i, 0) > 0) : false; }
    int  GetItemCount() const { return hwnd ? (int)::SendMessageW(hwnd, LB_GETCOUNT, 0, 0) : 0; }
    int  GetSelectedCount() const { return hwnd ? (int)::SendMessageW(hwnd, LB_GETSELCOUNT, 0, 0) : 0; }
    int  GetCaretIndex() const { return hwnd ? (int)::SendMessageW(hwnd, LB_GETCARETINDEX, 0, 0) : -1; }
    void SetCaretIndex(int i, bool fullyVisible = true) { if (hwnd) ::SendMessageW(hwnd, LB_SETCARETINDEX, (WPARAM)i, fullyVisible ? MAKELPARAM(0, 0) : MAKELPARAM(0, 1)); }
    int  GetTopIndex() const { return hwnd ? (int)::SendMessageW(hwnd, LB_GETTOPINDEX, 0, 0) : 0; }
    void SetTopIndex(int i) { if (hwnd) ::SendMessageW(hwnd, LB_SETTOPINDEX, (WPARAM)i, 0); }
    int  ItemFromPoint(int x, int y) const { return hwnd ? (int)::SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, MAKELPARAM(x, y)) : -1; }
    // NOTE: LB_GETTEXT takes NO buffer size — the control copies the whole
    // string. Sizing the destination from LB_GETTEXTLEN first keeps a long
    // item from overrunning a fixed local array.
    std::wstring GetItemText(int i) const {
        if (!hwnd) return {};
        LRESULT n = ::SendMessageW(hwnd, LB_GETTEXTLEN, (WPARAM)i, 0);
        if (n < 0) return {};
        std::wstring s((size_t)n + 1, L'\0');
        LRESULT got = ::SendMessageW(hwnd, LB_GETTEXT, (WPARAM)i, (LPARAM)&s[0]);
        if (got < 0) return {};
        s.resize((size_t)got);
        return s;
    }
    int  GetItemTextLength(int i) const { return hwnd ? (int)::SendMessageW(hwnd, LB_GETTEXTLEN, (WPARAM)i, 0) : 0; }
    // Tab stops (multi-column / tabbed data)
    void SetTabStops(const std::vector<int>& stops) {
        if (hwnd && !stops.empty()) ::SendMessageW(hwnd, LB_SETTABSTOPS, (WPARAM)stops.size(), (LPARAM)stops.data());
        else if (hwnd) ::SendMessageW(hwnd, LB_SETTABSTOPS, 0, 0);
    }
    // Horizontal scroll extent (for wide items)
    void SetHorizontalExtent(int cx) { if (hwnd) ::SendMessageW(hwnd, LB_SETHORIZONTALEXTENT, (WPARAM)cx, 0); }
    // Directory listing
    void Dir(int attrs, const std::wstring& pattern) { if (hwnd) ::SendMessageW(hwnd, LB_DIR, (WPARAM)attrs, (LPARAM)pattern.c_str()); }
};
using ListBox = ListBox_;

// ===== Lists =====

// A column of a ListView.
//
// WIDTH MODEL
// -----------
// A column's on-screen width is decided by three optional properties that
// combine:
//
//   * `autoSize` — the column is as wide as its widest cell (or its
//     header). Useful for columns whose content length is unknown at
//     design time.
//   * `width`    — the column's base width in DIPs. For a fixed column
//     this IS the width; for a flexible column it is the minimum.
//   * `weight`   — greater than zero makes the column flexible: it takes
//     a share of the space left over after the fixed and auto columns
//     have been served, in proportion to the weights of the other
//     flexible columns.
//   * `minWidth` — an additional lower bound for a flexible column.
//
// With no column marked flexible, every column keeps its declared width
// and the leftover space on the right stays empty.
//
//   gui::ListView lv{ gui::ListView::Options{
//       .columns = {
//           { L"Name",   200 },
//           { L"Qty",     60, Align::Right },
//           { L"Comment",  0, Align::Left, /*weight=*/1.0 },
//       },
//   }};
struct ListViewColumn {
    std::wstring text;
    int    width    = 60;      // base width in DIPs
    Align  align    = Align::Left;
    double weight   = 0.0;     // > 0 => flexible column
    int    minWidth = 0;       // lower bound for a flexible column
    bool   autoSize = false;   // size to the widest cell
};
struct ListViewRow   { std::vector<std::wstring> cells; };
inline bool operator==(const ListViewRow& a, const ListViewRow& b) {
    return a.cells == b.cells;
}
inline bool operator!=(const ListViewRow& a, const ListViewRow& b) {
    return !(a == b);
}

// Two columns are the same when they would lay out the same way.
//
// The comparison is what lets the sync pass tell "the model changed"
// from "the model is the same as last time" — the same role the
// `itemsPushed_` snapshot plays for the rows.
//
// `text` is part of the identity: a renamed column has to reach the
// native header, and a comparison that ignored the text would never
// notice the rename.
inline bool operator==(const ListViewColumn& a, const ListViewColumn& b) {
    return a.text == b.text &&
           a.width == b.width &&
           a.align == b.align &&
           a.weight == b.weight &&
           a.minWidth == b.minWidth &&
           a.autoSize == b.autoSize;
}
inline bool operator!=(const ListViewColumn& a, const ListViewColumn& b) {
    return !(a == b);
}
struct ListView_ : Widget {
    struct Options {
        using WidgetType = ListView_;
        WidgetOptions common{};
        std::vector<ListViewColumn> columns = {};
        std::vector<ListViewRow> items = {};
        bool checkboxes = false;
        bool editable = false;
        int selectedIndex = -1;
    };

    ListView_() = default;
    explicit ListView_(const Options& o) {
        applyCommon(o.common);
        columns = o.columns;
        items = o.items;
        checkboxes = o.checkboxes;
        editable = o.editable;
        selectedIndex = o.selectedIndex;
    }

    std::vector<ListViewColumn> columns;
    std::vector<ListViewRow> items;
    bool checkboxes = false;
      bool editable = false;        // LVS_EDITLABELS — let user rename rows in-place
  int  selectedIndex = -1;
    // A snapshot of `items` as they were when the native rows were last
    // pushed — see the same field on ComboBox_ for why the native rows are
    // not simply rebuilt from the model on every pass.
    std::vector<ListViewRow> itemsPushed_;
    // A snapshot of `columns` as they were when the native columns were
    // last pushed — the same idea as `itemsPushed_`.
    //
    // `columns` is a PUBLIC vector, so it can be replaced wholesale, and
    // the sync pass has to notice: without this snapshot the list view
    // was write-only in that direction — the model said three columns,
    // the native header still showed the one from OnCreate.
    std::vector<ListViewColumn> columnsPushed_;
    Signal<SelectEvent> onItemSelect;
    // True while the SDK itself is changing the native selection.
    //
    // Changing a row's state sends LVN_ITEMCHANGED, and the handler
    // mirrors the native selection back into the model. When the change
    // came from the SDK (a programmatic SetSelectedIndex, a row removal,
    // a sort) that echo is not a user action: it must not fire
    // onItemSelect, and it must not overwrite a model value the SDK has
    // already computed.
    //
    // Without this flag a programmatic SetSelectedIndex fired
    // onItemSelect TWICE (once from the notification, once from the SDK),
    // and RemoveRow of the selected row ended with the model at -1 —
    // because the removal's own notification arrived after the SDK had
    // already fixed the index, and the handler blindly overwrote it with
    // "nothing is selected".
    bool suppressSelectionNotify = false;
    const wchar_t* kind() const override { return L"ListView"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // Push `r` into the HWND at logical row index `i`. Centralised so
    // AddRow, InsertRow, and the OnCreate bulk-fill use the same code.
    void pushRowToHwnd(int i, const ListViewRow& r);

    // ── column sizing ─────────────────────────────────────────────────
    //
    // Recompute every column's width and push it into the native control.
    //
    // The native ListView knows nothing about weights, so the flex model
    // has to be resolved here, in DIPs, and then written out with
    // LVM_SETCOLUMNWIDTH. The three passes are:
    //
    //   1. auto columns are measured against their widest cell / header;
    //   2. the remaining space is shared between the flexible columns in
    //      proportion to their weights;
    //   3. every column's final width is written to the control.
    //
    // `availableWidth` is the client area of the list view minus the
    // vertical scrollbar, in DIPs.
    void ApplyColumnLayout(double availableWidth);

    // The width the list view can give to its columns, in DIPs: the
    // client area minus the vertical scrollbar (which the control shows
    // as soon as there are more rows than fit).
    double AvailableWidth() const;

    // The width a column wants before any flexible distribution: the
    // auto-measured width for an auto column, otherwise its declared
    // width (but never less than its minWidth).
    double MeasureColumn(const ListViewColumn& c, int colIndex) const;

    // The width the column currently has in the native control, in DIPs —
    // the same unit SetColumnWidth takes.
    int  GetColumnWidth(int col) const;
    void SetColumnWidth(int col, int width);

    // Read one cell's text back from the native control.
    //
    // Centralised so the OnSync row-diff and its head/tail probes all
    // read the same way: the buffer is grown until the text fits (a fixed
    // 512-wchar buffer silently truncated a long cell, exactly the defect
    // FindRowInColumn used to have). LVM_GETITEMTEXTW returns the number
    // of characters copied, so a full buffer means the text may have been
    // cut — grow and read again.
    std::wstring readCellText(int row, int col) const {
        if (!hwnd) return {};
        std::wstring buf;
        size_t cap = (size_t)std::max(1, SubItemTextLength(row, col)) + 1;
        for (int attempt = 0; attempt < 8; ++attempt) {
            buf.assign(cap, L'\0');
            LVITEMW it{};
            it.iSubItem = col;
            it.cchTextMax = (int)cap;
            it.pszText = &buf[0];
            const LRESULT copied =
                ::SendMessageW(hwnd, LVM_GETITEMTEXTW, row, (LPARAM)&it);
            if (copied < 0) return {};
            if ((size_t)copied < cap - 1) {
                buf.resize((size_t)copied);
                return buf;
            }
            buf.resize((size_t)copied);
            cap = cap * 2 + 16;
        }
        return buf;
    }

      void AddColumn(const ListViewColumn& c) {
        columns.push_back(c);
        // The model and the native control are updated together here, so
        // the snapshot has to follow — otherwise the next sync would see
        // a "change" and rebuild every column for nothing.
        columnsPushed_ = columns;
        if (hwnd) {
            LVCOLUMNW lc{};
            // LVCF_WIDTH is deliberately NOT set: LVCOLUMNW::cx is in
            // PHYSICAL pixels, while ListViewColumn::width is expressed
            // in DIPs like every other layout value in the SDK. Setting it
            // here would insert the raw DIP value as pixels and make the
            // column half as wide as declared on a 200%-DPI display.
            // ApplyColumnLayout() (called right below) sets every column
            // width from the DIP measurement, converting once on the way
            // out — the same path OnCreate uses.
            lc.mask = LVCF_TEXT | LVCF_FMT;
            lc.fmt = (c.align == Align::Right) ? LVCFMT_RIGHT : (c.align == Align::Center ? LVCFMT_CENTER : LVCFMT_LEFT);
            lc.pszText = const_cast<wchar_t*>(c.text.c_str());
            ListView_InsertColumn(hwnd, (int)columns.size() - 1, &lc);
            // A new column changes the distribution of the leftover
            // space, so the flex layout has to be resolved again.
            ApplyColumnLayout(AvailableWidth());
        }
    }
    void AddRow(const ListViewRow& r) {
        items.push_back(r);
        pushRowToHwnd((int)items.size() - 1, r);
    }
    void InsertRow(int i, const ListViewRow& r) {
        if (i < 0) i = 0;
        if (i > (int)items.size()) i = (int)items.size();
        items.insert(items.begin() + i, r);
        pushRowToHwnd(i, r);
        selectedIndex = detail::ShiftSelectionAfterInsert(selectedIndex, i);
    }
    void SetCell(int row, int col, const std::wstring& s) {
        if (row < 0 || row >= (int)items.size()) return;
        if (col < 0 || col >= (int)items[row].cells.size()) return;
        items[row].cells[col] = s;
        if (hwnd) ListView_SetItemText(hwnd, row, col, const_cast<wchar_t*>(s.c_str()));
    }
    // Row count. Mirrors ListBox::GetItemCount() / ComboBox::GetItemCount().
    int GetItemCount() const {
        return hwnd ? (int)::SendMessageW(hwnd, LVM_GETITEMCOUNT, 0, 0) : 0;
    }
    void RemoveRow(int i) {
        if (i < 0 || i >= (int)items.size()) return;
        items.erase(items.begin() + i);
        selectedIndex = detail::ShiftSelectionAfterRemove(selectedIndex, i, (int)items.size());
        if (hwnd) {
            // LVM_DELETEITEM sends LVN_ITEMCHANGED, and the notification
            // handler mirrors the native selection back into the model.
            // That echo arrives DURING the delete call — before the SDK
            // has re-applied the selection below — so without the
            // suppression it overwrote the index the SDK had just
            // computed with "nothing is selected" and the row ended up
            // unselected in both the model and the control.
            const bool wasSuppressed = suppressSelectionNotify;
            suppressSelectionNotify = true;

            ListView_DeleteItem(hwnd, (WPARAM)i);
            // LVM_DELETEITEM does not move the selection, so the native
            // control can now be pointing at a different row than the
            // model. Put them back in agreement.
            if (selectedIndex >= 0 && selectedIndex < (int)items.size()) {
                ListView_SetItemState(hwnd, selectedIndex, LVIS_SELECTED, LVIS_SELECTED);
            }
            suppressSelectionNotify = wasSuppressed;
        }
    }
    void ClearRows() {
        items.clear();
        selectedIndex = -1;
        if (hwnd) {
            // LVM_DELETEALLITEMS also sends LVN_ITEMCHANGED; suppress the
            // echo for the same reason RemoveRow does.
            const bool wasSuppressed = suppressSelectionNotify;
            suppressSelectionNotify = true;
            ListView_DeleteAllItems(hwnd);
            suppressSelectionNotify = wasSuppressed;
        }
    }

    // Selection API — programmatic select/check/state
    //
    // Setting the selection has to keep THREE things in step: the model's
    // `selectedIndex`, the native control's selected row, and the
    // notification the application sees.
    //
    // Two defects used to live here:
    //
    //  1. `ListView_SetItemState(hwnd, i, ..., 0x0F)` with the mask 0x0F
    //     sets FOUR state bits — LVIS_FOCUSED, LVIS_SELECTED, LVIS_CUT and
    //     LVIS_DROPHILITED — so selecting a row also wiped the "cut" and
    //     "drophilited" marks. A row the application had marked as cut
    //     silently lost that mark the moment it was selected. The mask
    //     now names exactly the two bits this call owns.
    //
    //  2. A negative index was passed straight through to the native
    //     control. `ListView_SetItemState(hwnd, -1, ...)` means "apply to
    //     EVERY row" in the Win32 API — so `SetSelectedIndex(-1)` marked
    //     the whole list as selected instead of clearing the selection.
    //     Clearing is now spelled out: every row's LVIS_SELECTED bit is
    //     cleared, then the requested row (if any) is selected.
    void SetSelectedIndex(int i) {
        // An out-of-range index is a caller error, not a selection. It is
        // clamped to "no selection" so the model can never point at a row
        // that does not exist — otherwise the next OnSync would push that
        // bogus index into the native control.
        const bool valid = (i >= 0 && i < (int)items.size());
        selectedIndex = valid ? i : -1;
        if (!hwnd) return;

        // Suppress the notification the control is about to send. Setting
        // the state programmatically DOES send LVN_ITEMCHANGED, and the
        // handler mirrors the native selection back into the model. That
        // echo is harmless on its own, but it makes a programmatic change
        // look like a user action (onItemSelect fires) and it fires the
        // signal a SECOND time when the SDK also emits it explicitly.
        const bool wasSuppressed = suppressSelectionNotify;
        suppressSelectionNotify = true;

        // Clear the previous selection first: the control is
        // LVS_SINGLESEL, but the native API does not clear the old row when
        // a new one is marked — and the old row would stay highlighted.
        ListView_SetItemState(hwnd, -1, 0, LVIS_SELECTED);

        if (valid) {
            // Only LVIS_SELECTED and LVIS_FOCUSED are touched. LVIS_CUT
            // and LVIS_DROPHILITED belong to the application (see
            // SetItemEnabled), and 0x0F used to wipe them.
            ListView_SetItemState(hwnd, i, LVIS_FOCUSED | LVIS_SELECTED,
                                   LVIS_FOCUSED | LVIS_SELECTED);
        }
        suppressSelectionNotify = wasSuppressed;
    }
    // The MODEL's selection index.
    //
    // `selectedIndex` is a public field, so a caller can assign it
    // directly. That assignment neither reaches the native control nor
    // re-applies the selection, so reading the field back is only
    // meaningful through this accessor, which reports the native
    // control's answer when there is one and the model's value otherwise.
    int GetSelectedIndex() const {
        return hwnd ? ListView_GetNextItem(hwnd, -1, LVNI_SELECTED) : selectedIndex;
    }
    int GetSelectedCount() const {
        return hwnd ? (int)::SendMessageW(hwnd, LVM_GETSELECTEDCOUNT, 0, 0) : 0;
    }
    // Item state (LVIS_SELECTED, LVIS_FOCUSED, LVIS_CUT, LVIS_DROPHILITED etc.)
    void SetItemState(int i, UINT state, UINT stateMask) {
        if (hwnd) ListView_SetItemState(hwnd, i, state, stateMask);
    }
    UINT GetItemState(int i) const {
        return hwnd ? ListView_GetItemState(hwnd, i, 0xFFFF) : 0;
    }
    void SetItemEnabled(int i, bool on) {
        if (!hwnd) return;
        UINT s = ListView_GetItemState(hwnd, i, 0xFFFF);
        if (on) s &= ~LVIS_CUT; else s |= LVIS_CUT;
        ListView_SetItemState(hwnd, i, s, LVIS_CUT);
    }
    // Item data (LPARAM per item — for client data)
    void SetItemData(int i, LPARAM data) {
        if (!hwnd) return;
        LVITEMW it{}; it.iItem = i; it.mask = LVIF_PARAM; it.lParam = data;
        ListView_SetItem(hwnd, &it);
    }
    LPARAM GetItemData(int i) const {
        if (!hwnd) return 0;
        LVITEMW it{}; it.iItem = i; it.mask = LVIF_PARAM;
        ListView_GetItem(hwnd, &it); return it.lParam;
    }
    // Column auto-resize
    void AutoResizeColumn(int col) { if (hwnd) ListView_SetColumnWidth(hwnd, col, LVSCW_AUTOSIZE); }
    void AutoResizeColumnToFit(int col) { if (hwnd) ListView_SetColumnWidth(hwnd, col, LVSCW_AUTOSIZE_USEHEADER); }
    // Ensure row visible
    void EnsureVisible(int i, bool partial = false) { if (hwnd) ListView_EnsureVisible(hwnd, i, partial); }
    // Find row by text (searches column 0 by default)
    int FindRow(const std::wstring& text, int start = -1) {
        if (!hwnd) return -1;
        LVFINDINFOW fi{}; fi.flags = LVFI_STRING; fi.psz = text.c_str();
        return (int)::SendMessageW(hwnd, LVM_FINDITEM, start, (LPARAM)&fi);
    }
    // Find the first row at or after `start` whose `col`-th subitem contains
    // `text` (substring match). Returns the row index, or -1 when not
    // found. LVM_FINDITEM can only match the first column, so a non-zero
    // `col` is resolved by walking rows and reading the subitem text.
    int FindRowInColumn(int col, const std::wstring& text, int start = -1) {
        if (!hwnd) return -1;
        if (col <= 0) {
            LVFINDINFOW fi{}; fi.flags = LVFI_STRING | LVFI_PARTIAL;
            fi.psz = text.c_str();
            return (int)::SendMessageW(hwnd, LVM_FINDITEM, start, (LPARAM)&fi);
        }
        int count = GetItemCount();
        int first = (start < 0) ? 0 : start;
        for (int i = first; i < count; ++i) {
            // Read the cell's text into a buffer that is grown until the
            // text fits.
            //
            // A fixed 512-wchar buffer silently truncated every longer cell:
            // the search then reported "not found" for a string that was
            // plainly visible in the list, because the text past the cut
            // never reached the comparison.
            //
            // LVM_GETITEMTEXTW returns the number of characters copied, so
            // a full buffer means the text may have been cut. The buffer is
            // then doubled and the read repeated.
            std::wstring buf;
            size_t cap = (size_t)std::max(1, SubItemTextLength(i, col)) + 1;
            for (int attempt = 0; attempt < 8; ++attempt) {
                buf.assign(cap, L'\0');
                LVITEMW it{};
                it.iSubItem = col;
                it.cchTextMax = (int)cap;
                it.pszText = &buf[0];
                // LVM_GETITEMTEXT returns the number of characters copied. Using
                // the FULL cchTextMax instead would build a std::wstring that
                // includes uninitialised stack bytes after the real text, which
                // can both hide a match (a stray NUL ends the search area) and
                // produce a false positive.
                const LRESULT copied = ::SendMessageW(hwnd, LVM_GETITEMTEXTW, i, (LPARAM)&it);
                if (copied < 0) { buf.clear(); break; }
                if ((size_t)copied < cap - 1) {
                    // The text fit, with room to spare: it is complete.
                    buf.resize((size_t)copied);
                    break;
                }
                // The buffer was filled to the brim — the text may have been
                // truncated. Grow it and read again.
                buf.resize((size_t)copied);
                cap = cap * 2 + 16;
            }
            if (buf.empty()) continue;
            if (buf.find(text) != std::wstring::npos)
                return i;
        }
        return -1;
    }
    // The length of a cell's text, in characters — a HINT for the read
    // buffer, not a limit.
    //
    // The model knows the length of every cell it created, so it is the
    // cheapest source. The control's own answer is not available for
    // subitems (there is no LVM_GETITEMTEXTLENGTH), and the fallback keeps
    // the buffer reasonable for a cell the model has not seen.
    int SubItemTextLength(int row, int col) const {
        if (row >= 0 && row < (int)items.size() &&
            col >= 0 && col < (int)items[row].cells.size())
            return (int)items[row].cells[col].size();
        return 256;
    }
    // Sort — pass a callback: cmp(lhs_index, rhs_index, client_data) returns <0/>0/=0
    // where the two indices are lParam values from the items themselves
    // (see AddItem, which takes an `itemData` for exactly this purpose).
    //
    // NOTE: LVM_SORTITEMSEX reorders the NATIVE rows only. The `items`
    // model is left alone, so after a sort the model and the view are in
    // DIFFERENT ORDERS — a later SetCell / RemoveRow would then act on
    // the wrong row. Use SortRows() when the model has to stay in sync.
    typedef int (*SortFn)(LPARAM, LPARAM, LPARAM);
    void SortItems(SortFn cmp, LPARAM ctx = 0) {
        if (hwnd) ::SendMessageW(hwnd, LVM_SORTITEMSEX, ctx, (LPARAM)cmp);
    }
    // Sort the MODEL and the native rows together, by one column.
    //
    // The comparator receives the two ROWS (as ListViewRow), so it can
    // look at any column — not just the one being sorted. `ascending`
    // picks the direction; the sort is stable, so rows that compare equal
    // keep their relative order.
    //
    // The native control is rebuilt from the sorted model afterwards,
    // because the native rows are in the OLD order at that point (the
    // model is the source of truth).
    //
    // The selection follows the row it was on: its index is recomputed
    // from the sorted order, so the same ROW stays selected instead of
    // the same INDEX.
    void SortRows(int column, bool ascending = true,
                  std::function<int(const ListViewRow&, const ListViewRow&)> cmp = {}) {
        if (column < 0) return;
        // The comparator. Without one, the column is compared as text.
        auto less = [&](const ListViewRow& a, const ListViewRow& b) {
            if (cmp) return cmp(a, b) < 0;
            if (column >= (int)a.cells.size() || column >= (int)b.cells.size())
                return false;
            return a.cells[column] < b.cells[column];
        };
        // Sort an INDEX VECTOR rather than the rows themselves, so each
        // row's original index travels with it. That is what makes it
        // possible to find the selected row again afterwards.
        //
        // Sorting the rows directly loses the identity in two ways:
        //
        //   * `std::stable_sort` MOVES the row objects, so the address of
        //     a row is not stable across the sort — `&items[oldSel]` is
        //     the address of a SLOT, and after the sort that slot holds a
        //     different row.
        //   * Matching the selected row by its CELL CONTENTS found the
        //     FIRST row with equal cells, so with duplicate rows the
        //     selection jumped onto a row the user never picked.
        std::vector<size_t> order(items.size());
        for (size_t i = 0; i < items.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(),
            [&](size_t ai, size_t bi) {
                if (ascending) return less(items[ai], items[bi]);
                return less(items[bi], items[ai]);
            });
        // Remember where the selected row went before the model is
        // permuted.
        const int oldSel = GetSelectedIndex();
        int newSel = -1;
        if (oldSel >= 0 && oldSel < (int)items.size()) {
            for (size_t k = 0; k < order.size(); ++k) {
                if (order[k] == (size_t)oldSel) { newSel = (int)k; break; }
            }
        }
        // Permute the model.
        {
            std::vector<ListViewRow> sorted;
            sorted.reserve(items.size());
            for (size_t idx : order) sorted.push_back(items[idx]);
            items.swap(sorted);
        }
        // Rebuild the native rows from the sorted model.
        if (hwnd) {
            // The rebuild deletes every row and re-inserts them, and both
            // operations send LVN_ITEMCHANGED. The selection is restored
            // explicitly below, so those echoes are not user actions and
            // must not fire onItemSelect — nor may they overwrite the
            // model index the SDK is about to compute.
            const bool wasSuppressed = suppressSelectionNotify;
            suppressSelectionNotify = true;

            ListView_DeleteAllItems(hwnd);
            for (int i = 0; i < (int)items.size(); ++i)
                pushRowToHwnd(i, items[i]);

            // Re-select the row that was selected before, wherever it moved
            // to. The LVIS_SELECTED bit alone is set here — LVIS_FOCUSED is
            // the control's business, and setting it here would fight the
            // control's own focus tracking.
            if (newSel >= 0 && newSel < (int)items.size()) {
                ListView_SetItemState(hwnd, newSel, LVIS_SELECTED, LVIS_SELECTED);
            }
            suppressSelectionNotify = wasSuppressed;
        }
        // The model's index is updated last, so it always reflects the
        // final, sorted order.
        selectedIndex = newSel;
    }
    // Hot tracking / activation
    void SetOneClickActivate(bool on) { if (hwnd) ListView_SetExtendedListViewStyleEx(hwnd, LVS_EX_ONECLICKACTIVATE, on ? LVS_EX_ONECLICKACTIVATE : 0); }
    void SetTwoClickActivate(bool on) { if (hwnd) ListView_SetExtendedListViewStyleEx(hwnd, LVS_EX_TWOCLICKACTIVATE, on ? LVS_EX_TWOCLICKACTIVATE : 0); }
    void SetTrackSelect(bool on) { if (hwnd) ListView_SetExtendedListViewStyleEx(hwnd, LVS_EX_TRACKSELECT, on ? LVS_EX_TRACKSELECT : 0); }
    // Header drag-reorder
    void SetHeaderDragDrop(bool on) { if (hwnd) ListView_SetExtendedListViewStyleEx(hwnd, LVS_EX_HEADERDRAGDROP, on ? LVS_EX_HEADERDRAGDROP : 0); }
    // Label tooltip
    void SetLabelTip(bool on) { if (hwnd) ListView_SetExtendedListViewStyleEx(hwnd, LVS_EX_LABELTIP, on ? LVS_EX_LABELTIP : 0); }
    // Sub-item images (needs SetImageList first)
    void SetSubItemImages(bool on) { if (hwnd) ListView_SetExtendedListViewStyleEx(hwnd, LVS_EX_SUBITEMIMAGES, on ? LVS_EX_SUBITEMIMAGES : 0); }
    // Header control access
    HWND GetHeader() const { return hwnd ? (HWND)::SendMessageW(hwnd, LVM_GETHEADER, 0, 0) : nullptr; }
    int GetColumnCount() const { return hwnd ? (int)::SendMessageW(GetHeader(), HDM_GETITEMCOUNT, 0, 0) : 0; }
    // In-place label edit
    void StartLabelEdit(int i) { if (hwnd) ListView_EditLabel(hwnd, i); }
    Signal<SelectEvent> onLabelEdit;   // LVN_ENDLABELEDIT
    Signal<SelectEvent> onDoubleClick; // NM_DBLCLK
    // Supplies the tooltip text for a row (LVN_GETINFOTIP).
    //
    // This is a provider rather than a Signal because the control asks
    // the application FOR a string: the answer has to travel back to the
    // control, and a Signal's `const T&` payload cannot carry a return
    // value. Returning an empty string leaves the control's own text in
    // place.
    //
    // The callback receives the row index and the sub-item index (-1
    // when the tooltip is for the whole row rather than one cell).
    std::function<std::wstring(int row, int subIndex)> infoTip;
};
using ListView = ListView_;

struct TreeNode {
    std::wstring text;
    std::vector<TreeNode> children;
    bool checked = false;        // for TVS_CHECKBOXES
    int  state = -1;             // state-IMAGE index; -1 = derive from `checked`
    bool expanded = false;       // expand this node when it is created
    // The bold / disabled state of the node.
    //
    // These live in the MODEL so they survive a rebuild. A tree is
    // rebuilt whenever a node is added or removed, and a rebuild
    // re-creates every item from the model — so a state that was only
    // ever applied to the native control (through SetItemBold /
    // SetItemEnabled) would be silently lost the next time a node is
    // added.
    bool bold = false;           // TVIS_BOLD
    bool enabled = true;         // false = TVIS_CUT (greyed out)

    // Constructor so callers can write `TreeNode{ L"label", isChecked }`
    // without having to spell out an empty `children` vector (and without
    // tripping -Wmissing-field-initializers on the `state` field).
    TreeNode() = default;
    TreeNode(std::wstring t, bool isChecked = false, int explicitState = -1,
             bool startExpanded = false)
        : text(std::move(t)), checked(isChecked), state(explicitState),
          expanded(startExpanded) {}

    // Constructor that takes the children, so a whole subtree can be
    // written as one nested literal:
    //
    //   TreeNode{ L"Documents", false, -1, {
    //       TreeNode{ L"report.docx" },
    //   }}
    //
    // `children` is a vector, so the initialiser list is copied into it.
    TreeNode(std::wstring t, bool isChecked, int explicitState,
             std::vector<TreeNode> kids, bool startExpanded = false)
        : text(std::move(t)), children(std::move(kids)),
          checked(isChecked), state(explicitState), expanded(startExpanded) {}
};

// Two nodes are the same when they would render the same way.
//
// The comparison is what lets the sync pass tell "the model changed"
// from "the model is the same as last time" — the same role the
// `itemsPushed_` snapshot plays for the other list-like controls.
//
// `children` is compared recursively, so a change deep in a subtree
// still counts as a change to the root that owns it.
inline bool operator==(const TreeNode& a, const TreeNode& b) {
    return a.text == b.text &&
           a.checked == b.checked &&
           a.state == b.state &&
           a.expanded == b.expanded &&
           a.bold == b.bold &&
           a.enabled == b.enabled &&
           a.children == b.children;
}
inline bool operator!=(const TreeNode& a, const TreeNode& b) {
    return !(a == b);
}

// Finds the model node at DFS index `index`, or nullptr.
//
// Declared here (rather than next to its definition further down) because
// TreeView_'s inline member functions need to call it, and an inline
// member function body is compiled at the point of the class definition.
namespace detail {
    inline TreeNode* TreeNodeAt(std::vector<TreeNode>& roots, int index);
}

struct TreeView_ : Widget {
    struct Options {
        using WidgetType = TreeView_;
        WidgetOptions common{};
        std::vector<TreeNode> roots = {};
        bool checkboxes = false;
        // TVS_EDITLABELS — let the user rename a node in place. The
        // finished name is written back into the model and reported
        // through `onLabelEditEnd`.
        bool editable = false;
    };

    TreeView_() = default;
    explicit TreeView_(const Options& o) {
        applyCommon(o.common);
        roots = o.roots;
        checkboxes = o.checkboxes;
        editable = o.editable;
    }

    std::vector<TreeNode> roots;
    bool checkboxes = false;     // adds TVS_CHECKBOXES
    bool editable = false;       // adds TVS_EDITLABELS — rename nodes in place
    Signal<SelectEvent> onSelect;
    // (TreeView model/view sync): a deferred-init lookup table
    // that lets RemoveNode(HTREEITEM) walk the model and delete the
    // corresponding TreeNode automatically. Without this, callers had
    // to manually keep `roots` in sync with the hwnd tree — and if they
    // forgot, RemoveNode left a phantom model node forever (later model
    // edits targeting that node did nothing visible).
    //
    // Storage: vector<HTREEITEM> in BFS/DFS traversal order. To go from
    // a given HTREEITEM to its slot in this vector we keep a parallel
    // hashmap (hwnd index). We populate the table during OnCreate and
    // AddNode; we remove an entry in RemoveNode and on each subsequent
    // re-walk after removal.
    std::vector<HTREEITEM>              nodeHandles;  // parallel to roots DFS walk
    std::unordered_map<HTREEITEM, size_t> handleIndex; // 1:1 with nodeHandles
    // A snapshot of `roots` as they were when the native tree was last
    // pushed — the same idea as `itemsPushed_` on ComboBox_ / ListBox_ /
    // ListView_.
    //
    // `roots` is a PUBLIC vector, so a caller can replace it wholesale
    // (that is the only way to rebuild a tree from a new set of nodes),
    // and the sync pass has to notice. Without this snapshot the tree
    // was write-only in that direction: the model said one node, the
    // screen showed another, and nothing reconciled them.
    std::vector<TreeNode> rootsPushed_;
    // Set while the SDK itself changes the native selection (Select(),
    // RemoveNode()), so the resulting TVN_SELCHANGED does not get
    // reported as a user action. Same mechanism as ListView_.
    bool suppressSelectNotify = false;
    const wchar_t* kind() const override { return L"TreeView"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // Adds the node to the hwnd tree and to the model in one step.
    // AddNode pushes into the appropriate roots[i].children list AND
    // inserts into the HWND, returning the new HTREEITEM handle.
    HTREEITEM AddNode(const TreeNode& n, HTREEITEM parent = TVI_ROOT, int* parentRootIdx = nullptr);
    void      RemoveNode(HTREEITEM h);

    // Renames the node at DFS index `index` — the same index space the
    // `onSelect` / `onLabelEditEnd` events report.
    //
    // Both sides are updated: the model node's text and the native item's
    // label. Callers that only rename the model would see the change
    // reverted the next time the tree is rebuilt from the model.
    void SetNodeText(int index, const std::wstring& text);

    // The text of the node at DFS index `index`, or an empty string when
    // the index is out of range.
    std::wstring GetNodeText(int index) const;

    // Expand/collapse
    void Expand(HTREEITEM h) { if (hwnd) ::SendMessageW(hwnd, TVM_EXPAND, TVE_EXPAND, (LPARAM)h); }
    void Collapse(HTREEITEM h) { if (hwnd) ::SendMessageW(hwnd, TVM_EXPAND, TVE_COLLAPSE, (LPARAM)h); }
    void Toggle(HTREEITEM h) { if (hwnd) ::SendMessageW(hwnd, TVM_EXPAND, TVE_TOGGLE, (LPARAM)h); }
    bool IsExpanded(HTREEITEM h) const { return hwnd && (::SendMessageW(hwnd, TVM_GETITEMSTATE, (WPARAM)h, TVIS_EXPANDED) & TVIS_EXPANDED) != 0; }
    // Collapse every node in the tree, at every depth.
    //
    // There is no Win32 message for "collapse everything" — TVM_EXPAND
    // works on one node at a time — so this walks the tree itself.
    //
    // The walk is DEPTH-FIRST. A node's children are collected BEFORE the
    // node is collapsed, so the walk never depends on a collapsed node
    // still reporting its children (which Win32 does, but which is not
    // worth relying on).
    //
    // Collapsing a node that is already collapsed is a no-op in Win32, so
    // the walk does not need to check IsExpanded first.
    void CollapseAll() { walkAllNodes(/*expand=*/false); }

    // Expand every node in the tree, at every depth.
    //
    // The mirror image of CollapseAll: the children are collected first and
    // the node is expanded afterwards, so the whole tree ends up visible.
    void ExpandAll() { walkAllNodes(/*expand=*/true); }

    // The single depth-first walk behind CollapseAll and ExpandAll.
    //
    // The two used to be two near-identical copies of the same stack
    // traversal, differing only in the leaf action (collapse vs. expand).
    // Keeping one traversal means the two cannot drift apart: the
    // ordering subtleties below (children collected BEFORE the node is
    // acted on) are then guaranteed for both.
    //
    // `expand` selects the leaf action. The ordering is the same either
    // way — children are collected first — because collapsing a node
    // hides them, and expanding one has to happen before its own
    // children are visited.
    void walkAllNodes(bool expand) {
        if (!hwnd) return;
        // An explicit stack instead of recursion: the tree can be deeper
        // than we want to recurse, and the sibling links make a stack walk
        // straightforward.
        std::vector<HTREEITEM> stack;
        for (HTREEITEM root = GetRoot(); root; root = GetNextSiblingNode(root))
            stack.push_back(root);
        while (!stack.empty()) {
            HTREEITEM h = stack.back();
            stack.pop_back();
            // Collect the children FIRST — acting on the parent hides
            // them, and the walk still needs to reach every one of them.
            std::vector<HTREEITEM> kids;
            for (HTREEITEM c = GetChild(h); c; c = GetNextSiblingNode(c))
                kids.push_back(c);
            if (expand) Expand(h);
            else        Collapse(h);
            for (HTREEITEM c : kids)
                stack.push_back(c);
        }
    }
    // Programmatic selection
    //
    // TVM_SELECTITEM makes the native control fire TVN_SELCHANGED, which
    // the notification handler turns into an `onSelect` emission. That
    // would report a programmatic change as a user action — a direct
    // violation of the SDK's selection contract (see DESIGN.md §3.6:
    // programmatic changes must NOT emit). The flag suppresses exactly
    // that echo.
    //
    // The flag is SAVED and RESTORED rather than cleared, the same way
    // ListView_ does it. Clearing it unconditionally breaks nesting: an
    // `onSelect` handler that calls Select() (to normalise the selection,
    // say) would leave the OUTER suppression off, and the echo from the
    // outer call would then be reported as a user action.
    void Select(HTREEITEM h) {
        if (!hwnd) return;
        const bool wasSuppressed = suppressSelectNotify;
        suppressSelectNotify = true;
        ::SendMessageW(hwnd, TVM_SELECTITEM, TVGN_CARET, (LPARAM)h);
        suppressSelectNotify = wasSuppressed;
    }
    HTREEITEM GetSelection() const { return hwnd ? (HTREEITEM)::SendMessageW(hwnd, TVM_GETNEXTITEM, TVGN_CARET, 0) : nullptr; }
    HTREEITEM GetRoot() const { return hwnd ? (HTREEITEM)::SendMessageW(hwnd, TVM_GETNEXTITEM, TVGN_ROOT, 0) : nullptr; }
    HTREEITEM GetChild(HTREEITEM h) const { return hwnd ? (HTREEITEM)::SendMessageW(hwnd, TVM_GETNEXTITEM, TVGN_CHILD, (LPARAM)h) : nullptr; }
    HTREEITEM GetNextSiblingNode(HTREEITEM h) const { return hwnd ? (HTREEITEM)::SendMessageW(hwnd, TVM_GETNEXTITEM, TVGN_NEXT, (LPARAM)h) : nullptr; }
    HTREEITEM GetPrevSiblingNode(HTREEITEM h) const { return hwnd ? (HTREEITEM)::SendMessageW(hwnd, TVM_GETNEXTITEM, TVGN_PREVIOUS, (LPARAM)h) : nullptr; }
    HTREEITEM GetParent(HTREEITEM h) const { return hwnd ? (HTREEITEM)::SendMessageW(hwnd, TVM_GETNEXTITEM, TVGN_PARENT, (LPARAM)h) : nullptr; }
    // Sort children
    void SortChildren(HTREEITEM h, bool recursive = false) { if (hwnd) ::SendMessageW(hwnd, TVM_SORTCHILDREN, recursive ? 1 : 0, (LPARAM)h); }
    // In-place label edit
    void StartLabelEdit(HTREEITEM h) { if (hwnd) ::SendMessageW(hwnd, TVM_EDITLABEL, 0, (LPARAM)h); }
    // Item state (bold, cut, drop highlight)
    void SetItemState(HTREEITEM h, UINT state, UINT stateMask) {
        if (!hwnd) return;
        TVITEMW it{}; it.hItem = h; it.mask = TVIF_STATE; it.state = state; it.stateMask = stateMask;
        ::SendMessageW(hwnd, TVM_SETITEM, 0, (LPARAM)&it);
    }
    UINT GetItemState(HTREEITEM h) const { return hwnd ? (UINT)::SendMessageW(hwnd, TVM_GETITEMSTATE, (WPARAM)h, 0xFFFF) : 0; }
    // Bold / enabled.
    //
    // These update BOTH the model and the native control. The model is
    // the copy that matters: a tree is rebuilt whenever a node is added
    // or removed, and a rebuild re-creates every item from the model, so
    // a state that only ever reached the native control would be lost
    // at the next AddNode.
    void SetItemBold(HTREEITEM h, bool bold) {
        TreeNode* node = ModelNodeFor(h);
        if (node) node->bold = bold;
        SetItemState(h, bold ? TVIS_BOLD : 0, TVIS_BOLD);
    }
    void SetItemEnabled(HTREEITEM h, bool on) {
        TreeNode* node = ModelNodeFor(h);
        if (node) node->enabled = on;
        SetItemState(h, on ? 0 : TVIS_CUT, TVIS_CUT);
    }
    // The model node behind a native handle, or nullptr when the handle
    // is not part of this tree.
    TreeNode* ModelNodeFor(HTREEITEM h) {
        if (!h) return nullptr;
        auto it = handleIndex.find(h);
        if (it == handleIndex.end()) return nullptr;
        return detail::TreeNodeAt(roots, (int)it->second);
    }
    // Image list
    void SetImageList(HIMAGELIST il) { if (hwnd) ::SendMessageW(hwnd, TVM_SETIMAGELIST, TVSIL_NORMAL, (LPARAM)il); }
    HIMAGELIST GetImageList() const { return hwnd ? (HIMAGELIST)::SendMessageW(hwnd, TVM_GETIMAGELIST, TVSIL_NORMAL, 0) : nullptr; }
    // Ensure visible
    void EnsureVisible(HTREEITEM h) { if (hwnd) ::SendMessageW(hwnd, TVM_ENSUREVISIBLE, (WPARAM)h, 0); }
    // Hit test
    HTREEITEM HitTest(int x, int y) const {
        if (!hwnd) return nullptr;
        TVHITTESTINFO ht{}; ht.pt.x = x; ht.pt.y = y;
        ::SendMessageW(hwnd, TVM_HITTEST, 0, (LPARAM)&ht); return ht.hItem;
    }
    // Visual styles options (extended styles, Vista+; guard for older SDKs)
#ifndef TVS_EX_SINGLEEXPAND
#define TVS_EX_SINGLEEXPAND 0x400
#endif
#ifndef TVS_EX_FULLROWSELECT
#define TVS_EX_FULLROWSELECT 0x100000
#endif
#ifndef TVS_EX_INFOTIP
#define TVS_EX_INFOTIP 0x2000
#endif
    void SetSingleExpand(bool on) { if (hwnd) ::SendMessageW(hwnd, TVM_SETEXTENDEDSTYLE, TVS_EX_SINGLEEXPAND, on ? TVS_EX_SINGLEEXPAND : 0); }
    void SetFullRowSelect(bool on) { if (hwnd) ::SendMessageW(hwnd, TVM_SETEXTENDEDSTYLE, TVS_EX_FULLROWSELECT, on ? TVS_EX_FULLROWSELECT : 0); }
    void SetInfoTip(bool on) { if (hwnd) ::SendMessageW(hwnd, TVM_SETEXTENDEDSTYLE, TVS_EX_INFOTIP, on ? TVS_EX_INFOTIP : 0); }
    // Item height
    //
    // TVM_SETITEMHEIGHT takes PHYSICAL pixels, so the value is converted
    // on the way in and back on the way out.
    void SetItemHeight(int h) { if (hwnd) ::SendMessageW(hwnd, TVM_SETITEMHEIGHT, detail::DipToPx(h), 0); }
    int  GetItemHeight() const {
        if (!hwnd) return 16;
        return (int)std::lround(detail::PxToDip((double)::SendMessageW(hwnd, TVM_GETITEMHEIGHT, 0, 0)));
    }
    // Notifications
    Signal<SelectEvent> onLabelEditEnd; // TVN_ENDLABELEDIT
    Signal<SelectEvent> onDragBegin;   // TVN_BEGINDRAG
};
using TreeView = TreeView_;

struct TabPage { std::wstring title; std::unique_ptr<Widget> body; };
struct TabControl_ : Widget {
    struct Options {
        using WidgetType = TabControl_;
        WidgetOptions common{};
        int selectedIndex = 0;
        bool vertical = false;
        bool buttons = false;
        bool flatButtons = false;
        bool hotTrack = false;
        bool ownerDrawFixed = false;
    };

    TabControl_() = default;
    explicit TabControl_(const Options& o) {
        applyCommon(o.common);
        selectedIndex = o.selectedIndex;
        vertical = o.vertical;
        buttons = o.buttons;
        flatButtons = o.flatButtons;
        hotTrack = o.hotTrack;
        ownerDrawFixed = o.ownerDrawFixed;
    }

    std::vector<TabPage> tabs;
    int selectedIndex = 0;
    // A snapshot of the tab TITLES as they were when the native strip was
    // last pushed — the same idea as `itemsPushed_` on the other
    // list-like controls.
    //
    // `tabs` is a PUBLIC vector, so it can be replaced wholesale, and the
    // sync pass has to notice. Without this snapshot the tab strip was
    // write-only in that direction: the model said three tabs, the
    // native strip still showed the one from OnCreate.
    //
    // Only the TITLES are snapshotted, not the bodies. A body is a widget
    // tree, and a tree has no cheap equality test — comparing the
    // pointers would report a change every time a body was replaced,
    // which is handled by SetTabBody() rather than by this pass.
    std::vector<std::wstring> tabsPushed_;
    // The native windows each tab's body owned at the last push.
    //
    // A tab body is a widget tree whose windows live UNDER the tab
    // control's own hwnd. The Application owns those windows and destroys
    // them at teardown, so a body that is DISCARDED leaves its windows
    // behind: they stay in the window tree and stay VISIBLE, floating over
    // whatever replaced them.
    //
    // Replacing `tabs` wholesale is exactly that case — the old TabPage
    // objects (and their bodies) are destroyed by the vector assignment,
    // but their windows survived. Measured: after replacing one tab with
    // three, the tab control had FOUR visible child windows instead of
    // three, and the old page's label was still on screen.
    //
    // So the windows are recorded when the body is created and destroyed
    // when the body goes away. One record per tab, so a single tab's body
    // can be replaced without disturbing the others.
    std::vector<detail::BodyWindowRecord> bodyWindows_;
    // Tab visual styles. Set these at construction; they become
    // part of the hwnd style and cannot be toggled afterwards.
    bool vertical = false;       // TCS_VERTICAL
    bool buttons = false;        // TCS_BUTTONS
    bool flatButtons = false;    // TCS_FLATBUTTONS (Windows Vista+)
    bool hotTrack = false;       // TCS_HOTTRACK
    bool ownerDrawFixed = false; // TCS_OWNERDRAWFIXED
    Signal<SelectEvent> onSelect;
    const wchar_t* kind() const override { return L"TabControl"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
      void  OnAfterSync() override;       // enforce body visibility last
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

      int InsertTab(int i, const std::wstring& title);
    void RemoveTab(int i);
    void SetTabTitle(int i, const std::wstring& title);
    // Attach a body to a tab that was inserted AT RUNTIME.
    //
    // A tab's body is a widget tree, and a widget tree only gets native
    // windows when it is created. OnCreate creates the bodies that existed
    // at that time — a tab added afterwards has a body that was never
    // created, so its widgets have no HWND at all and never appear.
    //
    // This is the supported way to finish a runtime tab: it creates the
    // body's native windows, lays the body out inside the tab control and
    // makes it visible if the tab is the selected one.
    //
    // Assigning `tabs[i].body` directly still works for the "the tab body
    // is set before the window is shown" case (that is what OnCreate
    // handles), but for a tab added while the window is already up the body
    // has to be handed to this method — otherwise the page stays blank.
    void SetTabBody(int i, std::unique_ptr<Widget> body);
    int  GetTabCount() const { return (int)tabs.size(); }
    // Programmatic selection.
    //
    // Setting the selection changes which BODY is on screen, so this
    // cannot be just a field assignment plus TCM_SETCURSEL: the
    // previously selected page's body has to be hidden and the newly
    // selected page's body has to be shown. `ApplySelection()` does
    // both, and it is the single place that keeps the native strip,
    // the model index and the visible body in agreement.
    void SetSelectedIndex(int i) {
        if (i >= 0 && i < (int)tabs.size()) {
            selectedIndex = i;
            ApplySelection();
        }
    }
    // Push the model's selection into the native control and re-apply
    // the body visibility.
    //
    // TCM_SETCURSEL does NOT send TCN_SELCHANGE, so calling this never
    // re-enters the notification handler and never fires onSelect.
    void ApplySelection();
    // Show the body of the selected tab, hide the bodies of all the
    // others. This is the same pass OnAfterSync runs, factored out so
    // that a runtime selection change can trigger it on its own.
    void ApplyBodyVisibility();
    // The MODEL's selection index.
    //
    // `selectedIndex` is the field the SDK keeps in step with the native
    // strip, so the two agree whenever the control exists. This accessor
    // exists because `selectedIndex` is a PUBLIC field that a caller can
    // assign directly — and a direct assignment neither reaches the
    // native control nor re-applies the body visibility. Reading the
    // field is therefore only safe through this accessor.
    int GetModelSelectedIndex() const { return selectedIndex; }
    // The currently selected tab, or the model's value when there is no
    // native control yet.
    //
    // Mirrors ComboBox / ListBox / ListView: the native control's answer
    // wins, because that is what the user actually sees.
    int GetSelectedIndex() const {
        return hwnd ? (int)::SendMessageW(hwnd, TCM_GETCURSEL, 0, 0) : selectedIndex;
    }
    // Image list (icons in tabs)
    void SetImageList(HIMAGELIST il) { if (hwnd) ::SendMessageW(hwnd, TCM_SETIMAGELIST, 0, (LPARAM)il); }
    // Item size / row count
    //
    // TCM_SETITEMSIZE takes PHYSICAL pixels. Every other size setter in
    // the SDK speaks user-DIPs, so the values are converted on the way in
    // rather than making this one method a raw-pixel trap.
    void SetItemSize(int w, int h) {
        if (hwnd) {
            auto sz = MAKELPARAM(detail::DipToPx(w), detail::DipToPx(h));
            ::SendMessageW(hwnd, TCM_SETITEMSIZE, 0, sz);
        }
    }
};
using TabControl = TabControl_;

// ===== Sliders & progress =====

namespace detail {
    // The range model shared by the three range-based controls: Slider,
    // Progress and Scrollbar.
    //
    // All three used to open-code the same sequence —
    //
    //     if (mn >= mx) mx = mn + 1;
    //     minValue = mn; maxValue = mx;
    //     if (value < mn) value = mn;
    //     if (value > mx) value = mx;
    //
    // — and the copies had already drifted apart: Scrollbar's upper
    // clamp ignored the visible page size, so its model value could sit
    // on a position the native scrollbar can never reach.
    //
    // `page` is the visible-page size, 0 for controls that have no such
    // notion (Slider, Progress). It matters because the reachable range
    // of a scrollbar stops short of `maxValue` by the size of that page
    // (Win32: nMin .. nMax - nPage) — the last "full page" of content
    // is already on screen when the thumb sits at the bottom.
    //
    // The widget's own `minValue` / `maxValue` / `value` fields stay
    // where they are (they are public API); these helpers just take
    // them by reference.

    // The largest position the control can actually be at.
    inline int ReachableMax(int minValue, int maxValue, int page) {
        int top = maxValue - (page > 0 ? page : 0);
        return top < minValue ? minValue : top;
    }

    // Clamp a candidate value into the reachable range.
    inline int ClampToRange(int v, int minValue, int maxValue, int page = 0) {
        return std::clamp(v, minValue, ReachableMax(minValue, maxValue, page));
    }

    // Apply a new range, keeping `value` inside the reachable range.
    inline void ApplyRange(int& minValue, int& maxValue, int& value,
                           int mn, int mx, int page = 0) {
        if (mn >= mx) mx = mn + 1;
        minValue = mn;
        maxValue = mx;
        value = ClampToRange(value, minValue, maxValue, page);
    }

    // ─────────────── pushing a range to a native control ───────────────
    //
    // The two range controls use DIFFERENT Win32 messages, and both of
    // them have a trap that a plain "send the range" helper hides:
    //
    //   Slider   TBM_SETRANGE takes the pair packed into 16 bits
    //            (MAKELONG(min, max)), so a range beyond 65535 wraps
    //            around into a NEGATIVE maximum. Measured with
    //            max=100000: the control reported max = -31072.
    //            TBM_SETRANGEMIN / TBM_SETRANGEMAX take the value in
    //            lParam, are 32-bit, and are order-independent — so
    //            they are what a range with real 32-bit limits needs.
    //
    //   Progress PBM_SETRANGE is likewise the 16-bit form; its
    //            32-bit sibling is PBM_SETRANGE32, which takes the LOW
    //            limit in wParam and the HIGH limit in lParam.
    //
    // Both helpers therefore take plain ints and are safe for any range
    // the model can hold. They deliberately do NOT touch the position:
    // the caller owns that, because for a scrollbar-like control the
    // position has to be clamped against the new range first.

    // Push a 32-bit range to a trackbar.
    //
    // TBM_SETRANGEMIN / TBM_SETRANGEMAX read the new limit from lParam
    // (wParam is ignored) and are independent of each other's order, so
    // sending them one after the other cannot leave the control in a
    // rejected state the way a single "set both at once" message can.
    inline void PushTrackbarRange(HWND h, int minValue, int maxValue) {
        if (!h) return;
        ::SendMessageW(h, TBM_SETRANGEMIN, 0, (LPARAM)minValue);
        ::SendMessageW(h, TBM_SETRANGEMAX, 0, (LPARAM)maxValue);
    }

    // Push a 32-bit range to a progress bar.
    //
    // PBM_SETRANGE32 takes the low limit in wParam and the high limit in
    // lParam. An inverted range is accepted verbatim (the control then
    // reports max < min), so the caller has to pass an ordered pair —
    // the model guarantees minValue < maxValue.
    inline void PushProgressRange(HWND h, int minValue, int maxValue) {
        if (!h) return;
        ::SendMessageW(h, PBM_SETRANGE32, (WPARAM)minValue, (LPARAM)maxValue);
    }
}

struct Slider : Widget {
    struct Options {
        using WidgetType = Slider;
        WidgetOptions common{};
        int minValue = 0;
        int maxValue = 100;
        int value = 0;
        bool vertical = false;
        bool ticks = true;
        bool ticksTop = false;
        bool ticksBottom = false;
        int tickFreq = 1;
        bool noThumb = false;
        bool selectionRange = false;
    };

    Slider() = default;
    explicit Slider(const Options& o) {
        applyCommon(o.common);
        minValue = o.minValue;
        maxValue = o.maxValue;
        value = o.value;
        vertical = o.vertical;
        ticks = o.ticks;
        ticksTop = o.ticksTop;
        ticksBottom = o.ticksBottom;
        tickFreq = o.tickFreq;
        noThumb = o.noThumb;
        selectionRange = o.selectionRange;
    }

    int  minValue = 0, maxValue = 100;
    int  value = 0;
    bool vertical = false;
    bool ticks = true;            // TBS_AUTOTICKS — automatic evenly-spaced ticks
    bool ticksTop = false;        // TBS_TOP — manually placed ticks at top
    bool ticksBottom = false;     // TBS_BOTTOM — manually placed ticks at bottom
    int  tickFreq = 1;            // TBM_SETTICFREQ
    // The tick frequency last pushed to the native trackbar. There is no
    // TBM_GETTICFREQ, so the applied value is cached here to keep a sync
    // pass idempotent (re-issuing TBM_SETTICFREQ on every layout repaints
    // the track for no reason).
    int  appliedTickFreq_ = -1;
    // Trackbar behavior styles
    bool noThumb = false;         // TBS_NOTHUMB — render as bare track, no draggable thumb
    bool selectionRange = false;  // TBS_ENABLESELRANGE — show a selection bar, see SetSel()
    Signal<ChangeEvent> onChange;
    Observable<int>* bindValue = nullptr;
    const wchar_t* kind() const override { return L"Slider"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    void SetValue(int v) {
        // Clamp to the range BEFORE storing it.
        //
        // TBM_SETPOS clamps the thumb itself, so without this the model
        // would keep the out-of-range value while the control shows the
        // clamped one — and the two would disagree about what the slider
        // is set to.
        v = detail::ClampToRange(v, minValue, maxValue);
        value = v;
        if (hwnd) ::SendMessageW(hwnd, TBM_SETPOS, TRUE, v);
    }
    void SetRange(int mn, int mx) {
        detail::ApplyRange(minValue, maxValue, value, mn, mx);
        if (hwnd) {
            detail::PushTrackbarRange(hwnd, minValue, maxValue);
            ::SendMessageW(hwnd, TBM_SETPOS, TRUE, value);
        }
    }
    Slider& bind(Observable<int>* obs) {
        bindValue = obs;
        return static_cast<Slider&>(Widget::bind<int>(obs,
            [this](const int& v) { SetValue(v); }));
    }
    // Thumb length and step sizes
    //
    // TBM_SETTHUMBLENGTH takes PHYSICAL pixels, so the length is
    // converted on the way in and back on the way out. TBM_SETPAGESIZE
    // and TBM_SETLINESIZE take scroll UNITS (not pixels), so those two
    // are passed through unchanged.
    void SetThumbLength(int len) { if (hwnd) ::SendMessageW(hwnd, TBM_SETTHUMBLENGTH, detail::DipToPx(len), 0); }
    int  GetThumbLength() const {
        if (!hwnd) return 0;
        return (int)std::lround(detail::PxToDip((double)::SendMessageW(hwnd, TBM_GETTHUMBLENGTH, 0, 0)));
    }
    void SetPageSize(int p) { if (hwnd) ::SendMessageW(hwnd, TBM_SETPAGESIZE, 0, p); }
    int  GetPageSize() const { return hwnd ? (int)::SendMessageW(hwnd, TBM_GETPAGESIZE, 0, 0) : 0; }
    void SetLineSize(int l) { if (hwnd) ::SendMessageW(hwnd, TBM_SETLINESIZE, 0, l); }
    int  GetLineSize() const { return hwnd ? (int)::SendMessageW(hwnd, TBM_GETLINESIZE, 0, 0) : 0; }
    // Discrete tick placement
    bool AddTickAt(int pos) { return hwnd && ::SendMessageW(hwnd, TBM_SETTIC, 0, pos) != 0; }
    void ClearTicks() { if (hwnd) ::SendMessageW(hwnd, TBM_CLEARTICS, TRUE, 0); }
    int  GetNumTicks() const { return hwnd ? (int)::SendMessageW(hwnd, TBM_GETNUMTICS, 0, 0) : 0; }
    int  GetTickPos(int i) const { return hwnd ? (int)::SendMessageW(hwnd, TBM_GETTICPOS, i, 0) : 0; }
    int  GetTickValue(int i) const { return hwnd ? (int)::SendMessageW(hwnd, TBM_GETTIC, i, 0) : 0; }
    // Tooltip side
    enum class TipSide { Top = 0, Bottom = 2, Left = 3, Right = 1 };
    void SetTipSide(TipSide s) { if (hwnd) ::SendMessageW(hwnd, TBM_SETTIPSIDE, (WPARAM)(int)s, 0); }
    // Attached buddy window for current value display
    void SetBuddy(HWND buddy, bool leftOrTop = true) { if (hwnd) ::SendMessageW(hwnd, TBM_SETBUDDY, (WPARAM)buddy, leftOrTop); }
    // Selection bar (only meaningful when selectionRange==true).
    // Use to highlight a range without changing `value` — useful for
    // audio EQ band displays, time-range selectors, etc.
    void SetSelStart(int s) { if (hwnd) ::SendMessageW(hwnd, TBM_SETSELSTART, 0, s); }
      void SetSelEnd(int e)   { if (hwnd) ::SendMessageW(hwnd, TBM_SETSELEND, (LPARAM)e, 0); } // explicit
    void SetSel(int s, int e) { if (hwnd) ::SendMessageW(hwnd, TBM_SETSEL, TRUE, MAKELPARAM(s, e)); }
    void ClearSel() { if (hwnd) ::SendMessageW(hwnd, TBM_CLEARSEL, TRUE, 0); }
};

struct Progress : Widget {
    struct Options {
        using WidgetType = Progress;
        WidgetOptions common{};
        int minValue = 0;
        int maxValue = 100;
        int value = 0;
        bool vertical = false;
        bool marquee = false;
        int marqueeMs = 30;
    };

    Progress() = default;
    explicit Progress(const Options& o) {
        applyCommon(o.common);
        minValue = o.minValue;
        maxValue = o.maxValue;
        value = o.value;
        vertical = o.vertical;
        marquee = o.marquee;
        marqueeMs = o.marqueeMs;
    }

    int  minValue = 0, maxValue = 100;
    int  value = 0;
    bool vertical = false;
    bool marquee = false;
    int  marqueeMs = 30;
    // The marquee state last pushed to the native bar: whether
    // PBS_MARQUEE was installed and which interval is running.
    bool marqueeApplied_ = false;
    int  marqueeMsApplied_ = 0;
    const wchar_t* kind() const override { return L"Progress"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    void SetValue(int v) {
        // Clamp to the range BEFORE storing it — PBM_SETPOS clamps the
        // bar itself, so an unclamped model value would disagree with
        // what the control actually shows.
        v = detail::ClampToRange(v, minValue, maxValue);
        value = v;
        if (hwnd) ::SendMessageW(hwnd, PBM_SETPOS, v, 0);
    }
    // Programmatic range change for progress.
    void SetRange(int mn, int mx) {
        detail::ApplyRange(minValue, maxValue, value, mn, mx);
        if (hwnd) {
            // The CORRECTED range goes out, not the raw arguments.
            // ApplyRange turns mn >= mx into mx = mn + 1, so sending mn/mx
            // would hand the control an inverted range — and PBM_SETRANGE32
            // accepts one verbatim (it then reports max < min).
            detail::PushProgressRange(hwnd, minValue, maxValue);
            ::SendMessageW(hwnd, PBM_SETPOS, value, 0);
        }
    }
    Progress& bind(Observable<int>* obs) {
        return static_cast<Progress&>(Widget::bind<int>(obs,
            [this](const int& v) { SetValue(v); }));
    }
    // Step / delta / state (PBS_NORMAL, PBS_ERROR, PBS_PAUSED)
    void SetStep(int step) { if (hwnd) ::SendMessageW(hwnd, PBM_SETSTEP, (WPARAM)step, 0); }
    int  GetStep() const { return hwnd ? (int)::SendMessageW(hwnd, PBM_GETSTEP, 0, 0) : 0; }
    // Advance by one step.
    //
    // The step size is read from the CONTROL (PBM_GETSTEP), because that
    // is where the authoritative step lives. If the control has no step
    // set, PBM_GETSTEP returns 0 — and PBM_STEPIT with a step of 0 would
    // never advance the bar, while the model would have been incremented
    // by 0 too, so the two stayed in agreement but nothing happened.
    //
    // A step of 0 is replaced by 1 so that "step" always means "advance
    // by something", which is what a caller pressing the button expects.
    int  Step() {
        int st = GetStep();
        if (st <= 0) st = 1;
        value += st;
        if (value > maxValue) value = maxValue;
        if (value < minValue) value = minValue;
        if (hwnd) ::SendMessageW(hwnd, PBM_SETPOS, (WPARAM)value, 0);
        return value;
    }
    int  Delta(int d) {
        value += d;
        if (value < minValue) value = minValue;
        if (value > maxValue) value = maxValue;
        if (hwnd) ::SendMessageW(hwnd, PBM_SETPOS, (WPARAM)value, 0);
        return value;
    }
    enum class State { Normal = 0, Error = 1, Paused = 2 };
    void SetState(State s) { if (hwnd) ::SendMessageW(hwnd, PBM_SETSTATE, (WPARAM)(int)s, 0); }
    State GetState() const { return hwnd ? (State)(int)::SendMessageW(hwnd, PBM_GETSTATE, 0, 0) : State::Normal; }
    void StartMarquee(int intervalMs = 30) { if (hwnd) ::SendMessageW(hwnd, PBM_SETMARQUEE, TRUE, (LPARAM)intervalMs); }
    void StopMarquee() { if (hwnd) ::SendMessageW(hwnd, PBM_SETMARQUEE, FALSE, 0); }
};

struct Scrollbar_ : Widget {
    struct Options {
        using WidgetType = Scrollbar_;
        WidgetOptions common{};
        int minValue = 0;
        int maxValue = 100;
        int value = 0;
        int page = 1;
        bool vertical = false;
    };

    Scrollbar_() = default;
    explicit Scrollbar_(const Options& o) {
        applyCommon(o.common);
        minValue = o.minValue;
        maxValue = o.maxValue;
        value = o.value;
        page = o.page;
        vertical = o.vertical;
    }

    int  minValue = 0, maxValue = 100;
    int  value = 0;
    // The size of the "page" — the amount of content visible at
    // once. This is what tells Win32 how long the thumb should be, and
    // therefore how far it can travel.
    //
    // Before this field existed the widget only ever set nMin/nMax and left
    // nPage at 0. With nPage = 0 Win32 draws the thumb as long as the
    // ENTIRE track and gives it zero travel: the thumb sits still no matter
    // where you drag it, and it can never reach either end of the range.
    // A live probe of a `Scrollbar` widget showed exactly that:
    //
    //     nMin=0 nMax=100 nPage=0 nPos=0
    //
    // i.e. a scrollbar with a full-length, immovable thumb — the "the
    // scrollbar can scroll up and down forever / it doesn't move" report.
    //
    // The Win32 convention is: the thumb's length is proportional to
    // nPage / (nMax - nMin + nPage), and the reachable positions run from
    // nMin to nMax - nPage. Leaving `page` at 0 means "the whole range is
    // visible", which is only right for a scrollbar that is not meant to
    // scroll anything. A sensible default is 1, which makes the thumb
    // travel the full range while still being a sane "one unit visible"
    // scrollbar.
    int  page = 1;
    bool vertical = false;
    Signal<ScrollEvent> onScroll;
    // Bound Observable for two-way binding: the model is updated when the
    // user moves the thumb, and the widget follows the model.
    Observable<int>* bindValue = nullptr;
    const wchar_t* kind() const override { return L"Scrollbar"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    void SetValue(int v) {
        // Clamp to the range BEFORE storing it.
        //
        // SetScrollPos clamps the position to the scrollbar's own range
        // (nMin .. nMax - nPage), so an unclamped model value would
        // disagree with the thumb's real position.
        v = detail::ClampToRange(v, minValue, maxValue, page);
        value = v;
        if (hwnd) ::SetScrollPos(hwnd, SB_CTL, v, TRUE);
    }
    // Programmatic range change for scrollbar.
    //
    // The range, the page size and the position have to reach the
    // control TOGETHER, through SBM_SETSCROLLINFO. SetScrollRange cannot
    // express nPage, and with nPage left at 0 Win32 draws a thumb as
    // long as the whole track and gives it no travel at all — the
    // scrollbar then looks present but cannot be moved.
    //
    // (The same trap is why OnSync re-issues the whole triple whenever
    // any of the three changed.)
    //
    // The value is clamped to the REACHABLE range — nMin .. nMax - nPage
    // — and not to nMax, so the model never holds a position the thumb
    // cannot actually reach. SetValue and SetScrollInfo use the same
    // bound.
    void SetRange(int mn, int mx) {
        detail::ApplyRange(minValue, maxValue, value, mn, mx, page);
        if (!hwnd) return;
        SCROLLINFO si{}; si.cbSize = sizeof(si);
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = minValue; si.nMax = maxValue; si.nPage = page; si.nPos = value;
        ::SendMessageW(hwnd, SBM_SETSCROLLINFO, TRUE, (LPARAM)&si);
    }
    // Set the visible page size together with the range, in one
    // shot. The Win32 scrollbar control only accepts a range/page/position
    // triple through SBM_SETSCROLLINFO — SetScrollRange + SetScrollPos
    // silently leave nPage at 0, which is what froze the thumb.
    void SetScrollInfo(int mn, int mx, int pg, int pos) {
        if (mn >= mx) mx = mn + 1;
        if (pg < 1) pg = 1;
        if (pg > mx - mn) pg = mx - mn;
        minValue = mn; maxValue = mx; page = pg;
        value = detail::ClampToRange(pos, minValue, maxValue, page);
        if (!hwnd) return;
        SCROLLINFO si{}; si.cbSize = sizeof(si);
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = mn; si.nMax = mx; si.nPage = pg; si.nPos = value;
        ::SendMessageW(hwnd, SBM_SETSCROLLINFO, TRUE, (LPARAM)&si);
    }
    Scrollbar_& bind(Observable<int>* obs) {
        bindValue = obs;
        return static_cast<Scrollbar_&>(Widget::bind<int>(obs,
            [this](const int& v) { SetValue(v); }));
    }
};
using Scrollbar = Scrollbar_;

// ===== Misc =====

struct Hotkey : Widget {
    struct Options {
        using WidgetType = Hotkey;
        WidgetOptions common{};
        WORD modifiers = 0;
        WORD vkey = 0;
    };

    Hotkey() = default;
    explicit Hotkey(const Options& o) {
        applyCommon(o.common);
        modifiers = o.modifiers;
        vkey = o.vkey;
    }

    WORD modifiers = 0;
    WORD vkey = 0;
    Signal<ChangeEvent> onChange;
    const wchar_t* kind() const override { return L"Hotkey"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;
};

struct DateTimePicker : Widget {
    SYSTEMTIME value{};
    enum class Kind { Date, Time, DateTime };
    Kind kind_ = Kind::Date;
    struct Options {
        using WidgetType = DateTimePicker;
        WidgetOptions common{};
        SYSTEMTIME value = {};
        Kind kind_ = Kind::Date;
        bool longFormat = true;
        bool showUpDown = false;
        bool showNone = false;
        bool rightAlign = false;
        std::wstring customFormat = {};
    };

    DateTimePicker() = default;
    explicit DateTimePicker(const Options& o) {
        applyCommon(o.common);
        value = o.value;
        kind_ = o.kind_;
        longFormat = o.longFormat;
        showUpDown = o.showUpDown;
        showNone = o.showNone;
        rightAlign = o.rightAlign;
        customFormat = o.customFormat;
    }
    // DTS_SHORTDATEFORMAT / DTS_TIMEFORMAT / DTS_LONGDATEFORMAT
    bool longFormat = true;        // DTS_LONGDATEFORMAT (only when kind_ == Date)
    // Optional behaviors
    bool showUpDown = false;       // DTS_UPDOWN (spin buttons instead of calendar drop-down)
    bool showNone = false;         // DTS_SHOWNONE (allow "no date" / GDT_NONE state)
      bool rightAlign = false;      // DTS_RIGHTALIGN (right-align the calendar popup)
      std::wstring customFormat;     // DTM_SETFORMAT (e.g. L"yyyy-MM-dd")
    // The format string that is currently applied to the native control.
    //
    // DTM_SETFORMAT has no getter, so the applied value is cached here to
    // keep a sync pass idempotent — re-issuing it on every layout would
    // rebuild the field's text for no reason.
    std::wstring formatApplied_;
    Signal<ChangeEvent> onChange;
    const wchar_t* kind() const override { return L"DateTime"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;
    // Programmatic setter.
    //
    // A zeroed SYSTEMTIME (wYear == 0) means "no date" and is pushed as
    // GDT_NONE. That state only exists on a control built with
    // DTS_SHOWNONE (`showNone`); without it the control has no "empty"
    // representation and the GDT_NONE write is silently ignored, leaving
    // the old date on screen. IsNull() will then report false and the
    // model and the control still agree, so the failure is visible rather
    // than a stale control.
    void  SetValue(const SYSTEMTIME& v) {
        value = v;
        if (hwnd) DateTime_SetSystemtime(hwnd, value.wYear ? GDT_VALID : GDT_NONE, &value);
    }
    // Query with null-state awareness
    bool GetValue(SYSTEMTIME& out) const {
        if (!hwnd) return false;
        // DateTime_GetSystemtime is a 2-arg macro; use SendMessageW directly
        DWORD r = (DWORD)::SendMessageW(hwnd, DTM_GETSYSTEMTIME, 0, (LPARAM)&out);
        return r == GDT_VALID;
    }
    bool IsNull() const {
        SYSTEMTIME st{};
        if (!hwnd) return true;
        return ::SendMessageW(hwnd, DTM_GETSYSTEMTIME, 0, (LPARAM)&st) == GDT_NONE;
    }
    // Custom format string (DTM_SETFORMAT). If empty, default is used.
    void SetFormat(const std::wstring& fmt) {
        customFormat = fmt;
        if (hwnd) ::SendMessageW(hwnd, DTM_SETFORMAT, 0, (LPARAM)fmt.c_str());
    }
    // Min/max selectable date range
    void SetRange(const SYSTEMTIME* minD, const SYSTEMTIME* maxD) {
        if (!hwnd) return;
        SYSTEMTIME st[2] = {};
        DWORD flags = 0;
        if (minD) { st[0] = *minD; flags |= GDTR_MIN; }
        if (maxD) { st[1] = *maxD; flags |= GDTR_MAX; }
        ::SendMessageW(hwnd, DTM_SETRANGE, flags, (LPARAM)(flags ? st : nullptr));
    }
    void Clear() {
        // The model has to be cleared too, not just the control.
        //
        // OnSync mirrors `value` into the control, so sending only GDT_NONE
        // left the model holding the OLD date and the very next sync pass
        // wrote it straight back — a cleared picker re-populated itself.
        //
        // DTS_SHOWNONE is what makes an empty state representable at all.
        // Without it the control cannot hold GDT_NONE, so the request is
        // unsatisfiable: rather than leaving the model claiming "empty"
        // while the control shows a date (which would be permanent drift and
        // a write on every sync pass), the model is kept in step with what
        // the control actually holds.
        value = SYSTEMTIME{};
        if (!hwnd) return;
        if (!showNone) {
            // No empty state on this control — read the date back so the
            // model keeps agreeing with the screen.
            SYSTEMTIME cur{};
            if (::SendMessageW(hwnd, DTM_GETSYSTEMTIME, 0, (LPARAM)&cur) == GDT_VALID)
                value = cur;
            return;
        }
        DateTime_SetSystemtime(hwnd, GDT_NONE, nullptr);
    }
};
using DateTime = DateTimePicker;

// IpAddress_ is a composite widget — four Edits + three dot Labels
// inside a single HStack. The bookkeeping that lets OnSync / SetValue find
// those four Edits lives in detail::ipCompositeRow / ipCompositeFields (one
// map entry per IpAddress, keyed by `this`).
//
// The destructor (below) erases those entries — otherwise every
// IpAddress the application created and then dropped would leave two
// map entries holding raw Edit* pointers into the freed composite row,
// and the maps would eventually point at freed memory.
//
// The destructor is the only place a public surface of this widget needs
// to know about the global maps.
struct IpAddress_ : Widget {
    struct Options {
        using WidgetType = IpAddress_;
        WidgetOptions common{};
        uint8_t a = 0;
        uint8_t b = 0;
        uint8_t c = 0;
        uint8_t d = 0;
    };

    IpAddress_() = default;
    explicit IpAddress_(const Options& o) {
        applyCommon(o.common);
        a = o.a;
        b = o.b;
        c = o.c;
        d = o.d;
    }

    uint8_t a = 0, b = 0, c = 0, d = 0;
    Signal<ChangeEvent> onChange;
    const wchar_t* kind() const override { return L"IpAddress"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;
    void  SetValue(uint8_t a_, uint8_t b_, uint8_t c_, uint8_t d_);
    ~IpAddress_() override;
};
using IpAddress = IpAddress_;

struct MonthCalendar_ : Widget {
    struct Options {
        using WidgetType = MonthCalendar_;
        WidgetOptions common{};
        SYSTEMTIME value = {};
        SYSTEMTIME valueEnd = {};
        SYSTEMTIME rangeMin = {};
        SYSTEMTIME rangeMax = {};
        bool multiSelect = false;
    };

    MonthCalendar_() = default;
    explicit MonthCalendar_(const Options& o) {
        applyCommon(o.common);
        value = o.value;
        valueEnd = o.valueEnd;
        rangeMin = o.rangeMin;
        rangeMax = o.rangeMax;
        multiSelect = o.multiSelect;
    }

    SYSTEMTIME value{};
    // The end of a multi-day selection. Only meaningful when
    // `multiSelect` is on; in single-select mode it mirrors `value`.
    //
    // A multi-select calendar cannot be addressed with MCM_SETCURSEL at
    // all (measured: the message is silently ignored and MCM_GETCURSEL
    // always fails), so the selection has to be carried by the
    // MCM_SETSELRANGE / MCM_GETSELRANGE pair. `value` is the start of
    // that range and `valueEnd` its end.
    SYSTEMTIME valueEnd{};
    SYSTEMTIME rangeMin{};
    SYSTEMTIME rangeMax{};
    bool multiSelect = false;     // MCS_MULTISELECT
    Signal<SelectEvent> onSelect;
    const wchar_t* kind() const override { return L"MonthCalendar"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // Programmatic selection
    //
    // A single date is a one-day range, so the same code path serves
    // both modes: in single-select mode the range collapses to
    // MCM_SETCURSEL, in multi-select mode it becomes MCM_SETSELRANGE.
    void SetSelection(const SYSTEMTIME& date) {
        value = date;
        valueEnd = date;
        if (!hwnd) return;
        if (multiSelect) {
            SYSTEMTIME r[2] = { date, date };
            ::SendMessageW(hwnd, MCM_SETSELRANGE, 0, (LPARAM)r);
        } else {
            ::SendMessageW(hwnd, MCM_SETCURSEL, 0, (LPARAM)&date);
        }
    }
    // The currently selected date(s). In single-select mode `from` and
    // `to` are the same day; in multi-select mode they are the ends of
    // the selected range.
    //
    // The two modes need different messages: MCM_GETCURSEL fails on a
    // multi-select calendar, and MCM_GETSELRANGE fails on a single-select
    // one. Asking the wrong one returns zeroed data, which would silently
    // blank the model.
    void GetSelection(SYSTEMTIME& from, SYSTEMTIME& to) const {
        if (!hwnd) { from = value; to = multiSelect ? valueEnd : value; return; }
        if (multiSelect) {
            SYSTEMTIME st[2] = {};
            if (::SendMessageW(hwnd, MCM_GETSELRANGE, 0, (LPARAM)st)) {
                from = st[0];
                to = st[1];
            } else {
                from = value;
                to = valueEnd;
            }
        } else {
            SYSTEMTIME st{};
            if (::SendMessageW(hwnd, MCM_GETCURSEL, 0, (LPARAM)&st)) from = st;
            else from = value;
            to = from;
        }
    }
    // The date the user last clicked, in multi-select mode.
    //
    // A multi-select calendar has no single "current" selection — the
    // control answers MCM_GETCURSEL with a failure — so the anchor of
    // the range is the closest thing to a caret position.
    SYSTEMTIME GetSelectedDate() const {
        SYSTEMTIME from{}, to{};
        GetSelection(from, to);
        return from;
    }
    // First day of week (0=Monday locale, 1=Sunday, ...)
    void SetFirstDayOfWeek(int day) { if (hwnd) { ::SendMessageW(hwnd, MCM_SETFIRSTDAYOFWEEK, 0, (LPARAM)day); ::InvalidateRect(hwnd, nullptr, FALSE); } }
    int  GetFirstDayOfWeek() const { return hwnd ? (int)::SendMessageW(hwnd, MCM_GETFIRSTDAYOFWEEK, 0, 0) : 0; }
    // Today
    void GetToday(SYSTEMTIME& t) const { if (hwnd) ::SendMessageW(hwnd, MCM_GETTODAY, 0, (LPARAM)&t); }
    void SetToday(const SYSTEMTIME& t) { if (hwnd) { ::SendMessageW(hwnd, MCM_SETTODAY, 0, (LPARAM)&t); ::InvalidateRect(hwnd, nullptr, FALSE); } }
    // Get current scroll speed (months per page scroll)
    int  GetMonthDelta() const { return hwnd ? (int)::SendMessageW(hwnd, MCM_GETMONTHDELTA, 0, 0) : 0; }
    // Bold specific dates (event calendar style)
    void SetBoldDates(const std::vector<SYSTEMTIME>& dates) {
        if (!hwnd) return;
        MONTHDAYSTATE mds[12] = {};
        for (auto& d : dates) {
            if (d.wMonth >= 1 && d.wMonth <= 12 && d.wDay >= 1 && d.wDay <= 31)
                mds[d.wMonth - 1] |= (DWORD)1 << (d.wDay - 1);
        }
        ::SendMessageW(hwnd, MCM_SETDAYSTATE, 12, (LPARAM)mds);
    }
    // Range re-set.
    //
    // A zeroed bound means "this end is unbounded". Win32's month calendar
    // treats the range as one unit, so the flags have to say exactly which
    // ends are bounded: MCM_SETRANGE with only GDTR_MIN clears the
    // maximum, and flags == 0 clears the range entirely (measured).
    // Sending GDTR_MIN | GDTR_MAX with a zeroed SYSTEMTIME asks the
    // control to clamp to year 0, which it cannot express — measured:
    // SetRange(min, {}) left the OLD maximum in place instead of clearing
    // it.
    void SetRange(const SYSTEMTIME& minD, const SYSTEMTIME& maxD) {
        rangeMin = minD; rangeMax = maxD;
        ApplyRange();
    }
    // Push the model's range into the control.
    void ApplyRange() {
        if (!hwnd) return;
        DWORD flags = 0;
        SYSTEMTIME st[2] = {};
        if (rangeMin.wYear) { st[0] = rangeMin; flags |= GDTR_MIN; }
        if (rangeMax.wYear) { st[1] = rangeMax; flags |= GDTR_MAX; }
        ::SendMessageW(hwnd, MCM_SETRANGE, flags, (LPARAM)st);
    }
};
using MonthCalendar = MonthCalendar_;

// ===== Frame controls =====

struct ToolbarButton {
    StockIcon icon = StockIcon::None;
    std::wstring text;                  // optional text label (enables TBSTYLE_EX_MIXEDBUTTONS)
    Signal<ClickEvent> onClick;
    int  bitmapIndex = -1;              // alternative: user-loaded bitmap index (TBIF_BYINDEX)
    bool dropdown = false;              // BTNS_DROPDOWN — clicking the arrow fires onDropdown
    // The enabled/hidden state lives in the MODEL, not only in the native
    // control.
    //
    // The toolbar's native buttons are rebuilt from scratch whenever the
    // model changes (a button is inserted or removed), because a button's
    // command id is fixed at insert time and cannot be renumbered in
    // place. A rebuild re-creates every button, so any state that was
    // only ever applied to the native control would be silently lost —
    // "disable the Print button" would be undone by the next
    // "add a button".
    //
    // Keeping the state in the model means the rebuild restores it.
    bool enabled = true;                // false = TBSTATE_ENABLED cleared
    bool hidden = false;                // true  = TBSTATE_HIDDEN
    // Checked / pressed are also model state, for the same reason: a rebuild
    // re-creates every native button, so a bit that lived only in the control
    // was lost the next time a button was inserted or removed.
    bool checked = false;               // true = TBSTATE_CHECKED
    bool pressed = false;               // true = TBSTATE_PRESSED
};
struct Toolbar_ : Widget {
    struct Options {
        using WidgetType = Toolbar_;
        WidgetOptions common{};
        std::vector<ToolbarButton> buttons = {};
        bool textRightOfIcon = false;
    };

    Toolbar_() = default;
    explicit Toolbar_(const Options& o) {
        applyCommon(o.common);
        buttons = o.buttons;
        textRightOfIcon = o.textRightOfIcon;
    }
    // The image list is owned by this widget, so it has to be released
    // with it. (The native toolbar keeps only a borrowed pointer to the
    // list, and the HWND is destroyed by the Application — after this
    // destructor runs — so detaching the list first keeps the control
    // from ever holding a dangling pointer.)
    ~Toolbar_() {
        if (imageList) {
            if (hwnd) ::SendMessageW(hwnd, TB_SETIMAGELIST, 0, (LPARAM)nullptr);
            ImageList_Destroy(imageList);
            imageList = nullptr;
        }
    }
    Toolbar_(const Toolbar_&) = delete;
    Toolbar_& operator=(const Toolbar_&) = delete;

    std::vector<ToolbarButton> buttons;
    // A snapshot of the buttons as they were when the native row was last
    // pushed — the same idea as `itemsPushed_` on the other list-like
    // controls.
    //
    // `buttons` is a PUBLIC vector, so it can be replaced wholesale, and
    // the sync pass has to notice. Without this snapshot the toolbar was
    // write-only in that direction: the model said three buttons, the
    // native row still showed the one from OnCreate.
    //
    // The snapshot holds the COMPARABLE fields only — a ToolbarButton
    // carries a Signal, which has no meaningful equality, so the
    // signature below is what decides whether the row has to be rebuilt.
    struct ButtonSignature {
        StockIcon icon = StockIcon::None;
        std::wstring text;
        int  bitmapIndex = -1;
        bool dropdown = false;
        bool enabled = true;
        bool hidden = false;
        bool checked = false;
        bool pressed = false;
        bool operator==(const ButtonSignature& o) const {
            return icon == o.icon && text == o.text &&
                   bitmapIndex == o.bitmapIndex && dropdown == o.dropdown &&
                   enabled == o.enabled && hidden == o.hidden &&
                   checked == o.checked && pressed == o.pressed;
        }
    };
    std::vector<ButtonSignature> buttonsPushed_;
    // TBSTYLE_LIST — render button text to the RIGHT of the icon
    // (Word-style look) instead of below. Applies at creation only.
    bool textRightOfIcon = false;

    // The image list the buttons draw their pictures from.
    //
    // A toolbar button's picture comes from the toolbar's OWN image list:
    // TBBUTTON::iBitmap is an index into it, not a resource id and not a
    // bitmap handle. Without an attached list there is nothing to draw,
    // and the button renders as blank space.
    //
    // The SDK builds this list itself from the buttons' StockIcon values,
    // using the shell's stock icon set (see detail::BuildToolbarImageList).
    // It is rebuilt whenever the buttons change, and destroyed with the
    // toolbar.
    HIMAGELIST imageList = nullptr;
    // The image index each StockIcon occupies in `imageList`. Buttons that
    // share an icon share one image.
    std::unordered_map<StockIcon, int> iconIndex;
    // The icon size, in PHYSICAL pixels, the list was built at. A DPI
    // change invalidates it, and the toolbar rebuilds on WM_DPICHANGED.
    int iconPx = 0;
    // The pixel size of a toolbar button (square). Derived from the DPI.
    int buttonPx = 0;

    const wchar_t* kind() const override { return L"Toolbar"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // Button state API
    //
    // These update BOTH the model and the native control. The model is
    // the copy that matters: the toolbar rebuilds its native buttons
    // whenever the button list changes, and a rebuild restores the state
    // from the model. Without the model copy, "disable the Print button"
    // would be undone by the next "add a button".
    //
    // EVERY state message takes a button's COMMAND ID, not its index. The
    // command ids are derived from the position (see CmdId) so that the
    // WM_COMMAND handler can map an id back to the model, which means the
    // two numbers are never equal — 3000 vs 0 for the first button.
    static constexpr int CmdIdBase = 3000;
    static constexpr int CmdId(int index) { return CmdIdBase + index; }
    void EnableButton(int index, bool on) {
        if (index < 0 || index >= (int)buttons.size()) return;
        buttons[index].enabled = on;
        // TB_ENABLEBUTTON addresses a button by COMMAND ID (see CmdId), not
        // by its position in the list. Passing the position made this a no-op
        // for every button, because the ids live in the 3000 range.
        if (hwnd) ::SendMessageW(hwnd, TB_ENABLEBUTTON, (WPARAM)CmdId(index), on ? TRUE : FALSE);
        // The model and the native row were updated together, so the
        // snapshot has to follow — otherwise the next sync would see a
        // "change" and rebuild the whole row.
        buttonsPushed_ = Signature();
    }
    void HideButton(int index, bool on) {
        if (index < 0 || index >= (int)buttons.size()) return;
        buttons[index].hidden = on;
        if (hwnd) ::SendMessageW(hwnd, TB_HIDEBUTTON, (WPARAM)CmdId(index), on ? TRUE : FALSE);
        buttonsPushed_ = Signature();
    }
    void CheckButton(int index, bool on) {
        if (index < 0 || index >= (int)buttons.size()) return;
        // Record it in the model as well, or the next rebuild (a button
        // inserted or removed) silently un-checks the button.
        buttons[index].checked = on;
        if (hwnd) ::SendMessageW(hwnd, TB_CHECKBUTTON, (WPARAM)CmdId(index), on ? TRUE : FALSE);
        buttonsPushed_ = Signature();
    }
    void PressButton(int index, bool on) {
        if (index < 0 || index >= (int)buttons.size()) return;
        buttons[index].pressed = on;
        if (hwnd) ::SendMessageW(hwnd, TB_PRESSBUTTON, (WPARAM)CmdId(index), on ? TRUE : FALSE);
        buttonsPushed_ = Signature();
    }
    // Row count / button size
    //
    // TB_SETBUTTONSIZE takes PHYSICAL pixels, so the size is converted
    // on the way in. TB_SETROWS takes a row COUNT, not a size, so it is
    // passed through unchanged.
    // TB_SETROWS takes a row COUNT in wParam, but its lParam must be a
    // pointer to a RECT (the toolbar's new bounding rectangle) or NULL.
    // Passing the address of an `int` made the control read a 16-byte RECT
    // out of a 4-byte local — a stack overread that also handed it a
    // garbage rectangle. The toolbar's actual size comes from the layout
    // pass and TB_AUTOSIZE (see OnSync), so NULL is the right answer here.
    void SetRows(int rows) {
        if (hwnd) ::SendMessageW(hwnd, TB_SETROWS, MAKEWPARAM(rows, TRUE), 0);
    }
    int  GetRows() const { return hwnd ? (int)::SendMessageW(hwnd, TB_GETROWS, 0, 0) : 0; }
    void SetButtonSize(int w, int h) {
        if (hwnd) ::SendMessageW(hwnd, TB_SETBUTTONSIZE, 0, MAKELPARAM(detail::DipToPx(w), detail::DipToPx(h)));
    }
    int  ButtonCount() const { return hwnd ? (int)::SendMessageW(hwnd, TB_BUTTONCOUNT, 0, 0) : 0; }
    // Rebuilds the native buttons from the `buttons` model.
    //
    // A toolbar button's command id is fixed at insert time — no
    // message changes it afterwards — and the WM_COMMAND handler maps
    // that id back to `buttons[id - 3000]`. So the ids have to follow
    // the model, and the only way to guarantee that is to rebuild the
    // native buttons whenever the model changes.
    void RebuildButtons();
    // The comparable signature of the current button set.
    //
    // A ToolbarButton carries a Signal, which has no meaningful
    // equality — so the sync pass compares these signatures to decide
    // whether the native row has to be rebuilt.
    std::vector<ButtonSignature> Signature() const {
        std::vector<ButtonSignature> sig;
        sig.reserve(buttons.size());
        for (const auto& b : buttons) {
            ButtonSignature s;
            s.icon = b.icon;
            s.text = b.text;
            s.bitmapIndex = b.bitmapIndex;
            s.dropdown = b.dropdown;
            s.enabled = b.enabled;
            s.hidden = b.hidden;
            s.checked = b.checked;
            s.pressed = b.pressed;
            sig.push_back(std::move(s));
        }
        return sig;
    }
    // (Re)build the image list the buttons draw their pictures from, and
    // attach it to the toolbar.
    //
    // Called automatically whenever the button set changes, and whenever
    // the DPI changes (the icons have to be re-rendered at the new size).
    // Exposed because a caller that replaced the image list with their own
    // (SetImageList) may want to restore the SDK's.
    void RebuildImageList();
    // The height the toolbar's content needs, in DIPs. Returns 0 before the
    // native control exists.
    double ContentHeightDip();
    // Make the button size (and, if the DPI changed, the icons) match the
    // current scale.
    void EnsureButtonSize();
    // Image list
    void SetImageList(HIMAGELIST normal) { if (hwnd) ::SendMessageW(hwnd, TB_SETIMAGELIST, 0, (LPARAM)normal); }
    void SetDisabledImageList(HIMAGELIST il) { if (hwnd) ::SendMessageW(hwnd, TB_SETDISABLEDIMAGELIST, 0, (LPARAM)il); }
    void SetHotImageList(HIMAGELIST il) { if (hwnd) ::SendMessageW(hwnd, TB_SETHOTIMAGELIST, 0, (LPARAM)il); }
      // Dynamic button insert/remove
      void InsertButton(int i, const ToolbarButton& b);
      void RemoveButton(int i) {
          if (i < 0 || i >= (int)buttons.size()) return;
          buttons.erase(buttons.begin() + i);
          // The command ids are 3000 + position, so removing a button
          // shifts every following one.
          RebuildButtons();
      }
    // Dropdown signal — fires with the index of the button whose dropdown
    // arrow was clicked (TBN_DROPDOWN). The handler is expected to show
    // its own popup menu.
    Signal<SelectEvent> onDropdown;
};
using Toolbar = Toolbar_;

struct StatusbarPart {
    std::wstring text;
    double width = -1;            // -1 = auto rest
      StockIcon icon = StockIcon::None; // optional per-part icon (SB_SETICON)
};
struct Statusbar_ : Widget {
    struct Options {
        using WidgetType = Statusbar_;
        WidgetOptions common{};
        std::vector<StatusbarPart> parts = {};
    };

    Statusbar_() = default;
    explicit Statusbar_(const Options& o) {
        applyCommon(o.common);
        parts = o.parts;
    }

    std::vector<StatusbarPart> parts;
    const wchar_t* kind() const override { return L"Statusbar"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;
    // Push the part boundaries, texts and icons into the native control.
    // Called from OnCreate and from every OnSync (a resize or a DPI change
    // moves the boundaries), so the two paths can never disagree.
    void  SyncParts();
    // Per-part text/icon and simple-mode toggle
    void SetPartText(int i, const std::wstring& s) {
        if (i < 0 || i >= (int)parts.size()) return;
        parts[i].text = s;
        if (hwnd) ::SendMessageW(hwnd, SB_SETTEXT, (WPARAM)i, (LPARAM)s.c_str());
    }
    // NOTE: SB_GETTEXT takes NO buffer size — the control copies the whole
    // string. Sizing the destination from SB_GETTEXTLENGTH first (its LOWORD
    // is the character count) keeps a long part from overrunning a fixed
    // local array.
    std::wstring GetPartText(int i) const {
        if (!hwnd) return {};
        LRESULT len = ::SendMessageW(hwnd, SB_GETTEXTLENGTH, (WPARAM)i, 0);
        const size_t n = (size_t)(len & 0xFFFF);
        std::wstring s(n + 1, L'\0');
        LRESULT got = ::SendMessageW(hwnd, SB_GETTEXT, (WPARAM)i, (LPARAM)&s[0]);
        if (got < 0) return {};
        s.resize(std::min(n, (size_t)(got & 0xFFFF)));
        return s;
    }
    int GetPartTextLength(int i) const { return hwnd ? (int)::SendMessageW(hwnd, SB_GETTEXTLENGTH, (WPARAM)i, 0) : 0; }
    void SetPartIcon(int i, StockIcon icon) {
        if (i < 0 || i >= (int)parts.size()) return;
        parts[i].icon = icon;
        // Push it into the native control right away.
        //
        // SetPartText does the same thing, so leaving the icon to wait for
        // the next sync pass made the two setters behave differently for
        // no reason — and the icon is the slower of the two to appear,
        // because a sync pass only happens on a layout/DPI change.
        //
        // SyncParts() re-issues SB_SETPARTS as well, which is harmless
        // (the boundaries are unchanged) and keeps the icon push and the
        // boundary push on one code path.
        if (hwnd) SyncParts();
    }
    void SetSimple(bool on) { if (hwnd) ::SendMessageW(hwnd, SB_SIMPLE, on ? TRUE : FALSE, 0); }
    bool IsSimple() const { return hwnd ? (::SendMessageW(hwnd, SB_ISSIMPLE, 0, 0) != 0) : false; }
    void SetSimpleText(const std::wstring& s) { if (hwnd) { SetSimple(true); ::SendMessageW(hwnd, SB_SETTEXT, 255, (LPARAM)s.c_str()); } }
    // SB_SETMINHEIGHT takes PHYSICAL pixels, so the value is converted.
    void SetMinHeight(int h) { if (hwnd) ::SendMessageW(hwnd, SB_SETMINHEIGHT, detail::DipToPx(h), 0); }
    int  GetPartCount() const { return hwnd ? (int)::SendMessageW(hwnd, SB_GETPARTS, 0, 0) : 0; }
};
using Statusbar = Statusbar_;

struct RebarBand {
      std::wstring                    title;       // user-supplied text shown on the gripper
      std::unique_ptr<Widget>         child;       // typically Toolbar / Combobox / arbitrary
      int                             minHeight = 24;
    int                             minWidth   = 100;
  // Initial size (cx) — defaults to a sensible fallback (400 DIPs)
    int                             initialCx   = 400;

    // A band OWNS its child widget, so it holds a unique_ptr and is
    // therefore move-only.
    RebarBand() = default;
    RebarBand(RebarBand&&) = default;
    RebarBand& operator=(RebarBand&&) = default;
    RebarBand(const RebarBand&) = delete;
    RebarBand& operator=(const RebarBand&) = delete;
};
struct Rebar_ : Widget {
    // NOTE: unlike the other containers, Rebar has no `Options` struct.
    // Its bands own their child widgets, and `Options` has to stay a
    // copyable aggregate so it can be used with designated initializers.
    // The same rule applies to GroupBox_::body, ScrollView_::body and
    // Pager_::content: an owned child is assigned after construction.
    std::vector<RebarBand> bands;
    // The signature of each band as it was last pushed to the native
    // control.
    //
    // `bands` is a PUBLIC vector, so a caller can replace it wholesale —
    // and the sync pass has to notice. It used to be a write-only field:
    // the "how many bands have been inserted" counter only ever counted
    // FORWARD, so a replaced band list left the native rebar showing the
    // OLD bands, and the new ones were never inserted at all.
    //
    // A band is identified by its TITLE and its CHILD, because those are
    // what the native band shows. The sizes are not part of the identity:
    // they can be changed on an existing band without re-inserting it.
    struct BandSignature {
        std::wstring title;
        const void*  child = nullptr;   // the band's child widget
        bool operator==(const BandSignature& o) const {
            return title == o.title && child == o.child;
        }
        bool operator!=(const BandSignature& o) const { return !(*this == o); }
    };
    std::vector<BandSignature> bandsPushed_;
    // The native windows each band's child owned at the last push.
    //
    // RB_DELETEBAND removes the BAND but does NOT destroy the band's child
    // window — the child is parented to the rebar, not to the band. So a
    // band that is removed leaves its child's window behind: still in the
    // window tree, still on screen, floating over whatever replaced it.
    //
    // Measured: replacing a rebar's two bands left THREE child windows
    // under the rebar (one orphan), and replacing them again left five.
    //
    // So the windows are recorded when the band is inserted and destroyed
    // when the band is deleted.
    std::vector<std::vector<HWND>> bandChildWindows_;
    // The signature of the current band list.
    std::vector<BandSignature> Signature() const {
        std::vector<BandSignature> sig;
        sig.reserve(bands.size());
        for (const auto& b : bands) {
            BandSignature s;
            s.title = b.title;
            s.child = b.child.get();
            sig.push_back(std::move(s));
        }
        return sig;
    }
    // Brings the native bands in line with the model.
    //
    // The native rebar can insert and delete bands, but it cannot REORDER
    // them and cannot change a band's child. So a model change is applied
    // by deleting the bands that are gone and inserting the ones that are
    // new — everything in between keeps its native band.
    void SyncBands();
    // Copies each band child's NATIVE rectangle back into its `bounds_`, so
    // the sync pass cannot collapse it to (0,0,1x1). See the definition.
    void SyncBandChildBounds();
    const wchar_t* kind() const override { return L"Rebar"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // Ergonomic helper so existing user code that did
    //   r.Add(std::move(toolbarPtr));
    // continues to compile by transparently wrapping into a RebarBand.
    //
    // It returns the REBAR (like Widget::Add does for every other
    // container), NOT the added child. Returning the child here was a
    // silent API trap: `r.Add(std::move(x))` looks exactly like
    // `vstack.Add(std::move(x))`, but the two returned different things,
    // so code that chained on the result behaved differently depending
    // on which container it was written against.
    //
    // Use AddBand() when the band itself is what you want to configure.
    Widget& Add(std::unique_ptr<Widget> w) {
        if (!w) return *this;
        RebarBand b; b.child = std::move(w);
        bands.push_back(std::move(b));
        return *this;
    }

    // Add a band and return its INDEX.
    //
    // It returns an index rather than a reference because the bands live
    // in a std::vector: a reference into it would dangle as soon as the
    // next band was added. Configure the band through the vector itself
    // (rebar.bands[i].minWidth = ...) if you need to tune it.
    //
    // The band must be configured BEFORE it is inserted into the native
    // control, because the native band is created from these values once
    // — later changes to `bands[i].minWidth` do not reach the HWND.
    int AddBand(std::unique_ptr<Widget> child, const std::wstring& title = {});

    // Band manipulation
    void ShowBand(int i, bool show) { if (hwnd) ::SendMessageW(hwnd, RB_SHOWBAND, i, show ? TRUE : FALSE); }
    void MaximizeBand(int i) { if (hwnd) ::SendMessageW(hwnd, RB_MAXIMIZEBAND, i, FALSE); }
    void MinimizeBand(int i) { if (hwnd) ::SendMessageW(hwnd, RB_MINIMIZEBAND, i, FALSE); }
    int  GetBandCount() const { return hwnd ? (int)::SendMessageW(hwnd, RB_GETBANDCOUNT, 0, 0) : 0; }
};
using Rebar = Rebar_;

struct Pager_ : Widget {
    struct Options {
        using WidgetType = Pager_;
        WidgetOptions common{};
        bool horizontal = true;
    };

    Pager_() = default;
    explicit Pager_(const Options& o) {
        applyCommon(o.common);
        horizontal = o.horizontal;
    }

    std::unique_ptr<Widget> content;
    // The native windows `content` owns — see detail::RefreshBodyWindows.
    detail::BodyWindowRecord contentWindows_;
    // The content's measured size, in DIPs.
    //
    // The content is measured in Pager_::OnMeasure — it used to never be
    // measured at all, which left the pager with no idea how big the
    // content it scrolls over is. The size is recorded here so the scroll
    // position report (SendPagerPos) and any caller that asks "how big is
    // the content?" get the same number.
    Size contentSize_{ 0, 0 };
    bool horizontal = true;
    // fixedWidth / fixedHeight (inherited from Widget) let a caller pin the
    // viewport size. Without them the on-screen size is always whatever
    // OnMeasure decides, which makes a Pager usable for "static frame around
    // a body" but not for "swappable pages inside a fixed area" where you
    // want a particular visible height.
    const wchar_t* kind() const override { return L"Pager"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;
    // Reports the content's scroll position to the pager control.
    //
    // A pager control does not display its child windows until it has
    // been sent a PGM_SETPOS message, so this is what makes the content
    // visible at all. See OnCreate.
    void SendPagerPos();
};
using Pager = Pager_;

struct Animate_ : Widget {
    struct Options {
        using WidgetType = Animate_;
        WidgetOptions common{};
        std::wstring filePath = {};
        bool autoPlay = false;
    };

    Animate_() = default;
    explicit Animate_(const Options& o) {
        applyCommon(o.common);
        filePath = o.filePath;
        autoPlay = o.autoPlay;
    }

    std::wstring filePath;
    bool autoPlay = false;
    // The path that is currently loaded into the native animation control.
    //
    // `filePath` is a public, mutable field, so it can be pointed at a
    // different animation after the widget exists — and the model has to
    // be able to do that (DESIGN.md §3.6). But the animation control can
    // only be re-opened, not patched: loading a new file means
    // Animate_Open again, which RESETS the control (position back to 0,
    // the previous clip unloaded).
    //
    // So the path is cached here and only re-opened when it actually
    // changes. Re-opening on every sync pass would restart the animation
    // on every layout — a window resize, a DPI change, any tab switch —
    // which looks like the animation is stuck on its first frame and
    // never gets past it.
    std::wstring openedPath_;
    // Whether the animation is currently PLAYING.
    //
    // `autoPlay` is the model's wish; this is the control's state. The
    // two can differ because the user can stop the animation, and because
    // Animate_Play / Animate_Stop are separate from the ACS_AUTOPLAY
    // style bit.
    //
    // It exists so a sync pass can tell "the caller wants autoplay and it
    // is already on" from "the caller wants autoplay and it is off" —
    // without it, ACS_AUTOPLAY would have to be re-applied on every pass,
    // and ACS_AUTOPLAY does NOT restart a stopped animation anyway.
    bool playingApplied_ = false;
    const wchar_t* kind() const override { return L"Animate"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;
};
using Animate = Animate_;

// ===== Editor =====

struct RichEdit_ : TextEditBase {
    bool readOnly = false;
    // Per-run formatting. Each entry describes a range [start, end).
    struct CharRun {
        int start = 0;
        int end   = 0;       // exclusive
        bool bold      = false;
        bool italic    = false;
        bool underline = false;
        std::wstring fontName;   // empty = default
        int fontSize = 0;        // 0 = default; else half-points (e.g. 24 = 12pt)
        // Two runs are the same when they format the same range the same
        // way. The sync pass compares the model's runs against the ones it
        // last pushed, and a `CharRun` has to have a meaningful equality for
        // that comparison to work.
        bool operator==(const CharRun& o) const {
            return start == o.start && end == o.end &&
                   bold == o.bold && italic == o.italic &&
                   underline == o.underline &&
                   fontName == o.fontName && fontSize == o.fontSize;
        }
        bool operator!=(const CharRun& o) const { return !(*this == o); }
    };
    std::vector<CharRun> runs;
    struct Options {
        using WidgetType = RichEdit_;
        WidgetOptions common{};
        std::wstring text = {};
        bool readOnly = false;
        std::vector<CharRun> runs = {};
    };

    RichEdit_() = default;
    explicit RichEdit_(const Options& o) {
        applyCommon(o.common);
        text = o.text;
        readOnly = o.readOnly;
        runs = o.runs;
    }

    Signal<ChangeEvent> onReady;
    // True once `onReady` has been emitted; tracked on the widget itself
    // so no global map is needed. Mutable because `OnSync` flips it during
    // the first non-empty layout.
    mutable bool readyEmitted_ = false;
    // The runs as they were last pushed to the native control.
    //
    // The re-apply condition used to be keyed on the TEXT LENGTH alone:
    //
    //     mustApplyRuns = ... && (!runsApplied_ || runsAppliedForTextLen_ != text.size());
    //
    // That made `runs` a write-only field. Changing the FORMATTING while the
    // text stayed the same length — turning bold off, adding an underline,
    // changing the font — never re-applied the character format, so the
    // control kept the old formatting. Measured: a bold run stayed bold
    // after the model said it was not, and an underline run never appeared.
    //
    // The runs are now compared against a snapshot of what was pushed, so
    // any change to the formatting reaches the control. The text length is
    // still part of the condition: an in-place edit by the user changes the
    // text without changing the runs, and the formatting has to follow the
    // new text.
    mutable std::vector<CharRun> runsPushed_;
    mutable bool runsApplied_ = false;
    mutable size_t runsAppliedForTextLen_ = 0;
    const wchar_t* kind() const override { return L"RichEdit"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // EN_LINK hyperlink support — apply CFE_LINK to a range
    void SetLink(int start, int end) {
        if (!hwnd || start >= end) return;
        CHARRANGE cr{ start, end };
        ::SendMessageW(hwnd, EM_EXSETSEL, 0, (LPARAM)&cr);
        CHARFORMAT2W cf{}; cf.cbSize = sizeof(cf); cf.dwMask = CFM_LINK; cf.dwEffects = CFE_LINK;
        ::SendMessageW(hwnd, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    }
    // Paragraph alignment
    enum class ParaAlign { Left = 0, Center = 1, Right = 2 };
    void SetParagraphAlign(ParaAlign a) {
        if (!hwnd) return;
        PARAFORMAT2 pf{}; pf.cbSize = sizeof(pf); pf.dwMask = PFM_ALIGNMENT; pf.wAlignment = (WORD)(int)a;
        ::SendMessageW(hwnd, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
    }

    // EN_LINK notification — user clicked a hyperlink
    Signal<ChangeEvent> onLinkClick;

    RichEdit_& bind(Observable<std::wstring>* obs) {
        bindText = obs;
        return static_cast<RichEdit_&>(Widget::bind<std::wstring>(obs,
            [this](const std::wstring& s) { SetText(s); }));
    }
};
using RichEdit = RichEdit_;

// ===== Menu =====

struct MenuItem { std::wstring text; Signal<ClickEvent> onClick; };
struct MenuEntry { std::wstring text; std::vector<MenuItem> items; };
struct MenuBar_ : Widget {
    struct Options {
        using WidgetType = MenuBar_;
        WidgetOptions common{};
        std::vector<MenuEntry> menus = {};
    };

    MenuBar_() = default;
    explicit MenuBar_(const Options& o) {
        applyCommon(o.common);
        menus = o.menus;
    }

    std::vector<MenuEntry> menus;
    // The native menu lives on the TOP-LEVEL window, so this widget has
    // no HWND of its own. `menuParent_` records where the menu was
    // installed, so a rebuild can put it back in the same place.
    HWND menuParent_ = nullptr;
    // A content fingerprint of the model the native menu was built from.
    //
    // The menu has to be rebuilt when the model changes, but the model is
    // compared by CONTENT rather than by identity: the caller usually
    // assigns a fresh vector, so comparing vectors would say "changed"
    // on every single sync pass and the menu would flicker on every
    // layout.
    struct MenuSignature {
        std::vector<std::wstring> menuTexts;
        std::vector<std::vector<std::wstring>> itemTexts;
        bool operator==(const MenuSignature& o) const {
            return menuTexts == o.menuTexts && itemTexts == o.itemTexts;
        }
    };
    MenuSignature menuSignature_;
    // The fingerprint of the current model.
    MenuSignature Signature() const {
        MenuSignature sig;
        sig.menuTexts.reserve(menus.size());
        sig.itemTexts.reserve(menus.size());
        for (const MenuEntry& m : menus) {
            sig.menuTexts.push_back(m.text);
            std::vector<std::wstring> items;
            items.reserve(m.items.size());
            for (const MenuItem& it : m.items) items.push_back(it.text);
            sig.itemTexts.push_back(std::move(items));
        }
        return sig;
    }
    // Build the native menu from the model and install it on the window.
    void RebuildMenu();
    const wchar_t* kind() const override { return L"MenuBar"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;
    // The command id of the item at (menu index, item index).
    //
    // The base is 5000 so it can't collide with the Toolbar (3000+i) when
    // a window has both. The Statusbar lives in the 100-200 range.
    //
    // The stride is 1000, not 100, so a menu can hold up to 1000 items
    // without its ids running into the NEXT menu's range. With a stride of
    // 100, a menu with more than 100 items overflowed:
    //
    //     kindId(0, 100) == kindId(1, 0) == 5100
    //
    // — two different items sharing one command id, so clicking one fired
    // the other.
    //
    // The whole id space has to stay inside a WORD: a WM_COMMAND carries
    // the id in the low word of wParam, so an id above 0xFFFF is TRUNCATED
    // on the way in and arrives as a different number.
    //
    // The old comment claimed "the base plus the largest reachable id is
    // well under that" — which is only true for a modest number of
    // top-level menus. With the 1000 stride, the 61st menu's first item
    // already reached 65536, one past the limit:
    //
    //     kindId(60, 536) == 5000 + 60000 + 536 == 65536
    //
    // A truncated id does not just fail to match — it lands somewhere
    // ELSE in the dispatch space. 65536 truncates to 0; 70000 truncates to
    // 4464, which is INSIDE the toolbar's 3000+ range, so clicking a menu
    // item would fire a toolbar button instead.
    //
    // So the id space is now sized to fit: the stride is 512, which holds
    // 512 items per menu, and the number of top-level menus is capped so
    // that the highest reachable id still fits in a WORD. The cap is
    // enforced at menu-CREATION time, so an over-large menu is reported
    // instead of silently mis-addressing its items.
    static constexpr int IdBase   = 5000;
    static constexpr int IdStride = 512;
    // The highest id the scheme may hand out. 0xFFFF is the WORD limit;
    // the cap leaves a margin so the ids stay clear of the top of the
    // range even if a future change adds an id range above the menus.
    static constexpr int IdLimit  = 0xFF00;
    // The number of top-level menus the id space can address.
    static constexpr int MaxMenus = (IdLimit - IdBase) / IdStride;
    // The number of items one menu may hold.
    static constexpr int MaxItems = IdStride;
    // The command id of the item at (menu index, item index), or -1 when
    // the pair is outside the addressable space. A -1 id means "this item
    // cannot be addressed" — the caller must not create it.
    static int kindId(int mi, int ii) {
        if (mi < 0 || ii < 0) return -1;
        if (mi >= MaxMenus || ii >= MaxItems) return -1;
        const int id = IdBase + mi * IdStride + ii;
        return (id <= IdLimit) ? id : -1;
    }
};
using MenuBar = MenuBar_;

// ───────────────────── Application & Window ─────────────────────

// The runtime state of a shown top-level window. Defined below, but
// referenced by Application::Win, so it is forward-declared here.
struct WindowState;

struct Application {
    int dpi = 96;
    HINSTANCE hInst = nullptr;
    HFONT defaultFont = nullptr;
    // The configuration this Application was constructed with. Kept so that
    // widgets created later can consult the same density / font settings.
    ApplicationOptions options{};
    // Resolved density metrics (spacing, padding, default control sizes).
    // Derived from `options.density`.
    DensityMetrics metrics{};
    // Store the RichEdit module handle so we can FreeLibrary it on
    // shutdown.
    HMODULE hRichEditModule = nullptr;
    // The brush every WM_CTLCOLOR* answer hands back.
    //
    // A child control that paints text (static text, checkbox, radio
    // button, group box) asks its parent for a brush and paints its own
    // background with it BEFORE drawing the text. If the parent answers
    // with a brush of a different colour than the window surface, the
    // text ends up on a visible rectangle of the wrong colour — the
    // "grey box behind the label" artefact.
    //
    // One brush per Application (not per window): the colour comes from
    // ApplicationOptions::background, which is application-wide.
    HBRUSH backgroundBrush = nullptr;
    // The brush handed back for WM_CTLCOLORSCROLLBAR — the scroll bar's
    // TRACK.
    //
    // The track is the band the thumb travels along. Win32 paints it with
    // whatever brush the parent returns for WM_CTLCOLORSCROLLBAR, while
    // the thumb and the arrow buttons keep the system button colours.
    // Answering with the window background therefore leaves the track
    // white and only the thumb grey, so the thumb's movable range reads
    // as part of the content behind the bar. This brush makes the whole
    // movable range one surface.
    //
    // Separate from `backgroundBrush`: the two colours are independent
    // (a light grey track on a white window is the usual combination),
    // and a scroll bar's track is the one place a surface that is
    // deliberately NOT the window colour belongs.
    HBRUSH scrollTrackBrush = nullptr;
    // GDI+ token for Image rendering with DPI-aware scaling.
    // GdiplusStartup() is called in the constructor, GdiplusShutdown
    // in the destructor. GDI+ is lightweight — it's fine to always init.
    ULONG_PTR gdiplusToken = 0;
    // Widget -> HWND map; populated during Window.Show / app.Run
    std::unordered_map<Widget*, HWND> hwnds;
    // Reverse map for message routing
    std::unordered_map<HWND, Widget*> widgetOf;
    // Per-window
    struct Win {
        HWND hwnd = nullptr;
        Widget* root = nullptr;
        std::wstring title;
        Size size{ 800, 600 };
        bool centerScreen = false;
        int dpi = 96;
        // Minimum track size, populated from Window::minWidth/minHeight.
        // WM_GETMINMAXINFO uses these to cap user-driven window resizing.
        int size_minW = 200, size_minH = 100;
        // Per-window font created at the monitor's actual DPI, so
        // a 4K @ 200% scaled monitor gets a font that is physically twice
        // as large as the same font on a 1080p monitor. windowFont is owned
        // by the Win and deleted when the window is destroyed.
        bool rtl = false;  // right-to-left layout (Arabic/Hebrew)
        HFONT windowFont = nullptr;
        std::vector<std::unique_ptr<Widget>> children;   // optional extra siblings (e.g. Statusbar)
        HWND tooltip = nullptr;   // shared tooltip control for this window
        bool created = false;     // createAll may be re-entered via
                                  // child paint messages; guard with this flag.
        // The Window object's shared runtime state.
        //
        // The WndProc has to be able to tell the Window object that the
        // window is closing (so a nested modal loop can stop), but it has
        // no way back to the Window object — the Application only knows
        // its own Win entries. Sharing one state object between the two
        // gives each side a handle without a back-pointer that could
        // dangle.
        //
        // The state is owned by the Window (a shared_ptr) and merely
        // referenced here, so it outlives the Application.
        std::shared_ptr<WindowState> state;

        // The Window object that created this record, or nullptr.
        //
        // `root` is a BARE pointer into that Window's `content` — the Window
        // owns the tree, the Win only points at it. So when the Window is
        // destroyed (a dialog that went out of scope, the common case) this
        // record must go with it; otherwise the next layoutRoot on ANY window
        // walks a freed tree through this one.
        //
        // Comparing `state` would work too, but a direct pointer is cheaper
        // and says what it means.
        Window* owner = nullptr;

        // This window's containers had a body replaced during the SYNC
        // pass, and the replacement still needs a layout pass.
        //
        // A body replacement is discovered in OnSync — which runs AFTER
        // the layout pass — so the new body's windows exist, but the body
        // itself was never measured or arranged. Its widgets keep the
        // bounds they were constructed with: (0,0) with no size.
        //
        // Measured before the fix (a GroupBox whose body was replaced at
        // runtime):
        //
        //     the new label's window: 2x2 at the container's origin
        //
        // The windows were there and the text was correct, but the content
        // was collapsed into a 2x2 pixel dot in the corner.
        //
        // The flag is per-WINDOW, not per-container: a layout pass
        // operates on a whole window, and a container can be destroyed
        // before the next pass — which would leave a dangling pointer in a
        // per-container list. A bool on the window cannot dangle.
        bool bodyNeedsLayout = false;
    };
    std::vector<std::unique_ptr<Win>> windows;
    Application();
    explicit Application(const ApplicationOptions& opts);
    ~Application();
    int  Run();
    void Quit(int code = 0) { PostQuitMessage(code); }
    void RequestLayout(Widget* root);
    void RequestSync(Widget* root);
    void registerHWND(Widget* w, HWND h);
    void unregisterHWND(HWND h);
    void layoutRoot(Win& w);
    void createAll(Win& w);
    void syncAll(Win& w);
    // One sync pass, without the "repeat while a body was replaced" loop.
    void syncAllOnce(Win& w);
    // `w`'s own DPI scale (physical px per DIP).
    //
    // `Win::dpi` is set when the window is created and refreshed on every
    // WM_DPICHANGED, so it is the authoritative per-window value. Everything
    // that lays out, syncs or dispatches a message for `w` installs this via
    // detail::DpiScaleScope, which is what stops two windows on monitors of
    // different DPI from laying out at each other's scale.
    //
    // This is a static member because the DPI scale guard is needed from
    // free functions (AppWndProc) that have a Win but no Application*.
    static double ScaleOf(const Win& w) {
        const int dpi = w.dpi > 0 ? w.dpi : 96;
        return (double)dpi / 96.0;
    }
    // Push `w`'s font onto every native control in `w`'s tree — and only
    // that tree.
    //
    // `Application::hwnds` is Application-wide (it holds every widget HWND of
    // every window), so iterating it to apply a PER-WINDOW font is wrong: a
    // window whose DPI just changed would re-font the controls of unrelated
    // windows, and those controls could be left holding an HFONT that the
    // caller had already deleted. Everything that applies `Win::windowFont`
    // must go through here so the tree scope is stated once.
    void applyFontToWindow(Win& w);
    // Runtime widget creation.
    //
    // A widget added to a container AFTER that container was shown never
    // went through createAll (which runs once, on WM_CREATE), so it has
    // no native window at all — it takes up space in the layout but is
    // invisible and receives no events.
    //
    // `createRuntimeWidget` creates the native window for such a widget,
    // parented to the window the container's own children live in, and
    // `relayout` runs a layout + sync pass so the new widget is measured,
    // arranged and positioned.
    void createRuntimeWidget(Widget* w, HWND host);
    void relayout(Widget* w);
    // Apply the per-widget setup to a widget whose native window was just
    // REBUILT (see detail::RecreateWidget).
    //
    // A rebuilt window is a blank slate: it has no font, no
    // event-forwarding subclass and no tooltip. The setup that createAll
    // applies after creating a window has to be re-applied here, or the
    // rebuilt control silently loses it — it would render in the stock
    // system font while the rest of the window uses the SDK's font, and
    // it would stop delivering WM_DROPFILES and WM_CONTEXTMENU.
    void setupRecreatedWidget(Widget* w);
    // Flag `container`'s window as needing a layout pass.
    //
    // A container's body can be replaced at runtime (GroupBox_::body,
    // TabControl_::tabs[i].body, ScrollView_::body, Pager_::content are all
    // PUBLIC fields). The replacement is discovered during the SYNC pass,
    // which runs AFTER the layout pass — so the new body was never measured
    // or arranged, and its widgets sit at (0,0) with no size.
    //
    // This flags the container's WINDOW (not the container), because a
    // layout pass operates on a whole window and a container can be
    // destroyed before the next pass.
    void markBodyNeedsLayout(Widget* container);
    // The depth of the nested sync passes.
    //
    // A sync pass can trigger another one — a TabControl whose strip was
    // rebuilt calls relayout from its OnSync. The INNER pass does the work;
    // the outer one must not loop again, or the two would multiply.
    int syncDepth_ = 0;
    // Helpers — used by widget OnCreate/OnWin32Message
    Widget* findByHwnd(HWND h);
    // Mouse-wheel / keyboard hit-testing for ScrollView.
    //
    // Returns the innermost ScrollView whose viewport contains the given
    // SCREEN point, or — when (sx, sy) are both 0 and `focus` is supplied —
    // the innermost ScrollView that contains the given child HWND. Returns
    // nullptr when the point/child is not inside any ScrollView, which is the
    // caller's signal to leave the message to DefWindowProc.
    //
    // This has to walk the widget tree rather than WindowFromPoint because
    // the hwnd under the cursor is the viewport STATIC or a body widget, and
    // neither is the ScrollView itself. "Innermost" is the right answer for
    // nested scroll containers: the user pointing at a control inside an
    // inner scroller expects that one to move, not the outer one.
    ScrollView* scrollViewAtPoint(int screenX, int screenY,
                                  HWND focus = nullptr);
    // Returns the application's only ScrollView, or nullptr when there are
    // zero or more than one. Used as a keyboard-scroll fallback: with a
    // single scrollable column there is no ambiguity about which one the user
    // means, but with several there is, and scrolling an arbitrary one would
    // be worse than doing nothing.
    ScrollView* soleScrollView();
    HFONT   font() { return defaultFont; }
    // True once ~Application has started tearing the windows down.
    //
    // While this is set, WM_DESTROY does NOT post WM_QUIT. The quit
    // message belongs to the THREAD's message queue, not to this
    // Application, so a WM_QUIT posted during teardown would outlive the
    // Application and immediately end the message loop of the NEXT one
    // built on this thread.
    bool shuttingDown = false;
    // Depth of Window::detach() calls in progress.
    //
    // detach() destroys a caller-owned Window's native window. If that happens
    // to be the last top-level window, WM_DESTROY would post WM_QUIT — but the
    // Window is being destroyed by ordinary C++ scope exit, not because the
    // application is ending. A stray WM_QUIT left in the thread's queue then
    // poisons whatever runs next (the next Application's Run() returns
    // immediately; a nested modal loop exits before it is visible).
    //
    // This is the same hazard `shuttingDown` guards, just for the per-Window
    // teardown path instead of ~Application.
    int detaching = 0;
};

// The mutable runtime state of ONE shown top-level window.
//
// It is shared between the Window object (which the caller owns) and the
// WndProc (which reaches it through the Application's window list). Both
// need to read and write it, and neither can own it: the Window may
// outlive the Application, and the WndProc has no way back to the Window.
//
// See Window::state for the full rationale.
struct WindowState {
    // The native window. Nulled when the window is destroyed, so a stale
    // handle can never be used on a recycled HWND value.
    HWND hwnd = nullptr;
    // True once the window has been asked to close. A nested modal loop
    // watches it.
    bool closing = false;
    // The value close() supplied; showModal() returns this.
    int  closeResult = 0;
};

struct Window {
    std::wstring title = L"Window";
    Size  size{ 800, 600 };
    bool  centerScreen = true;
    bool  resizable = true;
    bool  visible = true;
    bool  maximized = false; // show maximized on first display
    // When true, WS_EX_LAYOUTRTL is added to the window style and
    // HStack/VStack mirror their layout direction. Use for Arabic, Hebrew,
    // or any UI that needs right-to-left reading order.
    bool  rightToLeft = false;
    std::wstring iconResource;     // resource name, e.g. L"IDI_MYAPP"; empty = system default
    int    iconResourceId = 0;     // alternative integer resource id (IDI_*); 0 = ignore
    std::unique_ptr<Widget> content;
    std::vector<std::unique_ptr<Widget>> extras;   // e.g. MenuBar (uses HMENU)
    std::vector<std::unique_ptr<Widget>> overlays; // e.g. Statusbar pinned to bottom
    int  minWidth = 200, minHeight = 100;
    int  id = 0;

    Window() = default;
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    Window(Window&&) noexcept = default;
    Window& operator=(Window&&) noexcept = default;

    // A shown Window owns its widget tree, but the Application's Win record
    // only POINTS at it (Win::root is a bare Widget*). So when this object
    // dies, the record must die with it.
    //
    // Without this, a dialog created in an inner scope left a record behind
    // whose `root` pointed at the freed content tree. The next layoutRoot —
    // on any window, since the pass iterates app.windows — dereferenced it.
    // The crash was intermittent because it only fires once something
    // re-lays-out after the dialog is gone.
    ~Window() { detach(); }

    template<class W> Window& setContent(W&& w) {
        content = std::make_unique<std::decay_t<W>>(std::forward<W>(w));
        return *this;
    }
    Window& setContent(std::unique_ptr<Widget> w) {
        content = std::move(w);
        return *this;
    }
    // Dynamic title setter. Window doesn't own its own hwnd —
    // Application::Win does — so we route to all already-shown windows
    // that originated from this Window object. Since Window owns no
    // back-reference, the user passes the hwnd explicitly.
    void SetTitle(HWND h, const std::wstring& t) {
        title = t;
        if (h) ::SetWindowTextW(h, t.c_str());
    }
    void SetTitle(const std::wstring& t) {
        title = t;
        // No HWND yet — title is set into the field for the next show() call.
    }
    int  show(Application& app);
    int  show(Application& app, HWND owner);
    // Runs a nested message loop until this window closes, and returns
    // whatever close() was given. See WindowState for the lifetime rules
    // that make the closing flag safe to read from here.
    int  showModal(Application& app, HWND owner = nullptr);
    // Asks the window to close. Safe to call after the window is gone:
    // it then only records the result.
    void close(int result = 0);
    // The native window handle, or nullptr when there is no live window.
    HWND hwnd() const;
    // The value passed to the last close() call.
    int  closeResult() const;

  private:
    // Shared body of show()/showModal(). `owner` may be nullptr; `modal`
    // selects the dialog style.
    int  showImpl(Application& app, HWND owner, bool modal);

    // Remove this Window's record from the Application it was shown in, and
    // tear down its native window.
    //
    // Called from the destructor. It is safe to call on a Window that was
    // never shown (nothing to do), and it is idempotent.
    void detach();

    // The Application this Window was shown in, or nullptr. Set by showImpl
    // and cleared by ~Application, so a Window that outlives its Application
    // never dereferences a freed one.
    //
    // Application is a friend because ~Application has to clear it: the
    // Window object may outlive the Application, and a stale pointer there
    // would make ~Window call detach() on freed memory.
    friend struct Application;
    Application* app_ = nullptr;

    // The mutable runtime state of the shown window, shared with the
    // WndProc. See WindowState for why it is behind a shared_ptr.
    std::shared_ptr<WindowState> state_ = std::make_shared<WindowState>();
};

// ══════════════════════════════════════════════════════════════════════════
//  Implementation
// ══════════════════════════════════════════════════════════════════════════


// Diagnostic tracing. OFF by default; opt in with the GUI_SDK_TRACE=1
// environment variable or by calling detail::EnableDbgLog().
//
// These traces are genuinely useful for diagnosing layout bugs, so they are
// kept — but behind an explicit switch, and writes are coalesced into a
// buffered flush instead of two syscalls per line.
//
// The log path is %TEMP%\gui_sdk_debug.log, so the SDK writes somewhere
// writable on every account without forcing the caller to set anything up.
// Build with -DNDEBUG to compile all of this down to a no-op.
namespace detail {

    struct TraceState {
        std::mutex        mtx;
        HANDLE            file       = INVALID_HANDLE_VALUE;
        std::string       buf;              // pending lines, flushed in blocks
        std::atomic<bool> on        { false };
        bool              probed    = false;
        bool              registered = false;

        void openLocked() {
            if (file != INVALID_HANDLE_VALUE) return;
            wchar_t path[MAX_PATH];
            DWORD len = GetTempPathW(MAX_PATH, path);
            if (len == 0 || len >= MAX_PATH) return;
            wcscat_s(path, MAX_PATH, L"gui_sdk_debug.log");
            file = CreateFileW(path, FILE_APPEND_DATA,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        }
        void flushLocked() {
            if (buf.empty() || file == INVALID_HANDLE_VALUE) return;
            DWORD wrote = 0;
            WriteFile(file, buf.data(), (DWORD)buf.size(), &wrote, nullptr);
            buf.clear();
        }
        ~TraceState() {
            // Runs at process teardown; no locking, nothing else is alive.
            flushLocked();
            if (file != INVALID_HANDLE_VALUE) { CloseHandle(file); file = INVALID_HANDLE_VALUE; }
        }
    };

    inline TraceState& Trace() { static TraceState s; return s; }

    // Is tracing switched on? One relaxed atomic load in the common case.
    //
    // The env-var probe is done once and then cached, so this stays cheap
    // enough to call from the layout hot path. A benign race between two
    // threads doing the first probe at the same instant is harmless — both
    // compute the same answer and the store is idempotent.
    inline bool TraceEnabled() {
        TraceState& t = Trace();
        if (!t.probed) {
            t.probed = true;
            wchar_t v[16] = {};
            DWORD n = GetEnvironmentVariableW(L"GUI_SDK_TRACE", v, 16);
            t.on.store(n > 0 && !(n == 1 && v[0] == L'0'), std::memory_order_relaxed);
        }
        return t.on.load(std::memory_order_relaxed);
    }

      // In-process opt-in / opt-out, for tests and for apps that would rather
      // not depend on an environment variable.
      inline void EnableDbgLog(bool on = true) {
          TraceState& t = Trace();
          t.probed = true;
          t.on.store(on, std::memory_order_relaxed);
      }
  }

#ifndef NDEBUG
inline void DbgLog(const wchar_t* line) {
    if (!line) return;
    // The disabled check must come FIRST. Everything below it — the UTF-8
    // conversion and the buffer append — exists only to feed a file the
    // caller has not asked us to write.
    if (!detail::TraceEnabled()) return;

    char buf[1024];
    int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, buf, (int)sizeof(buf),
                                nullptr, nullptr);
    if (n <= 0) return;

    detail::TraceState& t = detail::Trace();
    std::lock_guard<std::mutex> lk(t.mtx);
    t.openLocked();
    if (t.file == INVALID_HANDLE_VALUE) return;   // unwritable %TEMP%: stay silent
    t.buf.append(buf, (size_t)n - 1);
    t.buf.push_back('\n');
    // Coalesce: one WriteFile per block instead of two per line. A full
    // layout pass of trace lines now costs one syscall rather than hundreds.
    if (t.buf.size() >= 32768) t.flushLocked();
}
#else
// Release: inlined away to nothing — zero overhead, zero file handle.
inline void DbgLog(const wchar_t*) {}
#endif

// ───────────────────── helpers (file-local) ─────────────────────

namespace detail {

// MinGW's <windows.h> doesn't expose SetProcessDpiAwarenessContext or
// GetDpiForSystem unless we ask for the latest SDK headers. Provide thin
// fallbacks so the rest of the code can be source-agnostic.
#ifndef _WIN32_WINNT_WIN10
#  define _WIN32_WINNT_WIN10 0x0A00
#endif
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#  define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((DPI_AWARENESS_CONTEXT)-4)
#endif

// Resolve a function pointer by name. Goes via a void* intermediate so
// the (legal-but-noisy under -Wcast-function-type) reinterpret cast
// happens inside this one helper rather than at every caller site.
//
// GetModuleHandleW only finds a module that is ALREADY loaded. A DLL that
// no symbol of is referenced is NOT loaded just because it appears on the
// link line — the linker's --as-needed drops such an import dependency.
// That is exactly the case for the two DLLs the SDK reaches for:
//
//   * uxtheme.dll — SetWindowTheme. Nothing references a uxtheme symbol,
//     so it was never loaded, so GetModuleHandleW returned NULL and
//     SetWindowTheme was NEVER called. The SDK's "modern visual style"
//     code was dead: every control kept whatever theme comctl32 picked
//     by default, and ApplicationOptions::visualStyles had no effect
//     whatsoever.
//
//   * shcore.dll — GetDpiForMonitor. Same story: the pointer was NULL,
//     so the DPI fell back to GetDeviceCaps(LOGPIXELSX), which reports
//     the SYSTEM dpi, not the MONITOR's. On a machine whose display is
//     not at 96 dpi that is precisely the mismatch that makes every
//     text label clipped — the failure the surrounding comments warn
//     about at length.
//
// So the module is loaded on demand. LOAD_LIBRARY_SEARCH_SYSTEM32 keeps
// the lookup out of the application directory, so a rogue uxtheme.dll
// sitting next to the executable cannot be picked up. The reference is
// deliberately kept: the returned function pointer may outlive this
// call, and unloading the DLL underneath it would be a crash.
template<class Fn>
inline Fn GetProcFn(const wchar_t* moduleName, const char* procName) {
    HMODULE h = GetModuleHandleW(moduleName);
    if (!h) {
        h = ::LoadLibraryExW(moduleName, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!h) {
            // LOAD_LIBRARY_SEARCH_SYSTEM32 needs Win7+ with KB2533623.
            // On anything older, fall back to the default search order.
            h = ::LoadLibraryW(moduleName);
        }
        if (!h) return nullptr;
    }
    return reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(h, procName)));
}

inline int  gDpi() { // current process DPI
    typedef UINT (WINAPI *GDFS)(void);
    static GDFS p = GetProcFn<GDFS>(L"user32.dll", "GetDpiForSystem");
    if (p) return (int)p();
    HDC dc = GetDC(nullptr);
    int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return dpi;
}

// The DPI scale factor (detail::g_dpiScale) and the DipToPx / PxToDip
// helpers live next to the widget declarations that use them.

// The primary display.
//
// EnumDisplayMonitors reports the monitors in the order the system
// enumerates them, and MONITORINFOF_PRIMARY marks the one the shell
// considers primary — which is NOT necessarily the first one reported.
// The fallback covers a headless / RDP session where no monitor claims
// the primary flag.
inline HMONITOR PrimaryMonitor() {
    HMONITOR mon = nullptr;
    EnumDisplayMonitors(nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT, LPARAM data) -> BOOL {
            MONITORINFO mi; mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(m, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY)) {
                *reinterpret_cast<HMONITOR*>(data) = m;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&mon));
    if (!mon) {
        const POINT ptZero{ 0, 0 };
        mon = MonitorFromPoint(ptZero, MONITOR_DEFAULTTOPRIMARY);
    }
    return mon;
}

// RichEdit platform shims come from the #include <richedit.h> at the top of
// this file (outside any namespace): the SDK relies on MSFTEDIT_CLASS /
// CHARFORMAT2W being defined by the system header.

// Stock-icon helper
inline HICON StockIconHandle(StockIcon s) {
    LPCTSTR id = nullptr;
    switch (s) {
    case StockIcon::Info:     id = IDI_INFORMATION; break;
    case StockIcon::Warning:  id = IDI_WARNING; break;
    case StockIcon::Error:    id = IDI_ERROR; break;
    case StockIcon::App:      id = IDI_APPLICATION; break;
    case StockIcon::Question: id = IDI_QUESTION; break;
    default: return nullptr;
    }
    // Pick the icon size that matches the current system DPI and
    // the Label's layout-box size. The right answer is:
    //   1. ask the system for the recommended icon size at the current
    //      DPI (GetSystemMetricsForDpi is the PerMonitorV2-aware variant
    //      — without it, GetSystemMetrics(SM_CXICON) returns 32 even on
    //      200% monitors because the system DPI of the calling process
    //      is still 96).
    //   2. clamp to a sensible min (16) so a 100% DPI screen still gets
    //      a usable icon.
    //   3. snap to the nearest pre-rendered size that user32.dll
    //      actually ships (16/24/32/48/256) — LoadImage will downscale
    //      from a larger size cleanly but won't upscale a smaller one
    //      sharper, so picking the smallest size >= target is the
    //      correct direction.
    int cx = 32;
    typedef int (WINAPI *GSMFD)(int, UINT);
    static GSMFD pGSMFD = detail::GetProcFn<GSMFD>(L"user32.dll", "GetSystemMetricsForDpi");
    if (pGSMFD) cx = pGSMFD(SM_CXICON, (UINT)detail::gDpi());
    else        cx = GetSystemMetrics(SM_CXICON);
    if (cx < 16) cx = 16;
    // Snap up to the nearest pre-rendered size user32.dll ships
    static const int sizes[] = { 16, 24, 32, 48, 64, 128, 256 };
    for (int sz : sizes) { if (sz >= cx) { cx = sz; break; } }
    return (HICON)LoadImageW(nullptr, id, IMAGE_ICON, cx, cx, LR_SHARED);
}

// ───────────────────── Shell stock icons for toolbars ─────────────────────
//
// A toolbar button draws its picture from the image list ATTACHED to the
// toolbar: TBBUTTON::iBitmap is an index into that list, not a resource id
// and not a bitmap handle. Attaching no image list (or attaching one whose
// images are unrelated) means the button draws nothing.
//
// The classic "STD_*" indices (STD_FILEOPEN, STD_PRINT, ...) belong to the
// comctl32 standard bitmaps. Those bitmaps are NOT loadable on modern
// Windows — comctl32.dll v6 exposes no RT_BITMAP resources — so the indices
// are dead weight: they address nothing.
//
// The replacement is the SHELL's stock icon set, which IS available on every
// Windows Vista+ machine and is DPI-aware by construction:
//
//   SHGetStockIconInfo(SIID_xxx, SHGSI_ICON, &sii)
//
// The returned HICON is a 32x32 shell icon. A toolbar wants a small square
// bitmap, so the icon is rendered into an off-screen 32-bit DIB and added to
// a per-toolbar image list at the requested pixel size.
//
// WHY AN IMAGE LIST AT ALL, RATHER THAN ONE HICON PER BUTTON:
// A toolbar button can only reference an index into the toolbar's image
// list. There is no per-button image handle. So every distinct icon a
// toolbar shows has to exist in that list.

// The shell stock icon id for an SDK StockIcon value.
//
// The SDK's StockIcon enum describes a MEANING ("this is an info badge"),
// while the shell's set describes an OBJECT TYPE ("this is a document").
// The mapping below picks the closest shell icon for each SDK value.
//
// The shell's stock set has NO undo/redo/cut/copy/paste icons and no
// question icon, so those SDK values map onto the closest thing the shell
// does have: a document for the clipboard-ish actions, and the help icon
// for the question mark.
//
// Returns SIID_INVALID when the SDK value has no sensible shell equivalent.
inline SHSTOCKICONID ShellStockIconId(StockIcon s) {
    switch (s) {
    case StockIcon::Info:     return SIID_INFO;
    case StockIcon::Warning:  return SIID_WARNING;
    case StockIcon::Error:    return SIID_ERROR;
    case StockIcon::Question: return SIID_HELP;
    case StockIcon::App:      return SIID_APPLICATION;
    case StockIcon::Search:   return SIID_FIND;
    case StockIcon::Print:    return SIID_PRINTER;
    case StockIcon::Undo:     return SIID_RENAME;      // no shell undo icon
    case StockIcon::Redo:     return SIID_RENAME;      // no shell redo icon
    case StockIcon::Cut:      return SIID_DOCNOASSOC;  // no shell cut icon
    case StockIcon::Copy:     return SIID_DOCASSOC;    // no shell copy icon
    case StockIcon::Paste:    return SIID_DOCASSOC;    // no shell paste icon
    case StockIcon::Delete:   return SIID_DELETE;
    default: return SIID_INVALID;
    }
}

// The pixel size a toolbar icon should be rendered at.
//
// A toolbar's icon size follows the SMALL ICON metric of the display the
// toolbar is on, scaled by the current DPI. 16 logical px is the classic
// toolbar icon size; at 225% that becomes 36 physical px, which is what a
// native toolbar uses on such a display.
//
// The metric is fetched with GetSystemMetricsForDpi — the Per-Monitor-V2
// aware variant. Plain GetSystemMetrics(SM_CXSMICON) answers for the SYSTEM
// dpi, so on a machine whose system dpi differs from the monitor the window
// is on, the icons come out at the wrong size.
//
// The DPI handed to it is the MONITOR's, because that is the scale the rest
// of the SDK lays out against (detail::Scale()).
//
// The result is clamped to 16..64 physical px: below 16 the glyphs turn to
// mush, and above 64 a toolbar row stops looking like a toolbar.
inline int ToolbarIconPx() {
    typedef int (WINAPI *GSMFD)(int, UINT);
    static GSMFD pGSMFD = GetProcFn<GSMFD>(L"user32.dll", "GetSystemMetricsForDpi");
    int px = 0;
    if (pGSMFD) {
        const UINT dpi = (UINT)std::lround(96.0 * Scale());
        px = pGSMFD(SM_CXSMICON, dpi);
    }
    if (px <= 0) {
        // No Per-Monitor-V2 metric (or it failed): fall back to the system
        // metric, scaled by the monitor's scale.
        px = (int)std::lround((double)GetSystemMetrics(SM_CXSMICON) * Scale());
    }
    if (px < 16) px = 16;
    if (px > 64) px = 64;
    return px;
}

// The pixel size of a toolbar BUTTON.
//
// A button is a little larger than the icon it holds, so the row has some
// breathing room. Native toolbars use roughly iconSize + 2*buttonMargin,
// where buttonMargin scales with the DPI too.
inline int ToolbarButtonPx(int iconPx) {
    int margin = (int)std::lround(iconPx * 2.0 / 16.0);   // ~2 DIPs at 100%
    if (margin < 2) margin = 2;
    return iconPx + margin;
}

// Build an image list holding one image per distinct StockIcon, and return
// the index of each icon in it.
//
// The image list is created with ILC_COLOR32 so the alpha channel of the
// shell icons survives — a 4-bit image list would quantise the icons to
// 16 colours and turn the smooth shell glyphs into mud.
//
// Icons are DE-DUPLICATED: two buttons using the same StockIcon share one
// image, and the returned map points both at it.
//
// The caller owns the returned image list and must destroy it.
inline HIMAGELIST BuildToolbarImageList(const std::vector<StockIcon>& icons,
                                         int cx, int cy,
                                         std::unordered_map<StockIcon, int>& index) {
    index.clear();
    if (icons.empty() || cx <= 0 || cy <= 0) return nullptr;

    HIMAGELIST il = ImageList_Create(cx, cy, ILC_COLOR32,
                                     (int)icons.size() + 1, (int)icons.size() + 1);
    if (!il) return nullptr;

    for (StockIcon s : icons) {
        if (s == StockIcon::None) continue;
        if (index.count(s)) continue;   // already added

        SHSTOCKICONID sid = ShellStockIconId(s);
        HICON icon = nullptr;
        bool owned = false;

        if (sid != SIID_INVALID) {
            SHSTOCKICONINFO sii{};
            sii.cbSize = sizeof(sii);
            // SHGSI_ICON is the flag that asks for the icon handle.
            // (SHIL_* are size selectors used by a different API and are
            // rejected here with E_INVALIDARG.)
            if (SUCCEEDED(SHGetStockIconInfo(sid, SHGSI_ICON, &sii)) && sii.hIcon) {
                icon = sii.hIcon;
                owned = true;      // SHGetStockIconInfo hands back an owned icon
            }
        }

        if (!icon) {
            // The shell icon is unavailable (older shell, or the icon
            // resource is missing). Fall back to the user32 stock icon,
            // which always exists.
            LPCWSTR id = nullptr;
            switch (s) {
            case StockIcon::Info:     id = IDI_INFORMATION; break;
            case StockIcon::Warning:  id = IDI_WARNING;      break;
            case StockIcon::Error:    id = IDI_ERROR;        break;
            case StockIcon::Question: id = IDI_QUESTION;     break;
            case StockIcon::App:      id = IDI_APPLICATION;  break;
            default: break;
            }
            if (id) {
                // LoadImage without LR_SHARED returns an icon the caller owns.
                icon = (HICON)LoadImageW(nullptr, id, IMAGE_ICON, cx, cy, 0);
                owned = true;
            }
        }

        if (!icon) continue;

        // ImageList_AddIcon copies the icon into the list at the list's own
        // size, preserving the alpha channel (verified against the shell
        // stock icons at several sizes).
        int idx = ImageList_AddIcon(il, icon);
        if (owned) DestroyIcon(icon);
        if (idx >= 0) index[s] = idx;
    }

    if (index.empty()) {
        ImageList_Destroy(il);
        return nullptr;
    }
    return il;
}

// Walk the widget tree depth-first, calling f(Widget&).
template<class F> void Walk(Widget* w, F&& f) {
    if (!w) return;
    f(*w);
    for (auto& c : w->children) Walk(c.get(), std::forward<F>(f));
}

// Deep walk: same as Walk but also recurses into "container body" fields
// (TabControl::tabs[i].body, GroupBox_::body, ScrollView_::body, Rebar_::bands,
// Pager_::content) that aren't reachable via the standard children vector.
// Needed because OnCreate/OnSync must reach every widget, even ones hidden
// behind a custom container field.
template<class F> void WalkDeep(Widget* w, F&& f) {
    if (!w) return;
    f(*w);
    for (auto& c : w->children) WalkDeep(c.get(), std::forward<F>(f));
    if (wcscmp(w->kind(), L"TabControl") == 0) {
        auto* tc = static_cast<TabControl_*>(w);
        for (auto& tp : tc->tabs) if (tp.body) WalkDeep(tp.body.get(), std::forward<F>(f));
    } else if (wcscmp(w->kind(), L"GroupBox") == 0) {
        auto* gb = static_cast<GroupBox_*>(w);
        if (gb->body) WalkDeep(gb->body.get(), std::forward<F>(f));
    } else if (wcscmp(w->kind(), L"ScrollView") == 0) {
        auto* sv = static_cast<ScrollView_*>(w);
        if (sv->body) WalkDeep(sv->body.get(), std::forward<F>(f));
    } else if (wcscmp(w->kind(), L"Rebar") == 0) {
        auto* rb = static_cast<Rebar_*>(w);
          // RebarBand.child is the per-band widget.
        for (auto& band : rb->bands) if (band.child) WalkDeep(band.child.get(), std::forward<F>(f));
    } else if (wcscmp(w->kind(), L"Pager") == 0) {
        auto* pg = static_cast<Pager_*>(w);
        if (pg->content) WalkDeep(pg->content.get(), std::forward<F>(f));
    }
}

// Destroy the native windows of a widget subtree.
//
// The Application owns the native windows and destroys them at teardown, so
// a widget tree that is DISCARDED (a tab body replaced, a rebar band
// removed) leaves its windows behind: they stay in the window tree, stay
// visible, and are never painted again because nothing routes messages to
// them. They then float over whatever replaced them.
//
// This destroys them explicitly and clears the widgets' handles, so the
// stale handles are never used.
//
// The windows are destroyed BOTTOM-UP: a parent's DestroyWindow destroys its
// children too, so destroying a child first and then the parent is safe,
// while destroying the parent first would leave the children's handles
// pointing at already-dead windows.
inline void DestroySubtreeWindows(Widget* root) {
    if (!root) return;
    // Collect first: the walk mutates the tree (clearing `hwnd` does), and
    // the collection has to be deepest-first.
    std::vector<Widget*> deepest;
    WalkDeep(root, [&](Widget& cw) { deepest.push_back(&cw); });
    // WalkDeep is pre-order (parents before children), so the reverse is
    // children-before-parents.
    for (auto it = deepest.rbegin(); it != deepest.rend(); ++it) {
        Widget* cw = *it;
        if (cw->hwnd) {
            ::DestroyWindow(cw->hwnd);
            cw->hwnd = nullptr;
        }
    }
}

// Collect every native window owned by a widget subtree.
//
// A container's content lives in a dedicated field (GroupBox::body, a
// TabControl's page bodies, ScrollView::body, Rebar bands, Pager::content)
// rather than in `children`, so the collection has to be a DEEP walk.
//
// A ScrollView is the odd one out: it owns TWO windows (the viewport and
// the scroll bar) and NEITHER of them is its `hwnd`, so they have to be
// added explicitly — otherwise a ScrollView's viewport would survive the
// body it belonged to.
inline void CollectSubtreeWindows(Widget* root, std::vector<HWND>& out) {
    WalkDeep(root, [&](Widget& cw) {
        if (cw.hwnd) out.push_back(cw.hwnd);
        if (cw.kind() && wcscmp(cw.kind(), L"ScrollView") == 0) {
            auto* sv = static_cast<ScrollView_*>(&cw);
            if (sv->viewport) out.push_back(sv->viewport);
            if (sv->bar) out.push_back(sv->bar);
        }
    });
}

    // Bring a container's body in line with what the caller assigned.
    //
    // `rec` is the container's body record (by reference, so it can be
    // updated in place) and `host` is the native window the body's widgets
    // are parented to.
    //
    // Returns true if the body was replaced and the windows were re-created.
    //
    // The container itself is passed in as well, because a replacement has
    // to trigger a layout pass: the replacement is discovered HERE, during
    // the SYNC pass, which runs AFTER the layout pass — so the new body
    // was never measured or arranged.
    //
    // Declared here and defined further down, next to CreateSubtree, which it
    // needs.
    inline bool RefreshBodyWindows(detail::BodyWindowRecord& rec, Widget* body,
                                    HWND host, HINSTANCE hi, Widget* container = nullptr);

// Deep walk for the SYNC pass: like WalkDeep, but does NOT descend into a
// ScrollView's body.
//
// Every other container lets the generic walk position its body widgets, so
// syncing the body from the container's own OnSync as well would sync each
// body widget TWICE per pass. For a ScrollView that is not just wasteful:
// its OnSync runs the whole body's OnSync inside one
// BeginDeferWindowPos/EndDeferWindowPos batch precisely so the children move
// atomically, and a second independent pass afterwards would undo that
// guarantee and repaint the subtree again.
//
// So the ScrollView owns its body (below), and this walk stops at it. The
// walk still DESCENDS into a ScrollView to reach the container itself and any
// plain `children`, which is what keeps nested containers working.
//
// The OnAfterSync pass deliberately uses the plain WalkDeep: visibility must
// reach every widget exactly once, including the ScrollView's body.
template<class F> void WalkDeepSync(Widget* w, F&& f) {
    if (!w) return;
    f(*w);
    for (auto& c : w->children) WalkDeepSync(c.get(), std::forward<F>(f));
    if (wcscmp(w->kind(), L"TabControl") == 0) {
        auto* tc = static_cast<TabControl_*>(w);
        for (auto& tp : tc->tabs) if (tp.body) WalkDeepSync(tp.body.get(), std::forward<F>(f));
    } else if (wcscmp(w->kind(), L"GroupBox") == 0) {
        auto* gb = static_cast<GroupBox_*>(w);
        if (gb->body) WalkDeepSync(gb->body.get(), std::forward<F>(f));
    } else if (wcscmp(w->kind(), L"ScrollView") == 0) {
        // Deliberately NOT descending into body — see above. The ScrollView's
        // own OnSync syncs it.
    } else if (wcscmp(w->kind(), L"Rebar") == 0) {
        auto* rb = static_cast<Rebar_*>(w);
        for (auto& band : rb->bands) if (band.child) WalkDeepSync(band.child.get(), std::forward<F>(f));
    } else if (wcscmp(w->kind(), L"Pager") == 0) {
        auto* pg = static_cast<Pager_*>(w);
        if (pg->content) WalkDeepSync(pg->content.get(), std::forward<F>(f));
    }
}

// ── Container chrome metrics (user-DIPs) ──
// Centralised so the measure pass and the arrange pass in layoutRoot agree.

// BS_GROUPBOX: title strip (~8) + top/bottom breathing room.
// kGroupBoxChrome is the TOTAL vertical chrome the GroupBox consumes (top
// inset to clear the caption + the bottom breathing room). kGroupBoxChromeTop
// is only the top portion reserved for the caption.
//
// The top inset is MEASURED, not guessed. Rendering a BS_GROUPBOX into a
// DIB and scanning it pixel by pixel (at 216 DPI, i.e. a 2.25x scale) shows
// the caption's ink spanning 4.9..15.6 DIP below the frame's top line. The
// old 16 DIP top inset therefore left only 0.4 DIP between the bottom of
// the caption and the top of the body — the title looked pasted onto the
// control below it. 24 DIP leaves a comfortable ~8 DIP gap.
constexpr double kGroupBoxChromeTop = 24.0;   // clears the title strip
constexpr double kGroupBoxChrome     = 32.0;   // top + bottom, total
constexpr double kGroupBoxSideInset  = 8.0;    // horizontal inset, both sides

// SysTabControl32: content area inset that Win32 reserves around the page
// body. `kTabBodyInsetT` must be at least as large as the tab strip
// height set via TCM_SETITEMSIZE in TabControl_::OnCreate, or the first
// row of page content paints under the selected tab.
constexpr double kTabBodyInsetL = 8.0;    // left
constexpr double kTabBodyInsetT = 32.0;   // top — clears the tab strip
constexpr double kTabBodyInsetR = 8.0;    // right
constexpr double kTabBodyInsetB = 8.0;    // bottom

// The BODY box of a container — the box its content actually lives in.
//
// A container that owns a body (GroupBox, TabControl) draws its chrome
// around that body: the group box's frame and caption, the tab control's
// tab strip. The content box is the container's own box minus that chrome.
//
// The SAME formula has to be used by the measure pass (which measures the
// body against it) and by the arrange pass (which places the body in it).
// If the two use different numbers, a body that sizes itself relative to
// the box it is offered gets two different answers, and the layout the
// container measured is not the layout it displays.
//
// These two helpers are the single authority for that geometry. The
// `detail::` constants are the same ones the arrange path reads, so the
// two cannot drift apart.
inline Size GroupBoxBodyBox(double selfW, double selfH) {
    return { std::max(1.0, selfW - 2 * kGroupBoxSideInset),
             std::max(1.0, selfH - kGroupBoxChrome) };
}

inline Size TabBodyBox(double selfW, double selfH) {
    return { std::max(1.0, selfW - kTabBodyInsetL - kTabBodyInsetR),
             std::max(1.0, selfH - kTabBodyInsetT - kTabBodyInsetB) };
}

// The LAYOUT PASS generation.
//
// A container's body is measured once in the container's own OnMeasure and
// again in the arrange pass — and the second measurement is only needed
// when the box the body is placed in differs from the box the container's
// OnMeasure used. See MeasureBodyInBox below.
//
// The "has this body already been measured against this box?" record has
// to be scoped to ONE layout pass, because a body has to be re-measured on
// every pass: its CONTENT can change (a label's text, a list's rows)
// without its box changing at all.
//
// This counter is bumped once per layout pass, so a record from an earlier
// pass never matches and the body is measured again.
inline thread_local unsigned g_layoutPass = 0;
inline unsigned LayoutPassGeneration() { return g_layoutPass; }
inline void BeginLayoutPass() { ++g_layoutPass; }
// Measure a container's body against the box it is about to be PLACED in.
//
// The body has to be measured against its FINAL box, not against the box
// the parent offered — see §4.8.2. But the container's own OnMeasure
// already measured it once, against the offered box, and when the two
// boxes are the SAME (the container's size was already known) measuring
// again is the duplicate measurement §4.8.1 forbids.
//
// So: measure only when the box actually changed. The widget records the
// box it was last measured against, and this helper compares.
//
// The record is scoped to ONE LAYOUT PASS. A body has to be re-measured
// on every pass — its content can have changed (a label's text, a list's
// rows) without its box changing at all, and a cached measurement would
// leave it sized for the PREVIOUS content. So the pass generation is
// part of the record, and a new pass starts a new generation.
//
// This is the single place that rule is implemented, so the GroupBox and
// the layoutRoot body-task pass cannot disagree about it.
inline void MeasureBodyInBox(Widget* body, Size box) {
    if (!body) return;
    if (body->measuredBoxValid_ &&
        body->measuredBoxPass_ == detail::LayoutPassGeneration() &&
        std::fabs(body->measuredBox_.w - box.w) < 0.001 &&
        std::fabs(body->measuredBox_.h - box.h) < 0.001) {
        return;   // already measured against this exact box, this pass
    }
    body->OnMeasure(box);
    body->measuredBox_ = Rect{ 0.0, 0.0, box.w, box.h };
    body->measuredBoxPass_ = detail::LayoutPassGeneration();
    body->measuredBoxValid_ = true;
}

// Forget a body's record of the box it was measured against.
//
// A body that is REPLACED at runtime, or whose container changed size
// outside the layout pass, must not be answered from a stale record.
inline void ForgetBodyMeasureBox(Widget* body) {
    if (!body) return;
    body->measuredBoxValid_ = false;
}

// The height of a plain text row, in DIPs.
//
// Several controls that show a single line of text (Label, Checkbox,
// Radio) size themselves to this, and it is the same value the Windows
// common controls use for a one-line static. It is a named constant so
// the three users cannot drift apart.
constexpr double kTextRowHeight = 20.0;

// The height of a framed label (SS_ETCHEDFRAME and friends). The frame
// needs two more pixels than a plain text row.
constexpr double kFramedRowHeight = 24.0;

// The height of the menu strip the window manager reserves above the
// client area when the window has a menu.
constexpr double kMenuStripHeight = 20.0;

// ── Shared stack-space accounting ──
//
// VStack/HStack/Grid all need the same quantity: "how much total gap do I
// owe". The per-child gap is just `spacing` itself, so the budget only has
// to carry the total.

struct GapBudget {
    double total = 0.0;  // space consumed by ALL gaps

    // `visibleCount` counts only children that will actually be placed;
    // hidden children must not contribute a gap or the row ends up with a
    // phantom gap the cursor then walks through.
    static GapBudget Make(int visibleCount, double spacing) {
        if (visibleCount < 2) return { 0.0 };
        return { spacing * (double)(visibleCount - 1) };
    }
};

} // namespace detail

// ───────────────────── Widget helpers ─────────────────────
//
// `SyncPosAndEnable()` is the body of every widget's `OnSync()`: position
// the HWND at `bounds_` and flip the enabled state. The widget subclasses
// extend it with whatever extra Win32 messages their control needs
// (TBM_SETPOS, PBM_SETPOS, etc.) but the boring SetWindowPos+EnableWindow
// pair lives in one place.

// Position an HWND from a DIP rectangle. Several widgets need this with a
// rectangle that is NOT their own bounds_ (a container's viewport, a
// scroll gutter, an IpAddress's host window).
//
// A zero/negative width or height would be rejected by SetWindowPos, so
// it is clamped to 1 pixel.
inline void SetWindowPosDip(HWND h, const Rect& r) {
    if (!h) return;
    // Route through detail::ToPx so there is exactly ONE DIP->px conversion
    // rule in the SDK. A second hand-rolled copy here is how the position and
    // the size drift apart: see the comment on ToPx for the 1px overlap this
    // used to cause between adjacent controls at fractional scales.
    const detail::RectPx p = detail::ToPx(r);
    SetWindowPos(h, nullptr, p.x, p.y, p.w, p.h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

// Create a child window at a DIP rectangle.
//
// CreateWindowExW takes its position and size in PHYSICAL pixels, while
// every widget works in DIPs. Routing every widget's OnCreate through
// this helper means the conversion is stated once — the previous form
// spelled the four multiplications out at each of the ~24 call sites,
// where a missing factor on ONE axis produced a correctly-sized widget
// in the wrong place.
//
// The width and height are clamped to at least one pixel: CreateWindowExW
// treats a zero width as "no size", and the layout engine can legitimately
// measure a widget to zero before it is given any space.
inline HWND CreateWindowDip(DWORD exStyle, const wchar_t* cls, const wchar_t* text,
                             DWORD style, const Rect& r, HWND parent, HINSTANCE hi) {
    const detail::RectPx p = detail::ToPx(r);
    return CreateWindowExW(exStyle, cls, text, style, p.x, p.y, p.w, p.h,
                           parent, nullptr, hi, nullptr);
}

inline void Widget::SyncPosAndEnable() {
    if (!hwnd) return;
    SetWindowPosDip(hwnd, bounds_);
    EnableWindow(hwnd, enabled);
    SyncOwnVisibility();
    SyncAcceptFiles();
}

// The single authority for "push this widget's OWN `visible` flag onto its
// native window".
//
// Every OnSync must go through this — either by calling SyncPosAndEnable()
// (which calls it for you) or by calling it directly when the widget
// positions itself for some reason (a composite with a host window, a
// control whose box is not `bounds_`).
//
// Witness: ComboBox_ and IpAddress_ hand-rolled their SetWindowPos +
// EnableWindow pair and therefore never applied `visible` at all. The
// layout engine would give the hidden widget no space, while its native
// window stayed on screen and kept painting over its neighbours.
//
// The `visibleApplied_` cache is what makes this cheap: ShowWindow is only
// issued when the state actually CHANGED. Re-issuing SW_SHOW on every sync
// would fight the TabControl's own show/hide pass and make hidden tab
// bodies flicker on each layout.
inline void Widget::SyncOwnVisibility() {
    if (!hwnd) return;
    if (visibleApplied_ == visible) return;
    ShowWindow(hwnd, visible ? SW_SHOW : SW_HIDE);
    visibleApplied_ = visible;
}

// Push the drop-target state onto the native window.
//
// DragAcceptFiles is a two-sided switch: DragAcceptFiles(hwnd, FALSE)
// unregisters the window as a drop target. The SDK used to call it with
// TRUE only, at creation time, so a widget whose `acceptFiles` flag was
// switched off after the fact stayed registered with the shell — the
// cursor still showed the "drop here" arrow over it and Explorer still
// delivered WM_DROPFILES to it, which the SDK then discarded.
//
// The cache keeps the call off the hot path: DragAcceptFiles is only
// issued when the state actually CHANGED.
inline void Widget::SyncAcceptFiles() {
    if (!hwnd) return;
    if (acceptFilesApplied_ == acceptFiles) return;
    ::DragAcceptFiles(hwnd, acceptFiles ? TRUE : FALSE);
    acceptFilesApplied_ = acceptFiles;
}
inline void Widget::SyncInvalidate() {
    if (!hwnd) return;
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

// Re-run measure + arrange + sync for the window this widget lives in.
//
// A widget whose OnMeasure depends on its content (Label, Checkbox,
// Radio, ...) was measured with the content it had at the time. When the
// content changes afterwards, the control keeps the OLD size and the new
// content is clipped — a Label that grew from "" to "selected: Gamma"
// stayed 8 DIPs wide and showed only "se".
//
// So any content change has to be followed by a layout pass. The pass is
// cheap (one measure + arrange + sync over the window's tree) and only
// runs when the widget is actually in a live tree.
inline void Widget::requestRelayout() {
    Application* app = owner_;
    if (!app) return;
    // owner_ is set when the widget's HWND is registered, which only
    // happens for widgets in a live tree.
    if (!hwnd) return;
    app->relayout(this);
}

// A widget's destructor unregisters its HWND from the Application that
// owns it.
//
// Without this, destroying a widget while its native window is still
// alive leaves a dangling `Widget*` in the Application's HWND map, and
// the next message for that window is dispatched to freed memory.
//
// The ordering problem is the common case, not an exotic one: the Window
// owns the widget tree and the Application owns the native windows, and
// they are usually declared like this —
//
//     Application app;
//     Window      window;      // destroyed FIRST
//
// so the tree is freed while the top-level HWND and all of its children
// are still alive.
//
// The HWND itself is NOT destroyed here: the Application owns the native
// windows and destroys them in its own destructor, which is the only
// place that knows the correct order (tooltip first, then the window).
inline Widget::~Widget() {
    // Unregister the handle we registered under, which is not always `hwnd`:
    // a widget with no native window of its own (ScrollView) registers a
    // child window instead, and `hwnd` stays null. Testing `hwnd` alone left
    // those entries in the Application's maps forever; the next
    // ~Application sweep then wrote through the freed Widget*.
    if (owner_ && registeredHwnd_) owner_->unregisterHWND(registeredHwnd_);
    // The children are destroyed by the container's own destructor, but a
    // widget that owns its body through a unique_ptr (GroupBox, ScrollView,
    // Pager, Rebar) has to let the body unregister itself first — and the
    // body is destroyed by the member's destructor, which runs AFTER this
    // body. Destroying the children explicitly here is therefore wrong.
    // What matters is only that the HWND stops being routable, which the
    // unregister above has already achieved.
    hwnd = nullptr;}

// ───────────────────── Application ─────────────────────

// Each thread keeps its current `Application*` here so AppWndProc can
// route messages to the right instance without having to thread the
// pointer through CreateWindowExW. Two Applications on different threads
// (e.g. a worker that opens a popup) each get their own routing without
// touching the other's state.
namespace detail { inline thread_local Application* g_currentApp = nullptr; }

// The Win that is CURRENTLY being created.
//
// CreateWindowExW fires WM_CREATE synchronously, and at that moment the
// new window's Win entry is in app.windows but its `hwnd` field is still
// null. The WndProc used to find it by taking the FIRST entry with a
// null hwnd — which is wrong as soon as a window is created twice: a
// previously closed window has had its hwnd cleared (see WM_DESTROY), so
// it would be picked instead of the one being created, and the new
// window would be attached to the dead one's widget tree.
//
// This pointer makes the lookup exact. It is set around the
// CreateWindowExW call and cleared immediately after, so it is only
// non-null while a window is being born.
namespace detail { inline thread_local Application::Win* g_creatingWin = nullptr; }


// The density metrics of the running Application.
//
// A widget that was constructed before its Application existed still has
// to resolve its inherited spacing, so this falls back to the built-in
// Comfortable defaults rather than returning a null reference.
inline const DensityMetrics& ActiveMetrics() {
    static const DensityMetrics kDefaults = MetricsFor(Density::Comfortable);
    Application* app = detail::g_currentApp;
    if (!app) return kDefaults;
    return app->metrics;
}


// ───────────────────── text measurement ─────────────────────
//
// Several widgets (Label, Button, Checkbox, Radio, and the IpAddress
// octet fields) need to know how wide a piece of text will be. These two
// helpers are the single authority:
//
//   * MeasureTextPx  — the raw pixel size of a string in the font the
//     widget will actually render with.
//   * MeasureTextDip — the same, expressed in user-DIPs (96-DPI units),
//     which is what every layout value in this SDK is expressed in.
//
// The font used is the Application's `defaultFont`, created by
// MakeDefaultFont() at the process/monitor DPI. The stock
// DEFAULT_GUI_FONT is a SYSTEM font scaled by the machine's system-DPI
// setting, not by the per-monitor DPI this process runs at, so measuring
// with it under-reports widths and makes labels overflow their boxes.
namespace detail {
    // The font that text measurement should use.
    //
    // A control renders its text with the font it was given via WM_SETFONT.
    // For every widget in a window that is exactly that window's
    // `windowFont` — the font created for the monitor the window lives on.
    //
    // Measurement MUST use the same font, or the measured width and the
    // rendered width disagree and the text gets clipped. The obvious
    // source — `Application::defaultFont` — is NOT that font: it is sized
    // for the *system* DPI (detail::gDpi()), while the window's font is
    // sized for the *monitor* DPI. On a machine where those differ (a
    // 100%-scaled primary display with a 150%-scaled secondary, or a
    // remote-desktop session), the measured text came out narrower than
    // the rendered text and the tail of every label was cut off.
    //
    // `layoutRoot` sets this to the window's font for the duration of the
    // layout pass, so the measurement and the rendering always agree.
    inline HFONT& MeasureFontRef() {
        static thread_local HFONT font = nullptr;
        return font;
    }
    inline HFONT UiFont() {
        if (MeasureFontRef()) return MeasureFontRef();
        if (g_currentApp && g_currentApp->defaultFont) return g_currentApp->defaultFont;
        return (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    }

    // Per-thread measurement device context.
    //
    // A measurement DC carries no state we depend on beyond the selected
    // font, and a GDI DC belongs to the thread that created it, so one
    // cached DC per thread is safe: a layout pass runs entirely on one
    // thread and nothing else ever touches this handle.
    struct TextMeasureDC {
        HDC      dc   = nullptr;   // cached device context
        HFONT    font = nullptr;   // font currently selected into `dc`
        uint64_t gen  = 0;         // font generation these extents belong to
        ~TextMeasureDC() { if (dc) DeleteDC(dc); }
    };

    // Memoized text extents.
    //
    // GetTextExtentPoint32W is a pure function of (font, string) — it does
    // not depend on the DC's other state, the window size, or anything the
    // caller can observe — so it memoizes exactly. The cache is keyed on
    // the HFONT as well as the text and is dropped wholesale when the font
    // changes, which is what makes it safe across WM_DPICHANGED: a stale
    // font would report widths for the wrong monitor.
    //
    // The entry count is bounded by the number of distinct strings the app
    // ever measures, and is flushed once it exceeds a generous cap —
    // correctness never depends on a hit.
    struct TextExtentCache {
        // text -> FULL pixel extent.
        //
        // Both cx and cy must be cached, not just the width: callers read
        // the whole SIZE, so a cache that returned cy = 0 on a hit would
        // make a widget's height depend on whether the cache happened to be
        // warm.
        std::unordered_map<std::wstring, SIZE> extent;
        size_t maxEntries = 4096;
    };
    inline TextExtentCache& ExtentCache() {
        static thread_local TextExtentCache cache;
        return cache;
    }

    inline TextMeasureDC& MeasureDC() {
        static thread_local TextMeasureDC cache;
        return cache;
    }

    // Process-wide generation counter for measurement fonts.
    //
    // The cache itself is thread_local (a GDI DC belongs to the thread that
    // created it), but font replacement is NOT thread-local: an Application
    // can be constructed on a worker thread that then publishes windows, or
    // destroyed on whichever thread tears it down. If thread A replaces the
    // app font and only thread A's cache were cleared, thread B would keep
    // serving extents measured with the font that was just deleted.
    //
    // Bumping a single shared counter makes the invalidation observable from
    // every thread: each thread compares its own recorded generation against
    // the current one on the measure path, and drops its cache the first
    // time it notices the mismatch. The check is one relaxed atomic load on
    // an uncontended variable — far cheaper than the GDI call it replaces.
    inline std::atomic<uint64_t> g_fontGeneration{ 1 };

    // Invalidate every memoized extent, in this thread and (via the
    // generation counter) in every other thread.
    //
    // Call this at every site that destroys or replaces a measurement font.
    //
    // It cannot be left to MeasureTextPx's "is the selected HFONT the one
    // we want?" check alone, because GDI RECYCLES handles: the
    // WM_DPICHANGED path deletes the old font and immediately creates a
    // replacement, and CreateFontW is quite happy to return the handle value
    // it just freed. Comparing handles would then report "unchanged" and
    // keep the stale widths measured for the previous monitor's DPI.
    //
    // There is a second, independent reason this has to deselect as well as
    // clear: MeasureTextPx leaves its font SELECTED into the cached DC, and
    // every caller of this function is about to DeleteObject that very font.
    // Win32 refuses to delete a GDI object that is selected into a DC — the
    // deletion is deferred until it is deselected — so the DC would keep
    // measuring with a font the SDK already believes is gone. Handing the DC
    // a process-owned stock font keeps the cached DC's selection from ever
    // outliving the font the SDK created.
    inline void InvalidateTextMetrics() {
        TextMeasureDC& c = MeasureDC();
        if (c.dc && c.font) {
            SelectObject(c.dc, GetStockObject(DEFAULT_GUI_FONT));
            c.font = nullptr;
        }
        ExtentCache().extent.clear();
        // Publish the invalidation to every other thread's cache. Release
        // ordering so a thread that observes the new generation is
        // guaranteed to see the font change that motivated it.
        g_fontGeneration.fetch_add(1, std::memory_order_release);
    }

    inline SIZE MeasureTextPx(const std::wstring& s) {
        TextMeasureDC& c = MeasureDC();
        if (!c.dc) {
            c.dc = CreateCompatibleDC(nullptr);
            // Out of GDI handles. Report a zero extent rather than crashing:
            // the layout engine clamps measured widths to sane minima, so a
            // control degrades to its default size instead of taking the
            // process down.
            if (!c.dc) return {};
        }
        // Cross-thread invalidation. If any thread replaced the font since we
        // last measured, this thread's extents were measured with a font
        // that no longer exists — so drop them before consulting the table.
        // This is what makes the cache safe when the Application that owns
        // the font lives on a different thread than the one laying out.
        const uint64_t gen = g_fontGeneration.load(std::memory_order_acquire);
        if (gen != c.gen) {
            ExtentCache().extent.clear();
            c.gen = gen;
        }

        // The application's font is replaced on every WM_DPICHANGED, so the
        // cached DC may still hold the previous one. Re-select whenever the
        // handle differs — measuring against a stale font silently
        // under- or over-reports every width, which is exactly the class of
        // bug this cache could otherwise introduce. Comparing handles is far
        // cheaper than a SelectObject, and a mismatch only happens on a DPI
        // change.
        HFONT want = UiFont();
        if (want != c.font) {
            SelectObject(c.dc, want);
            c.font = want;
            // Every cached width was measured in the previous font. Drop the
            // table rather than trying to re-key it: a DPI change is rare,
            // and a stale width is the exact bug class this cache exists to
            // avoid.
            ExtentCache().extent.clear();
        }

        TextExtentCache& cache = ExtentCache();
        auto it = cache.extent.find(s);
        if (it != cache.extent.end()) return it->second;

        SIZE sz{};
        GetTextExtentPoint32W(c.dc, s.c_str(), (int)s.size(), &sz);
        if (cache.extent.size() >= cache.maxEntries) cache.extent.clear();
        cache.extent.emplace(s, sz);
        return sz;
    }

    inline double MeasureTextDip(const std::wstring& s) {
        return PxToDip((double)MeasureTextPx(s).cx);
    }

    // The full extent of a string in DIPs, not just its width.
    //
    // The layout engine works in DIPs, so a widget that sizes itself from
    // the text needs BOTH dimensions converted. Using the raw pixel
    // extent for the width and the DIP height (or vice versa) produces
    // a control that is too wide on a high-DPI monitor while its text
    // is clipped vertically.
    inline Size MeasureTextDipSize(const std::wstring& s) {
        const SIZE px = MeasureTextPx(s);
        return { PxToDip((double)px.cx), PxToDip((double)px.cy) };
    }

    // The width of the vertical scrollbar of a control, in physical
    // pixels — 0 when the control is not currently showing one.
    //
    // The common controls have no portable "is the vertical scrollbar
    // visible" query: MinGW's commctrl.h does not define SIF_VERTICAL or
    // SCROLLINFO::nTrackLength (those are Windows 10+ additions), and
    // LVM_GETCOUNT is not a real message either. What IS portable is
    // the scrollbar itself: a list view with a vertical scrollbar owns
    // a child window of class "ScrollBar", and its width is exactly the
    // space the columns must not use.
    //
    // The child is found with GetWindow(hwnd, GW_CHILD) rather than
    // FindWindowEx, because the scrollbar is not guaranteed to be the
    // first child (the header is), so the siblings are walked until one
    // of the right class turns up.
    //
    // A list view can own BOTH a vertical and a horizontal scrollbar, so
    // the orientation has to be checked: the vertical one is TALL and
    // narrow, the horizontal one is WIDE and short. Only the vertical one
    // steals width from the columns — and picking the horizontal one
    // instead would shrink every column by the full width of the list
    // view.
    inline int VerticalScrollbarWidthPx(HWND parent) {
        if (!parent) return 0;
        for (HWND child = ::GetWindow(parent, GW_CHILD); child;
             child = ::GetWindow(child, GW_HWNDNEXT)) {
            wchar_t cls[32]{};
            if (!::GetClassNameW(child, cls, 32)) continue;
            if (wcscmp(cls, L"ScrollBar") != 0) continue;
            RECT r{};
            if (!::GetWindowRect(child, &r)) continue;
            const int w = r.right - r.left;
            const int h = r.bottom - r.top;
            // Vertical scrollbar: narrow and tall.
            if (w > 0 && h > w) return w;
        }
        return 0;
    }

    // Resolve the `kInherit` sentinels of a container's spacing and
    // padding against the application's density.
    //
    // The resolution is written back into the widget's own fields, so it
    // happens once and every later pass (measure, arrange, re-measure)
    // sees the same numbers. Writing back is safe because the resolved
    // value is never negative, and `ResolveMetric` only substitutes for a
    // negative input — so a second pass is a no-op.
    inline void ResolveContainerMetrics(double& spacing,
                                        double& paddingLeft, double& paddingTop,
                                        double& paddingRight, double& paddingBottom) {
        const DensityMetrics& m = ActiveMetrics();
        spacing     = ResolveMetric(spacing,     m.spacing);
        paddingLeft = ResolveMetric(paddingLeft, m.padding);
        paddingTop  = ResolveMetric(paddingTop,  m.padding);
        paddingRight= ResolveMetric(paddingRight,m.padding);
        paddingBottom=ResolveMetric(paddingBottom,m.padding);
    }

    // The same, for a container that keeps a separate horizontal and
    // vertical gap (Grid).
    inline void ResolveContainerMetrics(double& spacingX, double& spacingY,
                                        double& paddingLeft, double& paddingTop,
                                        double& paddingRight, double& paddingBottom) {
        const DensityMetrics& m = ActiveMetrics();
        spacingX    = ResolveMetric(spacingX,    m.spacing);
        spacingY    = ResolveMetric(spacingY,    m.spacing);
        paddingLeft = ResolveMetric(paddingLeft, m.padding);
        paddingTop  = ResolveMetric(paddingTop,  m.padding);
        paddingRight= ResolveMetric(paddingRight,m.padding);
        paddingBottom=ResolveMetric(paddingBottom,m.padding);
    }
}

// Containers (GroupBox and the like) use plain BUTTON-class controls as
// their HWND, and Win32 does not bubble WM_NOTIFY up a non-reflecting
// parent chain — so a SysLink click inside a GroupBox never reaches the
// top-level AppWndProc, never reaches findByHwnd(), and the handler never
// runs. Install a SetWindowSubclass forwarder on every container so it
// re-posts every WM_NOTIFY it sees up to its own parent. Dispatch at the
// top window still hits the right widget because NMHDR::hwndFrom is the
// *original* control HWND, not the GroupBox.
namespace detail {
    // The brush a container hands back for WM_CTLCOLOR*.
    //
    // A control that paints text (static text, checkbox caption, radio
    // caption, group-box title) asks its PARENT for a brush and paints its
    // own background with it before drawing the text. Win32's default
    // answer for a BUTTON-class parent is the stock COLOR_BTNFACE brush
    // (grey), which does not match the SDK's window surface — so the text
    // ends up on a visible grey rectangle.
    //
    // Every container (GroupBox, TabControl, ScrollView viewport, Rebar,
    // Pager, IpAddress row) is a real HWND that owns children, so it has
    // to answer these messages itself. The colour is the application's
    // background colour, so a caption inside a group box blends into the
    // same surface as one on the window itself.
    inline HBRUSH BackgroundBrush() {
        Application* app = g_currentApp;
        if (app && app->backgroundBrush) return app->backgroundBrush;
        return (HBRUSH)GetSysColorBrush(COLOR_WINDOW);
    }

    // The application's background COLOUR (not the brush).
    //
    // A control that paints its own background needs the colour to call
    // SetBkColor with — the brush is what the control ERASES with, the
    // colour is what the text is drawn on. With an OPAQUE background
    // mode the two have to agree, otherwise the erased rectangle and the
    // text's own background are different colours.
    inline COLORREF BackgroundColor() {
        Application* app = g_currentApp;
        if (app) return app->options.background;
        return GetSysColor(COLOR_WINDOW);
    }

    // The scroll bar TRACK colour (not the brush).
    //
    // Same reasoning as BackgroundColor(): the control erases the track
    // with the BRUSH, but the theme paints it with the BK COLOUR, so the
    // two have to agree.
    inline COLORREF ScrollTrackColor() {
        Application* app = g_currentApp;
        if (app) return app->options.scrollTrackColor;
        return GetSysColor(COLOR_SCROLLBAR);
    }

    // The brush a scroll bar's track is painted with.
    //
    // Win32's scroll bar draws the TRACK with the brush returned for
    // WM_CTLCOLORSCROLLBAR and keeps the system button colours for the
    // thumb and the arrow buttons. Handing back the window background
    // here would leave the track the window colour and only the thumb
    // grey, so the thumb's range of travel reads as part of the content
    // behind the bar.
    inline HBRUSH ScrollTrackBrush() {
        Application* app = g_currentApp;
        if (app && app->scrollTrackBrush) return app->scrollTrackBrush;
        return (HBRUSH)GetSysColorBrush(COLOR_SCROLLBAR);
    }

    // Apply the text colour for a control that paints its own caption.
    //
    // Without this the caption inherits the theme's default colour, which
    // on some themes is a grey that reads as disabled.
    inline void ApplyCaptionColor(HDC dc) {
        Application* app = g_currentApp;
        if (app) SetTextColor(dc, app->options.textColor);
    }

    inline LRESULT CALLBACK NotifyForwarderSubclassProc(
        HWND h, UINT m, WPARAM w, LPARAM l,
        UINT_PTR /*subclassId*/, DWORD_PTR /*refData*/)
    {
        // Forward BOTH WM_NOTIFY (NMHDR/*-driven controls like
        // ListView/TreeView/TabControl) and WM_COMMAND (regular controls
        // like Button/ComboBox/Edit). Without forwarding WM_COMMAND a
        // Button inside a ScrollView's viewport posts BN_CLICKED to the
        // viewport, which has no dispatcher, and the click silently
        // dies. Both kinds of messages are dispatched by AppWndProc on
        // the top window via `findByHwnd(lParam)` / `findByHwnd(nm->hwndFrom)`
        // which is invariant to which intermediate window processed
        // them last, so re-posting is safe.
        //
        // WM_HSCROLL / WM_VSCROLL join the list. A control inside a
        // container notifies its PARENT, and for a `Scrollbar` (or a `Slider`)
        // placed inside a ScrollView's viewport that parent is the STATIC
        // viewport, not the top window — so the notification stopped there
        // and never reached AppWndProc's findByHwnd dispatch. Verified: the
        // same message delivered to the viewport did nothing at all, while
        // the identical message delivered to the top window moved the
        // scrollbar. Re-posting is safe for the same reason as above —
        // dispatch keys off lParam, the original scrollbar's hwnd.
        if (m == WM_NOTIFY || m == WM_COMMAND ||
            m == WM_HSCROLL || m == WM_VSCROLL) {
            HWND parent = GetParent(h);
            if (parent) {
                return ::SendMessageW(parent, m, w, l);
            }
        }
        // WM_DRAWITEM joins the list.
        //
        // An owner-draw control notifies its DIRECT parent, and the direct
        // parent of an Image inside a GroupBox (or a ScrollView viewport, or
        // a tab page) is that container — not the top-level window, where
        // the dispatcher lives. Without forwarding, the container's
        // DefWindowProc handled the message and the image stayed blank.
        //
        // Forwarding is safe for the same reason as above: the handler
        // dispatches off DRAWITEMSTRUCT::hwndItem (the ORIGINAL control
        // HWND), not off which window processed the message last.
        if (m == WM_DRAWITEM) {
            HWND parent = GetParent(h);
            if (parent) {
                return ::SendMessageW(parent, m, w, l);
            }
        }
        // Paint the container's own background with the application's
        // background colour.
        //
        // A container HWND (GroupBox, scroll viewport, toolbar, rebar,
        // pager) is a real window with a class background brush, and the
        // stock one is COLOR_BTNFACE — grey. The container therefore
        // erased itself grey before its children painted, leaving a grey
        // block behind the content it hosts. Filling with the same brush
        // the WM_CTLCOLOR* answers hand out keeps the whole surface one
        // colour.
        if (m == WM_ERASEBKGND) {
            HDC dc = (HDC)w;
            if (!dc) return DefSubclassProc(h, m, w, l);
            RECT rc;
            GetClientRect(h, &rc);
            FillRect(dc, &rc, BackgroundBrush());
            return 1;
        }
        // Control colour messages are answered HERE, not forwarded: this
        // container is the direct parent of the control that asked, and
        // the brush it returns is the one the control paints its own
        // background with. Answering with the application's background
        // colour is what keeps a caption inside a group box (or a tab
        // page, or a scroll viewport) on the same surface as the window
        // instead of on a grey rectangle.
        //
        // The background mode matches the top window's handling: captions
        // (static / button / dialog) and text fields (edit / list box)
        // are all OPAQUE, so every control erases and repaints its own
        // rectangle. See the WM_CTLCOLORSTATIC case below for why
        // TRANSPARENT is wrong here.
        if (m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORBTN ||
            m == WM_CTLCOLOREDIT || m == WM_CTLCOLORDLG ||
            m == WM_CTLCOLORLISTBOX || m == WM_CTLCOLORSCROLLBAR) {
            HDC dc = (HDC)w;
            if (!dc) return DefSubclassProc(h, m, w, l);
            switch (m) {
            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLORBTN:
            case WM_CTLCOLORDLG:
                // OPAQUE, with the background brush returned below.
                //
                // TRANSPARENT looks tempting — the caption then shows the
                // parent's surface with no rectangle of its own. But a
                // STATIC control in TRANSPARENT mode does NOT erase its
                // own background: it only paints the glyphs. So when the
                // control is resized (which happens whenever its text
                // changes and the SDK re-measures it), the parent's
                // WM_ERASEBKGND wipes the old text out but the control
                // never paints the new text's surroundings — leaving the
                // old glyphs half-erased and holes in the middle of the
                // string. OPAQUE makes the control erase and repaint its
                // whole rectangle, which is what a text control needs.
                SetBkMode(dc, OPAQUE);
                SetBkColor(dc, BackgroundColor());
                break;
            case WM_CTLCOLOREDIT:
            case WM_CTLCOLORLISTBOX:
                SetBkMode(dc, OPAQUE);
                SetBkColor(dc, BackgroundColor());
                break;
            case WM_CTLCOLORSCROLLBAR:
                // A scroll bar paints its TRACK with this brush while the
                // thumb and the arrows use the system button colours. The
                // track is its own surface, so it gets the track colour
                // rather than the window background — otherwise only the
                // thumb is grey and the thumb's movable range blends
                // into the content behind the bar.
                SetBkMode(dc, OPAQUE);
                SetBkColor(dc, ScrollTrackColor());
                break;
            default:
                break;
            }
            if (m == WM_CTLCOLORSCROLLBAR) return (LRESULT)ScrollTrackBrush();
            ApplyCaptionColor(dc);
            return (LRESULT)BackgroundBrush();
        }
        return DefSubclassProc(h, m, w, l);
    }
    inline void InstallNotifyForwarder(HWND h) {
        if (!h) return;
        // SetWindowSubclass is IDEMPOTENT for a given (window, subclassId)
        // pair: installing the same subclass id twice on one window
        // replaces the first entry rather than adding a second one, so
        // the forwarder is guaranteed to run exactly once.
        //
        // That is why no "already installed?" bookkeeping is needed here.
        // An earlier version kept a thread_local set of HWNDs to guard
        // against double installation, but that set was a liability:
        //   * it never removed an entry, so it grew without bound over
        //     the life of a long-running app;
        //   * it keyed on the HWND VALUE, and Windows reuses HWND
        //     values, so a window created at a recycled address would
        //     be skipped — and its WM_COMMAND / WM_NOTIFY would then
        //     silently stop reaching the top window.
        SetWindowSubclass(h, NotifyForwarderSubclassProc,
            /*subclassId*/ 0x9F0B7A11, /*refData*/ 0);
    }

    // Forward a per-widget message to the top-level window.
    //
    // Two messages are delivered to the CHILD control and are swallowed
    // by its stock window procedure, so the SDK's dispatcher (which lives
    // on the top-level window) never saw them:
    //
    //   * WM_DROPFILES   — delivered to the window that called
    //     DragAcceptFiles. The stock EDIT / BUTTON / LISTBOX classes have
    //     no handler at all, so `acceptFiles` + `onDropFiles` were wired
    //     up, the control was registered as a drop target, and the drop
    //     did nothing whatsoever.
    //
    //   * WM_CONTEXTMENU — the stock classes behave DIFFERENTLY here:
    //     LISTBOX and STATIC forward it to their parent on their own, but
    //     EDIT (and RichEdit) handle it themselves and show the built-in
    //     spelling / cut-and-paste menu. So `onContextMenu` worked on
    //     some widgets and was silently dead on the text fields — the
    //     worst kind of failure, because the sample that demonstrated it
    //     used a ListBox, which happened to be the one that works.
    //
    // The subclass forwards the message to the top-level window, where
    // AppWndProc emits the signal. The child's HWND travels in lParam
    // (neither message otherwise uses lParam — the drop point comes from
    // DragQueryPoint and the context-menu point from wParam), so the
    // dispatcher knows WHICH widget the event landed on.
    //
    // The forward is a SendMessage, not a PostMessage: the DROPFILES
    // handle must be finished exactly once, and a posted message can be
    // dropped by the window being destroyed first — leaking the handle
    // and silently losing the drop.
    // A private message the forwarding subclass uses to hand a
    // swallowed per-widget event to the top-level window.
    //
    // A dedicated message id (rather than reusing WM_DROPFILES /
    // WM_CONTEXTMENU) keeps the encoding unambiguous: the dispatcher
    // then always knows that lParam is the child HWND and wParam holds
    // the event's own payload, with no guessing about which convention
    // produced the message.
    inline constexpr UINT kWidgetEventMsg = WM_APP + 0x51;

    // The original message id of the event currently being forwarded.
    //
    // It travels out of band because the message itself has only two
    // parameters, and both are already spoken for: wParam carries the
    // event's payload and lParam the receiving child's HWND (a full
    // 64-bit value on Win64 — packing the message id into the same word
    // would truncate it).
    //
    // The forward is a SendMessage, so it is dispatched synchronously
    // and the value cannot be overwritten by another event in between.
    inline thread_local UINT g_forwardedMsg = 0;

    inline LRESULT CALLBACK WidgetEventForwarderSubclassProc(
        HWND h, UINT m, WPARAM w, LPARAM l,
        UINT_PTR /*subclassId*/, DWORD_PTR /*refData*/)
    {
        if (m == WM_DROPFILES || m == WM_CONTEXTMENU) {
            // Only forward when the widget actually wants the event.
            //
            // The check happens HERE, at message time, not at
            // installation time: a handler can be connected after the
            // window was created, and it can also be disconnected
            // again. Deciding at message time is the only way to be
            // right in both directions.
            //
            // The widget is resolved from GWLP_USERDATA, which
            // Application::registerHWND writes for every widget window.
            Widget* self = reinterpret_cast<Widget*>(
                ::GetWindowLongPtrW(h, GWLP_USERDATA));
            if (self) {
                const bool wantsDrop = self->acceptFiles && !self->onDropFiles.empty();
                const bool wantsMenu = !self->onContextMenu.empty();
                if ((m == WM_DROPFILES && wantsDrop) ||
                    (m == WM_CONTEXTMENU && wantsMenu))
                {
                    // GetAncestor(GA_ROOT) climbs past every intermediate
                    // container (GroupBox body, ScrollView viewport, ...)
                    // in one step.
                    HWND top = ::GetAncestor(h, GA_ROOT);
                    if (top && top != h) {
                        // The payload is packed into wParam:
                        //   WM_DROPFILES   — the DROPFILES handle.
                        //   WM_CONTEXTMENU — the screen point, two signed
                        //     16-bit values (LOWORD = x, HIWORD = y).
                        //
                        // WM_CONTEXTMENU's own lParam carries the point,
                        // so it has to be preserved before lParam is
                        // reused for the child HWND. wParam's own meaning
                        // — the source HWND — is recovered from the child
                        // HWND instead.
                        WPARAM fw = w;
                        if (m == WM_CONTEXTMENU) {
                            const int x = (short)LOWORD(l);
                            const int y = (short)HIWORD(l);
                            fw = (WPARAM)(MAKELONG((WORD)x, (WORD)y));
                        }
                        g_forwardedMsg = m;
                        const LRESULT r =
                            ::SendMessageW(top, kWidgetEventMsg, fw, (LPARAM)h);
                        g_forwardedMsg = 0;
                        return r;
                    }
                }
            }
        }
        return DefSubclassProc(h, m, w, l);
    }

    // Install the forwarding subclass on a widget that accepts files or
    // wants context-menu notifications.
    //
    // Idempotent for the same reason InstallNotifyForwarder is: a given
    // (window, subclassId) pair replaces its previous entry.
    inline void InstallWidgetEventForwarder(HWND h) {
        if (!h) return;
        SetWindowSubclass(h, WidgetEventForwarderSubclassProc,
            /*subclassId*/ 0x9F0B7A12, /*refData*/ 0);
    }

    // Create a subtree rooted at `body` under `parent`, registering each
    // created HWND with the Application so WndProc dispatch can find it.
    //
    // Containers that host their content in a dedicated field rather than in
    // `children` (GroupBox_::body, TabControl_::tabs[i].body, Rebar bands,
    // Toolbar bands) all need this. Routing all of them through
    // registerHWND keeps one authority for the "register here" decision —
    // notably the GWLP_USERDATA write, which AppWndProc falls back to when
    // a message arrives for a window it has no map entry for.
    inline void CreateSubtree(Widget* body, HWND parent, HINSTANCE hi);
}

inline Application::Application() : Application(ApplicationOptions{}) {}

inline Application::Application(const ApplicationOptions& opts) {
    options = opts;
    metrics = MetricsFor(opts.density);
    hInst = GetModuleHandleW(nullptr);
    detail::g_currentApp = this;

    // Enable Per-Monitor V2 DPI awareness (Windows 10 1703+).
    // Without it, Windows caches a process-wide DPI from the launcher's
    // context and reports GetDpiForSystem()=96 even on a 200%-scaled 4K
    // monitor, so:
    //   * g_dpiScale stays at 1.0 → window is created at 1280x720
    //     physical pixels, occupying only 1/9 of a 4K monitor
    //   * the default font is created at 9pt @ 96DPI = 12 physical
    //     pixels, which is too small to read on a 4K panel
    // PerMonitorV2 makes Windows report the actual monitor DPI per
    // window, so the window can be scaled up and the font can be
    // created at the right physical size. The launch-time race (where the
    // cached awareness is wrong) is handled by also calling
    // SetThreadDpiAwarenessContext immediately before each
    // CreateWindowExW (see Window::show).
    //
    // `perMonitorDpi = false` opts out, for hosts that own the process's
    // DPI context themselves.
    if (opts.perMonitorDpi) {
        typedef BOOL (WINAPI *SPDAC)(DPI_AWARENESS_CONTEXT);
        SPDAC pSPDAC = detail::GetProcFn<SPDAC>(L"user32.dll", "SetProcessDpiAwarenessContext");
        if (pSPDAC) pSPDAC(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    dpi = detail::gDpi();
    // We keep a defaultFont in case a widget is created before any window
    // exists. It's a system-DPI font as best we can detect here.
    // The per-window font in Win.windowFont is the authoritative one.
    defaultFont = MakeFont(opts.font, dpi);
    // A previous Application may already have populated the memoized text
    // extents using the font it owned, which has just been deleted. Drop
    // them: the very next measurement has to run against the new font.
    detail::InvalidateTextMetrics();

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    // Enable ALL common control classes. With all ICC classes initialized,
    // Windows renders ListView, TreeView, TabControl, Toolbar and the other
    // modern controls with the current Visual Style (Win10/Win11
    // look-and-feel) instead of the flat gray Win95 fallback.
    icc.dwICC =
        ICC_ANIMATE_CLASS      |   // Animate (AVI playback)
        ICC_BAR_CLASSES         |   // Toolbar, StatusBar, Rebar, Pager
        ICC_COOL_CLASSES       |   // IE4+ rebar/ toolbar enhancements
        ICC_DATE_CLASSES        |   // DateTimePicker, MonthCalendar
        ICC_HOTKEY_CLASS       |   // Hotkey
        ICC_INTERNET_CLASSES    |   // IPAddress
        ICC_LISTVIEW_CLASSES    |   // ListView
        ICC_NATIVEFNTCTL_CLASS |   // Native font control
        ICC_PAGESCROLLER_CLASS |   // Pager
        ICC_PROGRESS_CLASS     |   // ProgressBar
        ICC_STANDARD_CLASSES    |   // Button, Edit, Static, ListBox, ComboBox, ScrollBar
        ICC_TAB_CLASSES        |   // TabControl, SysTabControl32
        ICC_TREEVIEW_CLASSES   |   // TreeView
        ICC_UPDOWN_CLASS       |   // UpDown (spin control, used by DateTimePicker)
        ICC_USEREX_CLASSES      |   // ComboBoxEx
        ICC_WIN95_CLASSES;         // legacy fallback
        // ICC_LINK_CLASS (= 0x8000) is required for SysLink (WC_LINK)
        // controls. Without it the class is not registered and
        // CreateWindowExW(L"SysLink", ...) fails with
        // ERROR_CANNOT_FIND_WND_CLASS (1407).
        icc.dwICC |= ICC_LINK_CLASS;

    // ── ComCtl32 v6 ───────────────────────────────────────────────────
    //
    // InitCommonControlsEx's dwICC says WHICH classes to register; it does
    // not choose WHICH VERSION of comctl32 provides them. Without an
    // application manifest declaring the v6 common-controls dependency, the
    // loader binds comctl32.dll to v5.81, and v5 does not implement
    // SysIPAddress32 (IpAddress), SysLink (Label link) or SysPager (Pager).
    //
    // The manifest is a BUILD-time concern, not a runtime one: gui.manifest
    // is compiled into a resource object by `windres -i gui.rc -o gui_res.o`
    // and passed to the linker. embed_manifest.bat can inject it into an
    // exe that is already built.
    InitCommonControlsEx(&icc);
    // Store the module handle so ~Application can FreeLibrary it.
    hRichEditModule = LoadLibraryW(L"msftedit.dll");
    // The brush handed back for every WM_CTLCOLOR* message.
    //
    // Child controls paint their own background with this brush before
    // drawing their text, so its colour has to be the window surface
    // colour — otherwise a label or checkbox sits on a mismatched
    // rectangle (a grey box behind the text on a white window).
    backgroundBrush = CreateSolidBrush(opts.background);
    // The scroll bar's track gets its own brush: Win32 paints the track
    // with the WM_CTLCOLORSCROLLBAR answer while the thumb and the arrow
    // buttons keep the system button colours. See
    // ApplicationOptions::scrollTrackColor.
    scrollTrackBrush = CreateSolidBrush(opts.scrollTrackColor);
    // Start GDI+ for DPI-aware Image rendering. GdiplusStartup must
    // happen before any Image widget is created.
    using namespace Gdiplus;
    GdiplusStartupInput gsi; gsi.SuppressExternalCodecs = FALSE;
    GdiplusStartup(&gdiplusToken, &gsi, nullptr);
}

inline Application::~Application() {
    // Destroy the tooltip before the widget: DestroyWindow on the tooltip
    // needs the parent/owner, so destroying the widget first orphans it.
    // Destroy the windows before tearing down GDI+ and freeing the
    // RichEdit module, so any queued WM_DRAWITEM still finishes against
    // a live HFONT.
    //
    // `shuttingDown` suppresses the WM_QUIT that WM_DESTROY would
    // otherwise post. That WM_QUIT belongs to the THREAD's message
    // queue, not to this Application, so it would outlive us and poison
    // whatever runs next on this thread: the next Application's message
    // loop would return immediately, and a nested modal loop would exit
    // before it ever became visible. That is exactly what happens in a
    // test harness that builds several Applications in a row, and in a
    // plugin host that reloads the UI.
    shuttingDown = true;

    // Detach every widget from this Application BEFORE destroying any native
    // window. The order matters, and getting it wrong is a heap corruption,
    // not a crash you can shrug off.
    //
    // A widget's destructor calls back into its Application to unregister its
    // HWND. The widget tree is owned by the `Window` object, which the CALLER
    // owns — and the caller is allowed to outlive us (the SDK only requires
    // Application be declared before Window, not the other way around, and the
    // reverse order is legal C++ that is easy to write by accident). Without
    // this detach, the tree's destruction after ours would call
    // unregisterHWND on a FREED Application: a use-after-free in the hash map.
    //
    // WHY BEFORE, NOT AFTER DestroyWindow:
    //
    // `hwnds` is NOT guaranteed to be a subset of "widgets still alive". It is
    // keyed by widget, and a widget that was never given a native window of
    // its own is still a valid entry (containers register themselves too). If
    // we destroy the native windows first, DestroyWindow runs WM_DESTROY on
    // the controls it owns and some widgets unregister themselves, but the
    // rest of `hwnds` — the widgets whose windows were children of a window
    // already torn down, or that never had one — stays. Then the caller's
    // `wins.clear()` frees that whole tree, and a later sweep of `hwnds` here
    // would write through pointers that are already freed.
    //
    // Measured: doing this sweep AFTER the DestroyWindow loop corrupts the
    // heap ("Free Heap block ... modified after it was freed", caught by the
    // NT heap checker) as soon as a few windows are involved. Doing it first
    // touches only live widgets.
    //
    // Clearing owner_ also makes each widget forget its HWND, which is right:
    // the native windows below are about to go away, and unregisterHWND would
    // find an already-cleared map anyway.
    for (auto& kv : hwnds) {
        if (kv.first) {
            kv.first->owner_ = nullptr;
            kv.first->registeredHwnd_ = nullptr;
            kv.first->topHwnd_ = nullptr;
        }
    }
    hwnds.clear();
    widgetOf.clear();

    for (auto& w : windows) {
        if (w->tooltip) { DestroyWindow(w->tooltip); w->tooltip = nullptr; }
        if (w->hwnd && IsWindow(w->hwnd)) DestroyWindow(w->hwnd);
        if (w->windowFont) { DeleteObject(w->windowFont); w->windowFont = nullptr; }
        // The Window object may outlive us. Clear its back-pointer so its
        // destructor does not call detach() on a freed Application.
        if (w->owner) { w->owner->app_ = nullptr; w->owner = nullptr; }
        // `root` points into a tree this Application does not own; it is
        // about to become meaningless.
        w->root = nullptr;
    }
    if (defaultFont) DeleteObject(defaultFont);
    if (backgroundBrush) { DeleteObject(backgroundBrush); backgroundBrush = nullptr; }
    if (scrollTrackBrush) { DeleteObject(scrollTrackBrush); scrollTrackBrush = nullptr; }
    // The memoized extents were measured with `defaultFont`, which has just
    // been deleted. Clearing them keeps a later Application (or a widget
    // measured after this one dies) from reading widths that belong to a
    // font that no longer exists.
    detail::InvalidateTextMetrics();
      if (hRichEditModule) FreeLibrary(hRichEditModule);
      if (gdiplusToken) Gdiplus::GdiplusShutdown(gdiplusToken);
    // Clear the thread_local pointer so a subsequent
    // AppWndProc dispatch (e.g. from a queued message) can't dereference
    // a destroyed Application. Defensive: most cleanup paths happen
    // before app.Run() returns, but plugin hosts and test harnesses
    // sometimes destroy Application explicitly.
    detail::g_currentApp = nullptr;
}

inline void Application::registerHWND(Widget* w, HWND h) {
    if (!w || !h) return;
    // Registering the SAME widget twice (a container that owns a window of
    // its own and later registers a child) must not leave the first handle
    // behind in `widgetOf`. The map is keyed by handle and holds a Widget*,
    // so a stale entry is a live pointer to a widget that may already have
    // dropped that handle — and the next message routed to the stale handle
    // would be dispatched to it.
    //
    // Unregister the previous handle for this widget first, so exactly one
    // handle maps to the widget at any time.
    auto prev = hwnds.find(w);
    if (prev != hwnds.end() && prev->second != h) {
        widgetOf.erase(prev->second);
    }
    hwnds[w] = h;
    widgetOf[h] = w;
    // Remember the owner so the widget can unregister itself when it is
    // destroyed (see ~Widget). Without this the map keeps a dangling
    // pointer and the next message for that window is dispatched to freed
    // memory.
    if (w) w->owner_ = this;
    // Remember the handle used for this registration. For almost every widget
    // that is its own `hwnd`, but a widget with no window of its own (see
    // ScrollView) registers a child instead, and ~Widget must unregister that
    // exact handle or the entry is never removed.
    if (w) w->registeredHwnd_ = h;
    // Record which top-level window this widget belongs to, so
    // Application::relayout can find it without walking every tree.
    // GetAncestor answers it directly from the HWND we were just handed,
    // which is correct even for a widget registered during CreateWindowExW
    // (WM_CREATE) — the parent chain already exists at that point.
    if (w) {
        HWND top = ::GetAncestor(h, GA_ROOT);
        w->topHwnd_ = top ? top : h;
    }
    SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(w));
}inline void Application::unregisterHWND(HWND h) {
    auto it = widgetOf.find(h);
    if (it != widgetOf.end()) {
        Widget* w = it->second;
        // Only drop the widget's forward mapping if it still points at THIS
        // handle. A widget that registered a second handle after this one
        // (see registerHWND) now maps to that newer handle, and erasing
        // `hwnds[w]` unconditionally would drop the live mapping too and
        // leave the widget unroutable while its window is still on screen.
        auto fwd = hwnds.find(w);
        if (fwd != hwnds.end() && fwd->second == h) hwnds.erase(fwd);
        widgetOf.erase(it);
        // The widget is no longer routable through THIS handle, so it must
        // not try to unregister it again when it is destroyed. The widget's
        // own back-pointers are only cleared when it has no other live
        // registration — otherwise a widget that still owns a second window
        // would forget it and leave that window registered forever.
        if (w) {
            auto live = hwnds.find(w);
            if (live == hwnds.end()) {
                w->owner_ = nullptr;
                w->registeredHwnd_ = nullptr;
            }
            // The HWND may be recycled by Windows for an unrelated window, so
            // the recorded top-level handle must not outlive this
            // registration: relayout would otherwise match some other
            // Application::Win.
            w->topHwnd_ = nullptr;
        }
        // Clear GWLP_USERDATA so a late WM_DRAWITEM or
        // WM_COMMAND that arrives during/after widget destruction
        // (e.g. queued messages on the message pump) won't find a
        // dangling Widget* via GetWindowLongPtrW. Without this,
        // ImageDrawItem would dereference a deleted widget.
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    }
}
inline Widget* Application::findByHwnd(HWND h) {
    auto it = widgetOf.find(h);
    if (it != widgetOf.end()) return it->second;
    // Fallback: windows created before this Application existed (or created
    // by a container that registered its body subtree directly into the
    // maps) still carry the Widget* in GWLP_USERDATA. Every WndProc branch
    // that needs "which widget does this hwnd belong to" should call this,
    // so the two-step resolution is defined in exactly one place.
    if (!h) return nullptr;
    return reinterpret_cast<Widget*>(GetWindowLongPtrW(h, GWLP_USERDATA));
}

inline ScrollView* Application::scrollViewAtPoint(int screenX, int screenY,
                                                  HWND focus) {
    ScrollView* best = nullptr;
    int bestDepth = -1;

    // Scan ONE window's tree. Everything below is the original per-window
    // body, unchanged; it is a lambda only so the winner can be decided
    // across windows after each scan.
    auto scanWin = [&](Win& win) {
        if (!win.root) return;
        detail::WalkDeep(win.root, [&](Widget& w) {
            if (!w.visible) return;
            if (!w.kind() || wcscmp(w.kind(), L"ScrollView") != 0) return;
            auto& sv = static_cast<ScrollView&>(w);

            // ScrollView is a pure container and has no hwnd of its
            // own — `viewport` and `bar` are both created as children of the
            // ScrollView's PARENT (see OnCreate). So the test must be on
            // `viewport`, not on `w.hwnd`.
            if (!sv.viewport) return;

            bool hit = false;
            if (focus) {
                // Is `focus` inside this ScrollView's subtree? Body widgets
                // are parented to `viewport`, and `bar` is a sibling, so
                // walking the parent chain covers every nesting shape.
                for (HWND cur = focus; cur; cur = GetParent(cur)) {
                    if (cur == sv.viewport || cur == sv.bar) { hit = true; break; }
                }
#ifdef GUI_SCROLL_TRACE
                if (!hit) {
                    wchar_t tb[512]; int n = 0;
                    for (HWND cur = focus; cur && n < 8; cur = GetParent(cur))
                        n += swprintf(tb + n, 512 - n, L"%p ", (void*)cur);
                    wchar_t line[640]; swprintf(line, 640,
                        L"[ScrollTrace-miss] vp=%p bar=%p chain=%s",
                        (void*)sv.viewport, (void*)sv.bar, tb);
                    DbgLog(line);
                }
#endif
            } else {
                // Is the screen point inside this ScrollView's viewport?
                // ScreenToClient against the viewport hwnd converts straight
                // to viewport-client coordinates, which is the same space the
                // viewport's own clipping uses — no need to map bounds_ (DIPs)
                // into pixels and screen space ourselves.
                POINT pt{ screenX, screenY };
                ScreenToClient(sv.viewport, &pt);
                RECT vr{}; GetClientRect(sv.viewport, &vr);
                hit = (pt.x >= vr.left && pt.x < vr.right &&
                       pt.y >= vr.top  && pt.y < vr.bottom);
            }
            if (!hit) return;

            // Innermost wins. Depth = how many ancestors the viewport hwnd
            // has below the top-level window; a ScrollView nested deeper in
            // the container tree produces a deeper chain, so this is a
            // reliable tie-break without needing parent pointers.
            int d = 0;
            for (HWND cur = GetParent(sv.viewport); cur && GetParent(cur); cur = GetParent(cur))
                ++d;
            if (d >= bestDepth) { bestDepth = d; best = &sv; }
        });
    };

    // Narrow to the window(s) that can actually contain the answer.
    //
    // The scan above is O(widgets) per window, so walking every window for an
    // answer that can only live in one of them was wasted work on every wheel
    // notch.
    //
    // The filter is deliberately a SUPERSET test, never an exact one:
    //
    //   * focus: a widget's ancestor chain ends at the top-level window that
    //     owns it, so GetAncestor(GA_ROOT) names exactly one window. Exact.
    //   * point: a ScrollView's viewport is always INSIDE its window, so any
    //     viewport containing the point must be inside a window whose rect
    //     contains the point. Testing that is cheap (GetWindowRect is ~6 ns)
    //     and cannot discard a valid answer — including when two top-level
    //     windows overlap, where both are scanned and "deepest wins" still
    //     decides, exactly as the old full scan did.
    //
    // WindowFromPoint was tried first and rejected: it costs ~6.4 us (it is a
    // real hit-test walking the z-order), which is MORE than the whole-tree
    // walk it was meant to avoid on small windows. It made the common case
    // slower. GetWindowRect on every window is ~24 ns total.
    std::vector<Win*> candidates;
    if (focus) {
        HWND top = ::GetAncestor(focus, GA_ROOT);
        if (top) {
            for (auto& win : windows) {
                if (win->hwnd == top) { candidates.push_back(win.get()); break; }
            }
        }
    } else {
        POINT pt{ screenX, screenY };
        for (auto& win : windows) {
            if (!win->hwnd) continue;
            RECT wr{};
            if (!::GetWindowRect(win->hwnd, &wr)) continue;
            if (pt.x >= wr.left && pt.x < wr.right &&
                pt.y >= wr.top  && pt.y < wr.bottom) {
                candidates.push_back(win.get());
            }
        }
    }

    if (!candidates.empty()) {
        for (Win* win : candidates) scanWin(*win);
        // Found it among the windows that can contain it.
        if (best) return best;
    }

    // Fallback: the filtering found no window (a point outside all of them, or
    // a focus hwnd that is not ours). Preserve the original full scan so the
    // result is identical to the pre-narrowing code in every case.
    for (auto& win : windows) {
        bool already = false;
        for (Win* c : candidates) if (c == win.get()) { already = true; break; }
        if (!already) scanWin(*win);
    }
    return best;
}

inline ScrollView* Application::soleScrollView() {
    ScrollView* only = nullptr;
    for (auto& win : windows) {
        if (!win->root) continue;
        ScrollView* found = nullptr;
        bool extra = false;
        detail::WalkDeep(win->root, [&](Widget& w) {
            if (extra) return;
            if (!w.visible) return;
            if (!w.kind() || wcscmp(w.kind(), L"ScrollView") != 0) return;
            if (found) { extra = true; return; }
            found = static_cast<ScrollView*>(&w);
        });
        if (extra) return nullptr;   // more than one in this window: ambiguous
        if (!found) continue;
        if (only) return nullptr;    // more than one across all windows
        only = found;
    }
    return only;
}

namespace detail {
    // Records where a widget was created, so that widgets added to it later
    // can be parented to the same native window.
    //
    // `parent` is the native window the widget was created in; `host` is the
    // native window its OWN children belong in. The two differ for a
    // container that owns a window: the GroupBox itself lives in the
    // top-level window, but its body widgets live inside the GroupBox.
    inline void RecordHost(Widget* w, HWND parent, HWND host) {
        if (!w) return;
        if (w->hostSet_) return;   // the first (authoritative) pass wins
        w->parentHwnd = parent;
        w->hostHwnd_  = host;
        w->hostSet_   = true;
    }

    inline void CreateSubtree(Widget* body, HWND parent, HINSTANCE hi) {
        if (!body) return;
        Application* app = g_currentApp;
          Walk(body, [&](Widget& cw) {
              // Do NOT re-create a widget that already has a native window.
              // See the note on the `if (!cw.hwnd)` guard in createAll.
              if (!cw.hwnd) cw.OnCreate(parent, hi);
            // The body widgets live in `parent`. The body's OWN children
            // live there too — a body is a layout container, so it has no
            // window of its own.
            RecordHost(&cw, parent, parent);
            if (!cw.hwnd) return;
            // registerHWND is a no-op without an Application, so a widget
            // created outside one still gets a working HWND — it just won't
            // be routable, exactly as before this was centralised.
            if (app) app->registerHWND(&cw, cw.hwnd);
        });
    }

    // The definition of RefreshBodyWindows, which lives up in the
    // helper section next to the other tree helpers. It is here because
    // it needs CreateSubtree.
    //
    // See the long comment on the declaration for what it does and why.
    inline bool RefreshBodyWindows(BodyWindowRecord& rec, Widget* body,
                                    HWND host, HINSTANCE hi, Widget* container) {
        const bool replaced = (rec.body != body) || (rec.host != host);
        if (replaced) {
            // Destroy the windows the OLD body owned.
            //
            // Only the windows that are still children of the recorded
            // host are destroyed: a handle can have been recycled by
            // Windows, and DestroyWindow on a recycled handle would take
            // an unrelated window with it.
            //
            // (The Application's own registry cannot be used for the
            // check: the old body widgets were destroyed by the
            // assignment, and their destructors unregistered their
            // handles. The windows themselves are still alive — that is
            // the whole problem.)
            for (HWND wh : rec.wins) {
                if (!wh || !IsWindow(wh)) continue;
                if (rec.host && ::GetParent(wh) != rec.host) continue;
                ::DestroyWindow(wh);
            }
            rec.wins.clear();
            rec.body = body;
            rec.host = host;
            // A replaced body has never been measured, so its "last
            // measured box" record must not be inherited from the old
            // body. (See Widget::measuredBox_.)
            if (body) body->measuredBoxValid_ = false;
        }

        if (!body || !host) return replaced;

        // Create the windows the body is missing.
        //
        // A body that already has its windows is left alone — that is the
        // common case (the body was there from the start), and re-creating
        // it would orphan the existing windows.
        bool missing = false;
        Walk(body, [&](Widget& cw) { if (!cw.hwnd) missing = true; });
        if (missing) {
            CreateSubtree(body, host, hi);
            // A window created here is a BLANK SLATE: it has no font, no
            // event-forwarding subclass and no tooltip. The creation pass
            // (createAll) applies those, but it only runs once, at
            // WM_CREATE time — so a body assigned later never got them.
            //
            // Measured (a GroupBox whose body was replaced at runtime):
            //
            //     the window's font:    0x000000005b0a0e32
            //     the new label's font: 0x0000000000000000   (NONE)
            //
            // The new body rendered with NO font at all — a plain STATIC
            // control with no font uses the system's default — while the
            // rest of the window used the SDK's font. And because the
            // layout is measured against the WINDOW's font, the new body's
            // box did not match the text inside it.
            if (g_currentApp) g_currentApp->setupRecreatedWidget(body);
        }

        // Record the windows the body owns now, so the next replacement
        // can destroy them.
        rec.wins.clear();
        CollectSubtreeWindows(body, rec.wins);

        // A replacement has to be followed by a LAYOUT pass.
        //
        // The replacement is discovered here, during the SYNC pass — and the
        // sync pass runs AFTER the layout pass. So the new body's windows
        // exist, but the body itself was never measured or arranged: its
        // widgets keep the bounds they were constructed with, which is
        // (0,0) with no size.
        //
        // Measured before the fix (a GroupBox whose body was replaced at
        // runtime):
        //
        //     the new label's window: 2x2 at the container's origin
        //
        // The content was collapsed into a 2x2 pixel dot in the corner.
        //
        // The window is flagged rather than laid out inline: the sync pass
        // is in the middle of walking the tree, and re-entering layoutRoot
        // from there would measure and arrange the whole tree twice per
        // pass — and could recurse, since a layout pass can trigger a sync.
        // The flag lets the sync pass finish first and the layout pass
        // follow it.
        if (replaced && container) {
            Application* app = g_currentApp;
            if (app) app->markBodyNeedsLayout(container);
        }
        return replaced;
    }

    // The native window a widget's children must be parented to.
    //
    // Every container in the SDK hosts its content in one of two ways, and
    // the answer depends on WHICH container it is:
    //
    //   * A container that owns a native window of its own (GroupBox,
    //     TabControl, ScrollView, Rebar, Pager) parents its body widgets to
    //     THAT window, so the body is clipped by the container and moves
    //     with it.
    //   * A pure layout container (VStack, HStack, Grid) has no native
    //     window at all, so its children are parented to whatever window the
    //     layout container itself was parented to.
    //
    // Both cases are decided at creation time and recorded in `hostHwnd_`, so
    // the rule is simply: children go where the container put them. This is
    // the single function that decides it, so a widget added at runtime
    // lands in exactly the same place as one that was there from the start.
    inline HWND ChildParentHwnd(Widget* parent) {
        if (!parent) return nullptr;
        // A container with its own window hosts its children inside it.
        const wchar_t* k = parent->kind();
        if (k) {
            if (wcscmp(k, L"GroupBox")   == 0) return parent->hwnd;
            if (wcscmp(k, L"TabControl") == 0) return parent->hwnd;
            if (wcscmp(k, L"Rebar")      == 0) return parent->hwnd;
            if (wcscmp(k, L"Pager")      == 0) return parent->hwnd;
            if (wcscmp(k, L"ScrollView") == 0) {
                // The ScrollView's body lives in its viewport window, not in
                // the ScrollView itself (the ScrollView has no HWND of its
                // own — see ScrollView_::OnCreate).
                auto* sv = static_cast<ScrollView_*>(parent);
                return sv->viewport;
            }
        }
        // Everything else: the window the container itself lives in.
        return parent->hostSet_ ? parent->hostHwnd_ : parent->parentHwnd;
    }

    // Creates the native window for a widget that was added to a container
    // AFTER the container was already on screen.
    //
    // The normal creation pass (Application::createAll) runs once, when the
    // top-level window receives WM_CREATE. A widget added afterwards never
    // went through that pass, so it had no HWND at all: it was measured and
    // arranged — it even took up space in the layout — but there was no
    // native window to draw it, so it was invisible and never received a
    // click.
    //
    // The walk below mirrors what createAll does, but it resolves the parent
    // window for EVERY level of the subtree instead of using one flat
    // parent. That matters for a nested container: adding a GroupBox to a
    // VStack must create the GroupBox in the top-level window AND its body
    // widgets inside the GroupBox — the GroupBox's own OnCreate does the
    // second half, so the walk must not reach inside it a second time.
    inline void CreateRuntimeWidget(Widget* child, HWND parentHwnd, HINSTANCE hi) {
        if (!child || !parentHwnd) return;
        Application* app = g_currentApp;

        // A container creates its own body subtree in its OnCreate, so the
        // walk must not descend into the body fields again — the same
        // reason createAll uses Walk (not WalkDeep) for the same job.
        Walk(child, [&](Widget& cw) {
            // Never re-create a widget that already has a window.
            if (cw.hwnd) return;
            cw.OnCreate(parentHwnd, hi);
            // The widget's own children live in the same window the widget
            // lives in (unless it is a container that owns a window, which
            // ChildParentHwnd handles).
            RecordHost(&cw, parentHwnd, parentHwnd);
            if (!cw.hwnd) return;
            if (app) app->registerHWND(&cw, cw.hwnd);
        });
    }
}


inline void Application::createAll(Win& w) {
    if (w.created) return;   // guard against re-entry (e.g. child paint)
    w.created = true;

    // Measure with the window's own font while the widgets are being
    // created.
    //
    // A composite widget's OnCreate can size its children from measured
    // text (the IpAddress does this: each octet field is sized to fit
    // "255" plus the Edit's margins). That measurement happens here, in
    // the middle of the creation pass — outside any layout pass — so
    // without this guard it would fall back to the application-wide
    // `defaultFont`, which is built for the SYSTEM dpi, while the layout
    // engine converts pixels to DIPs with the MONITOR's scale. The two
    // disagree by the ratio between the system dpi and the monitor's, so
    // the field came out too narrow and its digits were clipped.
    //
    // The guard restores the previous font on the way out.
    HFONT prevCreateFont = detail::MeasureFontRef();
    detail::MeasureFontRef() = w.windowFont ? w.windowFont
                                             : (defaultFont ? defaultFont
                                                            : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
    struct CreateFontGuard {
        HFONT prev;
        ~CreateFontGuard() { detail::MeasureFontRef() = prev; }
    } createFontGuard{ prevCreateFont };
    // One shared tooltip control serves every widget in this top-level window.
    w.tooltip = CreateWindowExW(0, TOOLTIPS_CLASS, nullptr,
        WS_POPUP | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        w.hwnd, nullptr, hInst, nullptr);

    // Per-widget post-creation setup, shared by the root tree and by each
    // pinned overlay (status bar / toolbar / rebar / pager). Both walks go
    // through one lambda so a fix applied to one cannot get lost in the
    // other.
    auto createWalk = [&](Widget* root) {
        // WalkDeep, not Walk: the walk has to reach widgets that live in a
        // container's BODY field (GroupBox::body, TabControl page bodies,
        // ScrollView::body, Rebar bands, Pager::content), not just in the
        // plain `children` vector.
        //
        // Those body widgets are created by their container's own OnCreate
        // (via detail::CreateSubtree), so they already have an HWND by the
        // time this walk reaches them — the `if (!cw.hwnd)` guard below
        // leaves them alone. But the per-widget setup that follows still
        // has to run for them: without it a Button inside a GroupBox got
        // no tooltip and accepted no dropped files, while the same Button
        // placed directly in a VStack got both.
        detail::WalkDeep(root, [&](Widget& cw) {
              // Do NOT re-create a widget that already has an HWND.
              //
              // A composite widget (the IpAddress is the SDK's only one) may
              // create its children's HWNDs itself — it needs them parented
              // to its own container window, not to the top-level window the
              // tree walk would use. It does that with
              // detail::CreateSubtree(...), which also registers the children
              // with the Application.
              //
              // But the walk then descends into the composite's `children`
              // vector and calls OnCreate on them AGAIN. For a leaf widget
              // whose OnCreate unconditionally calls CreateWindowExW, that
              // means a SECOND window: the new HWND overwrites the old one
              // in the widget, so the original is orphaned — still in the
              // window tree, still painted, never destroyed.
              //
              // The rest of the per-widget setup (tooltip registration,
              // drag-and-drop) still has to run for those widgets, because
              // CreateSubtree only creates the window.
              if (!cw.hwnd) cw.OnCreate(w.hwnd, hInst);
            // Record where this widget lives. `RecordHost` keeps the FIRST
            // pass authoritative, so a widget that was already created by
            // its container's own CreateSubtree keeps that (more precise)
            // parent instead of being re-recorded against the top-level
            // window.
            detail::RecordHost(&cw, w.hwnd, w.hwnd);
            if (!cw.hwnd) return;
            registerHWND(&cw, cw.hwnd);
            // The drop-target state is applied by the widget's own
            // SyncAcceptFiles() during the first sync pass, which also
            // handles the FALSE direction. Calling DragAcceptFiles here
            // with TRUE only would have made the flag un-undoable at
            // runtime.
            cw.SyncAcceptFiles();
            // The forwarding subclass is installed on EVERY widget, not
            // only on the ones that currently have a handler: a handler
            // can be connected after the window was created (and the
            // subclass decides at message time whether to forward), and
            // installing conditionally would silently miss that case.
            //
            // Without it, two messages never reached the dispatcher:
            //
            //   * WM_DROPFILES — delivered to the child control, and the
            //     stock EDIT / BUTTON / LISTBOX classes have no handler
            //     for it at all, so the drop died on the child.
            //
            //   * WM_CONTEXTMENU — the stock controls are INCONSISTENT:
            //     LISTBOX and STATIC forward it to their parent on their
            //     own, but EDIT and RichEdit handle it themselves and
            //     show the built-in spelling / clipboard menu. So the
            //     signal worked on some widgets and was silently dead on
            //     the text fields.
            detail::InstallWidgetEventForwarder(cw.hwnd);
            if (!cw.tooltip.empty()) {
                TOOLINFOW ti{}; ti.cbSize = sizeof(ti); ti.hwnd = w.hwnd;
                ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
                ti.uId = (UINT_PTR)cw.hwnd;
                ti.lpszText = (LPWSTR)cw.tooltip.c_str();
                ::SendMessageW(w.tooltip, TTM_ADDTOOL, 0, (LPARAM)&ti);
            }
        });
    };

    if (w.root) createWalk(w.root);
    for (auto& c : w.children) createWalk(c.get());
    // Apply the font after createWalk so container-body HWNDs (registered
    // by CreateSubtree during their container's OnCreate) are already in the
    // hwnds map. Prefer the per-window font (sized to the monitor's DPI)
    // over the app-level defaultFont (which was sized for the process DPI
    // when the Application was constructed — wrong on a 4K monitor).
    applyFontToWindow(w);
}

// Push `w`'s font onto the native controls of `w`'s tree, and nothing else.
//
// Scope is the whole point here. `Application::hwnds` is Application-wide, so
// walking it applied the per-window font to controls that belong to OTHER
// windows — see the WM_DPICHANGED call site for the dangling-HFONT symptom.
inline void Application::applyFontToWindow(Win& w) {
    HFONT fontToUse = w.windowFont ? w.windowFont : defaultFont;
    if (!fontToUse) return;
    auto apply = [&](Widget& cw) {
        if (cw.hwnd) ::SendMessageW(cw.hwnd, WM_SETFONT, (WPARAM)fontToUse, TRUE);
    };
    if (w.root) detail::WalkDeep(w.root, apply);
    for (auto& c : w.children) detail::WalkDeep(c.get(), apply);
}

// Create the native window for a widget that was added to an
// already-visible container.
//
// createAll runs once, when the top-level window gets WM_CREATE. A widget
// added afterwards never went through it, so it has NO native window at all:
// it is measured and arranged — it even consumes space in the layout — but
// there is nothing to draw it into and nothing to deliver its clicks, so it
// would be invisible.
//
// The new window is parented to `host`, which is the window the container's
// OWN children live in (see detail::ChildParentHwnd) — so a widget added to
// a GroupBox's body lands inside the GroupBox, exactly like one that was
// there from the start.
inline void Application::createRuntimeWidget(Widget* w, HWND host) {
    if (!w || !host) return;

    // The container may be a plain layout container (VStack / HStack / Grid)
    // whose children live in the window the container itself lives in. That
    // is what `host` already is in that case, so no special handling is
    // needed — the caller's `host` is always the right answer.
    detail::CreateRuntimeWidget(w, host, hInst);

    // The per-widget setup that createAll does after the window exists:
    // drag-and-drop acceptance, the tooltip registration and the font.
    //
    // The setup applies to the whole subtree, not just to `w` itself: a
    // widget added at runtime may carry children (or be a container with a
    // body), and those descendants need the same treatment they would have
    // received had they been present when the window was first shown.
    setupRecreatedWidget(w);
}

// Apply the per-widget setup to a widget (and its descendants) whose
// native windows were just created or rebuilt.
//
// The setup is the same one createAll applies after creating a window:
//
//   * the window's FONT — without it the control renders in the stock
//     system font while the rest of the window uses the SDK's font, and
//     the layout (which is measured against the window's font) no longer
//     matches the text;
//   * the event-forwarding subclass — without it the widget receives no
//     WM_DROPFILES and no WM_CONTEXTMENU;
//   * the tooltip registration;
//   * the drag-and-drop acceptance state.
//
// It applies to the whole SUBTREE, not just to `w` itself: a widget may
// carry children (or be a container with a body), and those descendants
// need the same treatment they would have received had they been present
// when the window was first shown.
inline void Application::setupRecreatedWidget(Widget* w) {
    if (!w) return;

    // Find the window this subtree lives in.
    //
    // The subtree's ROOT often has no native window of its own — a body is
    // a layout container (a VStack), and a VStack has no HWND. So the
    // window is found through any DESCENDANT's window: its top-level
    // ancestor is the window the widget lives in.
    //
    // (The widget's own `topHwnd_` is the direct answer, but it is only
    // set for a widget that was REGISTERED — a container that owns no
    // window never registers itself, so it has no `topHwnd_` either.)
    HWND top = nullptr;
    if (w->topHwnd_ && w->hwnd) {
        top = w->topHwnd_;
    } else {
        detail::WalkDeep(w, [&](Widget& cw) {
            if (!top && cw.hwnd) top = ::GetAncestor(cw.hwnd, GA_ROOT);
        });
    }
    if (!top) return;

    for (auto& win : windows) {
        if (win->hwnd != top) continue;

        HFONT fontToUse = win->windowFont ? win->windowFont : defaultFont;

        // WalkDeep, so descendants behind a container's body field are
        // reached too — same reason createAll uses WalkDeep here.
        detail::WalkDeep(w, [&](Widget& cw) {
            if (!cw.hwnd) return;
            // Same drop-target handling as createAll — the widget's own
            // sync applies the current `acceptFiles` state.
            cw.SyncAcceptFiles();
            // Same forwarding subclass as createAll installs — a
            // runtime-added widget has to receive drops and context-menu
            // clicks exactly like one that was present when the window was
            // first shown.
            detail::InstallWidgetEventForwarder(cw.hwnd);
            if (!cw.tooltip.empty() && win->tooltip) {
                TOOLINFOW ti{}; ti.cbSize = sizeof(ti); ti.hwnd = win->hwnd;
                ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
                ti.uId = (UINT_PTR)cw.hwnd;
                ti.lpszText = (LPWSTR)cw.tooltip.c_str();
                ::SendMessageW(win->tooltip, TTM_ADDTOOL, 0, (LPARAM)&ti);
            }
            // Give the new window the window's font, exactly like createAll
            // does for the widgets it creates.
            if (fontToUse) ::SendMessageW(cw.hwnd, WM_SETFONT, (WPARAM)fontToUse, TRUE);
        });
        break;
    }
}

// Re-measure, re-arrange and re-sync the window `w` lives in.
//
// Called after a widget was added to (or removed from) a visible tree, so
// the new widget gets a correct size and position instead of sitting at
// (0,0) with the size it was constructed with.
inline void Application::relayout(Widget* w) {
    if (!w) return;
    // Find the owning window in O(windows) by comparing the top-level HWND
    // recorded at registration time.
    //
    // This used to walk EVERY window's tree with WalkDeep looking for a
    // matching address: O(windows x widgets) per call. relayout runs on
    // every content change (setText, a checkbox toggle, an items edit), so
    // the cost was paid constantly for a result that never changed.
    //
    // Two fallbacks keep this safe if topHwnd_ is somehow unset (a widget
    // registered outside an Application, or one whose HWND was created
    // before this field existed): fall back to the linear tree search, which
    // is exactly the old behaviour. Correctness is never traded for speed.
    Win* target = nullptr;

    if (w->topHwnd_) {
        for (auto& win : windows) {
            if (win->hwnd == w->topHwnd_) { target = win.get(); break; }
        }
    }
    if (!target) {
        // Fallback: the slow but unconditional search, exactly as before.
        for (auto& win : windows) {
            bool found = false;
            if (win->root == w) {
                found = true;
            } else if (win->root) {
                detail::WalkDeep(win->root, [&](Widget& cw) {
                    if (&cw == w) { found = true; }
                });
            }
            if (!found) continue;
            target = win.get();
            // Fill in the field so the next call takes the fast path.
            if (!w->topHwnd_ && win->hwnd) w->topHwnd_ = win->hwnd;
            break;
        }
    }

    if (!target) return;
    layoutRoot(*target);
    // syncAll repeats itself while a container reports a body that was
    // replaced during the pass — see Application::syncAll.
    syncAll(*target);
}

// Flag `container`'s window as needing a layout pass.
//
// The container's body was replaced, and the replacement was discovered
// during the SYNC pass — which runs after the layout pass, so the new body
// was never measured or arranged.
//
// The flag lives on the WINDOW, not on the container: a layout pass
// operates on a whole window, and a container can be destroyed before the
// next pass, which would leave a dangling pointer behind.
inline void Application::markBodyNeedsLayout(Widget* container) {
    if (!container) return;
    HWND top = container->topHwnd_;
    if (!top) return;
    for (auto& win : windows) {
        if (win->hwnd == top) { win->bodyNeedsLayout = true; return; }
    }
}

inline void Application::syncAll(Win& w) {
    // A container's body can be replaced at runtime (GroupBox_::body,
    // TabControl_::tabs[i].body, ScrollView_::body, Pager_::content are all
    // PUBLIC fields). The replacement is discovered DURING the sync pass —
    // which runs after the layout pass — so the new body was never
    // measured or arranged and its widgets sit at (0,0) with no size.
    //
    // So the sync pass is repeated until no container reports a pending
    // replacement. Each round lays the new body out and then positions it.
    //
    // The nesting guard keeps this from multiplying: a sync pass can
    // trigger another one (a TabControl whose strip was rebuilt calls
    // relayout from its OnSync), and the inner pass does the work. Only
    // the OUTERMOST pass loops.
    if (syncDepth_ > 0) {
        syncAllOnce(w);
        return;
    }
    ++syncDepth_;
    // The bound stops a pathological model (a container whose body swaps
    // itself on every sync) from spinning forever.
    constexpr int kMaxRounds = 4;
    for (int round = 0; round < kMaxRounds; ++round) {
        syncAllOnce(w);
        if (!w.bodyNeedsLayout) break;
        // The flag says a body was replaced during the sync above and
        // still needs to be measured and arranged.
        w.bodyNeedsLayout = false;
        layoutRoot(w);
        // The next round's syncAllOnce positions the body that was just
        // measured. On the LAST round there is no next round, so the
        // positioning has to happen here — otherwise the body would be
        // measured but left at its old position.
        if (round + 1 == kMaxRounds) syncAllOnce(w);
    }
    --syncDepth_;
}

// One sync pass over the window's trees.
inline void Application::syncAllOnce(Win& w) {
    // Every DIP -> pixel conversion performed by a widget's OnSync must use
    // THIS window's scale, not whichever window last changed DPI.
    detail::DpiScaleScope dpiScope(Application::ScaleOf(w));
    // Two passes per tree:
    //
    //   1. OnSync — SetWindowPos + state messages. Uses WalkDeepSync, which
    //      stops at a ScrollView: that container syncs its own body inside a
    //      single deferred-position batch (so its children move atomically),
    //      and a second independent pass would both duplicate the work and
    //      break that guarantee. Syncing a body from BOTH the walk and the
    //      container is what made every GroupBox/ScrollView/Pager body widget
    //      run OnSync twice per frame.
    //
    //   2. OnAfterSync — tab-body visibility, anything that must win over a
    //      descendant's SetWindowPos. Uses the full WalkDeep so visibility
    //      reaches everything exactly once, and running it LAST is what stops
    //      a container's OnSync from re-showing a widget on an unselected tab.
    auto syncWalk = [&](Widget* root) {
        if (!root) return;
        detail::WalkDeepSync(root, [&](Widget& cw) { cw.OnSync(); });
        detail::WalkDeep(root, [&](Widget& cw) { cw.OnAfterSync(); });
    };
    syncWalk(w.root);
    for (auto& c : w.children) syncWalk(c.get());
}

inline void Application::layoutRoot(Win& w) {
    if (!w.root) return;

    // A new layout pass starts a new generation.
    //
    // The "already measured against this box?" record that
    // detail::MeasureBodyInBox keeps is scoped to one pass: a container's
    // body has to be re-measured on every pass, because its CONTENT can
    // change without its box changing at all. See the note on
    // detail::g_layoutPass.
    detail::BeginLayoutPass();

    // The whole measure/arrange pass runs at this window's scale, so text
    // extents, `PxToDip(GetClientRect)` and any DIP maths inside OnMeasure /
    // OnArrange all agree with each other and with the later OnSync.
    detail::DpiScaleScope dpiScope(Application::ScaleOf(w));
    // Measure with the font this window's controls will actually render
    // with.
    //
    // Every widget in this window got `w.windowFont` via WM_SETFONT (see
    // createAll and the WM_DPICHANGED handler), and `w.windowFont` is
    // sized for the MONITOR the window lives on. Measuring against
    // `Application::defaultFont` instead — sized for the SYSTEM DPI — is
    // a different font whenever the two differ, and the measured width
    // then disagrees with the rendered width: the tail of every text
    // label was cut off, and the cut appeared at a different place for
    // each string.
    //
    // The scope guard restores the previous font on the way out, so a
    // measurement made outside a layout pass (there are a few) still uses
    // the application-wide default.
    HFONT prevMeasureFont = detail::MeasureFontRef();
    detail::MeasureFontRef() = w.windowFont ? w.windowFont
                                             : (defaultFont ? defaultFont
                                                            : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
    struct MeasureFontGuard {
        HFONT prev;
        ~MeasureFontGuard() { detail::MeasureFontRef() = prev; }
    } measureGuard{ prevMeasureFont };

    RECT cr{}; GetClientRect(w.hwnd, &cr);
    // GetClientRect returns physical pixels; divide by g_dpiScale so the
    // layout code keeps thinking in user-DIP units.
    int cw = (int)std::lround(detail::PxToDip((double)(cr.right - cr.left)));
    int ch = (int)std::lround(detail::PxToDip((double)(cr.bottom - cr.top)));

    // Reserve space for overlays (status bar at bottom, toolbar/rebar at
    // top, etc.) — also in user-DIPs (20 → 20 user-DIPs). Menus always take
    // one strip line at the very top (≈20 DIPs).
    int topH = 0, bottomH = 0;
        int menuH = GetMenu(w.hwnd) ? (int)detail::kMenuStripHeight : 0;
    for (auto& c : w.children) {
        const wchar_t* k = c->kind();
        if (!k) continue;
        if (wcscmp(k, L"Statusbar") == 0) {
            // Measure prefers statusbar at its default 20 DIPs.
            Size cs = c->OnMeasure({ (double)cw, (double)(ch - menuH - topH - bottomH) });
            // The bar MUST be arranged, not merely measured.
            //
            // The native control bottom-anchors itself on WM_SIZE, so the
            // bar's window looked correct even while `bounds_` stayed at
            // (0,0,0,0) — which hid the bug. But `bounds_` is the only
            // source of the bar's WIDTH, and SyncParts() builds the
            // SB_SETPARTS edge array from it. With a zero width every
            // auto-sized part got `rest = 0 - edge` →
            // clamped to 1 px, so a three-part bar with one declared
            // width collapsed its middle part to nothing.
            //
            // Stack multiple bars upward from the bottom edge.
            const double barH = std::lround(cs.h);
            c->OnArrange({ 0.0, (double)ch - bottomH - barH, (double)cw, barH });
            bottomH += (int)barH;
        } else if (wcscmp(k, L"Toolbar") == 0) {
            // CCS_TOP-style toolbars take from the top edge.
            Size cs = c->OnMeasure({ (double)cw, (double)(ch - menuH - topH - bottomH) });
            c->OnArrange({ 0.0, (double)(menuH + topH), (double)cw, cs.h });
            topH += (int)std::lround(cs.h);
        } else if (wcscmp(k, L"Rebar") == 0) {
            Size cs = c->OnMeasure({ (double)cw, (double)(ch - menuH - topH - bottomH) });
            c->OnArrange({ 0.0, (double)(menuH + topH), (double)cw, cs.h });
            topH += (int)std::lround(cs.h);
        } else if (wcscmp(k, L"Pager") == 0) {
            // Pager anchored to the top (most common case in this SDK).
            Size cs = c->OnMeasure({ (double)cw, (double)(ch - menuH - topH - bottomH) });
            c->OnArrange({ 0.0, (double)(menuH + topH), (double)cw, cs.h });
            topH += (int)std::lround(cs.h);
        }
    }

    Rect rootRect{
        0.0,
        static_cast<double>(menuH + topH),
        static_cast<double>(cw),
        static_cast<double>(ch - menuH - topH - bottomH)
    };
    // Measure. The result is intentionally discarded: the root always gets
    // arranged to fill the remaining client area (see below), so its
    // preferred size only ever mattered to the caller of measure.
    w.root->OnMeasure({ rootRect.w, rootRect.h });
    // Arrange: root fills the entire client area (minus menu/overlay reservations),
    // regardless of its declared preferred size. Containers should fill the window —
    // if children overflow they get clipped/scrolled, not the root itself shrunk.
    Rect finalRect = rootRect;
    w.root->OnArrange(finalRect);

    // Arrange sub-trees inside containers (GroupBox, TabControl, etc.)
    // We collect (container, body, localRect) tasks via WalkDeep
    // (so every GroupBox/TabControl/ScrollView at any nesting depth is
    // visited) and apply them at the end. For TabControls the body's
    // local rect is derived from tc.bounds_ — which is the parent-
    // arranged position + size we just set, so this works whether the
    // TabControl is at the top level or inside a GroupBox.
    struct ContainerBodyTask {
        Widget* container;
        Widget* body;
        // The body rect, in CONTAINER-LOCAL coordinates. It is filled in
        // when the task RUNS, not when it is collected — see the note
        // below.
        Rect    localRect;
    };
    std::vector<ContainerBodyTask> bodyTasks;
    detail::WalkDeep(w.root, [&](Widget& childW) {
        const wchar_t* k = childW.kind();
        if (!k) return;
        if (wcscmp(k, L"GroupBox") == 0) {
            auto& gb = static_cast<GroupBox_&>(childW);
            if (gb.body) {
                // The rect is computed when the task runs, from the
                // GroupBox's FINAL bounds. See the note at the top of the
                // task loop.
                bodyTasks.push_back({ &childW, gb.body.get(), Rect{} });
            }
        } else if (wcscmp(k, L"TabControl") == 0) {
            auto& tc = static_cast<TabControl_&>(childW);
            for (auto& tp : tc.tabs) {
                if (tp.body) {
                    bodyTasks.push_back({ &childW, tp.body.get(), Rect{} });
                }
            }
        } else if (wcscmp(k, L"ScrollView") == 0) {
        // ScrollView_ is deliberately NOT given a body task here.
        //
        // ScrollView_::OnArrange is the single authority for its body:
        // it measures unconstrained, lays out at content size, and
        // applies the scroll offset itself. A body task here would
        // re-arrange the body afterwards, clobbering the scroll offset
        // and clamping the body to the viewport instead of its content
        // size.
        } else if (wcscmp(k, L"Pager") == 0) {
            // Pager's body field is named `content` rather than `body`,
            // but it is just another container body: Pager_::OnArrange
            // does not lay it out itself, so this pass owns its rect.
            auto& pg = static_cast<Pager_&>(childW);
            if (pg.content) {
                bodyTasks.push_back({ &childW, pg.content.get(), Rect{} });
            }
        }
    });
    for (auto& t : bodyTasks) {
// The rect here is container-local — every body task emits
// coordinates relative to the owning container's HWND client area
// (GroupBox/TabControl/ScrollView/Pager all parent their body
// widgets to their own HWND; see their OnCreate implementations).
//
// The rect is computed HERE, from the container's FINAL bounds, rather
// than when the task was collected.
//
// It used to be computed at collection time. The collection walk runs
// BEFORE the container's own OnArrange in the cases where the container
// arranges its body itself (the GroupBox), so the rect was derived from
// the container's PREVIOUS frame's bounds — a one-frame lag. On the
// first layout the bounds are still (0,0,0,0), so the body was laid out
// into a zero-sized rect and stayed invisible until the next frame.
//
// Computing it here means it is always derived from the bounds the
// container was just arranged into.
        const Rect containerBounds = t.container->bounds_;
        const wchar_t* ck = t.container->kind();
        if (ck && wcscmp(ck, L"GroupBox") == 0) {
            t.localRect = { detail::kGroupBoxSideInset,
                            detail::kGroupBoxChromeTop,
                            std::max(0.0, containerBounds.w - 2 * detail::kGroupBoxSideInset),
                            std::max(0.0, containerBounds.h - detail::kGroupBoxChrome) };
        } else if (ck && wcscmp(ck, L"TabControl") == 0) {
            t.localRect = { detail::kTabBodyInsetL,
                            detail::kTabBodyInsetT,
                            std::max(0.0, containerBounds.w - detail::kTabBodyInsetL - detail::kTabBodyInsetR),
                            std::max(0.0, containerBounds.h - detail::kTabBodyInsetT - detail::kTabBodyInsetB) };
        } else {
            // The Pager's content fills the pager's own box.
            t.localRect = { 0.0, 0.0, containerBounds.w, containerBounds.h };
        }
#ifndef NDEBUG
        if (detail::TraceEnabled()) {
            wchar_t b[320];
            swprintf(b, 320, L"  body of %ls -> OnArrange(%d,%d %dx%d)",
                t.container->kind(),
                (int)t.localRect.x, (int)t.localRect.y,
                (int)t.localRect.w, (int)t.localRect.h);
            DbgLog(b);
        }
#endif
        // The body is MEASURED against the rect it is about to be
        // ARRANGED into, and then arranged into it.
        //
        // The measure has to happen HERE, at the FINAL box, and not only
        // in the container's own OnMeasure. The container's OnMeasure runs
        // BEFORE the container has been arranged, so the box it knows about
        // is the box the parent OFFERED — and on the cross axis that is
        // not the box the container ends up with.
        //
        // The VStack is the clearest case: it stretches its children to
        // the stack's full content width, but it measures them against
        // "the width that is left after the children before them" (on the
        // main axis) or against the OFFERED width (on the cross axis). So
        // a GroupBox inside a VStack was measured against a 484-DIP body
        // box and then arranged into a 284-DIP one — two different
        // layouts, and the body that sizes itself relative to its box (one
        // that reports a fraction of the height, one that wraps) got two
        // different answers.
        //
        // Re-measuring here fixes that: the body is measured against the
        // box it is actually placed in, so the measure and the arrange
        // agree by construction.
        //
        // `MeasureBodyInBox` skips the measurement when the box is the
        // SAME one the body was already measured against, so a body is
        // still measured only once per box (§4.8.1) — the Pager content
        // at the top level of a window is measured once, not twice.
        detail::MeasureBodyInBox(t.body, { t.localRect.w, t.localRect.h });
        t.body->OnArrange(t.localRect);
    }

// Statusbar / Toolbar / Rebar / Pager are already laid out inside the
// top/bottom reservation loop at the top of layoutRoot, so no further
// arrange is needed here. Re-running would clobber the bottom-strip
// arrangement with a fresh (0, ch-bottomH, cw, bottomH) bounds,
// possibly overlapping pinned-top overlays.

}

inline void Application::RequestLayout(Widget* root) {
    for (auto& w : windows) {
        if (w->root == root) { layoutRoot(*w); return; }
    }
}
inline void Application::RequestSync(Widget* root) {
    for (auto& w : windows) {
        if (w->root == root) { syncAll(*w); return; }
    }
}

// A widget was added to `parent`.
//
// If the tree is already on screen the new child needs a native window of
// its own — the creation pass that ran at WM_CREATE time is long over, and
// a widget without an HWND is invisible and receives no events.
//
// The window is created parented to the same native window the container's
// own children live in, so the new widget lands in exactly the right place
// (inside the GroupBox / TabControl / ScrollView viewport it was added to,
// or in the top-level window for a plain layout container).
namespace detail {
    inline void OnChildAdded(Widget* parent, Widget* child) {
        if (!parent || !child) return;
        Application* app = g_currentApp;
        if (!app) return;

        // Not yet on screen? The creation pass will pick the child up when
        // the window is shown — there is nothing to do here.
        //
        // `parentHwnd` is only set once the widget has been created, so it
        // is the natural "is this tree live?" marker.
        if (!parent->parentHwnd) return;

        // Where do the container's children live? For a container that owns
        // a native window that is the container's own window; for a plain
        // layout container it is the window the container itself lives in.
        HWND host = ChildParentHwnd(parent);
        if (!host) return;

        app->createRuntimeWidget(child, host);
    }

    // Several children were added to `parent` in one go.
    //
    // The layout pass is deferred to this call so that `Add(a, b, c)`
    // triggers ONE layout instead of three. Without it, adding N widgets
    // to a live tree would run N full measure/arrange/sync passes over the
    // whole window — an O(N²) cost for a batch insert.
    inline void OnChildrenAdded(Widget* parent) {
        if (!parent) return;
        Application* app = g_currentApp;
        if (!app) return;
        if (!parent->parentHwnd) return;
        app->relayout(parent);
    }
}

// WndProc
// Forward declaration for WM_DRAWITEM handler (ImageDrawItem uses Image widget data)
inline LRESULT ImageDrawItem(HWND h, WPARAM, LPARAM l);

static LRESULT CALLBACK AppWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    Application* app = detail::g_currentApp;
    if (!app) return DefWindowProcW(hWnd, msg, wParam, lParam);
    Application::Win* owningWin = nullptr;
    for (auto& w : app->windows) if (w->hwnd == hWnd) { owningWin = w.get(); break; }
    if (!owningWin && msg == WM_CREATE) {
        // When CreateWindowExW fires WM_CREATE, our window is
        // already in app.windows but its hwnd field is still null.
        //
        // g_creatingWin points at exactly that entry — it is set around
        // the CreateWindowExW call. The old fallback ("take the first
        // entry with a null hwnd") was ambiguous: once a window had been
        // closed its hwnd was cleared, and the NEXT window created would
        // latch onto the dead entry and lay its widgets out in the wrong
        // window.
        Application::Win* cw = detail::g_creatingWin;
        if (cw && cw->hwnd == nullptr) {
            cw->hwnd = hWnd;
            owningWin = cw;
        } else {
            for (auto& w : app->windows) {
                if (!w->hwnd) { w->hwnd = hWnd; owningWin = w.get(); break; }
            }
        }
    }

    // Everything below runs at THIS window's DPI scale.
    //
    // Message handlers do DIP <-> pixel maths (WM_SETCURSOR hit-tests,
    // WM_DPICHANGED's own conversion, scrollbar stepping, owner-draw
    // rectangles). Without this, a message arriving for a window on a 96-DPI
    // monitor would use whatever scale the last DPI change on ANY window
    // happened to leave behind. `owningWin` may be null for a message that
    // arrives before the window is registered; in that case the previous
    // scale stands, which is the old behaviour.
    //
    // The guard is constructed AFTER `owningWin` is resolved and is scoped to
    // the whole switch, so every case and every early return is covered.
    std::optional<detail::DpiScaleScope> dpiScope;
    if (owningWin) dpiScope.emplace(Application::ScaleOf(*owningWin));

    switch (msg) {
    case WM_CREATE: {
        if (owningWin) {
            app->createAll(*owningWin);
            app->layoutRoot(*owningWin);
            app->syncAll(*owningWin);
        }
        return 0;
    }
    case WM_SIZE: {
        // Guard against WM_SIZE arriving before WM_CREATE
        // completes (e.g. DWM can resize a just-visible window before
        // the first paint, sending WM_SIZE while w.hwnd is still null
        // inside app.windows). The `created` flag is the guard: owningWin->
        // hwnd is only assigned after CreateWindowExW returns to the caller.
        if (owningWin && owningWin->created) {
            app->layoutRoot(*owningWin);
            app->syncAll(*owningWin);
        }
        return 0;
    }
    case WM_GETMINMAXINFO: {
        // Enforce Window::minWidth/minHeight so user can't shrink
        // the window below usable size.
        if (owningWin) {
            MINMAXINFO* mmi = (MINMAXINFO*)lParam;
            double s = detail::Scale();
            mmi->ptMinTrackSize.x = (LONG)std::lround(owningWin->size_minW * s);
            mmi->ptMinTrackSize.y = (LONG)std::lround(owningWin->size_minH * s);
            // Also enforce a MAX on the track size. Without this,
            // a window whose minimum is comfortable on a 1080p screen
            // (e.g. minWidth=680) becomes a 1530-px track minimum at
            // 225% DPI, and the user cannot resize the window smaller than
            // the actual visible session area when the app is hosted in
            // something like an RDP session that exposes only a 1707x960
            // raster even though the monitor behind it is a 4K panel
            // reporting 3840x2052.
            //
            // Pin the MAX track size to the smaller of the monitor work
            // area and the session SM_CXSCREEN so a track-stop can never
            // exceed what the user can see.
            HMONITOR mon = MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi; mi.cbSize = sizeof(mi);
            if (mon && GetMonitorInfoW(mon, &mi)) {
                int sw = mi.rcWork.right - mi.rcWork.left;
                int sh = mi.rcWork.bottom - mi.rcWork.top;
                sw = std::min(sw, (int)GetSystemMetrics(SM_CXSCREEN));
                sh = std::min(sh, (int)GetSystemMetrics(SM_CYSCREEN));
                mmi->ptMaxTrackSize.x = std::max((LONG)mmi->ptMinTrackSize.x + 16, (LONG)(sw - 40));
                mmi->ptMaxTrackSize.y = std::max((LONG)mmi->ptMinTrackSize.y + 16, (LONG)(sh - 40));
            }
        }
        return 0;
    }
    case WM_DPICHANGED: {
        RECT* suggested = (RECT*)lParam;
        if (owningWin) {
            int newDpi = LOWORD(wParam);
            // The window's size is expressed in DIPs, so the suggested
            // rectangle — which Windows gives us in PHYSICAL pixels for the
            // new DPI — has to be scaled by the ratio between the old and
            // the new DPI. Applying it verbatim shrinks the window by the
            // DPI ratio when the user drags it to a denser display (and
            // blows it up when they drag it to a sparser one).
            const double oldScale = detail::Scale();
            const double newScale = (double)newDpi / 96.0;
            const double ratio = (oldScale > 0.25) ? (newScale / oldScale) : 1.0;
            int newW = (int)std::lround((suggested->right - suggested->left) * ratio);
            int newH = (int)std::lround((suggested->bottom - suggested->top) * ratio);
            if (newW < 1) newW = 1;
            if (newH < 1) newH = 1;
            SetWindowPos(hWnd, nullptr, suggested->left, suggested->top,
                newW, newH, SWP_NOZORDER | SWP_NOACTIVATE);
            // Use the per-window font (sized to this monitor's DPI)
            // instead of the app-wide defaultFont. The per-window font is
            // the standard way to handle DPI-aware Win32 — when the user
            // drags the window between a 1080p monitor (96 DPI) and a 4K
            // monitor (192 DPI), the window's font needs to be recreated
            // at the new DPI for text to stay at the same physical size.
            owningWin->dpi = newDpi;
            // Do NOT write detail::g_dpiScale here.
            //
            // `owningWin->dpi` is the authoritative per-window value, and
            // AppWndProc already installed a DpiScaleScope for this window at
            // the top of the message. Poking the global here would be both
            // redundant (layoutRoot/syncAll install this same scale
            // themselves, from the freshly updated `owningWin->dpi`) and
            // harmful: the scope's destructor restores the value it found, so
            // a write here would be undone and the next message on this
            // window would run at the pre-change scale.
            //
            // `oldScale` above is still correct: the scope installed the
            // window's PRE-change scale, which is exactly what the suggested
            // rectangle has to be converted from.
            // Both fonts below are about to be replaced, so every memoized
            // text extent measured in the OLD font is now wrong. This has to
            // be explicit: the replacement font is created immediately after
            // the old one is deleted, and GDI happily recycles the freed
            // handle value, so the cache's "has the font changed?" check
            // would see the same HFONT and wrongly keep the stale widths.
            detail::InvalidateTextMetrics();
            if (owningWin->windowFont) DeleteObject(owningWin->windowFont);
            owningWin->windowFont = MakeFont(app->options.font, newDpi);
            // Also refresh app->defaultFont so any code that
            // reads it directly (vs windowFont) gets the new size too.
            //
            // `app->dpi` is the SYSTEM DPI (detail::gDpi()), while
            // `newDpi` is the MONITOR DPI the window just moved to.
            // Those are different quantities, so comparing them directly
            // was meaningless: on a machine whose system DPI differs
            // from every monitor's, the comparison was always true and
            // the application-wide font was silently resized to the
            // monitor's DPI — and then to the next monitor's, and so on.
            //
            // The application-wide font is the fallback for widgets that
            // have no window yet, so it must stay sized for the SYSTEM
            // DPI. The per-window font is the one that follows the
            // monitor, and it was already replaced above.
            if (app->dpi != detail::gDpi()) {
                if (app->defaultFont) DeleteObject(app->defaultFont);
                app->defaultFont = MakeFont(app->options.font, app->dpi);
            }
            // Apply the new font to THIS window's widgets only.
            //
            // This loop used to run over `app->hwnds`, which holds every
            // widget HWND of EVERY window in the Application. Combined with
            // `owningWin->windowFont` — a font that belongs to the window
            // that just changed DPI — a DPI change on one window re-fonted
            // the controls of every other window too. With two windows on
            // monitors of different DPI, dragging ONE of them across made the
            // other window's text jump to the wrong physical size, and the
            // HFONT it had been using was already freed by the
            // `DeleteObject(owningWin->windowFont)` above, so those controls
            // were left pointing at a dangling font handle.
            //
            // The per-window font is the authoritative one, and it only
            // applies to the tree it was created for.
            app->applyFontToWindow(*owningWin);
            app->layoutRoot(*owningWin);
            // The layout pass only recomputes the widget bounds; the
            // native windows are moved and resized by the SYNC pass. Without
            // the sync, every control keeps the geometry it had at the old
            // DPI — so after a DPI change the boxes stayed at the old size
            // while the text was redrawn at the new font's size, and the
            // text overflowed its box and was clipped.
            app->syncAll(*owningWin);
        }
        return 0;
    }
    case WM_COMMAND: {
        // Menu commands are dispatched by id (lParam == 0, id >= 100)
        // instead of by hwnd, so handle them before the regular hwnd-based
        // routing. Without this fast path every keystroke or non-menu
        // WM_COMMAND would walk the menu tree just to discover no match.
        WORD id = LOWORD(wParam);
        if (lParam == 0 && id >= 100) {
            // Find this window's MenuBar and look the id up in it.
            //
            // The MenuBar normally lives in `Window::extras`, which the
            // Window puts into `win->children` — but a caller may also put
            // one in the CONTENT tree (a VStack holding a MenuBar), and
            // that one is not in `win->children`. Both places are searched,
            // so the menu works wherever it was declared.
            //
            // The id space is owned by MenuBar::kindId, so the dispatcher
            // here stays a pure lookup, no guessing.
            MenuBar* mb = nullptr;
            for (auto& w : app->windows) {
                if (w->hwnd != hWnd) continue;
                for (auto& c : w->children) {
                    if (!c->kind() || wcscmp(c->kind(), L"MenuBar") != 0) continue;
                    mb = static_cast<MenuBar*>(c.get());
                    break;
                }
                if (mb) break;
                // Not in `extras` — look in the content tree.
                if (w->root) {
                    detail::WalkDeep(w->root, [&](Widget& c) {
                        if (mb) return;
                        if (c.kind() && wcscmp(c.kind(), L"MenuBar") == 0)
                            mb = static_cast<MenuBar*>(&c);
                    });
                }
                break;
            }
            if (!mb) return 0;   // no MenuBar registered for this window
            for (size_t i = 0; i < mb->menus.size(); ++i) {
                for (size_t j = 0; j < mb->menus[i].items.size(); ++j) {
                    if ((int)id != mb->kindId((int)i, (int)j)) continue;
                    ClickEvent ev;
                    ev.sender = mb;
                    // A menu command carries no position: the menu
                    // was chosen from a drop-down, and the mouse
                    // position at dispatch time is wherever the
                    // pointer happens to be — not where the item
                    // was clicked. The cursor position is still
                    // worth reporting, so it is filled in, but it
                    // must NOT be read out of `lParam`: lParam is
                    // 0 for a menu command (that is how the
                    // dispatcher recognises one), so the old code
                    // reported the point (0, 0) — the top-left
                    // corner of the screen — for every menu item.
                    POINT cp{};
                    ::GetCursorPos(&cp);
                    ev.screenPos = { (double)cp.x, (double)cp.y };
                    // The modifier state has to come from
                    // GetKeyState: a WM_COMMAND has no key-state
                    // word. The old code shifted the LOWORD of
                    // wParam — which is the command ID, not a
                    // modifier mask — so the reported modifiers
                    // were the command id's low bits, i.e. garbage
                    // that happened to look like a modifier set.
                    ev.modifiers = detail::CurrentModifiers();
                    if (!mb->menus[i].items[j].onClick.empty())
                        mb->menus[i].items[j].onClick.emit(ev);
                    return 0;
                }
            }
            return 0;  // id was in menu range but no match — drop it
        }
        Widget* sender = app->findByHwnd((HWND)lParam);
        if (sender && sender->OnWin32Message(hWnd, msg, wParam, lParam) == 0) return 0;
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    // Paint the window background with the application's own brush.
    //
    // The class background brush is COLOR_BTNFACE (grey), which does not
    // match the SDK's window surface, and short-circuiting the erase
    // (return 1) left the surface in whatever state the compositor
    // happened to have. Both are wrong now that every WM_CTLCOLOR* answer
    // hands out the application's background brush: the brush the child
    // controls paint with has to be the SAME colour as the surface they
    // sit on, or the difference shows up as a rectangle.
    //
    // Filling here is also what makes a partial invalidation (a scrollbar
    // drag, a resize) repaint cleanly: the strip that is invalidated gets
    // the right background instead of a stale or mismatched one.
    case WM_ERASEBKGND: {
        HDC dc = (HDC)wParam;
        if (!dc) return 1;
        RECT rc;
        GetClientRect(hWnd, &rc);
        HBRUSH brush = app->backgroundBrush
            ? app->backgroundBrush
            : (HBRUSH)GetSysColorBrush(COLOR_WINDOW);
        FillRect(dc, &rc, brush);
        return 1;
    }
    // ── Control colour messages ───────────────────────────────────────
    //
    // Before a child control paints itself, Win32 sends its PARENT one of
    // the WM_CTLCOLOR* messages and uses the returned brush to paint the
    // control's background. The default answer is the stock COLOR_BTNFACE
    // brush (grey), which does NOT match the SDK's window surface — so
    // every static text, checkbox caption, radio caption and group-box
    // title would sit on a visible grey rectangle.
    //
    // The fix is the standard Win32 one: answer with a brush of the
    // window's own background colour, and set the text colour explicitly
    // so the caption does not inherit the theme's grey-on-grey default.
    //
    // The background mode differs per message:
    //
    //   * STATIC / BTN / DLG paint their caption over the parent's
    //     surface. TRANSPARENT would avoid a rectangle of its own, but a
    //     STATIC in TRANSPARENT mode does NOT erase its background — it
    //     only paints the glyphs. So when the control is resized the
    //     parent's erase wipes the old text but the control never repaints
    //     its surroundings: the old glyphs stay half-erased and holes
    //     appear in the middle of the string. OPAQUE makes the control
    //     erase and repaint its whole rectangle, which is what a text
    //     control needs.
    //   * EDIT / LISTBOX draw into an opaque field, so their background
    //     must stay OPAQUE and be set to the background COLOUR. Making
    //     them transparent lets the parent's pixels show through the
    //     text field.
    //   * SCROLLBAR paints its TRACK with the returned brush, while the
    //     thumb and the arrow buttons use the system button colours. So
    //     this one message gets its OWN brush (the track colour), not
    //     the window background — otherwise the track is the window
    //     colour and only the thumb is grey.
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORDLG:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORSCROLLBAR: {
        HDC dc = (HDC)wParam;
        if (!dc) return DefWindowProcW(hWnd, msg, wParam, lParam);
        switch (msg) {
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLORDLG:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            SetBkMode(dc, OPAQUE);
            SetBkColor(dc, detail::BackgroundColor());
            break;
        case WM_CTLCOLORSCROLLBAR:
            // The track is the band the thumb travels along. It is a
            // surface of its own — NOT the window background — so the
            // thumb reads as a slider ON a track instead of a stray
            // grey rectangle floating on the content.
            SetBkMode(dc, OPAQUE);
            SetBkColor(dc, detail::ScrollTrackColor());
            break;
        default:
            break;
        }
        SetTextColor(dc, app->options.textColor);
        // The brush is owned by the Application and outlives every window,
        // so it is safe to hand out without copying.
        if (msg == WM_CTLCOLORSCROLLBAR) {
            if (app->scrollTrackBrush) return (LRESULT)app->scrollTrackBrush;
            return (LRESULT)GetSysColorBrush(COLOR_SCROLLBAR);
        }
        if (app->backgroundBrush) return (LRESULT)app->backgroundBrush;
        // Fall back to the stock window brush if the Application's brush
        // could not be created (out of GDI resources).
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    case WM_NOTIFY: {
        NMHDR* nm = (NMHDR*)lParam;
        // A WM_NOTIFY always carries a notification header, but the message
        // is forwarded up the parent chain by the NotifyForwarder subclass,
        // and a handler that posts one itself could get it with a null
        // lParam. Dereferencing that would be a null-pointer crash inside
        // the message pump.
        if (!nm) return DefWindowProcW(hWnd, msg, wParam, lParam);
        Widget* sender = app->findByHwnd(nm->hwndFrom);
        if (sender && sender->OnWin32Message(hWnd, msg, wParam, lParam) == 0) return 0;
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    case WM_DRAWITEM: {
        // Image widgets use SS_OWNERDRAW + GDI+ for DPI-aware rendering.
        // Image::OnWin32Message returns 0 (not handled) so we handle it here.
        //
        // The handler resolves the widget from DRAWITEMSTRUCT::hwndItem —
        // the control that asked to be owner-drawn — so it works no matter
        // which window in the chain delivered the message. Containers
        // forward WM_DRAWITEM up to here (see NotifyForwarderSubclassProc),
        // because Win32 sends it to the DIRECT parent.
        LRESULT r = ImageDrawItem(hWnd, wParam, lParam);
        if (r) return r;
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    case WM_HSCROLL: case WM_VSCROLL: {
        Widget* sender = app->findByHwnd((HWND)lParam);
#ifdef GUI_SCROLL_TRACE
        { wchar_t t[400]; swprintf(t, 400,
            L"[ScrollTrace] %ls lParam=%p sender=%p kind=%ls",
            msg == WM_VSCROLL ? L"WM_VSCROLL" : L"WM_HSCROLL",
            (void*)lParam, (void*)sender,
            sender && sender->kind() ? sender->kind() : L"<null>");
          DbgLog(t); }
#endif
        if (sender && sender->OnWin32Message(hWnd, msg, wParam, lParam) == 0) return 0;
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
        const UINT umsg = msg;
        // The mouse wheel must be routed to the ScrollView under the cursor.
        // Two things make this harder than it looks and both are handled below:
        //
        //  1. WM_MOUSEWHEEL goes to the window with FOCUS, not the window
        //     under the cursor, and its lParam is in SCREEN coordinates.
        //  2. The cursor is usually over the ScrollView's `viewport` (a plain
        //     STATIC) or over one of the body widgets parented to it —
        //     neither of which IS the ScrollView. So "which ScrollView is
        //     under the pointer" has to be answered by walking the widget
        //     tree, not by asking findByHwnd for the hwnd under the cursor.
        //
        // `msg` is shadowed further down by the WM_KEYDOWN case's `switch`,
        // so this case works on its own copy of the message id.
        //
        // We do NOT forward to DefWindowProc when nothing scrolls: doing so
        // would let the message bubble to the parent chain and eventually
        // scroll some unrelated ancestor container.
        const bool horizontal = (umsg == WM_MOUSEHWHEEL);
        // Positive delta means "away from the user" (scroll content down).
        const int delta = GET_WHEEL_DELTA_WPARAM(wParam);

        // Skip ListBox/ComboBox/RichEdit style built-in wheel handling: those
        // controls scroll themselves and Win32 will do the right thing if we
        // let the message through. We only intercept when the pointer is over
        // a ScrollView's viewport (or the ScrollView itself), because that is
        // the case where nothing else would scroll.
        ScrollView* sv = app->scrollViewAtPoint(GET_X_LPARAM(lParam),
                                                GET_Y_LPARAM(lParam));
#ifdef GUI_SCROLL_TRACE
        { wchar_t t[400]; swprintf(t, 400,
            L"[ScrollTrace] WHEEL delta=%d horiz=%d sv=%p svKind=%ls",
            delta, (int)horizontal, (void*)sv,
            sv ? L"ScrollView" : L"<null>");
          DbgLog(t); }
        if (sv) {
            wchar_t t[400]; swprintf(t, 400,
                L"[ScrollTrace] WHEEL sv scrollY=%d scrollX=%d maxY=%.1f maxX=%.1f horiz=%d",
                sv->scrollY(), sv->scrollX(), sv->maxScrollY(), sv->maxScrollX(),
                (int)sv->horizontal);
            DbgLog(t);
        }
#endif
        if (!sv) return DefWindowProcW(hWnd, msg, wParam, lParam);

        // Scrollbar_ children opt out: the caller explicitly built a wheel
        // scrollbar, so honour its value rather than hijacking the gesture.
        int notches = delta / WHEEL_DELTA;
        if (notches == 0 && delta != 0) notches = delta > 0 ? 1 : -1;  // hi-res wheels
        //
        // Direction — match a browser (natural scroll), and note that the
        // two axes do NOT get the same sign, because the Win32 gesture
        // descriptions are not mirror images of each other:
        //
        //   * VERTICAL (WM_MOUSEWHEEL): a POSITIVE delta is a roll AWAY
        //     from the user (wheel up), which in a browser scrolls towards
        //     the TOP of the document — the offset DECREASES. Rolling the
        //     wheel towards the user (wheel down, to reveal content BELOW)
        //     arrives as a NEGATIVE delta and must INCREASE the offset.
        //     Net effect: NEGATE. Adding `notches` directly made the wheel
        //     behave inverted — roll down and the content jumped up.
        //   * HORIZONTAL (WM_MOUSEHWHEEL): a POSITIVE delta is a tilt to
        //     the RIGHT, which naturally scrolls towards the RIGHT — the
        //     offset INCREASES. Keep the sign.
        const int vstep = -notches * ScrollView::kWheelStep;
        const int hstep =  notches * ScrollView::kWheelStep;
        sv->scrollBy(horizontal ? hstep : 0, horizontal ? 0 : vstep);
        return 0;
    }
    case WM_KEYDOWN: {
        // Keyboard scrolling. Without it a ScrollView could only be
        // moved with the pointer, so the content below the fold was
        // unreachable for keyboard-only users (and for anyone whose wheel is
        // broken). We forward PageUp/PageDown/Home/End/arrows to the
        // ScrollView that owns keyboard focus — the same one the mouse wheel
        // would have scrolled — but only when the focused control is not one
        // that consumes the key itself (Edit, ComboBox, RichEdit, ListBox).
        if (VK_PRIOR == wParam || VK_NEXT == wParam ||
            VK_HOME  == wParam || VK_END   == wParam) {
            HWND focus = GetFocus();
            Widget* fw = app->findByHwnd(focus);
            // Never steal keys from a text-editing or list control: those
            // have their own, documented meaning for these keys (Home/End move
            // the caret, PageUp/PageDown page the list, ...).
              if (fw && (fw->kind() &&
                         (wcscmp(fw->kind(), L"Edit")      == 0 ||
                          wcscmp(fw->kind(), L"RichEdit")  == 0 ||
                          wcscmp(fw->kind(), L"ListBox")   == 0 ||
                          wcscmp(fw->kind(), L"ComboBox")  == 0)))
                  break;
            ScrollView* sv = app->scrollViewAtPoint(0, 0, focus);
            // Fallback: focus is not inside any ScrollView. If the window
            // contains exactly one, that is unambiguously the one the user
            // means — the common case for a window whose body is a single
            // scrollable column. With two or more we have no basis to choose
            // and correctly do nothing rather than scrolling an arbitrary one.
            if (!sv) sv = app->soleScrollView();
            if (!sv) break;
            // Both axes. Home/End are the documented "jump to start /
            // jump to end" keys and users reasonably expect them to work on
            // whichever axis actually scrolls — a horizontal ScrollView has
            // pageH_ == 0, so a vertical-only handler would make End a no-op
            // there. Page size comes from whichever axis is the scrolling
            // one (ScrollView uses one axis at a time; see kScrollBarWidth).
            const bool horiz = sv->horizontal;
            const int page = std::max(1, horiz ? sv->pageW_ : sv->pageH_);
            // scrollTo clamps against the same max* values, so passing a
            // raw "past the end" hint is safe. The widget's own
            // maxScrollX()/maxScrollY() are the single definition of
            // "the end", so there is exactly one of the axis rules.
            const double maxX = sv->maxScrollX();
            const double maxY = sv->maxScrollY();
            const int step = ScrollView::kPageStep(page);
            switch (wParam) {
                case VK_PRIOR: sv->scrollBy(horiz ? -step : 0, horiz ? 0 : -step); break;
                case VK_NEXT:  sv->scrollBy(horiz ?  step : 0, horiz ? 0 :  step); break;
                case VK_HOME:  sv->scrollTo(0, 0); break;
                case VK_END:   sv->scrollTo(horiz ? maxX : sv->scrollX(),
                                            horiz ? sv->scrollY() : maxY); break;
            }
            return 0;
        }
        break;
    }
    case detail::kWidgetEventMsg: {
        // A per-widget event that the stock control would have
        // swallowed, forwarded here by the widget's subclass.
        //
        // lParam is the receiving child's HWND and wParam the event's
        // payload (the DROPFILES handle, or the context-menu screen
        // point). The ORIGINAL message id travels out of band, in
        // detail::g_forwardedMsg.
        const UINT origMsg = detail::g_forwardedMsg;
        const HWND child = (HWND)lParam;
        Widget* sender = app->findByHwnd(child);

        if (origMsg == WM_DROPFILES) {
            // The HDROP is a HANDLE that the RECEIVER owns: the shell
            // hands it over with the message and expects exactly one
            // DragFinish. Every path out of this branch has to call it,
            // including the early returns — a branch that returns without
            // it leaks the handle (and the shell's temporary file, when
            // the drop came from a drag-and-drop of a file).
            //
            // So the handle is finished FIRST, before any of the checks
            // that can bail out.
            const HDROP hdrop = (HDROP)wParam;
            if (!hdrop) return 0;
            if (sender && sender->acceptFiles && !sender->onDropFiles.empty()) {
                // The paths are parsed by detail::DropFilePaths, which
                // sizes each buffer from DragQueryFileW's own answer so
                // long paths are not truncated and no path loses its last
                // character.
                const std::vector<std::wstring> paths = detail::DropFilePaths(hdrop);
                sender->onDropFiles.emit(paths);
            }
            ::DragFinish(hdrop);
            return 0;
        }

        if (!sender) return 0;

        if (origMsg == WM_CONTEXTMENU) {
            if (sender->onContextMenu.empty()) return 0;
            ClickEvent ev;
            ev.sender = sender;
            const int x = (short)(wParam & 0xFFFF);
            const int y = (short)((wParam >> 16) & 0xFFFF);
            ev.screenPos = {(double)x, (double)y};
            ev.modifiers = detail::CurrentModifiers();
            sender->onContextMenu.emit(ev);
            return 0;
        }
        return 0;
    }
    case WM_DROPFILES: {
        // A drop delivered straight to the top-level window (no widget
        // subclass involved) — e.g. when the top-level window itself was
        // registered as a drop target.
        const HDROP hdrop = (HDROP)wParam;
        Widget* sender = app->findByHwnd(hWnd);
        if (sender && sender->acceptFiles && !sender->onDropFiles.empty()) {
            const std::vector<std::wstring> paths = detail::DropFilePaths(hdrop);
            sender->onDropFiles.emit(paths);
            ::DragFinish(hdrop);
            return 0;
        }
        ::DragFinish(hdrop);
        return 0;
    }
    case WM_CONTEXTMENU: {
        // Right-click context menu notification. If the widget has a
        // onContextMenu handler wired, emit it; otherwise let Win32 show
        // the control's built-in context menu (Edit/SysLink/etc).
        //
        // This is the DIRECT form of the message: wParam is the source
        // HWND and lParam the click coords. The stock controls behave
        // inconsistently here — LISTBOX and STATIC forward
        // WM_CONTEXTMENU to their parent on their own (so it arrives
        // here in this form), while EDIT and RichEdit handle it
        // themselves and show the built-in spelling / clipboard menu, so
        // the SDK's subclass forwards those as kWidgetEventMsg above.
        HWND wh = (HWND)wParam;
        Widget* sender = app->findByHwnd(wh);
        if (sender && !sender->onContextMenu.empty()) {
            ClickEvent ev;
            ev.sender = sender;
            const int x = (short)LOWORD(lParam);
            const int y = (short)HIWORD(lParam);
            ev.screenPos = {(double)x, (double)y};
            ev.modifiers = detail::CurrentModifiers();
            sender->onContextMenu.emit(ev);
            return 0;
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    case WM_CLOSE: {
        // The window is on its way out. A nested modal loop watches the
        // shared state's `closing` flag, so it must be set for EVERY way
        // the window can be closed — the X button, Esc, Alt+F4 — not
        // just for close().
        if (owningWin && owningWin->state) owningWin->state->closing = true;
        break;   // fall through to DefWindowProc, which does the destroy
    }
    case WM_DESTROY: {
        app->unregisterHWND(hWnd);
        // ── When does the whole application exit? ───────────────────────
        //
        // Only when the LAST top-level window is gone.
        //
        // The original rule was "any top-level window destroyed => quit",
        // which silently broke multiple windows: with a main window and a
        // dialog open, clicking the dialog's X killed the app while the
        // main window was still alive and on screen. Verified: the main
        // HWND survived (IsWindow==TRUE) but PostQuitMessage had already
        // been called, so Application::Run() returned immediately.
        //
        // "Last" is counted over windows that still have a live HWND, and
        // hWnd ITSELF must be excluded: it is being destroyed right now,
        // so IsWindow(hWnd) is already FALSE while its Win entry is still
        // in the vector. Counting it would make a lone window believe
        // another was alive and the app would never quit.
        //
        // Owned windows ARE counted. That is deliberate: when the owner is
        // destroyed the OS tears its owned windows down too, and each of
        // those fires its own WM_DESTROY — the last of them (the owner or
        // the final dialog, whichever finishes last) posts the quit. So a
        // main window with an open dialog still exits once, cleanly.
        bool anotherAlive = false;
        for (auto& other : app->windows) {
            if (other->hwnd && other->hwnd != hWnd && IsWindow(other->hwnd)) {
                anotherAlive = true;
                break;
            }
        }
        // Clear the dead handle so nothing keeps routing messages to it.
        if (owningWin && hWnd == owningWin->hwnd) owningWin->hwnd = nullptr;
        // Same for the shared state: a stale HWND value can be RECYCLED
        // by Windows and handed to an unrelated window, and IsWindow()
        // would then report it as alive. Clearing it here means close()
        // can never post a message to somebody else's window.
        if (owningWin && owningWin->state && owningWin->state->hwnd == hWnd) {
            owningWin->state->hwnd = nullptr;
            owningWin->state->closing = true;
        }
        if (!anotherAlive && !app->shuttingDown && app->detaching == 0)
            PostQuitMessage(0);
        return 0;
    }
    case WM_SETCURSOR: {
        if (LOWORD(lParam) == HTCLIENT) {
            // Resolve the DEEPEST window under the pointer, then walk UP the
            // parent chain looking for the nearest widget that asks for a
            // cursor.
            //
            // This used to use ChildWindowFromPointEx(hWnd, ...), which is a
            // SHALLOW hit-test: it returns a direct child of `hWnd` and does
            // not descend. So from the top-level window it only ever found
            // the first container (a GroupBox / ScrollView / Pager HWND), and
            // the `cursor` of anything nested inside one was unreachable —
            // measured: hit-test from the top returned the GroupBox, whose
            // cursor is 0, while the Label actually under the pointer sat two
            // levels down with cursor = IDC_ARROW.
            //
            // WindowFromPoint descends to the real leaf, and the upward walk
            // makes an unset `cursor` on the leaf inherit from its nearest
            // ancestor that sets one — which is what a widget toolkit is
            // expected to do, and means a container's cursor covers its body.
            //
            // The walk STARTS at the receiver itself. WM_SETCURSOR is
            // delivered to the window containing the cursor, so `hWnd` is
            // often the very control whose `cursor` was set (a BUTTON or an
            // EDIT handles HTCLIENT itself and never lets the message reach
            // the top-level window). Starting strictly below `hWnd` would skip
            // that control and silently fall back to the class cursor.
            POINT pt; GetCursorPos(&pt);
            HWND deep = ::WindowFromPoint(pt);
            if (!deep || (deep != hWnd && !::IsChild(hWnd, deep))) {
                deep = hWnd;   // not over us (or a stale hit): start at `hWnd`
            }
            for (HWND cur = deep; cur; cur = ::GetParent(cur)) {
                Widget* sender = app->findByHwnd(cur);
                if (sender && sender->cursor != 0) {
                    HCURSOR hc = (HCURSOR)LoadImageW(nullptr, MAKEINTRESOURCEW(sender->cursor),
                        IMAGE_CURSOR, 0, 0, LR_SHARED);
                    if (hc) { SetCursor(hc); return TRUE; }
                    break;   // the widget asked for a cursor we can't load
                }
                if (cur == hWnd) break;   // done with our subtree
            }
        }
        break;
    }
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

inline int Application::Run() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        // Do NOT call IsDialogMessageW. It is designed for modal
        // dialog boxes (controls parented to a window with WS_EX_DLGMODALFRAME /
        // DS_SETFONT). For a plain WS_OVERLAPPEDWINDOW top-level window,
        // IsDialogMessageW detects the non-dialog template and either
        // silently no-ops OR — worse — actively interferes with WM_CHAR /
        // WM_KEYDOWN delivery to Edit and ComboBox child controls, so
        // typing into inputs breaks (the original PageBasic symptom).
        //
        // Tab navigation between widgets is handled by Win32's built-in
        // focus management: focus follows Tab traversal through child
        // hwnds automatically, and we set WS_TABSTOP on the controls
        // that should receive it (Edit, ComboBox, Button, etc.).
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}

// ───────────────────── Window ─────────────────────

namespace detail {
    // Opt a control into modern ComCtl6 visual styles ("Explorer"
    // theme). Without this, ListView / TreeView / TabControl / Toolbar / Rebar
    // render with the flat Win9x look even on Win10/11. SetWindowTheme is in
    // uxtheme.dll; the OS resolves it lazily so we just call it directly.
    typedef HRESULT (WINAPI *SWT)(HWND, LPCWSTR, LPCWSTR);
    static SWT pSetWindowTheme = GetProcFn<SWT>(
        L"uxtheme.dll", "SetWindowTheme");

    // Whether visual styles are wanted at all.
    //
    // The Application is the single authority: ApplicationOptions::
    // visualStyles is a documented public option, and every control asks
    // here rather than deciding on its own. Reading the option straight
    // from the Application was the fix for an option that was accepted
    // and then silently ignored — the caller set `visualStyles = false`
    // and every control was themed anyway.
    inline bool VisualStylesEnabled() {
        Application* app = g_currentApp;
        return app ? app->options.visualStyles : true;
    }

    inline void UseModernVisualStyle(HWND h) {
        if (!h || !pSetWindowTheme) return;
        if (!VisualStylesEnabled()) {
            // Opt the window OUT of theming.
            //
            // Just skipping the call is not enough: a process that links
            // comctl32 v6 (through the manifest) has its common controls
            // themed by the OS whether or not the SDK asks for it. The
            // documented way to take a window back out of the theme is
            // SetWindowTheme with an EMPTY subapp name — that is what
            // removes the visual style, not merely the "Explorer"
            // variation of it.
            //
            // An empty string is not a null pointer here: a null second
            // argument would leave the current theme in place.
            pSetWindowTheme(h, L"", nullptr);
            return;
        }
        pSetWindowTheme(h, L"Explorer", nullptr);
    }

    // Set or clear a window STYLE bit on a live control.
    //
    // A style bit is not a value: there is no message for it, so the only
    // way to change one after the control exists is to rewrite the style
    // and tell the window the frame changed. Both halves matter:
    //
    //   * SetWindowLong alone changes the bits but does NOT re-run the
    //     non-client layout, so a control whose appearance depends on
    //     the bit (ES_NUMBER, LBS_EXTENDEDSEL, ...) keeps rendering as
    //     if the bit were not set;
    //   * SWP_FRAMECHANGED without the style change does nothing.
    //
    // Returns true when the style actually moved, so callers can keep a
    // sync pass idempotent (re-issuing this on every layout would
    // re-run WM_NCCALCSIZE on every frame).
    //
    // `mask` is the set of bits to touch; `value` decides which of them
    // end up set. The usual call is:
    //
    //     detail::ApplyStyleBits(hwnd, ES_NUMBER, want ? ES_NUMBER : 0);
    inline bool ApplyStyleBits(HWND h, DWORD mask, DWORD value) {
        if (!h || mask == 0) return false;
        const LONG cur = ::GetWindowLongW(h, GWL_STYLE);
        const DWORD want = ((DWORD)cur & ~mask) | (value & mask);
        if ((DWORD)cur == want) return false;      // already correct
        ::SetWindowLongW(h, GWL_STYLE, (LONG)want);
        ::SetWindowPos(h, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        return true;
    }

    // Read back the current window style.
    inline DWORD WindowStyle(HWND h) {
        return h ? (DWORD)::GetWindowLongW(h, GWL_STYLE) : 0u;
    }

    // Recreate a widget's native window.
    //
    // SOME controls cannot be restyled after they are created: they
    // re-assert their own style when they see WM_STYLECHANGED, so the
    // SetWindowLongW is silently undone. The comctl32 "Sys*" family is
    // the case that matters here — SysDateTimePick32 and
    // SysMonthCal32 both revert a runtime style rewrite, which means
    // their style-bit model fields (DTS_UPDOWN, DTS_SHOWNONE,
    // MCS_MULTISELECT) can only be honoured by creating the control
    // again with the new style.
    //
    // Measured on this machine:
    //
    //     control            SetWindowLongW(GWL_STYLE) result
    //     SysDateTimePick32  reverted by the control
    //     SysMonthCal32      reverted by the control
    //     SysPager           reverted by the control
    //     Button / Edit / ListView / TreeView / TabControl /
    //     Toolbar / Slider / Progress / ComboBox / ListBox   honoured
    //
    // The widget's state is re-applied by its own OnCreate, so the
    // caller must have put everything it wants into the MODEL first —
    // which is exactly how the SDK works.
    //
    // `create` is called with the parent HWND and the instance handle,
    // and must assign the widget's `hwnd`. The old window is destroyed
    // FIRST, so the new one is created at the same z-order slot.
    //
    // `clearOwned` is called after the old window is gone, and must clear
    // the HWNDs of any child widgets the destroyed window owned — the
    // native windows died with their parent, but the Widget objects
    // still hold the stale handles, and OnCreate would otherwise skip
    // them (the creation paths check `if (!cw.hwnd)`).
    //
    // Returns true when the widget was rebuilt.
    template <class W, class Clear>
    inline bool RecreateWidget(W& w, HWND parent, HINSTANCE hi, Clear&& clearOwned) {
        if (!w.hwnd) return false;
        Application* app = g_currentApp;
        if (!app) return false;

        // Unregister the old window so a message that arrives for the
        // stale handle is not routed to this widget.
        app->unregisterHWND(w.hwnd);
        ::DestroyWindow(w.hwnd);
        w.hwnd = nullptr;

        // The native children died with their parent; clear the stale
        // handles so the creation path re-creates them.
        clearOwned();

        // Create the new window and register it, exactly as the normal
        // creation path does.
        w.OnCreate(parent, hi);
        if (!w.hwnd) return false;
        app->registerHWND(&w, w.hwnd);

        // A NEW native window is a blank slate, and the setup that
        // createAll applies after creating a window has to be applied
        // here too — otherwise the rebuilt control silently loses it.
        //
        // Measured (a DateTimePicker whose `showUpDown` was flipped at
        // runtime, which forces the recreate):
        //
        //     the font before the recreate: the window's font
        //     the font after  the recreate: DEFAULT_GUI_FONT
        //
        // The control was rendering in the stock 8pt system font while
        // every other control on the window was in the SDK's font — and
        // the LAYOUT was still measured against the window's font, so
        // the control's box did not match the text inside it.
        //
        // The same applies to the event-forwarding subclass (without it
        // the rebuilt control delivers no WM_DROPFILES and no
        // WM_CONTEXTMENU) and to the tooltip registration.
        app->setupRecreatedWidget(&w);
        return true;
    }

    // The same, for a widget that owns no child windows.
    template <class W>
    inline bool RecreateWidget(W& w, HWND parent, HINSTANCE hi) {
        return RecreateWidget(w, parent, hi, [] {});
    }

    // Per-IpAddress composite bookkeeping. Each IpAddress
    // widget (composed of 4 Edit fields + 3 dot Labels inside an
    // HStack) keeps its helper row + 4 Edit pointers in these maps
    // because the IpAddress struct itself is an aggregate (no
    // extra members can be added in-place). The maps are populated
    // in OnCreate and read from OnSync/SetValue.
    inline std::unordered_map<const void*, struct ::gui::HStack*> ipCompositeRow;
    inline std::unordered_map<const void*, std::array<struct ::gui::Edit*, 4>> ipCompositeFields;

    // The geometry of an IpAddress's four octet fields.
    //
    // The field width is derived from the FONT, not guessed: a field has
    // to fit "255" plus the Edit control's own left/right margins, or the
    // digits get clipped and the octet reads as a single digit.
    //
    // The dot separator gets a fixed, deliberately tiny width: it is an
    // INLINE element, and letting it claim its "natural" Label width made
    // the three dots reserve most of the control's width.
    inline const double kIpDotWidthDip = 8.0;

    // The gap between two adjacent parts of the composite row (field, dot,
    // field, ...). The row is an HStack with this spacing, and the
    // IpAddress's own natural width is derived from it — so both live here
    // to keep them from drifting apart.
    inline const double kIpRowSpacingDip = 2.0;

    // The width of one octet field, in DIPs.
    inline double IpFieldWidthDip() {
        // "255" is the widest legal octet. The text is measured in pixels
        // with the application's own (DPI-aware) font, converted to DIPs,
        // then given the Edit's horizontal margins (a themed Edit reserves
        // a few pixels on each side) plus a little slack.
        return MeasureTextDip(L"255") + 14.0;
    }

    // The natural width of the composite row: four fields, three dots and
    // the gaps between them.
    inline double IpRowNaturalWidthDip() {
        return 4 * IpFieldWidthDip()
             + 3 * kIpDotWidthDip
             + 3 * kIpRowSpacingDip;
    }
}

inline void Window::detach() {
    Application* app = app_;
    app_ = nullptr;
    if (!app) return;

    // Find our record. `windows` holds at most a handful of entries, and this
    // runs once per Window, so a linear scan is the right cost.
    for (size_t i = 0; i < app->windows.size(); ++i) {
        Application::Win* win = app->windows[i].get();
        if (!win || win->owner != this) continue;

        // Tear the native window down now rather than leaving it to
        // ~Application: the caller's Window is going away, and a window still
        // on screen after its content tree was freed would paint garbage.
        //
        // This is the same sequence ~Application performs, minus the
        // Application-wide bookkeeping.
        // Destroying a caller-owned window is NOT the application quitting, so
        // suppress the WM_QUIT that WM_DESTROY would otherwise post for the
        // "last window gone" case. See Application::detaching.
        ++app->detaching;
        if (win->tooltip && IsWindow(win->tooltip)) {
            DestroyWindow(win->tooltip);
            win->tooltip = nullptr;
        }
        if (win->hwnd && IsWindow(win->hwnd)) DestroyWindow(win->hwnd);
        --app->detaching;
        win->hwnd = nullptr;
        if (win->windowFont) {
            DeleteObject(win->windowFont);
            win->windowFont = nullptr;
        }
        // The record's `root` is about to dangle, so it must not survive.
        win->root = nullptr;
        if (win->state) {
            win->state->hwnd = nullptr;
            win->state->closing = true;
        }
        app->windows.erase(app->windows.begin() + (ptrdiff_t)i);
        return;
    }
}

inline int Window::showImpl(Application& app, HWND owner, bool modal) {
    // ── DPI awareness must be established BEFORE any DPI query ──────────
    //
    // The monitor's real DPI is what every size in this SDK is scaled
    // against, and it can only be read reliably once the THREAD is
    // Per-Monitor-V2 aware. `GetDpiForMonitor` asks the OS about the
    // monitor as the *process* currently sees it: in a DPI-unaware
    // context it answers with the SYSTEM dpi (96 on a machine whose
    // display is really 216), not the monitor's.
    //
    // That mismatch is silent and catastrophic for layout. `g_dpiScale`
    // was set from the system DPI (1.0) while the window font was built
    // at the monitor's DPI (216) — so every widget box was laid out at
    // 100% while its text was rendered at 225%. The text overflowed the
    // box and got clipped, and because the overflow depends on each
    // string's width, the visible symptom looked random: sometimes a
    // letter in the middle was missing, sometimes the whole tail was
    // gone, sometimes the label was blank.
    //
    // So: switch the thread's DPI context FIRST, then query the monitor.
    // The guard restores the previous context on every exit path.
    typedef DPI_AWARENESS_CONTEXT (WINAPI *STDAC)(DPI_AWARENESS_CONTEXT);
    STDAC stdac = detail::GetProcFn<STDAC>(L"user32.dll", "SetThreadDpiAwarenessContext");
    struct DpiCtxGuard {
        STDAC fn; DPI_AWARENESS_CONTEXT prev;
        ~DpiCtxGuard() { if (fn && prev) fn(prev); }
    } guard{ stdac, nullptr };
    if (stdac) guard.prev = stdac((DPI_AWARENESS_CONTEXT)-4);  // PerMonitorV2

    auto win = std::make_unique<Application::Win>();
    win->owner = this;
    // Remember which Application we were shown in, so the destructor can pull
    // the record back out. Cleared by ~Application (see below) so a Window
    // that outlives the Application never dereferences it.
    app_ = &app;
    win->title = title;
    win->size  = size;
    win->centerScreen = centerScreen;
      win->rtl = rightToLeft;
    win->dpi = app.dpi;
    win->root = content.get();
    // Propagate min-track-size to the Application::Win so
    // WM_GETMINMAXINFO can enforce them.
    win->size_minW = minWidth;
    win->size_minH = minHeight;

    // collect overlays (statusbars etc) and menus
    for (auto& e : overlays) win->children.push_back(std::move(e));
    for (auto& e : extras) {
        if (e->kind() && wcscmp(e->kind(), L"MenuBar") == 0) {
            win->children.insert(win->children.begin(), std::move(e));
        } else {
            win->children.push_back(std::move(e));
        }
    }

    // Register class
    static bool clsReg = false;
    WNDCLASSW wc{};
    if (!clsReg) {
        wc.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc   = AppWndProc;
        wc.hInstance     = app.hInst;
        // LoadImage with IMAGE_CURSOR + LR_SHARED is DPI-aware —
        // it returns a cursor sized for the monitor the window is on, so
        // on a 4K @ 200% monitor the cursor is proportionally larger
        // instead of being a 32×32 pixel mouse pointer that looks tiny.
        wc.hCursor       = (HCURSOR)LoadImageW(nullptr, IDC_ARROW, IMAGE_CURSOR,
                                                  0, 0, LR_SHARED);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"GuiSdkWindow";
        if (!RegisterClassW(&wc)) return -1;
        clsReg = true;
    }

    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    if (!resizable) style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    // A modal window is a DIALOG, not an application window: WS_POPUP +
    // caption + system menu. An owned WS_OVERLAPPEDWINDOW would still
    // offer a minimise box and (on some shells) a taskbar button, both of
    // which are wrong for a dialog the user has to answer.
    //
    // WS_EX_DLGMODALFRAME gives the double-thickness frame dialogs use;
    // it is cosmetic only, so the WndProc still treats this as an ordinary
    // GuiSdkWindow (no IsDialogMessage, no dialog template).
    DWORD exStyle = rightToLeft ? WS_EX_LAYOUTRTL : 0;
    if (modal) {
        style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
        exStyle |= WS_EX_DLGMODALFRAME;
    }
    // When maximized, add WS_MAXIMIZE to the create style so the
    // window is born maximized (Windows positions+sizes it on the
    // monitor before first paint).
    if (maximized && !modal) style |= WS_MAXIMIZE;

    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    int w = (int)std::lround(size.w);
    int hgt = (int)std::lround(size.h);
    // Figure out the DPI scale factor BEFORE creating the window.
    // In DPI-unaware mode, CreateWindowExW values are interpreted as
    // 100%-DPI pixels, so to get a window that's `size.w` wide AT
    // 100% DPI but rendered at the monitor's actual DPI, we have to
    // pass (size.w * dpiScale) to CreateWindowExW. We use
    // GetDpiForMonitor on the target monitor to figure out dpiScale.
    // Hoist monDpiX out of the inner block so we can use it to
    // create a per-window font at the monitor's actual DPI below.
    HMONITOR dpiMon = detail::PrimaryMonitor();
    UINT monDpiX = 96, monDpiY = 96;
    {
        typedef HRESULT (WINAPI *GDFM)(HMONITOR, int, UINT*, UINT*);
        GDFM pGDFM = detail::GetProcFn<GDFM>(L"shcore.dll", "GetDpiForMonitor");
        if (pGDFM) {
            pGDFM(dpiMon, 0 /*MDT_EFFECTIVE_DPI*/, &monDpiX, &monDpiY);
        } else {
            HDC dc = GetDC(nullptr);
            monDpiX = monDpiY = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
            ReleaseDC(nullptr, dc);
        }
        detail::g_dpiScale = (double)monDpiX / 96.0;
        w  = detail::DipToPx((double)w);
        hgt = detail::DipToPx((double)hgt);
    }
    // BOTH center-screen positioning and an unconditional screen-bounds
    // clamp, so a caller-supplied size is honoured up to the screen and
    // never clipped by the monitor frame — the size is clamped to the
    // primary monitor's work area with a 40-px margin regardless of
    // positioning mode (centered or fixed).
    HMONITOR mon = detail::PrimaryMonitor();
    MONITORINFO mi; mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    RECT wa = mi.rcWork;
    int sw = wa.right - wa.left;
    int sh = wa.bottom - wa.top;
    // GetMonitorInfoW returns the monitor's device-pixel work
    // area, which can be the wrong scale in some hosting scenarios —
    // most commonly an RDP / VNC session, where the remote monitor can
    // be a 4K display (3840x2052 px) while the session the user looks
    // at via Remote Desktop Client is rendered into a different pixel
    // budget. The monitor-frame clamp above would then happily create
    // a 2070-px window inside an "infinite" virtual frame, of which
    // only the leftmost slice actually reaches the user's eyes (a
    // "you can see the labels but they're hidden behind an etched frame
    // from the *next* row" symptom — labels drawn off-screen to the
    // right of the visible portion). Constraining the clamp to
    // GetSystemMetrics(SM_CXSCREEN) pins the window to "what the host
    // can actually let us see", and on a native desktop where the two
    // numbers agree the result is identical so there is no penalty.
    sw = std::min(sw, (int)GetSystemMetrics(SM_CXSCREEN));
    sh = std::min(sh, (int)GetSystemMetrics(SM_CYSCREEN));
    // Whatever (w, hgt) ends up being, never exceed the work area minus
    // a 40-px margin so the user can still grab the title bar and the
    // edges are not against the screen frame.
    if (w  > sw - 40) w  = std::max(64, sw - 40);
    if (hgt > sh - 40) hgt = std::max(64, sh - 40);
    // honour a caller-pinned position only when the clamp changed size
    // and no centering was asked for; otherwise the (x, y) left over from
    // the centred-or-default path stays at zero / centered.
    if (centerScreen) {
        x = wa.left + (sw - w) / 2;
        y = wa.top  + (sh - hgt) / 2;
    } else if (x == 0 && y == 0) {
        // Default position for non-centred windows: a sensible origin
        // inside the work area, so a freshly-created window is always
        // fully visible.
        x = wa.left + 40;
        y = wa.top  + 40;
    }
    // Remember the actual monitor DPI on the Win so the per-window
    // font can be created at the right size, and so WM_DPICHANGED can
    // update it correctly when the user drags the window between
    // monitors with different DPI scales.
    win->dpi = (int)monDpiX;
    // CreateWindowExW synchronously fires WM_CREATE inside the
    // call. AppWndProc's WM_CREATE handler needs to look up the owning
    // window by hwnd. Push the Win first, but also stash the Win pointer
    // in the GWLP_USERDATA of the soon-to-be-created window so that the
    // WM_CREATE lookup can find it even though win->hwnd is still null.
    // (AppWndProc falls back to GWLP_USERDATA if no hwnd match is found.)
    // The DPI-awareness context for this thread was already switched to
    // Per-Monitor-V2 at the top of this function — before the monitor's
    // DPI was queried — so the window inherits our desired awareness.
    //
    // Push the Win before creating the hwnd: WM_CREATE fires from inside
    // CreateWindowExW and the WndProc needs to find this entry to run
    // createAll/layoutRoot/syncAll. win->hwnd is still null at that point,
    // which is why AppWndProc also matches an hwnd-less entry.
    app.windows.push_back(std::move(win));
    // Create the window's font BEFORE the window exists.
    //
    // The order matters: CreateWindowExW fires WM_CREATE synchronously,
    // and the WM_CREATE handler runs createAll -> layoutRoot -> syncAll
    // — a FULL layout pass. If the per-window font did not exist yet,
    // that first pass would measure the text with the application-wide
    // `defaultFont` (sized for the SYSTEM dpi) while every control was
    // about to render with the window's own font (sized for the MONITOR's
    // dpi). On a machine where those two differ, the measured width was
    // smaller than the rendered width, so the text overflowed the box it
    // was measured for and got clipped — and because the overflow
    // depended on each string's width, the symptom looked random: a
    // letter missing in the middle, or the whole tail of the label gone.
    //
    // Creating the font first means the very first layout pass measures
    // with exactly the font the controls will render with.
    app.windows.back()->windowFont = MakeFont(app.options.font, app.windows.back()->dpi);
    // Pass `owner` as CreateWindowExW's hWndParent. For a non-WS_CHILD
    // window Win32 interprets that as OWNERSHIP, which is what we want:
    // the dialog floats above the owner, minimises with it, and stays out
    // of the taskbar. Passing nullptr (the default) gives a plain
    // independent top-level window.
    //
    // g_creatingWin tells the WndProc which entry in app.windows belongs
    // to the window being born (its hwnd is still null at WM_CREATE
    // time). The guard restores the previous value on every exit path.
    struct CreatingGuard {
        Application::Win* prev;
        ~CreatingGuard() { detail::g_creatingWin = prev; }
    } cguard{ detail::g_creatingWin };
    detail::g_creatingWin = app.windows.back().get();
    HWND h = CreateWindowExW(exStyle, L"GuiSdkWindow", title.c_str(), style,
        x, y, w, hgt, owner, nullptr, app.hInst, nullptr);
    if (!h) {
        if (app.windows.back()->windowFont) {
            DeleteObject(app.windows.back()->windowFont);
            app.windows.back()->windowFont = nullptr;
        }
        app.windows.pop_back();
        return -1;
    }
    // Publish the window to the shared state and to the Application's
    // window list. The state is what the WndProc uses to report a close
    // back to this Window object.
    state_->hwnd = h;
    app.windows.back()->hwnd = h;
    app.windows.back()->state = state_;

    // Hand the window the font it will lay its children out with.
    if (app.windows.back()->windowFont) {
        ::SendMessageW(h, WM_SETFONT, (WPARAM)app.windows.back()->windowFont, TRUE);
    }
    // Per-window icon (optional)
    if (!iconResource.empty() || iconResourceId != 0) {
        HICON big = nullptr, small = nullptr;
        if (iconResourceId != 0) {
            big   = (HICON)LoadImageW(app.hInst, MAKEINTRESOURCEW(iconResourceId), IMAGE_ICON, 32, 32, 0);
            small = (HICON)LoadImageW(app.hInst, MAKEINTRESOURCEW(iconResourceId), IMAGE_ICON, 16, 16, 0);
        } else {
            big   = (HICON)LoadImageW(app.hInst, iconResource.c_str(),        IMAGE_ICON, 32, 32, 0);
            small = (HICON)LoadImageW(app.hInst, iconResource.c_str(),        IMAGE_ICON, 16, 16, 0);
        }
        if (big)   ::SendMessageW(h, WM_SETICON, ICON_BIG,   (LPARAM)big);
        if (small) ::SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)small);
    }
    // (The Win is already in app.windows — see the push before
    // CreateWindowExW. That ordering is required because CreateWindowExW
    // synchronously fires WM_CREATE, and AppWndProc must find the Win.)

    // Windows may restore the window to a previous (possibly
    // off-screen / squished) position from its saved placement. Force the
    // requested position+size with MoveWindow, which overrides the
    // saved placement. Also pin the window to the primary monitor's work
    // area so it never appears on a tiny secondary display.
    if (centerScreen && !maximized) {
        // Skip the forced MoveWindow + SetWindowPlacement when the
        // window is supposed to come up maximized. SetWindowPlacement with
        // rcNormalPosition and showCmd=SW_SHOWNORMAL would override the
        // WS_MAXIMIZE we set in the create style and leave the window
        // at the requested 1280x720 size instead of full-screen.
        MoveWindow(h, x, y, w, hgt, TRUE);
        // Also clear the saved window placement so Windows can't
        // restore the window to a tiny (569x400) position on the next
        // launch. WINDOWPLACEMENT.length is set; ptMinPosition etc.
        // would otherwise persist across runs.
        WINDOWPLACEMENT wp; wp.length = sizeof(wp);
        GetWindowPlacement(h, &wp);
        wp.rcNormalPosition = { x, y, x + w, y + hgt };
        wp.showCmd = SW_SHOWNORMAL;
        SetWindowPlacement(h, &wp);
    }

    // WS_MAXIMIZE in the create style makes Windows size the
    // window to the monitor work area at create time, but the window is
    // NOT visible until we call ShowWindow.
    ShowWindow(h, (maximized && !modal) ? SW_SHOWMAXIMIZED : SW_SHOW);
    UpdateWindow(h);
    return 0;
}

inline int Window::show(Application& app) {
    return showImpl(app, /*owner*/ nullptr, /*modal*/ false);
}

inline int Window::show(Application& app, HWND owner) {
    return showImpl(app, owner, /*modal*/ false);
}

inline int Window::showModal(Application& app, HWND owner) {
    // A previous showModal() on this object may have left state behind.
    // Resetting it here means a Window can be reused for a second dialog.
    state_->closing = false;
    state_->closeResult = 0;

    if (showImpl(app, owner, /*modal*/ true) != 0) return -1;

    HWND self = state_->hwnd;
    if (!self) return -1;

    // Disable the owner: this is what makes the dialog modal. Win32 greys
    // the owner out and swallows mouse/keyboard input aimed at it, so the
    // user cannot interact with the parent until the dialog closes.
    //
    // The previous state is read with IsWindowEnabled BEFORE disabling,
    // NOT from EnableWindow's return value. MSDN documents EnableWindow
    // as returning "nonzero if the window was previously enabled", but
    // the observed behaviour is the opposite: measured on this machine,
    // a window that was ENABLED returned 0 from EnableWindow(h, FALSE),
    // and one that was DISABLED returned 1 from EnableWindow(h, TRUE).
    // Relying on the documented wording would therefore invert the
    // check and leave the owner permanently greyed out.
    //
    // Reading the state first also handles nesting: if the owner was
    // ALREADY disabled (an outer dialog is up), we must not re-enable it
    // when this dialog closes.
    bool ownerWasEnabled = false;
    if (owner && IsWindow(owner)) {
        ownerWasEnabled = (IsWindowEnabled(owner) != FALSE);
        EnableWindow(owner, FALSE);
    }

    // Nested message loop.
    //
    // The loop ends when THIS window is closed.
    //
    // Two conditions, because either can fire first:
    //   * state_->closing — set by close(), so the loop stops as soon as
    //     the request is made rather than waiting for the window to die.
    //   * IsWindow(self) — the ground truth. It covers the paths that
    //     never go through close(): the X button, Esc, Alt+F4, and the
    //     owner being torn down (which takes its owned windows with it).
    //
    // Both are needed. The flag alone would loop forever when the dialog
    // is dismissed by the user; IsWindow alone would keep the dialog on
    // screen for an extra frame after close() was called.
    MSG msg;
    bool sawQuit = false;
    while (!state_->closing && IsWindow(self)) {
        // WM_QUIT can only mean the whole application is shutting down
        // (the main window was closed behind the dialog). Stop pumping and
        // re-post below so Application::Run() sees it too.
        BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got == 0) { sawQuit = true; break; }   // WM_QUIT
        if (got == -1) break;                      // error
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // The window may still be alive: WM_CLOSE has been posted but not yet
    // dispatched when the loop noticed the flag. Destroying it here is
    // what actually frees the native window. The IsWindow guard makes
    // this idempotent.
    if (IsWindow(self)) DestroyWindow(self);

    // Restore the owner's previous enabled state. Only re-enable when we
    // were the ones who disabled it.
    if (owner && ownerWasEnabled && IsWindow(owner)) {
        EnableWindow(owner, TRUE);
        SetActiveWindow(owner);
    }

    // A WM_QUIT consumed inside the nested loop would otherwise be lost —
    // the outer loop would keep running against a dead application.
    if (sawQuit) PostQuitMessage((int)msg.wParam);

    int result = state_->closeResult;
    // The native window is gone. Clear the handle so a later close() or
    // hwnd() cannot touch a recycled HWND value.
    state_->hwnd = nullptr;
    return result;
}

inline void Window::close(int result) {
    state_->closeResult = result;
    // `closing` is set here as well as by the WndProc's WM_CLOSE handler:
    // setting it up front means a nested modal loop notices the request
    // even before the posted WM_CLOSE has been dispatched, so the dialog
    // does not stay on screen for an extra frame.
    state_->closing = true;
    if (state_->hwnd && IsWindow(state_->hwnd)) {
        ::PostMessageW(state_->hwnd, WM_CLOSE, 0, 0);
    }
}

inline HWND Window::hwnd() const {
    HWND h = state_->hwnd;
    return (h && IsWindow(h)) ? h : nullptr;
}

inline int Window::closeResult() const {
    return state_->closeResult;
}

// ───────────────────── layout helpers ─────────────────────

inline Size Widget::OnMeasure(Size /*avail*/) {
// The default must not return {0,0}: the widget would receive zero
// size in the parent container, be SetWindowPos'd to (0,0,0,0), and
// become invisible — leaving the user staring at an empty window with
// no diagnostic.
//
// So we assert in debug builds if a subclass forgot to override
// OnMeasure (which is a strong hint of an unfinished widget type),
// and return a sensible minimum so the user can at least see the
// widget in release builds. The msgbox nudge in DbgLog helps
// surface the issue.
#ifndef NDEBUG
    assert(false && "Widget::OnMeasure() not overridden — your custom widget "
                     "needs a Sized variant, or you're using plain Widget{} "
                     "directly. Returning 1×1 as a placeholder.");
#endif
    DbgLog(L"Widget::OnMeasure() not overridden — falling back to 1×1 placeholder.");
    return { 1.0, 1.0 };
}
inline void Widget::OnArrange(Rect final) {
    bounds_ = final;
}
inline void Widget::OnCreate(HWND /*parent*/, HINSTANCE /*hi*/) {}
inline void Widget::OnSync() {}
// OnAfterSync runs *after* every widget's OnSync. Used by containers
// (TabControl) to enforce final visibility state that may have been
// overwritten by descendant OnSync implementations calling SetWindowPos.
inline void Widget::OnAfterSync() {}

// ApplyVisible pushes a container-driven visibility state into the native
// window.
//
// The default implementation covers the widget's OWN HWND only. A widget
// that owns several native windows (or none) overrides this — see the
// declaration in gui.hpp for why that matters.
//
// `show` is the CONTAINER's opinion ("this page is selected"), not the
// widget's own `visible` flag: a widget the application explicitly hid
// stays hidden either way.
//
// `visibleApplied_` is deliberately NOT touched here. That cache belongs
// to the widget's OWN `visible` flag and is consumed by
// SyncPosAndEnable(); writing to it from here would make the next sync
// pass compare a stale value against `visible` and re-show the window
// that this call just hid.
inline void Widget::ApplyVisible(bool show) {
    if (!hwnd) return;
    // SetWindowPos with SWP_SHOWWINDOW / SWP_HIDEWINDOW (rather than
    // ShowWindow) because ShowWindow's SW_SHOW is documented as
    // "activates the window" — for a child control that is at best
    // meaningless and at worst steals focus. The SetWindowPos form also
    // matches what the TabControl's own visibility pass used to do, so
    // the z-order behaviour is unchanged.
    ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
        ((show && visible) ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
}

inline LRESULT Widget::OnWin32Message(HWND /*h*/, UINT /*m*/, WPARAM /*w*/, LPARAM /*l*/) {
    return 1; // not handled
}

// ───────────────────── Grid ─────────────────────
//
// Grid layout algorithm (CSS Grid-inspired):
//   1. Collect all children's min/pref sizes, keyed by their cell (col, row, colSpan, rowSpan)
//   2. Resolve column widths:
//        Auto: max child minW across rows in that column
//        Fixed: use the fixed value
//        Fill/Star (*): distribute remaining space equally
//        Percent: clamp to available width
//   3. Same for rows
//   4. Assign each child its cell bounds
//
// `Grid::OnMeasure` and `Grid::OnArrange` share one allocation rule:
// both call `GridSizer::Resolve` below, so the tracks always fit inside
// the offered box and measure/arrange never disagree about where the same
// widget belongs.

namespace detail {

struct GridSizer {
    std::vector<double> colW;
    std::vector<double> rowH;

    // Resolve every column width and row height for a content box of
    // `innerW x innerH`, given the grid's track definitions, its spacing,
    // and the per-cell content minimums.
    //
    // The critical invariant: the returned tracks plus the gaps between
    // them always fit inside innerW / innerH. Gap budget is deducted BEFORE
    // the Fixed / Percent / Star split, so the tracks only ever divide what
    // is genuinely left over.
    static GridSizer Resolve(const std::vector<GridLength>& columns,
                             const std::vector<GridLength>& rows,
                             const std::vector<std::vector<double>>& colMin,  // [col][row]
                             const std::vector<std::vector<double>>& rowMin,  // [row][col]
                             double innerW, double innerH,
                             double spacingX, double spacingY) {
        const int nc = (int)columns.size();
        const int nr = (int)rows.size();
        GridSizer out;
        out.colW.assign(nc, 0.0);
        out.rowH.assign(nr, 0.0);
        if (nc == 0 || nr == 0) return out;

        // Gaps consume real estate: nc columns produce nc-1 gaps.
        const double gapW = (nc > 1) ? spacingX * (nc - 1) : 0.0;
        const double gapH = (nr > 1) ? spacingY * (nr - 1) : 0.0;
        double availW = std::max(0.0, innerW - gapW);
        double availH = std::max(0.0, innerH - gapH);

        // ── columns ──
        double totalFixed = 0, totalPercent = 0, totalStar = 0;
        for (int c = 0; c < nc; ++c) {
            switch (columns[c].unit) {
                case GridUnit::Fixed:   out.colW[c] = std::max(0.0, columns[c].value); totalFixed += out.colW[c]; break;
                case GridUnit::Percent: totalPercent += std::max(0.0, columns[c].value); break;
                case GridUnit::Fill:
                case GridUnit::Auto:   totalStar += columns[c].value > 0 ? columns[c].value : 1.0; break;
            }
        }
        // Auto columns take their content minimum first.
        for (int c = 0; c < nc; ++c) {
            if (columns[c].unit != GridUnit::Auto) continue;
            double m = 0;
            for (int r = 0; r < nr; ++r) m = std::max(m, colMin[c][r]);
            out.colW[c] = m;
        }

        // Fixed columns are honoured verbatim but may not exceed the space
        // available: clamp them proportionally so a 3x300 column set inside a
        // 400-wide box shrinks to fit instead of painting off the right edge.
        if (totalFixed > availW && totalFixed > 0) {
            const double k = availW / totalFixed;
            for (int c = 0; c < nc; ++c) {
                if (columns[c].unit == GridUnit::Fixed) {
                    out.colW[c] *= k;
                    totalFixed -= out.colW[c];   // keep the running total in sync
                }
            }
        }

        double remainingW = availW - totalFixed;

        // Percent tracks are allocated out of what is left after Fixed, and
        // a set summing past 100% is eroded down so it cannot over-allocate.
        if (totalPercent > 0 && remainingW > 0) {
            double sumPercent = 0;
            for (int c = 0; c < nc; ++c) {
                if (columns[c].unit != GridUnit::Percent) continue;
                out.colW[c] = remainingW * std::max(0.0, columns[c].value) / 100.0;
                sumPercent += out.colW[c];
            }
            remainingW -= std::min(remainingW, sumPercent);
        }
        // Star tracks split whatever is still free.
        if (totalStar > 0 && remainingW > 0) {
            for (int c = 0; c < nc; ++c) {
                if (columns[c].unit != GridUnit::Auto && columns[c].unit != GridUnit::Fill) continue;
                const double w = columns[c].value > 0 ? columns[c].value : 1.0;
                out.colW[c] += remainingW * w / totalStar;
            }
        }
        // Anything still zero-width (Auto in an empty column, Fill with no
        // free space left) collapses rather than disappearing silently.
        for (int c = 0; c < nc; ++c) {
            if (out.colW[c] < 0) out.colW[c] = 0;
        }

        // ── rows ──
        double totalFixedH = 0;
        for (int r = 0; r < nr; ++r) {
            if (rows[r].unit != GridUnit::Fixed) continue;
            out.rowH[r] = std::max(0.0, rows[r].value);
            totalFixedH += out.rowH[r];
        }
        for (int r = 0; r < nr; ++r) {
            if (rows[r].unit != GridUnit::Auto && rows[r].unit != GridUnit::Fill) continue;
            double m = 0;
            for (int c = 0; c < nc; ++c) m = std::max(m, rowMin[r][c]);
            out.rowH[r] = m;
        }
        if (totalFixedH > availH && totalFixedH > 0) {
            const double k = availH / totalFixedH;
            for (int r = 0; r < nr; ++r) {
                if (rows[r].unit != GridUnit::Fixed) {
                    out.rowH[r] *= k;
                    totalFixedH -= out.rowH[r];
                }
            }
        }
        // Remaining Auto rows keep their content height. Only Fill rows are
        // stretch tracks; letting an Auto (content-sized) row absorb the
        // leftover height would inflate it past its content and push the
        // last row off the bottom of the grid.
        double remainingH = availH - totalFixedH;
        int nStretchRows = 0;
        for (int r = 0; r < nr; ++r)
            if (rows[r].unit == GridUnit::Fill) ++nStretchRows;
        if (remainingH > 0 && nStretchRows > 0) {
            for (int r = 0; r < nr; ++r)
                if (rows[r].unit == GridUnit::Fill) out.rowH[r] += remainingH / nStretchRows;
        }
        for (int r = 0; r < nr; ++r) if (out.rowH[r] < 0) out.rowH[r] = 0;

        // ── final clamp ──
        // Auto/Fill tracks that could not be shrunk by the Fixed clamp above
        // (because they are content-sized, not fixed) can still sum past the
        // box. Clamp them proportionally as a last resort so the grid's
        // painted area never exceeds the rect it was given.
        double sumW = 0; for (int c = 0; c < nc; ++c) sumW += out.colW[c];
        if (sumW > availW && sumW > 0) {
            const double k = availW / sumW;
            for (int c = 0; c < nc; ++c) out.colW[c] *= k;
        }
        double sumH = 0; for (int r = 0; r < nr; ++r) sumH += out.rowH[r];
        if (sumH > availH && sumH > 0) {
            const double k = availH / sumH;
            for (int r = 0; r < nr; ++r) out.rowH[r] *= k;
        }
        return out;
    }
};

    // Resolve which cells each grid child actually occupies.
    //
    // The measure pass and the arrange pass MUST agree on this, or the
    // track sizes and the widget placements describe different grids.
    // They used to disagree: the measure pass used the caller's requested
    // cell, while the arrange pass used the first cell that happened to be
    // free. When a span overlapped a neighbour, the measure pass sized
    // the row for the requested cell and the arrange pass put the widget
    // in a different one — so the widget landed in a row that had been
    // given no height at all and came out 0 pixels tall.
    //
    // `hints` maps a child to its requested (col, row, colSpan, rowSpan).
    // The result is one placement per placed child.
    //
    // Rules (all of them caller-error tolerant, none of them lossy):
    //   * a child whose requested cell is out of range is skipped — it has
    //     no place in this grid;
    //   * a child whose requested cell is already taken moves to the
    //     first free cell, searching row-major from the top-left;
    //   * a span that runs into an already-taken cell is truncated to the
    //     free cells it can take;
    //   * a child that finds no free cell at all (the grid is full)
    //     still gets its REQUESTED cell, overlapping whoever is there.
    //     It is not dropped: an un-arranged widget keeps its default 2x2
    //     rect, so it is invisible and unclickable while the widget it
    //     overlaps grows over it. Overlapping is visibly wrong; being
    //     invisible is silently wrong, and the caller has to be able to
    //     SEE the mistake.
    template<class Placement>
    inline void ResolveGridCells(
            const std::vector<std::unique_ptr<Widget>>& children,
            const std::unordered_map<Widget*, GridCellHint>& hints,
            int nc, int nr,
            std::vector<Placement>& out) {
        out.clear();
        std::vector<std::vector<Widget*>> owner(nr, std::vector<Widget*>(nc, nullptr));
        for (auto& ch : children) {
            if (!ch) continue;
            if (!ch->visible) continue;
            auto h = hints.find(ch.get());
            if (h == hints.end()) continue;
            int col = h->second.col, row = h->second.row;
            if (row < 0 || col < 0 || row >= nr || col >= nc) continue;
            const int csp = std::max(1, h->second.colSpan);
            const int rsp = std::max(1, h->second.rowSpan);

            // The origin: the requested cell if it is free, otherwise the
            // first free cell in row-major order.
            int orgCol = col, orgRow = row;
            bool gridFull = false;
            if (owner[orgRow][orgCol]) {
                orgCol = -1;
                for (int r = 0; r < nr && orgCol < 0; ++r)
                    for (int c = 0; c < nc; ++c)
                        if (!owner[r][c]) { orgRow = r; orgCol = c; break; }
                if (orgCol < 0) {
                    // The grid is full. Keep the requested cell and
                    // overlap — see the note above.
                    orgCol = col; orgRow = row;
                    gridFull = true;
                }
            }

            // Truncate the span at the first already-taken cell, unless
            // the grid was full (then there is nothing to truncate to and
            // the widget simply overlaps).
            int colEnd = orgCol, rowEnd = orgRow;
            if (gridFull) {
                colEnd = std::min(orgCol + csp, nc);
                rowEnd = std::min(orgRow + rsp, nr);
            } else {
                for (int c = orgCol; c < std::min(orgCol + csp, nc); ++c) {
                    bool free = true;
                    for (int r = orgRow; r < std::min(orgRow + rsp, nr); ++r)
                        if (owner[r][c]) { free = false; break; }
                    if (!free) break;
                    colEnd = c + 1;
                }
                for (int r = orgRow; r < std::min(orgRow + rsp, nr); ++r) {
                    bool free = true;
                    for (int c = orgCol; c < colEnd; ++c) if (owner[r][c]) { free = false; break; }
                    if (!free) break;
                    rowEnd = r + 1;
                }
            }
            out.push_back(Placement{ ch.get(), orgCol, orgRow,
                                     colEnd - orgCol, rowEnd - orgRow });
            owner[orgRow][orgCol] = ch.get();
            for (int r = orgRow; r < rowEnd; ++r)
                for (int c = orgCol; c < colEnd; ++c)
                    if (!owner[r][c]) owner[r][c] = ch.get();
        }
    }

} // namespace detail

inline Size Grid::OnMeasure(Size available) {
    // Resolve the `kInherit` sentinels of the spacing / padding against
    // the application's density (see VStack::OnMeasure).
    detail::ResolveContainerMetrics(spacingX, spacingY,
                                    paddingLeft, paddingTop,
                                    paddingRight, paddingBottom);
    if (columns.empty()) columns.push_back({});
    if (rows.empty()) rows.push_back({});

    int nc = (int)columns.size();
    int nr = (int)rows.size();

    // Per-cell content minimums, taken from each child's preferred size and
    // spread evenly across the cells it spans.
    std::vector<std::vector<double>> colMin(nc, std::vector<double>(nr, 0.0));
    std::vector<std::vector<double>> rowMin(nr, std::vector<double>(nc, 0.0));

    // The cells each child ACTUALLY occupies. This is resolved by the
    // shared helper so that this pass and OnArrange describe the same
    // grid — see the helper for why that matters.
    detail::ResolveGridCells(children, cellHints, nc, nr, placements);

    // Measure each child ONCE and remember the sizes — the arrange pass
    // reuses them instead of measuring the children a second time against
    // a different available size. See detail::ChildSizeCache.
    //
    // The children are measured against the CONTENT box — the grid's box
    // minus its padding — because that is the box the arrange pass lays
    // them out in (see the `innerW` / `innerH` the track sizer uses).
    // Measuring them against the full offered box gave a child that sizes
    // itself relative to its box a different answer in the two passes.
    //
    // A PINNED size wins over the offered one. The grid's pinned size is
    // its TOTAL size, and the grid is arranged into that pinned box, so
    // the children have to be measured against the pinned CONTENT box —
    // otherwise a grid pinned to 120 DIPs inside a 500-DIP parent measured
    // its children against 500 DIPs and then arranged them in 120. A child
    // that sizes itself relative to its box (one that reports a fraction
    // of the width) then got two completely different answers, and the
    // layout the grid produced was not the layout it had measured.
    //
    // The same applies to the track sizing below: the tracks are resolved
    // against the same content box the children were measured against.
    const double gridW = (fixedWidthDip()  > 0) ? fixedWidthDip()  : available.w;
    const double gridH = (fixedHeightDip() > 0) ? fixedHeightDip() : available.h;
    const double measureW = std::max(1.0, gridW - paddingLeft - paddingRight);
    const double measureH = std::max(1.0, gridH - paddingTop - paddingBottom);
    std::vector<Size> childSizes;
    childSizes.reserve(children.size());
    for (auto& c : children) {
        if (!c || !c->visible) { childSizes.push_back(Size{ 0.0, 0.0 }); continue; }
        childSizes.push_back(c->OnMeasure({ measureW, measureH }));
    }
    detail::CacheChildSizes(children, childSizes, childSizes_);

    // The track minimums come from the sizes measured above. The arrange
    // pass reads the SAME numbers (from the cache), so both passes size
    // the tracks from one source.
    for (const auto& pl : placements) {
        Widget* child = pl.widget;
        const int col = pl.col, row = pl.row;
        const int colEnd = col + pl.colSpan - 1;
        const int rowEnd = row + pl.rowSpan - 1;
        const int csp = pl.colSpan;
        const int rsp = pl.rowSpan;
        // The child's index in `children` — found by POINTER, not by
        // counting: a child that was skipped (no cell hint, or out of
        // range) is NOT in the placements list, so counting would pair a
        // placement with the wrong child's size.
        const Size* cs = nullptr;
        for (size_t i = 0; i < children.size(); ++i) {
            if (children[i].get() == child) { cs = &childSizes[i]; break; }
        }
        if (!cs) continue;
        for (int r = row; r <= rowEnd; ++r)
            for (int c = col; c <= colEnd; ++c) {
                colMin[c][r] = std::max(colMin[c][r], cs->w / (double)csp);
                rowMin[r][c] = std::max(rowMin[r][c], cs->h / (double)rsp);
            }
    }

    // The tracks are sized against the SAME content box the children were
    // measured against — the grid's own (pinned, if any) box minus the
    // padding. They used to be resolved against the OFFERED box, so a
    // pinned grid sized its tracks for a box it was never going to be
    // arranged into.
    const double innerW = measureW;
    const double innerH = measureH;
    detail::GridSizer sz = detail::GridSizer::Resolve(
        columns, rows, colMin, rowMin, innerW, innerH, spacingX, spacingY);

    // The preferred size is what the tracks actually consumed (including the
    // gaps), never more than what was offered — so a parent that hands us a
    // tight box gets a tight preferred size back and does not grow to fit a
    // grid that cannot shrink.
    double contentW = paddingLeft + paddingRight;
    double contentH = paddingTop + paddingBottom;
    for (int c = 0; c < nc; ++c) contentW += sz.colW[c] + (c < nc - 1 ? spacingX : 0);
    for (int r = 0; r < nr; ++r) contentH += sz.rowH[r] + (r < nr - 1 ? spacingY : 0);
    contentW = std::min(contentW, std::max(0.0, gridW));
    contentH = std::min(contentH, std::max(0.0, gridH));

    prefW_ = contentW; prefH_ = contentH;
    minW_ = prefW_; minH_ = prefH_;
    // Honour a caller-pinned size so a grid can be sized directly instead of
    // relying on Fixed rows to pin it.
    if (fixedHeightDip() > 0) { prefH_ = fixedHeightDip(); minH_ = prefH_; }
    if (fixedWidthDip()  > 0) { prefW_ = fixedWidthDip();  minW_ = prefW_; }
    applyDefaultGrow(0, 0);
    return { prefW_, prefH_ };
}

inline void Grid::OnArrange(Rect final) {
    bounds_ = final;
    if (columns.empty()) columns.push_back({});
    if (rows.empty()) rows.push_back({});
    const int nc = (int)columns.size(), nr = (int)rows.size();

    // The cells each child occupies — resolved with the SAME helper the
    // measure pass used, so the two passes describe the same grid. See
    // detail::ResolveGridCells for why that matters.
    detail::ResolveGridCells(children, cellHints, nc, nr, placements);

    // The child sizes come from the MEASURE pass's cache. The arrange
    // pass does NOT measure the children again.
    //
    // It used to: it called OnMeasure({ final.w, final.h }) and used what
    // came back. But that re-measures the children against the box the
    // grid was ACTUALLY given, while the measure pass measured them
    // against the box the grid was OFFERED — different numbers whenever
    // the grid is nested in a stack (the stack offers its children the
    // height left after the children before them). So a child that sizes
    // itself relative to its box got two different answers, and the two
    // passes described two different grids.
    //
    // Worse, the two passes seeded the sizer from DIFFERENT numbers: the
    // measure pass used the child's measured PREFERRED size, the arrange
    // pass used the child's declared MINIMUM (`minW_` / `minH_`). For a
    // stack child — whose `minH_` is deliberately 0 so it can be
    // squeezed — that minimum is 0, so the arrange pass sized the track
    // for ZERO content and the child came out 0 pixels tall.
    //
    // So both passes now read the SAME cached sizes.
    //
    // The fallback box (used only when the cache does not describe the
    // current child list) is the CONTENT box — the same one the measure
    // pass uses. It used to be the grid's FULL box, so a tree that
    // changed between the two passes produced two different answers.
    std::vector<Size> scratch;
    const std::vector<Size>& childSizes =
        detail::ArrangeChildSizes(children,
                                  Size{ std::max(1.0, final.w - paddingLeft - paddingRight),
                                        std::max(1.0, final.h - paddingTop - paddingBottom) },
                                  scratch, childSizes_);

    std::vector<std::vector<double>> colMin(nc, std::vector<double>(nr, 0.0));
    std::vector<std::vector<double>> rowMin(nr, std::vector<double>(nc, 0.0));
    for (const auto& pl : placements) {
        Widget* ch = pl.widget;
        const int col = pl.col, row = pl.row;
        const int colEnd = col + pl.colSpan - 1;
        const int rowEnd = row + pl.rowSpan - 1;
        const int csp = pl.colSpan, rsp = pl.rowSpan;
        // The child's measured size. The index is found by POINTER, not
        // by counting: a child that was skipped (no cell hint, or out of
        // range) is NOT in the placements list, so counting would pair a
        // placement with the wrong child's size.
        const Size* cs = nullptr;
        for (size_t i = 0; i < children.size(); ++i) {
            if (children[i].get() == ch) { cs = &childSizes[i]; break; }
        }
        if (!cs) continue;
        for (int r = row; r <= rowEnd; ++r)
            for (int c = col; c <= colEnd; ++c) {
                colMin[c][r] = std::max(colMin[c][r], cs->w / (double)csp);
                rowMin[r][c] = std::max(rowMin[r][c], cs->h / (double)rsp);
            }
    }

    const double innerW = final.w - paddingLeft - paddingRight;
    const double innerH = final.h - paddingTop - paddingBottom;
    detail::GridSizer sz = detail::GridSizer::Resolve(
        columns, rows, colMin, rowMin, innerW, innerH, spacingX, spacingY);
    const std::vector<double>& colW = sz.colW;
    const std::vector<double>& rowH = sz.rowH;

    // Prefix offsets for each row / column edge. Computing these once up
    // front means the placement loop below is O(1) per cell and, more
    // importantly, that the running cursor can never drift out of sync with
    // the gap rules the sizer assumed.
    std::vector<double> colX(nc, 0.0), rowY(nr, 0.0);
    {
        double x = final.x + paddingLeft;
        for (int c = 0; c < nc; ++c) { colX[c] = x; x += colW[c] + (c < nc - 1 ? spacingX : 0); }
        double y = final.y + paddingTop;
        for (int r = 0; r < nr; ++r) { rowY[r] = y; y += rowH[r] + (r < nr - 1 ? spacingY : 0); }
    }

    // Place every widget at the cell it was given. The placements come
    // straight from ResolveGridCells, so the widget's box is derived from
    // the SAME cells the measure pass sized the tracks with.
    for (const auto& pl : placements) {
        const int c = pl.col, r = pl.row;
        const int colEnd = c + pl.colSpan - 1;
        const int rowEnd = r + pl.rowSpan - 1;

        // Span box = from this cell's origin to the far edge of the last
        // spanned cell (exclusive of any trailing gap).
        const double x = colX[c];
        const double y = rowY[r];
        const double spanW = std::max(0.0, colX[colEnd] + colW[colEnd] - x);
        const double spanH = std::max(0.0, rowY[rowEnd] + rowH[rowEnd] - y);

        pl.widget->OnArrange({ x, y, spanW, spanH });
    }
}

// ───────────────────── VStack / HStack / GroupBox / ScrollView ─────────────────────

inline Size VStack::OnMeasure(Size available) {
    // Resolve the `kInherit` sentinels of the spacing / padding against
    // the application's density. This happens once — the resolved values
    // are written back, so every later pass sees the same numbers.
    detail::ResolveContainerMetrics(spacing, paddingLeft, paddingTop,
                                     paddingRight, paddingBottom);
    // Honour a caller-pinned height/width before anything else, so a
    // container can be given an exact size without having to wrap it in a
    // Grid.
    //
    // The pinned size is the container's TOTAL size — the box including its
    // own padding. So the padding is NOT taken off here: the common code
    // below takes it off exactly once, and taking it off twice made the
    // children 2x the padding narrower than the box they were arranged
    // into. (Measured: a VStack pinned to 200 wide with 10-DIP side padding
    // offered its child 160 DIPs, while the arrange pass gave it 180.)
    double availH = available.h;
    if (fixedHeightDip() > 0) availH = fixedHeightDip();
    double availW = available.w;
    if (fixedWidthDip()  > 0) availW = fixedWidthDip();
    // The children live in the CONTENT box — the box minus the padding.
    //
    // The arrange pass hands them `final.w - paddingLeft - paddingRight`,
    // so the measure pass has to offer the SAME width. It used to offer
    // the full `available.w` (padding included), so a child that sizes
    // itself relative to the box it is offered (one that reports a
    // fraction of its width, one that wraps) got two different answers
    // from the two passes, and the two passes described two different
    // layouts.
    availW -= paddingLeft + paddingRight;
    if (availW < 1) availW = 1;

    double totalFixedH = paddingTop + paddingBottom;
    // The widest CHILD, without the padding.
    //
    // The padding is added back when the preferred width is computed below —
    // the container's preferred width is its TOTAL width, padding included.
    // Seeding `maxW` with the padding sum and then taking the max against
    // the children's widths made the padding a FLOOR instead of an ADDEND:
    // a VStack with a 50-DIP child and 10-DIP side padding reported 50 DIPs
    // wide instead of 70, so a parent that sized it to its preferred width
    // gave the content box only 30 DIPs and the child was squeezed into it.
    double maxChildW = 0;
    int nVisible = 0;
    // The children are measured ONE AT A TIME here, with the height that is
    // left AFTER the children before them — so a child that sizes itself
    // relative to the box it is offered gets a different answer than it
    // would in the arrange pass.
    //
    // So the sizes are CACHED: the arrange pass reuses them instead of
    // measuring the children a second time against a different height.
    // See detail::ChildSizeCache for the measurement.
    std::vector<Size> childSizes;
    childSizes.reserve(children.size());
    for (auto& c : children) {
        if (!c->visible) { childSizes.push_back(Size{ 0.0, 0.0 }); continue; }
        ++nVisible;
        Size childAvail{ availW, availH - totalFixedH };
        Size cs = c->OnMeasure(childAvail);
        if (cs.h <= 0) cs.h = 0;
        if (cs.w <= 0) cs.w = 0;
        childSizes.push_back(cs);
        totalFixedH += cs.h;
        if (cs.w > maxChildW) maxChildW = cs.w;
    }
    // Remember what was measured, so the arrange pass can reuse it
    // instead of measuring the children a second time against a
    // different available size. See detail::ChildSizeCache.
    detail::CacheChildSizes(children, childSizes, childSizes_);
    // Gap budget must be derived from the VISIBLE child count:
    // n visible children get n-1 gaps, not n.
    totalFixedH += detail::GapBudget::Make(nVisible, spacing).total;
    // The preferred width is the CONTENT width plus the padding — the
    // container's TOTAL width.
    //
    // The padding used to be a FLOOR (the widest child could never be
    // narrower than the padding sum) instead of an ADDEND, so the reported
    // width was `max(childWidth, paddingSum)` — the padding was only
    // included when the content was narrower than the padding itself.
    // A VStack with a 50-DIP child and 10-DIP side padding therefore
    // reported 50 DIPs instead of 70, and a parent that sized the stack to
    // its preferred width handed the content box 30 DIPs — the child was
    // squeezed into a third of its natural width.
    //
    // The HStack and the Grid both add the padding back explicitly; this
    // brings the VStack in line with them.
    prefW_ = maxChildW + paddingLeft + paddingRight;
    prefH_ = totalFixedH;
    minW_  = prefW_;
    minH_  = 0;
    // A pinned height wins over the measured content height. This is
    // what lets a caller reserve exactly N DIPs for a stack (and, combined
    // with the overflow logic in OnArrange, clip/shrink the content to fit)
    // instead of having to fake it with a Grid.
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
    if (fixedWidthDip()  > 0) prefW_ = fixedWidthDip();
    // A stack typically wants all available width. The caller's own hint
    // (setFlexGrow) is preserved — it is the LARGER of the two that wins,
    // and a caller who asked for a specific ratio gets it.
    applyDefaultGrow(1, 0);
    return { minW_, prefH_ };
}

inline void VStack::OnArrange(Rect final) {
    bounds_ = final;
#ifndef NDEBUG
    // Gate the FORMATTING, not just the write. swprintf is itself a real
    // cost (and typeid().name() below is worse), and this block sits in the
    // layout hot path — one line per child, per arrange. Checking the trace
    // switch first means a default build does no formatting work at all.
    if (detail::TraceEnabled()) {
        wchar_t b[256];
        swprintf(b, 256, L"  VStack.OnArrange final=(%d,%d %dx%d)",
                 (int)final.x, (int)final.y, (int)final.w, (int)final.h);
        DbgLog(b);
    }
#endif
    double y = final.y + paddingTop;
    double innerW = final.w - paddingLeft - paddingRight;
    double remaining = final.h - paddingTop - paddingBottom;
    // The child sizes come from the MEASURE pass, which measured them
    // against the height that was left AFTER the children before them.
    //
    // Measuring them AGAIN here would offer them the FULL remaining height
    // instead — a different constraint — so a child that sizes itself
    // relative to its box would get two different answers, and the two
    // passes would describe different layouts.
    //
    // The cached sizes are reused only when they were measured for the
    // CURRENT child list; otherwise the children are measured again (the
    // layout changed under us). See detail::ChildSizeCache.
    std::vector<Size> scratch;
    const std::vector<Size>& childSizes =
        detail::ArrangeChildSizes(children, Size{ innerW, remaining }, scratch, childSizes_);
    // Count the visible children once — the gap budget below and the shrink
    // passes both key off it.
    int nVisibleV = 0;
    for (auto& c : children) if (c->visible) ++nVisibleV;
    detail::GapBudget gapB = detail::GapBudget::Make(nVisibleV, spacing);
    double gaps = gapB.total;

    // Overflow shrink. A stack whose children are taller than the box (plus
    // spacing) must shrink them, otherwise every child keeps its full
    // preferred height, the stack overflows its parent, and it paints
    // straight over whatever was laid out below it in the window.
    //
    // The subtlety worth keeping in mind: almost every widget's OnMeasure
    // sets minH_ = prefH_, so a naive "shrink down to the declared minimum"
    // has a zero-sized pool and does nothing. The categories that actually
    // mean something are:
    //   * fixedHeight > 0  — an explicit request; honoured as long as
    //                        possible, squeezed only if nothing else will
    //                        do, because overflowing the parent is worse.
    //   * fixedHeight == 0 — merely measured to a preferred size; no promise
    //                        was made, so its floor is 0 and it can absorb
    //                        the entire shortfall.
    std::vector<double> heights;
    heights.reserve(children.size());
    for (size_t i = 0; i < children.size(); ++i) {
            if (!children[i]->visible) { heights.push_back(0); continue; }
            heights.push_back(childSizes[i].h);
        }

        double used = 0;
        for (double h : heights) used += h;
        used += gaps;

        // Three-pass overflow shrink. Each pass targets a different category
        // of children so a small overflow only squeezes the safest targets.
        //   1. flexible (non-fixedHeight) — may go to 0
        //   2. fixedHeight — squeezed proportionally, last resort before gap
        //      trimming because honouring a pinned height is the lesser sin
        //      than letting the stack paint outside its own bounds
        //   3. the gap budget itself — final guard so we never push a child
        //      past the bottom edge no matter what the children ask for
        if (used > remaining && remaining > 0) {
            auto shrink = [&](bool fixed) {
                double pool = 0;
                for (size_t i = 0; i < children.size(); ++i) {
                    if (!children[i]->visible) continue;
                    if ((children[i]->fixedHeight > 0) == fixed) pool += heights[i];
                }
                if (pool <= 0) return;
                double take = std::min(used - remaining, pool);
                double k = take / pool;
                for (size_t i = 0; i < children.size(); ++i) {
                    if (!children[i]->visible) continue;
                    if ((children[i]->fixedHeight > 0) == fixed) heights[i] -= heights[i] * k;
                }
                used -= take;
            };
            shrink(/*fixed=*/false);
            if (used > remaining) shrink(/*fixed=*/true);
            if (used > remaining && gaps > 0) {
                double trim = std::min(used - remaining, gaps);
                gaps -= trim;
                used -= trim;
            }
        }

    double usedAfter = 0;
    for (double h : heights) usedAfter += h;
    double freeSpace = remaining - usedAfter - gaps;
    if (freeSpace < 0) freeSpace = 0;
    // VStack intentionally does NOT distribute leftover vertical space by
    // default. Distributing it makes every child GroupBox balloon to the
    // full window height (their internal VStacks/HStacks would then have
    // huge empty space). An empty band at the bottom of an over-tall
    // window is the lesser evil vs. every panel being over-stretched.
    // HStack keeps the same policy: a child only grows if it asked via
    // setFlexGrow/growX_.
    double totalGrow = 0;
    for (auto& c : children) if (c->visible) totalGrow += c->growY_;

    // Distribute leftover space and place each child. The per-child gap
    // comes from the *trimmed* total `gaps` (the overflow pass above may
    // have reduced it). Re-deriving from a stale snapshot would push
    // trailing children back outside the fitted box.
    size_t idx = 0;
    const double perGapV = (nVisibleV > 1) ? gaps / (double)(nVisibleV - 1) : 0.0;

    for (auto& c : children) {
        if (!c->visible) { ++idx; continue; }
        const Size& cs = childSizes[idx];
        double extra = (totalGrow > 0 && c->growY_ > 0) ? freeSpace * (c->growY_ / totalGrow) : 0;
        double h = heights[idx] + extra;
        double x = final.x + paddingLeft;
        double w = innerW;
        // A child that pinned its own width keeps it.
        //
        // The cross axis of a VStack is horizontal, and "stretch to fill" is
        // the default there — but stretching must NOT override a size the
        // caller explicitly asked for. Handing a pinned-width child the full
        // inner width silently discarded `fixedWidth`: the control was
        // created at the pinned size and then RESIZED to the stack's width,
        // so the layout box no longer matched the widget's own measurement.
        //
        // For a plain text control that was merely wasteful. For a raster
        // widget it was visibly wrong: `Image` draws the bitmap stretched to
        // fill its control rect (see ImageDrawItem), so a 64-DIP square PNG
        // in a VStack was smeared across the full width of the window. The
        // same applied to `Animate`, which centres its frame in a larger
        // control but still reported the stretched box.
        //
        // The pinned width wins over the stretch.
        //
        // The x offset below still uses the child's MEASURED width (cs.w),
        // which for a pinned child IS the pinned width — so Center and Right
        // alignment place the narrower box correctly against the same inner
        // width, and the offset arithmetic for unpinned children is unchanged.
        if (c->fixedWidthDip() > 0) w = std::min(innerW, c->fixedWidthDip());
        if (align == Align::Center) x += (innerW - cs.w) / 2.0;
        else if (align == Align::Right) x += (innerW - cs.w);
#ifndef NDEBUG
        // Same reasoning as the VStack header above: gate the formatting,
        // because typeid(*c).name() plus a six-argument swprintf per child
        // per arrange is one of the most expensive things in the layout
        // engine when it runs unconditionally.
        if (detail::TraceEnabled()) {
            wchar_t b[256];
            swprintf(b, 256, L"    VStack child '%s' OnArrange=(%d,%d %dx%d) prefW=%g prefH=%g",
                     typeid(*c).name(), (int)x, (int)y, (int)w, (int)h, cs.w, cs.h);
            DbgLog(b);
        }
#endif
        c->OnArrange({ x, y, w, h });
        y += h;
        if (idx + 1 < children.size()) y += perGapV;
        ++idx;
    }
}

inline void VStack::OnCreate(HWND /*parent*/, HINSTANCE /*hi*/) {}
inline void VStack::OnSync() {}

// ───────────────────── HStack with wrap support ─────────────────────
//
// Greedy CSS-Flexbox line-breaking:
//   1. Measure each child with the full available width to get its
//      natural size (so wrap mode is honest about content sizes).
//   2. Pack children into rows greedily: keep adding until the next
//      child would overflow the available width, then start a new row.
//   3. Each row's height is the max child height in that row.
//   4. Total height = sum of row heights + wrapSpacing between rows.

// The ONE greedy line-breaking algorithm.
//
// Both the measure and the arrange pass have to break the wrap rows the
// same way. Two copies of this loop are two chances to drift apart, and
// they DID: the measure pass broke rows against the width the stack was
// OFFERED, the arrange pass against the width it was GIVEN.
//
// The inputs are the width of the CONTENT box and the children's measured
// sizes. The arrange pass passes the CACHED sizes, so a child is still
// measured exactly once per layout pass.
//
// A hidden child is skipped entirely — it takes no space and is not in
// any row.
inline std::vector<HStack::WrapRow> HStack::BreakRows(
    const std::vector<std::unique_ptr<Widget>>& children,
    const std::vector<Size>& sizes,
    double availW, double spacing) {
    std::vector<WrapRow> rows;
    WrapRow curRow;
    for (size_t i = 0; i < children.size(); ++i) {
        if (!children[i] || !children[i]->visible) continue;
        if (i >= sizes.size()) break;
        const double cw = sizes[i].w;
        const double ch = sizes[i].h;
        // The gap is added only BETWEEN two children of the same row, so
        // the first child of a row costs nothing extra.
        const double gap = curRow.indices.empty() ? 0.0 : spacing;
        if (!curRow.indices.empty() && availW > 0 &&
            curRow.width + gap + cw > availW) {
            rows.push_back(curRow);
            curRow = WrapRow{};
        }
        curRow.indices.push_back(i);
        curRow.width += (curRow.indices.size() > 1 ? spacing : 0) + cw;
        if (ch > curRow.height) curRow.height = ch;
    }
    if (!curRow.indices.empty()) rows.push_back(curRow);
    return rows;
}

inline Size HStack::OnMeasure(Size available) {
    // Resolve the `kInherit` sentinels of the spacing / padding against
    // the application's density (see VStack::OnMeasure).
    detail::ResolveContainerMetrics(spacing, paddingLeft, paddingTop,
                                     paddingRight, paddingBottom);
    if (wrapSpacing < 0) wrapSpacing = ActiveMetrics().spacing;
    // Honour a caller-pinned height/width, mirroring VStack. Without this,
    // a caller could not reserve space for an HStack without wrapping it in
    // a Grid hack, which produced the same "empty band / hidden label"
    // artifact.
    //
    // The pinned size is the container's TOTAL size, so the padding is NOT
    // taken off here — the common code below takes it off exactly once.
    // Taking it off in both places made the children 2x the padding
    // narrower than the box they were arranged into.
    double availW = available.w;
    double availH = available.h;
    if (fixedWidthDip() > 0) availW = fixedWidthDip();
    if (fixedHeightDip() > 0) availH = fixedHeightDip();
    // The children live in the CONTENT box — the box minus the padding.
    //
    // The arrange pass hands them `final.w - paddingLeft - paddingRight`,
    // so the measure pass has to offer the SAME width. It used to offer
    // the full `available.w` (padding included), so a child that sizes
    // itself relative to the box it is offered got two different answers
    // from the two passes.
    availW -= paddingLeft + paddingRight;
    if (availW < 1) availW = 1;
    if (availH < 1) availH = 1;

    // The budget of the content box, in pixels of width. The children are
    // measured one at a time against what is LEFT of it.
    double totalFixedW = 0;
    double maxH = paddingTop + paddingBottom;
    if (!wrap) {
        int nVisible = 0;
        // The children are measured ONE AT A TIME here, with the width that
        // is left AFTER the children before them — so a child that sizes
        // itself relative to the box it is offered gets a different answer
        // than it would in the arrange pass.
        //
        // So the sizes are CACHED: the arrange pass reuses them instead of
        // measuring the children a second time against a different width.
        // See detail::ChildSizeCache for the measurement.
        std::vector<Size> childSizes;
        childSizes.reserve(children.size());
        for (auto& c : children) {
            if (!c->visible) { childSizes.push_back(Size{ 0.0, 0.0 }); continue; }
            ++nVisible;
            Size childAvail{ availW - totalFixedW, availH - paddingTop - paddingBottom };
            Size cs = c->OnMeasure(childAvail);
            if (cs.w <= 0) cs.w = 0;
            if (cs.h <= 0) cs.h = 0;
            childSizes.push_back(cs);
            totalFixedW += cs.w;
            if (cs.h > maxH) maxH = cs.h;
        }
        // Remember what was measured, so the arrange pass can reuse it
        // instead of measuring the children a second time against a
        // different available width. See detail::ChildSizeCache.
        detail::CacheChildSizes(children, childSizes, childSizes_);
        // Derive the gap budget from the VISIBLE child count — n visible
        // children produce n-1 gaps. Counting hidden children here reserved
        // extra gaps that the arrange pass (which skips them) never spends.
        totalFixedW += detail::GapBudget::Make(nVisible, spacing).total;
        // The preferred width is the CONTENT width plus the padding — the
        // container's total width. `totalFixedW` is the content budget (the
        // padding was already taken off above), so it has to be put back
        // here; otherwise the stack reported a width that was 20 DIPs
        // narrower than the box it lays its children out in.
        prefW_ = totalFixedW + paddingLeft + paddingRight;
        prefH_ = maxH; minW_ = 0; minH_ = maxH;
        // A caller-pinned size wins over the measured content size.
        if (fixedHeightDip() > 0) { prefH_ = fixedHeightDip(); minH_ = prefH_; }
        if (fixedWidthDip() > 0) { prefW_ = fixedWidthDip(); minW_ = prefW_; }
        // Preserve a caller-set growX_; the widget's own default is 0 (a
        // row does not stretch by itself). (`growX_ = totalGrow > 0 ? 1 : 0`
        // discarded setFlexGrow() on every measure pass before that, so an
        // HStack could never actually be told to absorb leftover width.)
        applyDefaultGrow(0, 0);
        // Report the PREFERRED width, not `minW_`.
        //
        // `minW_` is 0 on purpose: a row that overflows its box is allowed
        // to be squeezed (OnArrange's shrink pass relies on that). But the
        // value MEASURE returns is what the parent (and any ScrollView
        // above it) records as this widget's natural size, and returning 0
        // there meant every HStack claimed to be zero DIPs wide.
        //
        // The visible symptom was a HORIZONTAL ScrollView that could never
        // scroll: the body was an HStack, it measured to width 0, so the
        // ScrollView recorded contentW_ = 0 — less than the viewport — and
        // concluded there was nothing to scroll. The row of buttons then
        // had to be squeezed into the viewport by the arrange pass, which
        // is exactly the "buttons crushed together" the sample showed.
        return { prefW_, prefH_ };
    }

    // Wrap mode — greedy line-breaking
    std::vector<Size> childSizes;
    childSizes.reserve(children.size());
    for (auto& c : children) {
        if (!c->visible) { childSizes.push_back({0, 0}); continue; }
        // Measure with the CONTENT width so the child sees the box it will
        // actually be placed in.
        //
        // The height is the CONTENT height too — the stack's own box minus
        // its vertical padding. It used to be the FULL height (padding
        // included), so a child that sizes itself relative to the height it
        // is offered got a different answer in wrap mode than it did in the
        // no-wrap branch of this very function, and a different answer than
        // it got from the arrange pass (which places the rows in the
        // content box). Measured: a wrap-mode HStack with 10-DIP top and
        // bottom padding offered its child 100 DIPs of height in a 100-DIP
        // box, while the no-wrap branch and the VStack offered 80.
        Size cs = c->OnMeasure({availW, availH - paddingTop - paddingBottom});
        childSizes.push_back(cs);
    }
    // Remember what was measured, so the wrap arrange pass can reuse it
    // instead of measuring the children a second time against a different
    // available height. See detail::ChildSizeCache.
    detail::CacheChildSizes(children, childSizes, childSizes_);

    // The rows are broken against the CONTENT width — the width the stack's
    // children actually live in once the padding is taken off. The arrange
    // pass places the rows in that same content box, so the two passes
    // agree on where the rows break.
    //
    // It used to break them against `available.w` — the width the stack was
    // OFFERED, padding included. With any horizontal padding that is a
    // WIDER box than the one the children are placed in, so a row could
    // hold one more child than the content box has room for: the last
    // child was laid out past the padding, and the container's own
    // preferred height (the sum of the row heights) described ONE row
    // where the arrange pass needed TWO.
    const double contentW = availW;
    wrapRows_ = BreakRows(children, childSizes, contentW, spacing);
    wrapBreakWidth_ = contentW;

    double totalW = paddingLeft + paddingRight;
    double totalH = paddingTop + paddingBottom;
    double maxRowW = 0;
    for (auto& row : wrapRows_) {
        maxRowW = std::max(maxRowW, row.width);
        totalH += row.height;
        if (&row != &wrapRows_.back()) totalH += wrapSpacing;
    }
    // Stretch reports the full available width (each row stretches to fill
    // it during arrange), so parent containers give us enough room not to
    // wrap again on the next measure pass.
    double defaultGrowX = 0;
    if (align == Align::Stretch) {
        totalW = available.w;
        defaultGrowX = 1;
    } else {
        totalW += maxRowW;
    }
    prefW_ = totalW; prefH_ = totalH; minW_ = 0; minH_ = 0;
    // Honour a caller-pinned size in wrap mode as well, and stop clobbering
    // a caller-set growX_ (see the no-wrap branch above).
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
    if (fixedWidthDip() > 0) { prefW_ = fixedWidthDip(); defaultGrowX = 0; }
    applyDefaultGrow(defaultGrowX, 0);
    return { prefW_, prefH_ };
}

inline void HStack::OnArrange(Rect final) {
    bounds_ = final;
    double availW = final.w - paddingLeft - paddingRight;
    if (!wrap) {
        double x = final.x + paddingLeft;
        double innerH = final.h - paddingTop - paddingBottom;
        // The child sizes come from the MEASURE pass, which measured them
        // against the width that was left AFTER the children before them.
        //
        // Measuring them AGAIN here would offer them the FULL width
        // instead — a different constraint — so a child that sizes itself
        // relative to its box would get two different answers, and the two
        // passes would describe different layouts.
        //
        // The cached sizes are reused only when they were measured for the
        // CURRENT child list; otherwise the children are measured again
        // (the layout changed under us). See detail::ChildSizeCache.
        std::vector<Size> scratch;
        const std::vector<Size>& childSizes =
            detail::ArrangeChildSizes(children, Size{ availW, innerH }, scratch, childSizes_);
        int nVisible = 0;
        for (auto& c : children) if (c->visible) ++nVisible;
        double gaps = detail::GapBudget::Make(nVisible, spacing).total;

        // Three-pass overflow shrink — same shape as VStack, mirrored so
        // the failure mode ("row overflows client area, offscreen buttons
        // are still hit-testable") doesn't recur on the horizontal axis.
        //   1. flexible children (no fixedWidth) may go to 0
        //   2. fixedWidth children are squeezed proportionally if that is
        //      still not enough — staying in-bounds is a stronger promise
        //      than honouring a caller hint
        //   3. trim the gap budget itself as a final guard
        std::vector<double> widths;
        widths.reserve(children.size());
        for (size_t i = 0; i < children.size(); ++i) {
            if (!children[i]->visible) { widths.push_back(0); continue; }
            widths.push_back(childSizes[i].w);
        }

        double used = gaps;
        for (double w : widths) used += w;

        if (used > availW && availW > 0) {
            auto shrink = [&](bool fixed) {
                double pool = 0;
                for (size_t i = 0; i < children.size(); ++i) {
                    if (!children[i]->visible) continue;
                    if ((children[i]->fixedWidth > 0) == fixed) pool += widths[i];
                }
                if (pool <= 0) return;
                double take = std::min(used - availW, pool);
                double k = take / pool;
                for (size_t i = 0; i < children.size(); ++i) {
                    if (!children[i]->visible) continue;
                    if ((children[i]->fixedWidth > 0) == fixed) widths[i] -= widths[i] * k;
                }
                used -= take;
            };
            shrink(/*fixed=*/false);
            if (used > availW) shrink(/*fixed=*/true);
            if (used > availW && gaps > 0) {
                double trim = std::min(used - availW, gaps);
                gaps -= trim;
                used -= trim;
            }
        }
        // The overflow pass may have trimmed the gap budget; advance by the
        // trimmed per-child share so the trailing children stay inside the
        // box we just fitted them into. `nVisible` was already counted
        // above when the budget was built — recomputing it here would be a
        // second source of truth for the same number.
        double perGap = (nVisible > 1) ? gaps / (double)(nVisible - 1) : 0.0;
        // `widths[0]` must not be read unconditionally: doing so reads past
        // the end of an empty vector when every child is hidden (or the
        // HStack has no children at all). std::vector::operator[] on an
        // empty vector is undefined behaviour — a plausible crash source
        // for layouts that toggle child visibility before the first paint.
        double freeSpace = 0;
        if (!widths.empty()) {
            // The box being fitted into is `availW` (the padded inner
            // width). Subtract the (possibly trimmed) per-child gaps so a
            // row that has been squeezed into its box does not also have
            // every gap accounted for at its untrimmed spacing.
            freeSpace = availW - widths[0];
            for (size_t i = 1; i < widths.size(); ++i)
                freeSpace -= perGap + widths[i];
            if (freeSpace < 0) freeSpace = 0;
        }
        double totalGrow = 0;
        for (auto& c : children) if (c->visible) totalGrow += c->growX_;

        // A child only gets leftover space when it explicitly opted in via
        // growX_ / setFlexGrow. Align::Stretch does not auto-distribute
        // to every child, because doing so silently overrode fixedWidth
        // (an 18-DIP and a 220-DIP scrollbar in the same HStack both
        // ballooned to fill the row, then overlapped whatever was below
        // them).

        size_t idx = 0;
        for (auto& c : children) {
            if (!c->visible) { ++idx; continue; }
            const Size& cs = childSizes[idx];
            double extra = (totalGrow > 0 && c->growX_ > 0) ? freeSpace * (c->growX_ / totalGrow) : 0;
            double w = widths[idx] + extra;
            double y = final.y + paddingTop;
            double h = (c->growY_ > 0) ? innerH : cs.h;
            // Clamp the child's height to the box we were actually
            // given.
            //
            // `cs.h` is the child's own measured PREFERRED height. When the
            // parent stack ran out of room it squeezed this HStack's own
            // height (see VStack::OnArrange's overflow shrink) — but nothing
            // told the HStack about it, so it kept arranging its children at
            // their natural height. The children then painted past the row's
            // bottom edge, straight over whatever was laid out below.
            //
            // Clamping here makes the row honour the height the parent
            // gave it, which is the same contract the horizontal axis
            // already honours via the `widths` shrink pass above.
            if (h > innerH) h = innerH;
            if (h < 0) h = 0;
            if (align == Align::Center) y += (innerH - h) / 2.0;
            else if (align == Align::Right) y += (innerH - h);
            c->OnArrange({x, y, w, h});
            // Advance by the per-child share of the (possibly trimmed) gap
            // budget. Advancing by the untrimmed total would push the
            // trailing children back past the right edge of the box we
            // just fitted them into.
            x += w;
            if (idx + 1 < children.size()) x += perGap;
            ++idx;
        }
        return;
    }

    // Wrap arrange — greedy line-breaking
    //
    // The child sizes come from the MEASURE pass, which measured them
    // against the full available width. Measuring them AGAIN here would
    // offer them the arranged height instead — a different constraint — so
    // a child that sizes itself relative to its box would get two
    // different answers, and the two passes would describe different
    // layouts. See detail::ChildSizeCache.
    // The row break points come from the MEASURE pass. Recomputing them
    // here would use the ARRANGED width — a different number — and could
    // break the rows at different places, so the container's preferred
    // height (the sum of the row heights) would describe a layout it is
    // not showing. See wrapRows_.
    //
    // The rows are only reused when they still describe the current child
    // list; otherwise they are recomputed from the measured sizes.
    //
    // The row break points come from the MEASURE pass, reused only when
    // they were broken at the SAME width the stack is being arranged into.
    //
    // The rows are a function of the content width. If the arrange pass
    // is given a different width than the measure pass was offered — the
    // usual case, because a parent stack offers its children "what is
    // left after the children before them" while the arrange pass gives
    // the child the box it actually got — the rows have to be re-broken.
    //
    // It used to reuse them unconditionally, so a row built for a 200-DIP
    // box was placed in a 180-DIP box and its last child landed 20 DIPs
    // outside the content area. And it used to re-break them with a
    // SEPARATE copy of the algorithm, so the two copies could drift.
    //
    // Now there is ONE algorithm (HStack::BreakRows), called with the
    // CACHED child sizes, so the children are still measured exactly once.
    std::vector<Size> scratch;
    const std::vector<Size>& childSizes =
        detail::ArrangeChildSizes(children,
                                  Size{ availW, final.h - paddingTop - paddingBottom },
                                  scratch, childSizes_);

    const bool rowsUsable = childSizes_.Matches(children) &&
                            !wrapRows_.empty() &&
                            std::abs(wrapBreakWidth_ - availW) < 0.001;
    std::vector<WrapRow> recomputed;
    const std::vector<WrapRow>* rowPtr = &wrapRows_;
    if (!rowsUsable) {
        // The rows do not describe this child list at this width — either
        // the tree changed under us, or the stack was arranged into a
        // different box than the one it was measured for. Either way they
        // have to be built again, from the CACHED sizes.
        recomputed = BreakRows(children, childSizes, availW, spacing);
        rowPtr = &recomputed;
    }
    const std::vector<WrapRow>& rows = *rowPtr;

    double y = final.y + paddingTop;
    for (auto& row : rows) {
        double x = final.x + paddingLeft;

        // Same defect as the no-wrap branch above: stretching
        // every child by (availW - row.width) / n silently overrides each
        // widget's fixedWidth. Leftover width is only given to children
        // that opted in with setFlexGrow().
        double rowGrow = 0;
        for (size_t gi : row.indices) if (children[gi]->growX_ > 0) rowGrow += children[gi]->growX_;
        double extra = 0;
        if (rowGrow > 0 && availW > row.width) {
            extra = (availW - row.width) / rowGrow;   // per-unit, scaled below
        }

        for (size_t idx2 : row.indices) {
            Widget& c = *children[idx2];
            Size cs = childSizes[idx2];
            double w = cs.w + (c.growX_ > 0 ? extra * c.growX_ : 0.0);
            double h = cs.h;
            if (h > row.height) h = row.height;
            double cy = y;
            if (align == Align::Center) cy += (row.height - h) / 2.0;
            else if (align == Align::Right) cy += row.height - h;
            c.OnArrange({x, cy, w, h});
            // Advance by `w + spacing` for every child except the
            // last one in this row.
            if (idx2 != row.indices.back()) x += w + spacing;
            else                          x += w;
        }
        y += row.height;
        if (&row != &rows.back()) y += wrapSpacing;
    }
}

inline void HStack::OnCreate(HWND /*parent*/, HINSTANCE /*hi*/) {}
inline void HStack::OnSync() {}

inline Size GroupBox_::OnMeasure(Size available) {
    // The chrome constant lives in detail:: as kGroupBoxChrome
    // (32 DIPs — 24 for the caption strip + 8 of bottom padding) so that
    // Measure, Arrange, and Application::layoutRoot's body-task pass all
    // read the same value instead of three independent literals.
    //
    // The body is measured against the BODY box — the GroupBox's own box
    // minus the side insets and the vertical chrome. That is the box the
    // body is arranged into (see GroupBox_::OnArrange and the body-task
    // pass in layoutRoot), so the two passes have to agree on it.
    //
    // It used to be measured against the FULL width, padding included,
    // while the arrange pass placed it in the inset box — two different
    // constraints, so a body that sizes itself relative to the box it is
    // offered got two different answers.
    //
    // A PINNED size wins over the offered one. The GroupBox is arranged
    // into its pinned box, so the body has to be measured against the
    // pinned BODY box. It used to measure against the OFFERED box, so a
    // GroupBox pinned to 300 wide inside a 500-wide parent measured its
    // body against 484 DIPs and then arranged it in 284 — two entirely
    // different layouts.
    const double gbW = (fixedWidthDip()  > 0) ? fixedWidthDip()  : available.w;
    const double gbH = (fixedHeightDip() > 0) ? fixedHeightDip() : available.h;
    // The BODY box, from the shared helper — the same formula the arrange
    // path uses, so the two cannot drift apart.
    const Size inner = detail::GroupBoxBodyBox(gbW, gbH);
    if (body) {
        detail::MeasureBodyInBox(body.get(), inner);
        // The GroupBox's preferred size is the BODY's size plus the
        // chrome the GroupBox adds around it. Leaving the chrome out made
        // the GroupBox claim to be narrower than the space its body
        // actually occupies, so a parent sized the GroupBox too small and
        // the body was squeezed.
        prefW_ = body->prefW_ + 2 * detail::kGroupBoxSideInset;
        prefH_ = body->prefH_ + detail::kGroupBoxChrome;
        minW_ = prefW_;
        minH_ = 0;
    } else { prefW_ = prefH_ = 0; }
    applyDefaultGrow(1, 0);

    // Honour a caller-pinned size.
    //
    // Without this the GroupBox always reported the height its CONTENT
    // needed, and a `fixedHeight` was silently dropped. The symptom was
    // a group box whose caption and frame were clipped: the frame is
    // drawn by the OS at the control's own edges, so a control that is
    // shorter than its caption needs shows the caption cut in half, and
    // a nested group box can lose its top edge entirely.
    //
    // A pinned WIDTH wins over the body's width; a pinned HEIGHT wins
    // over the measured height. The chrome is part of the pinned height
    // — the caller asks for a 190-DIP group box, and that is the total
    // height of the frame plus the body, not the body alone.
    if (fixedWidthDip() > 0)  { prefW_ = fixedWidthDip();  minW_ = prefW_; }
    if (fixedHeightDip() > 0) { prefH_ = fixedHeightDip(); }
    return { minW_, prefH_ };
}
inline void GroupBox_::OnArrange(Rect final) {
    bounds_ = final;
#ifndef NDEBUG
    if (detail::TraceEnabled()) {
        wchar_t b[256];
        swprintf(b, 256, L"  GB.OnArrange '%ls' final=(%d,%d %dx%d)",
                 title.c_str(), (int)final.x, (int)final.y, (int)final.w, (int)final.h);
        DbgLog(b);
    }
#endif
    if (body) {
        // Body widgets are parented to the GroupBox's OWN hwnd (see
        // OnCreate), so they live in GroupBox-CLIENT coordinates that are
        // relative to the GroupBox origin — NOT absolute window coords.
        // (This is why the 8/16 insets below are added to zero, not to
        // final.x/final.y: SetWindowPos in each body's OnSync interprets
        // these numbers against the GroupBox's client area.)
        //
        // Both edges derive from the SAME detail:: constants that
        // Application::layoutRoot's body-task pass uses, so the two passes
        // cannot disagree.
        Rect bodyRect{
            detail::kGroupBoxSideInset,
            detail::kGroupBoxChromeTop,
            std::max(0.0, final.w - 2 * detail::kGroupBoxSideInset),
            std::max(0.0, final.h - detail::kGroupBoxChrome)
        };
        // The body is MEASURED against the box it is about to be arranged
        // into, and then arranged into it.
        //
        // The measure has to happen HERE, at the FINAL box. The
        // GroupBox's own OnMeasure ran BEFORE the GroupBox was arranged,
        // so the box it knew about was the box the parent OFFERED — and
        // on the cross axis that is not the box the GroupBox ends up
        // with: a VStack stretches its children to the stack's full
        // content width, but measures them against the offered width.
        //
        // So a GroupBox inside a VStack was measured against a 484-DIP
        // body box and then arranged into a 284-DIP one — two different
        // layouts, and a body that sizes itself relative to its box (one
        // that reports a fraction of the height, one that wraps) got two
        // different answers.
        //
        // Measuring here fixes that: the body is measured against the box
        // it is actually placed in, so the measure and the arrange agree
        // by construction.
        //
        // `MeasureBodyInBox` skips the measurement when the box is the
        // SAME one the body was already measured against, so a body is
        // still measured only once per box (§4.8.1).
        detail::MeasureBodyInBox(body.get(), { bodyRect.w, bodyRect.h });
        body->OnArrange(bodyRect);    }
}
inline void GroupBox_::OnCreate(HWND parent, HINSTANCE hi) {
    hwnd = CreateWindowDip(0, L"BUTTON", title.c_str(),
        WS_CHILD | WS_VISIBLE | BS_GROUPBOX, bounds_, parent, hi);
    // BUTTON-class groupboxes do NOT forward WM_NOTIFY
    // up their parent chain, but child controls (SysLink, ListView,
    // TreeView, ToolTip, ...) send their click/selection events as
    // WM_NOTIFY to their *direct* parent — which for our body is the
    // groupbox itself, not the top window. We subclass the groupbox
    // with a wndproc that re-posts every WM_NOTIFY (where the source
    // is some descendant) to the groupbox's parent. This bubbles the
    // notification up the tree until it hits the AppWndProc dispatcher
    // in Application, which routes it to the right Widget by hwndFrom.
    //
    // Without this, clicking a SysLink inside a GroupBox never reaches
    // the link's onClick handler and ShellExecuteW is never called.
    detail::InstallNotifyForwarder(hwnd);
    if (body) {
        // Parent body widgets to the GroupBox's own hwnd, so their
        // coordinates are relative to the GroupBox — the natural and
        // consistent choice. Parenting them to the top-level window
        // instead would require positioning them in top-window coordinates
        // while the GroupBox itself is positioned in its parent's
        // coordinates (which could be a TabControl, a VStack deep inside a
        // TabControl, etc) — a coordinate-system mismatch that puts the
        // body widgets in completely wrong positions whenever the
        // GroupBox is nested inside a non-top-level container.
        detail::CreateSubtree(body.get(), hwnd, hi);
        // Record the windows the body owns, so a body REPLACED at runtime
        // can have its old windows destroyed. See detail::RefreshBodyWindows.
        //
        // Without this the record stayed empty, and the first OnSync read
        // the body as "replaced" — reporting a replacement that never
        // happened, and asking for a layout pass that was not needed.
        bodyWindows_.body  = body.get();
        bodyWindows_.host  = hwnd;
        bodyWindows_.wins.clear();
        detail::CollectSubtreeWindows(body.get(), bodyWindows_.wins);
    }
}
inline void GroupBox_::OnSync() {
    if (hwnd) {
        SetWindowTextW(hwnd, title.c_str());
        SyncPosAndEnable();
    }
    // Bring the body's windows in line with the body.
    //
    // `body` is a PUBLIC field, so it can be replaced at runtime. The
    // creation pass only runs once (at WM_CREATE time), so a body
    // assigned later has no native window at all and never appears — and
    // the OLD body's windows survive the replacement as orphans, still on
    // screen, showing the old content.
    //
    // Measured before the fix (a GroupBox whose body was replaced after
    // the window was up):
    //
    //     children of the group box: 1 -> 1
    //     the surviving window still said "FIRST"
    //     the model label's hwnd was null
    //
    // — the old page was still on screen and the new one was never shown.
    if (hwnd) {
        detail::RefreshBodyWindows(bodyWindows_, body.get(), hwnd,
                                    detail::g_currentApp ? detail::g_currentApp->hInst : nullptr,
                                    this);
    }
    // The body is NOT synced from here.
    //
    // Application::syncAll's OnSync walk is a WalkDeepSync, which descends
    // into a GroupBox body. Doing it here as well ran every body widget's
    // OnSync twice per frame. The body still gets synced exactly once, by
    // the walk.
}

// MinGW's <commctrl.h> is missing several standard scrollbar messages and
// SB_* codes that MSVC's headers define. The values come from the Win32
// documentation and are stable ABI, so defining them here makes
// ScrollView's real scrollbar work under both toolchains instead of
// failing to compile (or, worse, silently sending the wrong message and
// doing nothing when the user clicks the bar).
#ifndef SBM_SETRANGE32
#define SBM_SETRANGE32  (WM_USER + 103)
#endif
#ifndef SBM_SETPOS32
#define SBM_SETPOS32    (WM_USER + 104)
#endif
#ifndef SBM_GETRANGE32
#define SBM_GETRANGE32  (WM_USER + 105)
#endif
#ifndef SBM_GETPOS32
#define SBM_GETPOS32    (WM_USER + 106)
#endif
#ifndef SBM_SETPAGESIZE
#define SBM_SETPAGESIZE (WM_USER + 107)
#endif
#ifndef SBM_GETPAGESIZE
#define SBM_GETPAGESIZE (WM_USER + 108)
#endif
#ifndef SBM_SETRANGE
#define SBM_SETRANGE    (WM_USER +  89)
#endif
#ifndef SBM_SETPOS
#define SBM_SETPOS      (WM_USER +  90)
#endif
#ifndef SBM_SETPAGERANGE
#define SBM_SETPAGERANGE (WM_USER + 91)
#endif
// SB_THUMBTRACKPOS is documented as (SB_THUMBPOSITION | 4). SB_THUMBPOSITION
// is 1, so the result is 5. MinGW omits the alias; derive it numerically
// instead of from the symbol, because on some MinGW headers SB_THUMBPOSITION
// is already 4 (not 1), which would make `| 4` collapse to the same value
// and produce a duplicate-case compile error in the switch below.
#ifndef SB_THUMBTRACKPOS
#define SB_THUMBTRACKPOS 5
#endif

// The pager control's position message payload.
//
// MinGW's <commctrl.h> defines PGM_SETPOS but not the PAGERPOS struct that
// the message carries, so the SDK declares it here. The layout is fixed by
// the Win32 ABI and identical to MSVC's <commctrl.h>:
//
//   typedef struct tagPAGERPOS {
//     SIZE_T cbSize;
//     POINT  pos;
//     int    cx;
//     int    cy;
//   } PAGERPOS, *PPAGERPOS;
//
// PGM_SETPOS is what makes a pager display its children at all: without it
// the pager stays an empty frame. See Pager_::SendPagerPos.
#ifndef PAGERPOS_DEFINED_GUI_SDK
#define PAGERPOS_DEFINED_GUI_SDK
typedef struct tagPAGERPOS {
    SIZE_T cbSize;
    POINT  pos;
    int    cx;
    int    cy;
} PAGERPOS, *PPAGERPOS;
#endif
#ifndef PGM_SETPOS
#define PGM_SETPOS (PGM_FIRST + 8)
#endif

// The toolbar's per-button STATE flags.
//
// The REAL Win32 values (TBBUTTON::fsState, and the same bits TB_GETSTATE
// reports) are
//
//     TBSTATE_CHECKED   0x01
//     TBSTATE_PRESSED   0x02
//     TBSTATE_ENABLED   0x04
//     TBSTATE_HIDDEN    0x08
//     TBSTATE_INDETERMINATE 0x10
//
// and there is NO "disabled" flag at all: a disabled button is one whose
// TBSTATE_ENABLED bit is CLEARED. The SDK used to invent `TBSTATE_DISABLED
// = 0x04`, which is TBSTATE_ENABLED — so RebuildButtons' "disabled" branch
// OR'd the enabled bit onto a bit that was already set and changed nothing.
// Every button was created enabled and stayed enabled; EnableButton() only
// looked like it worked because the setter also updated the model, and the
// next rebuild re-enabled the button anyway.
//
// CHECKED, PRESSED and HIDDEN are the three MinGW's <commctrl.h> does not
// reliably expose, so only those get fallbacks — never an "enabled" one,
// because a fallback there would silently reintroduce the same collision.
#ifndef TBSTATE_CHECKED
#define TBSTATE_CHECKED 0x01
#endif
#ifndef TBSTATE_PRESSED
#define TBSTATE_PRESSED 0x02
#endif
#ifndef TBSTATE_ENABLED
#define TBSTATE_ENABLED 0x04
#endif
#ifndef TBSTATE_HIDDEN
#define TBSTATE_HIDDEN 0x08
#endif

inline Size ScrollView_::OnMeasure(Size available) {
    if (!body) {
        // No content yet: honour pinned dimensions or fall back to available space.
        // Returning (0,0) breaks parent containers that try to measure us.
        prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : available.w;
        prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : available.h;
        minW_ = 0; minH_ = 0; applyDefaultGrow(1, 0);
        return { minW_, prefH_ };
    }

    // Honour a caller-pinned size first. Without this, ScrollView reported
    // {0, contentHeight} which caused parent containers to reserve zero width,
    // leaving the viewport invisible. When the caller sets fixedWidth/fixedHeight
    // they want that exact size regardless of the body's natural size.
    //
    // The pinned size only decides WHICH rect we report — it must NOT
    // skip the body measurement below. Pinning a size changes the
    // viewport, never whether we know how big the content is.
    //
    // The gutter is reserved on the scrolling axis' TRAILING edge.
    // `horizontal` selects the scrolling AXIS (left-to-right vs top-to-
    // bottom); the bar always sits at the end of that axis.
    const double gutW = gutterW();
    const double gutH = gutterH();

    // The ScrollView's OWN box — the pinned size when there is one, the
    // offered size otherwise.
    //
    // Everything below (the viewport, the measurement budget, the reported
    // size) has to be derived from THIS box, because this is the box the
    // arrange pass will give the ScrollView. It used to be derived from
    // the OFFERED box, so a ScrollView pinned to 300 wide inside a
    // 500-wide parent measured its body against 484 DIPs and then arranged
    // it in the 284-DIP viewport — two entirely different layouts.
    const double selfW = (fixedWidthDip()  > 0) ? fixedWidthDip()  : available.w;
    const double selfH = (fixedHeightDip() > 0) ? fixedHeightDip() : available.h;

    // Measure content unconstrained on the scrolling axis so we learn its
    // true size instead of a value clamped by the viewport we are about to
    // create. The height budget is large so a nested ScrollView still
    // reports its real content upward. The reported size is then clamped
    // to (parent budget * 8) so a runaway content size does not produce
    // a 1e6-page Win32 scrollbar whose thumb pixel moves sub-pixel.
    //
    // The scrolling axis' budget must be UNCONSTRAINED, and the two
    // orientations need different numbers for that:
    //
    //   * vertical: the HEIGHT is the scrolling axis, so it gets the
    //     generous budget. The width is the cross axis and stays bounded
    //     by the viewport.
    //   * horizontal: the WIDTH is the scrolling axis, so it must be
    //     free too. Constraining it made the body's HStack lay its
    //     children out INSIDE the viewport width: HStack's overflow pass
    //     then squeezed every button proportionally to fit, so a row of
    //     twelve buttons came out as a tight cluster of narrow stubs
    //     instead of a row that OVERFLOWS and can be scrolled. The
    //     content width was then measured as the viewport width, so
    //     there was nothing to scroll at all.
    //
    // The free budget is the viewport size times a large factor, so the
    // body can be as wide (or tall) as it likes and still report it.
    const double parentBudget = std::isfinite(selfH) ? selfH : 8000.0;
    const double parentWidth  = std::isfinite(selfW) ? selfW : 8000.0;
    const double measureW = horizontal ? parentWidth * 8.0
                                      : std::max(1.0, selfW - gutW);
    const double measureH = parentBudget * 8.0;
    Size bs = body->OnMeasure({ measureW, measureH });
    contentW_ = std::min(bs.w, 65535.0);
    contentH_ = std::min(bs.h, 65535.0);

    double viewW = std::max(1.0, selfW - gutW);
    double viewH = std::max(1.0, selfH - gutH);
    minW_ = 0; minH_ = 0; applyDefaultGrow(1, 0);

    if (fixedWidthDip() > 0 || fixedHeightDip() > 0) {
        // Pinned: report exactly what the caller asked for. The remaining
        // axis falls back to the space the parent offered (plus the gutter
        // we reserved for the scrollbar, so the content keeps its width).
        prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : (viewW + gutW);
        prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : (viewH + gutH);
        return { minW_, prefH_ };
    }

    prefW_ = viewW + gutW;
    prefH_ = (contentH_ + gutH <= selfH) ? contentH_ + gutH : viewH;
    return { minW_, prefH_ };
}

inline void ScrollView_::OnArrange(Rect final) {
    bounds_ = final;
    if (!body) return;

    // The body is laid out at its full measured content size, offset by
    // (-scrollX, -scrollY) inside the viewport. Body widgets are parented
    // to `viewport` (a plain STATIC window), so these are viewport-client
    // coordinates and the negative offset does the scrolling.
    //
    // The gutter comes from the axis helpers, so a vertical ScrollView
    // reserves 16 DIPs on the RIGHT (where its bar goes) and a horizontal
    // one reserves 16 DIPs at the BOTTOM.
    const double gutW = gutterW();
    const double gutH = gutterH();

    double viewW = std::max(1.0, final.w - gutW);
    double viewH = std::max(1.0, final.h - gutH);
    pageW_ = (int)std::lround(viewW);
    pageH_ = (int)std::lround(viewH);

    // Clamp the scroll offset against the real content extent.
    //
    // The maximum reachable offset is `content - viewport`, NOT
    // `content - viewport + gutter`. Win32's own scroll convention puts the
    // last position at `nMax - nPage + 1` (see the SBM_SETSCROLLINFO call in
    // OnSync), so the model here has to be `nMax = content`, `nPage = view`.
    // Adding the gutter here meant the clamp allowed one gutter further than
    // the bar could actually report, so the content's last gutter-strip was
    // unreachable in principle and the thumb's top position desynced from the
    // real offset by that much.
    //
    // The clamp is also restricted to the scrolling axis. A vertical
    // ScrollView can only move in Y and a horizontal one only in X, so
    // pinning the other axis to 0 here means an out-of-range X can never
    // shift the content sideways into a blank area.
    double maxX = horizontal ? std::max(0.0, contentW_ - viewW) : 0.0;
    double maxY = horizontal ? 0.0 : std::max(0.0, contentH_ - viewH);
    scrollX_ = (int)std::lround(std::clamp((double)scrollX_, 0.0, maxX));
    scrollY_ = (int)std::lround(std::clamp((double)scrollY_, 0.0, maxY));

    Rect contentRect{ -(double)scrollX_, -(double)scrollY_,
        std::max(contentW_, viewW), std::max(contentH_, viewH) };
    // The body is laid out at the CONTENT size, not at the viewport size.
    // Measuring it at the viewport width made the body's HStack squeeze its
    // children to fit the viewport (see the note in OnMeasure) — the row
    // stopped overflowing, so there was nothing to scroll, and the buttons
    // were drawn as narrow stubs.
    //
    // The body is NOT measured again here. The measure pass above already
    // measured it — unconstrained, so its true content size is known — and
    // re-measuring it at the CONTENT size would hand it a THIRD constraint
    // (the generous budget, the viewport, and now the content size).
    //
    // A body that sizes itself relative to the box it is offered would get
    // a different answer from each of those, so the size the content size
    // was computed FROM would not be the size the body is laid out at —
    // the same class of disagreement the stacks and the Grid had.
    //
    // The body keeps the sizes from the measure pass, and is arranged at
    // the content rect.
    body->OnArrange(contentRect);
}

// The scroll offset is clamped HERE, on every path that can change
// it, instead of only in OnArrange.
//
// OnArrange runs only when the LAYOUT changes. The scroll paths (mouse
// wheel, arrow clicks, keyboard, thumb drags) all go through
// scrollTo() -> OnSync(), which never re-clamps — so every one of those
// paths could push the offset past the end of the content and keep going,
// leaving the content far below the viewport with nothing but blank
// background visible while the scrollbar still reported nPos = 0.
//
// The clamp has to use the same numbers the scrollbar uses, so it is
// expressed in terms of the same content/viewport extents.
inline void ScrollView_::scrollTo(double x, double y) {
    const double maxX = horizontal ? std::max(0.0, contentW_ - (double)pageW_) : 0.0;
    const double maxY = horizontal ? 0.0 : std::max(0.0, contentH_ - (double)pageH_);
#ifdef GUI_SCROLL_TRACE
    { wchar_t t[400]; swprintf(t, 400,
        L"[ScrollTrace] scrollTo(x=%.1f y=%.1f) old=(%d,%d) contentH=%.1f pageH=%d maxY=%.1f",
        x, y, scrollX_, scrollY_, contentH_, pageH_, maxY);
      DbgLog(t); }
#endif
    scrollX_ = (int)std::lround(std::clamp(x, 0.0, maxX));
    scrollY_ = (int)std::lround(std::clamp(y, 0.0, maxY));
    OnSync();
}

inline void ScrollView_::OnCreate(HWND parent, HINSTANCE hi) {
    const double s = detail::Scale();
    // A ScrollView has NO HWND of its own — its two native windows are the
    // `viewport` and the `bar`. That makes it invisible to the "already
    // has a native window?" guard that every other widget relies on: the
    // guard is `if (cw.hwnd) return;`, and a ScrollView's `hwnd` is
    // ALWAYS null, so the guard never fires for it.
    //
    // The creation passes meet the same ScrollView twice: once when its
    // containing TabControl creates the page body (parented to the
    // TabControl's own window, which is where the page content belongs),
    // and once when the generic creation walk reaches it again (parented
    // to the top-level window). The second pass OVERWRITES the `viewport`
    // and `bar` members, so the first pair became orphans: still on
    // screen, never positioned, never hidden, and floating over
    // whatever the TabControl painted underneath them.
    //
    // So the guard is explicit here: a ScrollView that already owns its
    // two windows keeps them.
    if (viewport && bar) return;
    // The gutter goes on the trailing edge of the scrolling axis: a vertical
    // ScrollView scrolls top-to-bottom and puts the bar on the RIGHT, a
    // horizontal one scrolls left-to-right and puts the bar at the BOTTOM.
    //
    // The subtraction is driven by gutterW()/gutterH(), so the viewport and
    // the bar never overlap: the viewport occupies the widget minus the
    // gutter, and the bar occupies exactly the gutter. This keeps the
    // right-most 16 DIPs of every body control visible, and keeps
    // hit-testing at the bar's down-arrow resolving to the bar rather than
    // to the viewport covering it.
    const int vw = (int)std::lround(std::max(1.0, bounds_.w - gutterW()) * s);
    const int vh = (int)std::lround(std::max(1.0, bounds_.h - gutterH()) * s);
    const int bw = (int)std::lround(kScrollBarWidth * s);

    // `viewport` is a plain STATIC control, NOT a scrollbar. It exists
    // purely to be a clipping container whose client area the body
    // widgets can be parented into, exactly like GroupBox's BUTTON-class
    // window. Using the real L"SCROLLBAR" class here would make every
    // click inside the view a scroll gesture and swallow clicks aimed at
    // the children.
    //
    // WS_CLIPSIBLINGS is deliberate: it makes each child clip itself to the
    // parent's client area, which is what keeps the body's negative scroll
    // offset from painting outside the viewport. The bar is a sibling that
    // does not overlap the viewport, so it needs no z-order help.
    viewport = CreateWindowExW(0, L"STATIC", nullptr,
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, vw, vh, parent, nullptr, hi, nullptr);
    // WM_COMMAND from any child (Button::onClick, ComboBox::onSelect,
    // etc.) is sent by the control to its HWND parent — which inside a
    // ScrollView is this STATIC viewport, NOT the top-level window. The
    // top window's AppWndProc therefore never sees those clicks and the
    // route-by-hwnd dispatch never fires for any widget in the body.
    // Install a subclass that forwards both WM_COMMAND and WM_NOTIFY up
    // the parent chain so AppWndProc can route them. (GroupBox/TabControl
    // already install this.)
    detail::InstallNotifyForwarder(viewport);

    // The scrollbar is a SIBLING of the viewport, occupying exactly the
    // gutter strip the viewport left empty — never a pixel of overlap. That
    // is what makes its arrows clickable: WindowFromPoint on the arrow now
    // resolves to the bar rather than to the viewport covering it.
    bar = CreateWindowExW(0, L"SCROLLBAR", nullptr,
        WS_CHILD | WS_VISIBLE | (horizontal ? SBS_HORZ : SBS_VERT),
        horizontal ? 0 : vw,
        horizontal ? vh : 0,
        horizontal ? vw : bw,
        horizontal ? bw : vh,
        parent, nullptr, hi, nullptr);

    if (body && viewport) {
        // Body widgets must be parented to `viewport`, not to `parent`:
        // OnArrange above gives them viewport-relative coordinates
        // (including the negative scroll offset), so they must live in
        // the viewport's client space for those coordinates to mean
        // anything.
        detail::CreateSubtree(body.get(), viewport, hi);
        // Record the windows the body owns, so a body REPLACED at runtime
        // can have its old windows destroyed. See detail::RefreshBodyWindows.
        bodyWindows_.body  = body.get();
        bodyWindows_.host  = viewport;
        bodyWindows_.wins.clear();
        detail::CollectSubtreeWindows(body.get(), bodyWindows_.wins);
    }

    // Register `bar` against this ScrollView so WM_VSCROLL /
    // WM_HSCROLL can be routed to us.
    //
    // A scrollbar control notifies its parent with WM_VSCROLL whose lParam is
    // the BAR's hwnd, and AppWndProc dispatches purely by that lParam:
    //
    //     Widget* sender = app->findByHwnd((HWND)lParam);
    //     if (sender && sender->OnWin32Message(...) == 0) return 0;
    //     return DefWindowProcW(...);            // <-- and this
    //
    // ScrollView_ has no hwnd of its own (it is a pure container: viewport +
    // bar are both parented to `parent`), so neither `bar` nor `viewport` is
    // in Application::widgetOf. `bar` MUST be registered explicitly, or
    // findByHwnd(bar) falls through to the GWLP_USERDATA fallback, which
    // CreateWindowExW leaves at 0 for these windows, and the WM_VSCROLL
    // message is handed to DefWindowProcW — which does nothing with it.
    //
    // `viewport` must NOT be registered to this ScrollView: it hosts the
    // body widgets, and its WM_COMMAND/WM_NOTIFY traffic is already handled
    // by NotifyForwarderSubclassProc plus per-widget registration. Claiming
    // it here would make findByHwnd(viewport) return the ScrollView and steal
    // routing from the actual child that sent the message.
    Application* app = detail::g_currentApp;
    if (app && bar) app->registerHWND(this, bar);
}

inline void ScrollView_::OnSync() {
    if (syncing_) return;      // re-entrancy guard, see field comment
    syncing_ = true;

    // Bring the body's windows in line with the body.
    //
    // `body` is a PUBLIC field, so it can be replaced at runtime. The
    // creation pass only runs once, so a body assigned later has no native
    // window at all and never appears; and the OLD body's windows survive
    // the replacement as orphans, still on screen.
    //
    // The body's host is the VIEWPORT (not the ScrollView's parent): the
    // body widgets are parented to the viewport, so that is where their
    // windows have to be created and where the old ones have to be
    // destroyed.
    if (viewport) {
        detail::RefreshBodyWindows(bodyWindows_, body.get(), viewport,
                                    detail::g_currentApp ? detail::g_currentApp->hInst : nullptr,
                                    this);
    }

    // Same gutter rule as OnCreate — the viewport occupies the widget
    // minus the bar's strip, the bar occupies exactly that strip. Using the
    // axis helpers here (instead of repeating the crossed-over conditional)
    // is what keeps the two functions in agreement; a divergence between
    // them is what produced the 16-DIP overlap.
    const double gutW = gutterW();
    const double gutH = gutterH();

    if (viewport)
        SetWindowPosDip(viewport, Rect{ bounds_.x, bounds_.y,
                                        std::max(1.0, bounds_.w - gutW),
                                        std::max(1.0, bounds_.h - gutH) });
    // The bar occupies exactly the gutter strip the viewport left empty, so
    // the two can never overlap and the bar stays hit-testable.
    //
    // The bar's origin is the TOP of the gutter for a vertical ScrollView
    // (where the bar spans the widget's full height) and the LEFT of the
    // gutter for a horizontal one. Deriving the origin from the gutter
    // geometry — rather than from a bottom-anchored formula — makes both
    // orientations correct with one expression.
    if (bar) {
        const double barX = horizontal ? bounds_.x
                                       : (bounds_.x + bounds_.w - gutW);
        const double barY = horizontal ? (bounds_.y + bounds_.h - gutH)
                                       : bounds_.y;
        SetWindowPosDip(bar, Rect{ barX, barY,
                                   horizontal ? (bounds_.w - gutW) : kScrollBarWidth,
                                   horizontal ? kScrollBarWidth : (bounds_.h - gutH) });
    }

    if (body) {
        // The scroll offset is applied by POSITIONING the body widgets at
        // (-scrollX, -scrollY) in viewport-client space — NOT by
        // ScrollWindowEx. ScrollWindowEx shifts already-rendered pixels and
        // is not idempotent, so it would stack with the positioning and
        // make the content drift.
        //
        // Order matters: lay out first, then sync. OnSync is what pushes
        // state into the child HWNDs and moves them; running it after the
        // layout means the children are already at their new coordinates
        // when the state messages land, so no half-moved frame is painted.
        //
        // The child moves are batched into one atomic desktop update
        // (BeginDeferWindowPos/EndDeferWindowPos) with redraw suppressed,
        // and the viewport's paint valve is opened exactly once at the
        // end. Repositioning children one at a time let Win32's
        // incremental repaint catch the cascade mid-stream, which showed
        // up as a "scrollbar ghost" and made the whole window flash.
        //
        // `WM_SETREDRAW TRUE` must be followed by RedrawWindow — re-enabling
        // redraw alone does not flush the held paints.
        const double viewW = std::max(1.0, bounds_.w - gutW);
        const double viewH = std::max(1.0, bounds_.h - gutH);
        Rect contentRect{ -(double)scrollX_, -(double)scrollY_,
            std::max(contentW_, viewW), std::max(contentH_, viewH) };

        if (viewport) {
            ::SendMessageW(viewport, WM_SETREDRAW, FALSE, 0);
        }

        body->OnArrange(contentRect);

        if (viewport) {
            // Size the batch exactly. Asking for more slots than the count
            // is fine; asking for fewer makes DeferWindowPos return NULL
            // once the batch fills up.
            int nWidgets = 0;
            detail::Walk(body.get(), [&](Widget&) { ++nWidgets; });
            HDWP hdwp = BeginDeferWindowPos(nWidgets + 8);
            if (hdwp) {
                detail::Walk(body.get(), [&](Widget& cw) {
                    if (!cw.hwnd) return;
                    // On overflow DeferWindowPos returns NULL. Keep the
                    // ORIGINAL handle so the rest of the batch still
                    // completes; the failed entry just keeps its last
                    // position, which beats crashing.
                    const detail::RectPx cp = detail::ToPx(cw.bounds_);
                    HDWP next = DeferWindowPos(hdwp, cw.hwnd, nullptr,
                        cp.x, cp.y, cp.w, cp.h,
                        SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
                    if (next) hdwp = next;
                });
                EndDeferWindowPos(hdwp);
            }
        }

        detail::WalkDeepSync(body.get(), [&](Widget& cw) { cw.OnSync(); });

        if (viewport) {
            ::SendMessageW(viewport, WM_SETREDRAW, TRUE, 0);
            // Single coherent repaint of the whole subtree. The children
            // already live in their new positions, so this paints the
            // right thing exactly once.
            //
            //   RDW_NOERASE     — skip the background-blanking brush.
            //   RDW_ALLCHILDREN — the body widgets are grandchildren of the
            //                     viewport, so they are not covered by a
            //                     viewport-only invalidate.
            ::SendMessageW(viewport, WM_SETREDRAW, TRUE, 0);
            RedrawWindow(viewport, nullptr, nullptr,
                RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN | RDW_NOERASE);
        }
    }

    // Drive the scrollbar's range from the real content extent.
    //
    // SBM_SETRANGE32 / SBM_SETPOS32 / SBM_SETPAGESIZE (the WM_USER+103/104/101
    // messages) are only implemented by a window's BUILT-IN scroll bars,
    // which are created from WS_VSCROLL / WS_HSCROLL by DefScrollProc. A
    // standalone SCROLLBAR-class child window silently ignores all three —
    // SBM_GETSCROLLINFO keeps reporting range 0..0, page 0, no matter what
    // was sent, so the bar would be permanently a full-length dead thumb.
    //
    // The one API that works on a SCROLLBAR *control* is SBM_SETSCROLLINFO
    // (equivalently SetScrollRange/SetScrollPos with SB_CTL, which is what
    // Scrollbar_::OnSync already uses).
    //
    // Units follow the Win32 convention: nMax is the content extent,
    // nPage the viewport extent, so the thumb travel is nMax - nPage + 1 and
    // the reachable positions match the clamps in OnArrange exactly.
    if (bar) {
        const int nMax   = horizontal ? (int)std::lround(contentW_)
                                      : (int)std::lround(contentH_);
        const int nPage  = horizontal ? pageW_ : pageH_;
        const int nPos   = horizontal ? scrollX_ : scrollY_;

        // Nothing to scroll: collapse the range so the control draws a
        // disabled-looking full thumb instead of an active 1px one.
        if (nPage <= 0 || nMax <= nPage) {
            SCROLLINFO si{}; si.cbSize = sizeof(si);
            si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
            si.nMin = 0; si.nMax = 0; si.nPage = 0; si.nPos = 0;
            ::SendMessageW(bar, SBM_SETSCROLLINFO, TRUE, (LPARAM)&si);
        } else {
            SCROLLINFO si{}; si.cbSize = sizeof(si);
            si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
            si.nMin = 0; si.nMax = nMax; si.nPage = nPage;
            si.nPos = std::clamp(nPos, 0, std::max(0, nMax - nPage));
            ::SendMessageW(bar, SBM_SETSCROLLINFO, TRUE, (LPARAM)&si);
        }
    }

    // Apply the widget's OWN `visible` flag to the two windows it owns.
    //
    // OnSync never touched visibility before: the only thing that ever
    // applied it was the container-driven ApplyVisible() from the
    // TabControl's pass. So a ScrollView that the APPLICATION hid
    // (`visible = false`) kept its viewport and its scrollbar on screen —
    // and because the ScrollView has no HWND of its own, the generic
    // sync walk could not have caught it either.
    //
    // The argument is `containerVisible_`, NOT a constant `true`. It is the
    // last thing the container said; re-applying a hard `true` would undo a
    // hidden page on every self-sync (scrollTo, scrollbar messages, an
    // OnArrange-driven sync), which put a non-selected page's content and
    // scrollbar back on top of the selected one. `containerVisible_`
    // defaults to true, so a stand-alone ScrollView behaves exactly as
    // before, and the TabControl's OnAfterSync pass still wins because it
    // runs after every OnSync and rewrites the memo.
    ApplyVisible(containerVisible_);

    syncing_ = false;
}

// A ScrollView owns two native windows and no HWND of its own: the
// clipping `viewport` and the `bar` (the scrollbar). Both have to follow
// the widget's visibility.
//
// This is what fixes the "the hidden tab's scrollbar floats on top of the
// selected tab" artefact: the TabControl hides a page by walking its
// widgets, and a ScrollView contributes no HWND to that walk — so its
// viewport and bar stayed visible no matter which page was selected, and
// the third page's scrollbar was drawn over the first page's list.
inline void ScrollView_::ApplyVisible(bool show) {
    // Remember the container's answer: OnSync re-applies visibility to both
    // windows (they are not `hwnd`, so nothing else can), and it must
    // re-apply THIS value rather than a blanket `true`.
    containerVisible_ = show;
    const bool vis = show && visible;
    // Visibility, `enabled` and `acceptFiles` all have to be pushed to BOTH
    // windows, because a ScrollView owns no HWND of its own: `viewport` and
    // `bar` are siblings parented to the ScrollView's parent, so neither the
    // generic walk nor Widget::SyncPosAndEnable() ever touches them.
    //
    // `enabled` used to be dropped completely — `sv->enabled = false` left the
    // body widgets clickable — and so was `acceptFiles`, which is only applied
    // from Widget::SyncAcceptFiles(). Both are cheap and idempotent, so they
    // are applied unconditionally here rather than through a cache: this
    // function only runs from OnSync and from the container's show/hide pass.
    auto apply = [vis, this](HWND h) {
        if (!h) return;
        ::SetWindowPos(h, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
            (vis ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        ::EnableWindow(h, enabled ? TRUE : FALSE);
        ::DragAcceptFiles(h, acceptFiles ? TRUE : FALSE);
    };
    apply(viewport);
    apply(bar);
}

inline LRESULT ScrollView_::OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) {
    // WM_HSCROLL / WM_VSCROLL arrive because `bar` is an actual scrollbar
    // control.
    //
    // The reliable identity is the one Win32 puts in the message itself:
    // lParam is the hwnd of the scrollbar that generated the notification.
    // AppWndProc dispatches with `hWnd` = the TOP-LEVEL window the message
    // arrived at, never the scrollbar, so `h` is never `bar`. We are
    // already registered as the owner of `bar` (see OnCreate), so receiving
    // the message at all is proof it came from our bar. Keep the
    // `h == bar` test too, since it costs nothing and keeps the handler
    // honest if the routing ever broadens.
    if ((m == WM_HSCROLL || m == WM_VSCROLL) && ((HWND)l == bar || h == bar)) {
        const int sbType = (int)LOWORD(w);
        const int trackPos = (int)HIWORD(w);
        const bool isHoriz = (m == WM_HSCROLL);
#ifdef GUI_SCROLL_TRACE
        { wchar_t t[400]; swprintf(t, 400,
            L"[ScrollTrace] SV got %ls sbType=%d trackPos=%d scrollY_=%d syncing=%d",
            isHoriz ? L"WM_HSCROLL" : L"WM_VSCROLL", sbType, trackPos, scrollY_,
            (int)syncing_);
          DbgLog(t); }
#endif

        // Read the position the control actually committed, not our cached
        // scrollY_. A standalone SCROLLBAR control updates its own nPos from
        // the arrow/track/thumb click BEFORE it posts WM_VSCROLL to the
        // parent, so nPos is already the value the user asked for. Trusting
        // the cached value made every scroll step relative to a stale offset,
        // which is why arrow clicks appeared to move the content by nothing
        // or by twice the intended amount depending on sync timing.
        SCROLLINFO si{}; si.cbSize = sizeof(si); si.fMask = SIF_POS;
        ::SendMessageW(bar, SBM_GETSCROLLINFO, 0, (LPARAM)&si);
        const int ctlPos = si.nPos;
        int newPos = isHoriz ? scrollX_ : scrollY_;
#ifdef GUI_SCROLL_TRACE
        { wchar_t t[400]; swprintf(t, 400,
            L"[ScrollTrace] SV ctlPos=%d (nMax=%d nPage=%d) scrollY_=%d",
            ctlPos, si.nMax, si.nPage, scrollY_);
          DbgLog(t); }
#endif

        // Maximum reachable offset, matching OnArrange's clamp.
        const int maxPos = (int)std::lround(std::max(0.0,
            isHoriz ? contentW_ - pageW_ : contentH_ - pageH_));

        switch (sbType) {
            // Win32 places the thumb position in HIWORD(w) for both
            // SB_THUMBTRACKPOS (live drag) and SB_THUMBPOSITION (drag
            // released). For a real finger drag, the control's own nPos is
            // also updated to the same value and is the more precise source
            // (HIWORD is only 16 bits, so beyond ~32767 it saturates). For a
            // programmatic message (synthesized with a known position), nPos
            // is unchanged, which gives a stale value. Use HIWORD as the
            // authoritative source: it is always present and always correct
            // for these two cases, and it has the property "0 means a real
            // drag landed on zero" that nPos does not (because nPos may
            // already have the value we would otherwise read).
            case SB_THUMBPOSITION:
            case SB_THUMBTRACKPOS: newPos = trackPos;               break;
            case SB_LINEUP:        newPos = ctlPos - kLineStep;       break;
            case SB_LINEDOWN:      newPos = ctlPos + kLineStep;       break;
            // Page scroll conventionally advances by 9/10 of a page so the
            // next page always shares a row of context with the previous one.
            case SB_PAGEUP:        newPos = ctlPos - kPageStep(isHoriz ? pageW_ : pageH_); break;
            case SB_PAGEDOWN:      newPos = ctlPos + kPageStep(isHoriz ? pageW_ : pageH_); break;
            case SB_TOP:           newPos = 0;                         break;
            case SB_BOTTOM:        newPos = maxPos;                   break;
            // SB_THUMBLOCK / SB_THUMBTRACK arrive as SB_THUMBPOSITION with
            // the tracking bit; fall through to the position we already read.
            default: break;
        }
        newPos = std::clamp(newPos, 0, std::max(0, maxPos));

        // Only act when the position actually changed. OnSync re-pushes
        // nPos, which makes the control emit another WM_VSCROLL; without
        // this guard the two would ping-pong and the content would jitter.
        if (newPos == (isHoriz ? scrollX_ : scrollY_)) return 0;

        // Route through scrollTo so the value gets clamped and the body is
        // repositioned; scrollTo -> OnSync, which is guarded by syncing_.
        if (isHoriz) scrollTo(newPos, scrollY_);
        else         scrollTo(scrollX_, newPos);
        return 0;
    }
    return Widget::OnWin32Message(h, m, w, l);
}

// ───────────────────── Button ─────────────────────

  inline Size Button::OnMeasure([[maybe_unused]] Size available) {
      applyDefaultGrow(expandWidth ? 1 : 0, expandHeight ? 1 : 0);
      // Approx text size — measured with the application's own (DPI-aware)
      // font, the same one the button will be rendered with.
      //
      // The measurement is converted to DIPs: the layout engine works in
      // DIPs, so a physical pixel count would make the button twice as
      // wide on a 200% monitor.
      const Size textSize = detail::MeasureTextDipSize(text);
      const DensityMetrics& m = ActiveMetrics();
      if (fixedWidthDip() > 0) prefW_ = fixedWidthDip();
      else {
          prefW_ = m.buttonWidth;
          if (textSize.w + 16 > prefW_) prefW_ = textSize.w + 16;
      }
      if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
      else {
          prefH_ = m.rowHeight;
          if (textSize.h + 8  > prefH_) prefH_ = textSize.h + 8;
      }
      minW_  = prefW_; minH_ = prefH_;
      return { prefW_, prefH_ };
  }
inline void Button::OnArrange(Rect final) {
    bounds_ = final;
}
inline void Button::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE | (primary ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON);
    hwnd = CreateWindowDip(0, L"BUTTON", text.c_str(), style, bounds_, parent, hi);
}
inline void Button::OnSync() {
    if (!hwnd) return;
    // Only push the text down when it actually changed.
    //
    // SetWindowTextW invalidates the OLD caption's ink rectangle, and
    // SetWindowPos (below) invalidates the NEW client rectangle. The two
    // are sized by different strings, so they can end up offset — and the
    // resulting update region has a gap in the middle of the caption,
    // which makes the button paint with a hole in it. Skipping the
    // redundant write removes the extra invalidation.
    {
        const std::wstring want = bindText ? bindText->get() : text;
        if (detail::CaptionNeedsUpdate(hwnd, want)) SetWindowTextW(hwnd, want.c_str());
    }
    SyncPosAndEnable();
    // The button TYPE is a creation-time style bit: BS_DEFPUSHBUTTON
    // (0x01) vs BS_PUSHBUTTON (0x00). `primary` used to be write-only —
    // the button kept the type it was created with.
    //
    // BS_DEFPUSHBUTTON also makes the button the DEFAULT one (Enter
    // triggers it), so the type field is replaced as a whole. The mask
    // is the full type field (0x0F), which covers BS_PUSHBUTTON,
    // BS_DEFPUSHBUTTON, BS_CHECKBOX, ... — this widget only ever uses
    // the two push-button types.
    {
        const DWORD wantType = primary ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON;
        const DWORD curStyle = detail::WindowStyle(hwnd);
        if ((curStyle & BS_TYPEMASK) != wantType) {
            detail::ApplyStyleBits(hwnd, BS_TYPEMASK, wantType);
        }
    }
    // One continuous repaint, so the caption is always drawn end to end.
    ::InvalidateRect(hwnd, nullptr, TRUE);
    ::UpdateWindow(hwnd);
}
inline LRESULT Button::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND && HIWORD(w) == BN_CLICKED && (HWND)l == hwnd) {
        ClickEvent ev; ev.sender = this;
        DWORD mp = GetMessagePos();
        ev.screenPos.x = (double)(short)LOWORD(mp);
        ev.screenPos.y = (double)(short)HIWORD(mp);
        // A WM_COMMAND carries no modifier state of its own, so the
        // currently-held keys are the only source. Without this the field
        // was always 0 for buttons, and a handler could never tell a
        // Ctrl-click from a plain one.
        ev.modifiers = detail::CurrentModifiers();
        onClick.emit(ev);
        return 0;
    }
    return 1;
}

// ───────────────────── Edit ─────────────────────

  inline Size Edit::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
      const DensityMetrics& m = ActiveMetrics();
      // `fixedHeight` / `fixedWidth` are the base-class fields (user-DIPs).
      // Edit deliberately does NOT shadow them: a shadowing copy would be
      // written by `Options::common` but never read here, silently dropping
      // the requested size.
      if (fixedHeightDip() > 0) { prefH_ = fixedHeightDip(); }
      else { prefH_ = multiline ? m.rowHeight * 2.0 : m.rowHeight - 2.0; }
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : m.fieldWidth;
    if (expandWidth) applyDefaultGrow(1, 0);
      minW_ = prefW_; minH_ = prefH_;
      return { prefW_, prefH_ };
  }
inline void Edit::OnArrange(Rect final) {
    bounds_ = final;
}
inline void Edit::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL;
    if (password)   style |= ES_PASSWORD;
    if (multiline) {
        style |= ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL;
          if (wantReturn) style |= ES_WANTRETURN;  // allow Enter to insert newline
    }
    if (readOnly)   style |= ES_READONLY;
    if (number)     style |= ES_NUMBER;
    if (lower)      style |= ES_LOWERCASE;
    if (upper)      style |= ES_UPPERCASE;
    hwnd = CreateWindowDip(WS_EX_CLIENTEDGE, L"EDIT",
        text.empty() ? L"" : text.c_str(), style, bounds_, parent, hi);
    // EM_LIMITTEXT — enforce the configured maxChars cap.
    if (maxChars > 0 && hwnd) ::SendMessageW(hwnd, EM_SETLIMITTEXT, (WPARAM)maxChars, 0);
    // EM_SETCUEBANNER (placeholder): only call when there's something to
    // show AND the edit is currently empty.
    //
    // Also: cue banner only works on comctl32 v6 Edit controls. If
    // our build doesn't include the v6 manifest, it falls back to
    // v5 and the cue banner message is silently ignored. We detect
    // that case by checking the OS version (v6 ships with Vista+,
    // which all modern Win32 targets have anyway).
    if (!placeholder.empty() && text.empty()) {
        // FDrawFocused=TRUE renders the cue banner in
        // gray even when the Edit is focused. Default (FALSE) makes
        // the placeholder disappear the moment focus moves into the
        // Edit — which is why the very first Edit on the page (the
        // one that receives initial focus via Tab) had no visible
        // placeholder while subsequent edits did.
        ::SendMessageW(hwnd, EM_SETCUEBANNER, TRUE, (LPARAM)placeholder.c_str());
    }
    if (spin) {
        // Create UpDown as a *child of the Edit itself* (not the
        // root window) so that EnumChildWindows(Edit.hwnd) finds it and
        // TabControl::OnAfterSync can hide/show it together with the Edit.
        // The UpDown is created with a zero size: Win32 sizes the spin
        // buttons itself (UDS_ALIGNRIGHT), so there is no DIP rect to
        // convert here.
        updownHwnd = CreateWindowExW(0, UPDOWN_CLASS, nullptr,
            WS_CHILD | WS_VISIBLE | UDS_ALIGNRIGHT | UDS_SETBUDDYINT | UDS_ARROWKEYS,
            0, 0, 0, 0, hwnd, nullptr, hi, nullptr);
        ::SendMessageW(updownHwnd, UDM_SETBUDDY, (WPARAM)hwnd, 0);
          ::SendMessageW(updownHwnd, UDM_SETRANGE32, minValue, maxValue);
    }
}
inline void Edit::OnSync() {
    if (!hwnd) return;
    // Mirror model -> native text.
    //
    // The rewrite is skipped while the model is echoing the user's own
    // typing back (applyingModel). SetWindowTextW replaces the whole
    // text and drops the caret position and selection, so running it on
    // every sync would make the caret jump back to the start of the
    // field after each keystroke.
    if (!applyingModel) {
        if (detail::WindowCaption(hwnd) != text) SetWindowTextW(hwnd, text.c_str());
    }
    // Re-assert the cue banner whenever the model says "empty". OnCreate
    // only set EM_SETCUEBANNER once, at creation time. After that the
    // banner lives inside the native edit control and Win32 hides it as
    // soon as the user types — it does NOT come back on its own when the
    // text is cleared programmatically (SetText(L"") / EM_SETSEL+Del),
    // leaving the user staring at a blank box. Re-issuing
    // EM_SETCUEBANNER on each sync while `text` is empty restores the
    // hint; it's a cheap no-op when the banner is already shown.
    //
    // `placeholder` is part of the model (DESIGN.md §3.6), so assigning
    // it AFTER creation has to reach the control too — it used to be a
    // write-only field: the banner stayed whatever OnCreate installed.
    //
    // An empty placeholder CLEARS the banner. EM_SETCUEBANNER with an
    // empty string is the documented way to remove it, so the empty case
    // is issued the same way as the non-empty one — guarding on
    // `!placeholder.empty()` would make "clear the hint" unrepresentable.
    if (text.empty()) {
        ::SendMessageW(hwnd, EM_SETCUEBANNER, TRUE, (LPARAM)placeholder.c_str());
    }
    // `maxChars` is part of the model too: assigning it after creation
    // used to leave the native limit where OnCreate put it.
    //
    // EM_SETLIMITTEXT with 0 means "no limit" in the model, but Win32
    // reads 0 as "cap at zero characters" — so 0 is skipped rather than
    // pushed. EM_GETLIMITTEXT's default (30000) is what an unlimited
    // control reports, and pushing 0 would lock the field shut.
    if (maxChars > 0) {
        ::SendMessageW(hwnd, EM_LIMITTEXT, maxChars, 0);
    }
    // `readOnly` is part of the model too. ES_READONLY is a creation-time
    // style bit that cannot be flipped with SetWindowLong, but
    // EM_SETREADONLY toggles the same behaviour at runtime — so the
    // model is pushed through the message, not the style.
    {
        const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
        const bool nativeRO = (style & ES_READONLY) != 0;
        if (nativeRO != readOnly) {
            ::SendMessageW(hwnd, EM_SETREADONLY, readOnly ? TRUE : FALSE, 0);
        }
    }
    // The remaining Edit style bits are creation-time only — there is no
    // message for them, so they are pushed by rewriting the style.
    //
    // They used to be write-only fields: `number = true` after creation
    // left the control accepting letters, because OnCreate had already
    // built the style and never touched it again.
    //
    // ES_AUTOHSCROLL / ES_MULTILINE / WS_VSCROLL are deliberately NOT
    // here: they change the control's LAYOUT (a multiline edit grows a
    // scrollbar and a different height), so flipping them on a live
    // control would need the widget re-measured and re-arranged. Those
    // stay creation-time properties.
    //
    // ES_WANTRETURN, on the other hand, is pure BEHAVIOUR (whether Enter
    // inserts a newline or activates the default button) and does not
    // change the control's geometry, so it can be rewritten at runtime.
    // It used to be write-only: `wantReturn = true` after creation left
    // the control without the bit.
    {
        DWORD mask = ES_NUMBER | ES_PASSWORD | ES_UPPERCASE | ES_LOWERCASE;
        DWORD want = 0;
        if (number) want |= ES_NUMBER;
        if (password) want |= ES_PASSWORD;
        // ES_UPPERCASE and ES_LOWERCASE are MUTUALLY EXCLUSIVE: with both
        // set Win32 forces uppercase. The model has two independent
        // booleans, so the conflict is resolved here — `lower` wins, and
        // the model is normalised so the two never disagree.
        if (lower) want |= ES_LOWERCASE;
        else if (upper) want |= ES_UPPERCASE;
        detail::ApplyStyleBits(hwnd, mask, want);
        // ES_WANTRETURN only means anything on a multiline edit, so the
        // bit follows `multiline` — the same pairing OnCreate uses.
        detail::ApplyStyleBits(hwnd, ES_WANTRETURN,
            (multiline && wantReturn) ? ES_WANTRETURN : 0);
    }
    // `spin` is a child UpDown control, not a style bit — so it cannot be
    // applied by rewriting the style. It used to be write-only: assigning
    // `spin` after creation left the field without its spinner.
    //
    // The UpDown is created as a child of the EDIT itself, so that
    // EnumChildWindows(Edit.hwnd) finds it and TabControl::OnAfterSync can
    // hide/show it together with the Edit. It is created with a zero size:
    // Win32 sizes the spin buttons itself (UDS_ALIGNRIGHT).
    {
        const bool wantSpin = spin;
        if (wantSpin && !updownHwnd) {
            HINSTANCE hi = detail::g_currentApp ? detail::g_currentApp->hInst : nullptr;
            updownHwnd = CreateWindowExW(0, UPDOWN_CLASS, nullptr,
                WS_CHILD | WS_VISIBLE | UDS_ALIGNRIGHT | UDS_SETBUDDYINT | UDS_ARROWKEYS,
                0, 0, 0, 0, hwnd, nullptr, hi, nullptr);
            if (updownHwnd) ::SendMessageW(updownHwnd, UDM_SETBUDDY, (WPARAM)hwnd, 0);
            spinRangeSet_ = false;
        } else if (!wantSpin && updownHwnd) {
            ::DestroyWindow(updownHwnd);
            updownHwnd = nullptr;
            spinRangeSet_ = false;
        }
        // Keep the spinner's range in step with the model.
        //
        // UDM_SETRANGE32 has no getter, so the applied value is cached —
        // re-issuing it on every layout would be pure waste.
        if (updownHwnd && (!spinRangeSet_ || spinRangeMin_ != minValue ||
                           spinRangeMax_ != maxValue)) {
            ::SendMessageW(updownHwnd, UDM_SETRANGE32, minValue, maxValue);
            spinRangeMin_ = minValue;
            spinRangeMax_ = maxValue;
            spinRangeSet_ = true;
        }
    }
    SyncPosAndEnable();
}
inline LRESULT Edit::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND && HIWORD(w) == EN_CHANGE && (HWND)l == hwnd) {
        std::wstring cur = detail::WindowCaption(hwnd);
        if (cur == text) return 0;   // no change → no event spam
        text = std::move(cur);
        // Propagate the new text to any bound Observable BEFORE emitting
        // onChange, so the observer's callback reads the up-to-date value
        // rather than the previous one.
        //
        // The write-back is guarded by `applyingModel`: the Observable's
        // watcher pushes the same value straight back into this Edit via
        // SetText(), and SetText() goes through SetWindowTextW. That
        // replaces the whole control text, which DESTROYS the caret
        // position and the selection — so after every single keystroke
        // the caret jumped back to the start of the field and the user had
        // to re-click to keep typing.
        //
        // The guard tells the Edit that the text currently in the control
        // already came from the model, so the model's echo can be skipped
        // instead of rewriting the control.
        if (bindText) {
            applyingModel = true;
            bindText->set(text);
            applyingModel = false;
        }
        { ChangeEvent ev; ev.sender = this; onChange.emit(ev); }
        return 0;
    }
    return 1;
}

// ───────────────────── Label ─────────────────────

inline Size Label::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    // Honour a caller-pinned size first. Without this, every layout that
    // uses fixedWidth/fixedHeight to reserve space for a Label discovers
    // the Label reports its natural size instead, so the parent container
    // over-allocates and the remaining widgets end up displaced or hidden.
    if (fixedHeightDip() > 0) {
        prefH_ = fixedHeightDip();
        prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : (prefW_ > 0 ? prefW_ : 200);
        minW_ = prefW_; minH_ = prefH_;
        return { prefW_, prefH_ };
    }
    if (fixedWidthDip() > 0) {
        prefW_ = fixedWidthDip();
    } else {
        // Measure the TEXT instead of hard-coding 200.
        //
        // A Label that reported a fixed 200 DIPs regardless of its content
        // made every inline Label a 200-DIP-wide placeholder. That is
        // harmless for a full-width caption (it just looks wide), but it is
        // catastrophic for a Label used as an INLINE separator — the "."
        // between the four octets of an IpAddress, for example. Three of
        // those claimed 600 DIPs of a ~170-DIP control, which squeezed the
        // four Edit fields down to 26.9 DIPs each and made the octets
        // unreadable.
        //
        // The measured width is the text's pixel width plus a small margin,
        // converted to DIPs. A caller who wants a specific width still
        // uses fixedWidth, and an empty Label still reports a small
        // default rather than 200.
        prefW_ = std::max<double>(8.0, detail::MeasureTextDip(text) + 4.0);
    }
    prefH_ = detail::kTextRowHeight;
    if (icon != StockIcon::None) prefW_ = std::max<double>(prefW_, 24);
    if (frameBlackRect || frameEtched || frameBlackFrame || frameEtchedHorz || frameEtchedVert) {
        prefH_ = detail::kFramedRowHeight;
        if (fixedWidthDip() <= 0) prefW_ = 60;
    }
    if (link) {
        if (fixedWidthDip() <= 0) prefW_ = 200;
    }
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void Label::OnArrange(Rect final) {
    bounds_ = final;
}
inline void Label::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE;
    if (frameBlackRect)  style |= SS_BLACKRECT;
    else if (frameEtched) style |= SS_ETCHEDFRAME;
    else if (frameBlackFrame) style |= SS_BLACKFRAME;
    else if (frameEtchedHorz) style |= SS_ETCHEDHORZ;
    else if (frameEtchedVert) style |= SS_ETCHEDVERT;
    else if (icon != StockIcon::None) {
        // SS_CENTERIMAGE centers the icon vertically in the
        // control's bounding box. Without it, SS_ICON paints the icon
        // at top-left and any mismatch between the icon's physical size
        // (DPI-appropriate) and the Label's user-DIP layout box shows
        // up as the icon stuck to the top edge. SS_CENTERIMAGE is the
        // Win32-native way to make the icon follow the box; we keep
        // SS_ICON for the icon handle itself.
        style |= SS_ICON | SS_CENTERIMAGE;
    }
    else {
        if (link) style |= SS_NOTIFY;
        switch (align) {
        case Align::Left:    style |= SS_LEFT;   break;
        case Align::Center:  style |= SS_CENTER; break;
        case Align::Right:   style |= SS_RIGHT;  break;
        case Align::Stretch: /* SS_CENTER (above) already covers fill */ break;
        }
    }
    if (link) {
        // SysLink
        // SysLink REQUIRES ICC_LINK_CLASS (0x8000) in
        // InitCommonControlsEx (see Application ctor); without it the
        // class is not registered and CreateWindowExW(L"SysLink", ...) fails
        // with ERROR_CANNOT_FIND_WND_CLASS (1407), returning a null hwnd
        // that silently disappears from the widget tree.
        // We also add WS_TABSTOP so the link can receive keyboard focus —
        // standard SysLink idiom.
        DWORD linkStyle = style | WS_TABSTOP;
        hwnd = CreateWindowDip(0, L"SysLink", L"<a>...</a>", linkStyle, bounds_, parent, hi);
        // Build link text
        std::wstring s = L"<a href=\"" + linkUrl + L"\">" + text + L"</a>";
        SetWindowTextW(hwnd, s.c_str());
    } else {
        hwnd = CreateWindowDip(0, L"STATIC", text.c_str(), style, bounds_, parent, hi);
        if (icon != StockIcon::None) {
            HICON h = detail::StockIconHandle(icon);
            if (h) ::SendMessageW(hwnd, STM_SETICON, (WPARAM)h, 0);
        }
    }
}
inline void Label::OnSync() {
    if (!hwnd) return;
    // When this is a SysLink, restore the <a href="...">text</a> wrap.
    // Without this, OnSync (called on every resize / DPI change) would
    // strip the HTML and turn the link into plain text.
    if (link) {
        std::wstring s = L"<a href=\"" + linkUrl + L"\">" + text + L"</a>";
        if (detail::CaptionNeedsUpdate(hwnd, s)) SetWindowTextW(hwnd, s.c_str());
    } else {
        if (detail::CaptionNeedsUpdate(hwnd, text)) SetWindowTextW(hwnd, text.c_str());
    }
    SyncPosAndEnable();
    // The STATIC style bits are creation-time only, so they are pushed by
    // rewriting the style. `frame*` and `align` used to be write-only
    // fields: assigning them after construction left the label with the
    // frame/alignment OnCreate gave it.
    //
    // SS_* lives in the LOW FIVE bits of the style (0x1F): SS_BLACKRECT
    // is 0x01 and SS_ETCHEDFRAME is 0x11, SS_ETCHEDHORZ is 0x12 and
    // SS_ETCHEDVERT is 0x13 — so the whole five-bit field is replaced as
    // a unit rather than OR-ed into.
    //
    // `link` is NOT handled here: it decides the WINDOW CLASS (SysLink vs
    // STATIC), and a control cannot change its class in place — it has to
    // be recreated. That stays a creation-time property.
    {
        DWORD want = 0;
        if (frameBlackRect)  want = SS_BLACKRECT;
        else if (frameEtched) want = SS_ETCHEDFRAME;
        else if (frameBlackFrame) want = SS_BLACKFRAME;
        else if (frameEtchedHorz) want = SS_ETCHEDHORZ;
        else if (frameEtchedVert) want = SS_ETCHEDVERT;
        else if (icon != StockIcon::None) {
            want = SS_ICON | SS_CENTERIMAGE;
        } else {
            if (link) want |= SS_NOTIFY;
            switch (align) {
            case Align::Left:    want |= SS_LEFT;   break;
            case Align::Center:  want |= SS_CENTER; break;
            case Align::Right:   want |= SS_RIGHT;  break;
            case Align::Stretch: break;
            }
        }
        detail::ApplyStyleBits(hwnd, 0x1F, want);
    }
    // Repaint the whole control, in one continuous update region.
    //
    // A STATIC control paints its whole string ONCE, in a single DrawText,
    // and GDI clips that one call to the update region. SetWindowTextW
    // invalidates the OLD text's ink rectangle; SetWindowPos (above)
    // invalidates the NEW client rectangle. Those two rectangles are sized
    // by DIFFERENT strings, so they can be offset from each other — and the
    // resulting update region is then a union of two disjoint pieces with a
    // gap between them. The characters that land in the gap are never
    // drawn at all, while the ones before and after it are — which is
    // exactly the reported symptom: a hole in the MIDDLE of the label,
    // with the tail of the string still visible.
    //
    // Forcing one full repaint makes the update region a single rectangle,
    // so the string is always drawn end to end.
    ::InvalidateRect(hwnd, nullptr, TRUE);
    ::UpdateWindow(hwnd);
}
inline LRESULT Label::OnWin32Message([[maybe_unused]] HWND h, UINT m, [[maybe_unused]] WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY) {
        NMHDR* nm = (NMHDR*)l;
        if (nm->hwndFrom == hwnd && (nm->code == NM_CLICK || nm->code == NM_RETURN)) {
            NMLINK* nml = (NMLINK*)l;
            // 1) Emit onClick so user-side handlers
            // (analytics, status bar updates, gating logic) can
            // observe the click. 2) THEN default-open the URL via
            // ShellExecuteW — matching what users expect from a
            // hyperlink control in any other toolkit (HTML <a>,
            // QLabel::setOpenExternalLinks, WPF Hyperlink.RequestNavigate,
            // WinForms LinkLabel). To suppress the default launch,
            // consumers should clear `linkUrl` (or use a non-Link
            // Label for purely observable onClick semantics).
            if (!onClick.empty()) {
                ClickEvent ev; ev.sender = this;
                DWORD mp = GetMessagePos();
                ev.screenPos.x = (double)(short)LOWORD(mp);
                ev.screenPos.y = (double)(short)HIWORD(mp);
                ev.modifiers = detail::CurrentModifiers();
                onClick.emit(ev);
            }
            if (!linkUrl.empty()) {
                // Launch via ShellExecuteW. The return
                // value > 32 means a process was successfully started
                // and the OS took ownership of opening the URL. If we
                // get an SE_ERR_* return (≤ 32) we fall back to a
                // message box so the user has a copyable URL.
                //
                // If the user runs the EXE in an environment where no
                // browser is registered (e.g. headless server,
                // stripped-down container), ShellExecute will return
                // SE_ERR_NOASSOC / SE_ERR_ASSOCINCOMPLETE. The message
                // box fallback is the only way to get the URL visible
                // in that case.
                #ifndef NDEBUG
                HINSTANCE hi = ShellExecuteW(nullptr, L"open", linkUrl.c_str(),
                    nullptr, nullptr, SW_SHOWNORMAL);
                INT_PTR rc = (INT_PTR)hi;
                wchar_t log[512];
                swprintf_s(log, 512, L"  SysLink click: url='%ls' ShellExecuteW rc=%Iu linkHwnd=%p", linkUrl.c_str(), rc, (void*)hwnd);
                DbgLog(log);
                if (rc <= 32) {
                    MessageBoxW(h, linkUrl.c_str(), L"Open link", MB_OK | MB_ICONINFORMATION);
                }
#else
                ShellExecuteW(nullptr, L"open", linkUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#endif
            } else if (onClick.empty()) {
                // No URL AND no handler — show the URL from the
                // SysLink markup so the user has some feedback.
                MessageBoxW(h, nml->item.szUrl, L"Link", MB_OK);
            }
            return 0;
        }
    }
    return 1;
}

// ───────────────────── Image ─────────────────────

inline Size Image::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    // `physicalSize` opt-in: the requested width/height are PHYSICAL PIXELS
    // and must not be upscaled by the DPI factor.
    //
    // The layout engine works in user-DIPs and converts to physical pixels
    // once, in SetWindowPosDip, by multiplying with g_dpiScale. So a widget
    // that wants an exact physical size has to express it in the DIP space
    // the engine works in: `pixels / scale`. After the conversion the
    // control ends up at exactly the requested pixel count, whatever the
    // monitor's DPI is.
    //
    // The normal case (physicalSize=false) keeps the user-DIP semantics: a
    // 24x24 image declaration is 24 DIP and scales to 48x48 physical pixels
    // on a 4K @ 200% monitor.
    //
    // The pinned size is read through the DIP accessors, which already
    // account for `physicalSize` (physical pixels -> DIP). The 96-DIP
    // default is scaled the same way, so an Image with physicalSize=true
    // and no explicit size also gets a physically-sized default.
    const double s = detail::Scale();
    const double defW = physicalSize ? 96.0 / s : 96.0;
    const double defH = physicalSize ? 96.0 / s : 96.0;
    prefW_ = fixedWidthDip()  > 0 ? fixedWidthDip()  : defW;
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : defH;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
// Image uses GDI+ for DPI-aware rendering. When filePath is set,
// Gdiplus::Image loads PNG/JPEG/BMP/GIF/TIFF and draws scaled to the
// widget's physical size. When resourceName is set the same drawing path
// serves a bitmap compiled into the executable.

namespace detail {
// Loads an RT_BITMAP resource into a GDI+ image.
//
// A bitmap resource is NOT a .bmp file. It is stored as a raw
// BITMAPINFOHEADER (+ optional colour table) immediately followed by the
// pixel bits — the same bytes a .bmp file holds AFTER its 14-byte
// BITMAPFILEHEADER. GDI+ has no way to open the header-less form, which
// is the reason the widget's `resourceName` never rendered anything: there
// was no resource loading code at all.
//
// The two halves are therefore recombined the way the file format defines
// them: synthesise the file header, point bfOffBits at the pixel data, and
// hand the concatenation to GDI+.
//
// `name` may be a textual resource name or a numeric ID written as digits;
// FindResourceW distinguishes the two by pointer type, so the numeric form
// has to be detected here and passed through MAKEINTRESOURCEW.
inline std::unique_ptr<Gdiplus::Image> LoadBitmapResource(HINSTANCE hi, const std::wstring& name) {
    if (!hi || name.empty()) return nullptr;

    const bool numeric = std::all_of(name.begin(), name.end(),
        [](wchar_t c) { return c >= L'0' && c <= L'9'; });
    HRSRC hrsrc = numeric
        ? FindResourceW(hi, MAKEINTRESOURCEW((WORD)std::wcstoul(name.c_str(), nullptr, 10)), RT_BITMAP)
        : FindResourceW(hi, name.c_str(), RT_BITMAP);
    if (!hrsrc) return nullptr;

    HGLOBAL hglob = LoadResource(hi, hrsrc);
    if (!hglob) return nullptr;
    const BYTE* res = (const BYTE*)LockResource(hglob);
    const DWORD size = SizeofResource(hi, hrsrc);
    if (!res || size < sizeof(BITMAPINFOHEADER)) return nullptr;

    const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)res;
    // biSize is not always sizeof(BITMAPINFOHEADER) — an old resource can
    // carry a BITMAPCOREHEADER or a v4/v5 header, and the colour table
    // starts after whatever header is actually there.
    DWORD paletteBytes = 0;
    if (bih->biClrUsed)          paletteBytes = bih->biClrUsed * sizeof(RGBQUAD);
    else if (bih->biBitCount <= 8) paletteBytes = (1u << bih->biBitCount) * sizeof(RGBQUAD);
    const DWORD offBits = (DWORD)(bih->biSize + paletteBytes);
    if (offBits >= size) return nullptr;   // header claims more than the resource holds

    // CreateDIBitmap paints the pixels into a device-dependent bitmap,
    // which is exactly the form Gdiplus::Bitmap::FromHBITMAP consumes, so
    // no file-format round trip is needed. (An RT_BITMAP resource carries
    // no alpha channel in practice — DIB sections compiled in as resources
    // have their alpha bytes zeroed — so FromHBITMAP's opaque-only reading
    // loses nothing. Transparent PNGs are what `filePath` is for.)
    HDC screen = GetDC(nullptr);
    if (!screen) return nullptr;
    HBITMAP hbm = CreateDIBitmap(screen, bih, CBM_INIT,
        res + offBits, (const BITMAPINFO*)bih, DIB_RGB_COLORS);
    ReleaseDC(nullptr, screen);
    if (!hbm) return nullptr;

    Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromHBITMAP(hbm, nullptr);
    DeleteObject(hbm);
    if (!bmp) return nullptr;
    if (bmp->GetLastStatus() != Gdiplus::Ok) { delete bmp; return nullptr; }
    return std::unique_ptr<Gdiplus::Image>(bmp);
}
} // namespace detail

inline void Image::SetImageResource(const std::wstring& name) {
    resourceName = name;
    filePath.clear();
    gdiImage.reset();
    // Load it now rather than at the next OnCreate.
    //
    // OnCreate only ever runs once, so without this the setter was a pure
    // no-op on a live widget: it recorded the name and cleared whatever was
    // on screen, and the resource itself was never read.
    if (!name.empty()) {
        HINSTANCE hi = detail::g_currentApp ? detail::g_currentApp->hInst : nullptr;
        gdiImage = detail::LoadBitmapResource(hi, name);
    }
    // The cache has to follow the setter, or the next sync pass would see
    // "the source changed" and load the picture a second time.
    loadedSource_ = resourceName;
    loadedFromFile_ = false;
    if (hwnd) ::InvalidateRect(hwnd, nullptr, FALSE);
}
inline void Image::LoadSource() {
    // `filePath` wins over `resourceName` (DESIGN.md §6.6).
    if (!filePath.empty()) {
        Gdiplus::Image* raw = Gdiplus::Image::FromFile(filePath.c_str());
        if (raw && raw->GetLastStatus() == Gdiplus::Ok) {
            gdiImage.reset(raw);
        } else {
            gdiImage.reset();
            if (raw) delete raw;
        }
        return;
    }
    if (!resourceName.empty()) {
        HINSTANCE hi = detail::g_currentApp ? detail::g_currentApp->hInst : nullptr;
        gdiImage = detail::LoadBitmapResource(hi, resourceName);
        return;
    }
    // No source at all — the widget shows an empty box.
    gdiImage.reset();
}

inline void Image::OnArrange(Rect final) { bounds_ = final; }
inline void Image::OnCreate(HWND parent, HINSTANCE hi) {
    // Empty state is silent visually (the ImageDrawItem handler paints the
    // background and returns TRUE when there is no image, so the widget
    // shows as an empty box) but worth logging so a caller who forgot to
    // assign a source gets a hint in the debug log.
    if (filePath.empty() && resourceName.empty()) {
        wchar_t b[256];
        swprintf(b, 256, L"  Image: no filePath or resourceName set — control will be blank");
        DbgLog(b);
    }
    // The control needs a NON-ZERO control ID.
    //
    // Win32 sends WM_DRAWITEM to the parent of an owner-draw control and
    // puts the control's ID in wParam. A control created with hMenu ==
    // nullptr gets ID 0 — and with ID 0 the STATIC control silently
    // degrades to an ordinary, non-painting static text control: the
    // WM_DRAWITEM is never sent at all, so the widget stays blank.
    //
    // That is exactly what happened before: every Image rendered as an
    // empty rectangle, because CreateWindowDip passes hMenu = nullptr and
    // therefore handed out ID 0.
    //
    // The ID only has to be unique among the siblings of one parent (the
    // counter is global, which is stricter than necessary but harmless),
    // and it must not collide with the SDK's own WM_COMMAND id ranges
    // (StatusBar 100-200, Toolbar 3000+, MenuBar 5000+).
    const int ctrlId = detail::NextControlId();
    const detail::RectPx p = detail::ToPx(bounds_);
    hwnd = CreateWindowExW(0, L"STATIC", nullptr,
        WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
        p.x, p.y, p.w, p.h,
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ctrlId)), hi, nullptr);
    // Gdiplus::Image is owned by std::unique_ptr, auto-deleted on
    // Image widget destruction.
    //
    // The cache is filled here too, so the first sync pass does not decode
    // the picture a second time.
    LoadSource();
    loadedSource_ = !filePath.empty() ? filePath : resourceName;
    loadedFromFile_ = !filePath.empty();
}
inline void Image::OnSync() {
    SyncPosAndEnable();
    // The source is part of the model (DESIGN.md §3.6: whatever the model
    // says, the control has to show — in BOTH directions), so a sync pass
    // has to push it.
    //
    // It used to push NOTHING: `filePath` / `resourceName` were write-only.
    // Assigning a source after the widget existed left the widget showing
    // the OLD picture — or nothing at all. Measured before the fix:
    //
    //     image->filePath = L"checker.png";  sync
    //     model filePath="checker.png"   native picture: none
    //
    // The load is conditional so a sync pass stays cheap and idempotent:
    // decoding a PNG on every layout pass (a resize, a DPI change, a tab
    // switch) would be needlessly expensive — and a source that does not
    // load would be retried on every single pass.
    //
    // The cache records the source that was ATTEMPTED, not one that
    // loaded, so a broken path is tried once and not again.
    const bool wantFromFile = !filePath.empty();
    const std::wstring& wantSource = wantFromFile ? filePath : resourceName;
    if (wantSource != loadedSource_ || wantFromFile != loadedFromFile_) {
        LoadSource();
        loadedSource_ = wantSource;
        loadedFromFile_ = wantFromFile;
    }
    SyncInvalidate();
}
inline LRESULT ImageDrawItem([[maybe_unused]] HWND h, WPARAM, LPARAM l) {
    DRAWITEMSTRUCT* dis = (DRAWITEMSTRUCT*)l;
    if (!dis || dis->CtlType != ODT_STATIC) return FALSE;
    // The Widget* comes from the ITEM window (the STATIC control that asked
    // to be owner-drawn), NOT from `h`.
    //
    // `h` is the window that RECEIVED the WM_DRAWITEM — the control's
    // parent. Reading GWLP_USERDATA from it gives the parent's own
    // userdata (0 for the top-level window, whose AppWndProc never sets
    // it), so the lookup always failed and the image never drew.
    //
    // DRAWITEMSTRUCT::hwndItem is the control that owns the item, and
    // Application::registerHWND stored the Image* there — so this is the
    // window whose userdata actually points at the widget.
    Widget* wgt = (Widget*)GetWindowLongPtrW(dis->hwndItem, GWLP_USERDATA);
    if (!wgt) return FALSE;
    Image* img = wgt->dyn<Image>();
    if (!img) return FALSE;
    // Fill the item rectangle with the application's background colour
    // FIRST — and do it EVEN WHEN THERE IS NO IMAGE.
    //
    // An owner-draw control does not erase its own background — the owner
    // is responsible for it. Without this fill a PNG with transparency
    // shows the previous frame's leftovers through the transparent pixels,
    // and a partially invalidated item leaves a trail of the old picture.
    //
    // The fill must happen for the EMPTY case too: "Clear the image" drops
    // the GDI+ image and expects the widget to go blank. If the empty case
    // returned early, the old pixels stayed on screen and the button looked
    // like it did nothing. Filling first and then returning TRUE turns the
    // widget into an empty (background-coloured) box, which is exactly
    // what "cleared" should look like.
    //
    // The brush is the same one the window hands out for WM_CTLCOLOR*,
    // so the image sits on exactly the same surface as the rest of the
    // content.
    //
    // The fill has to happen BEFORE the Gdiplus::Graphics is created: a
    // Graphics object takes exclusive use of the HDC it is built on, and
    // drawing GDI onto that DC while the Graphics is alive is undefined.
    if (Application* app = detail::g_currentApp) {
        RECT fill{ dis->rcItem.left, dis->rcItem.top,
                   dis->rcItem.right, dis->rcItem.bottom };
        HBRUSH br = app->backgroundBrush
            ? app->backgroundBrush
            : (HBRUSH)GetSysColorBrush(COLOR_WINDOW);
        FillRect(dis->hDC, &fill, br);
    }
    // No image: the background fill above already cleared the widget, and
    // the answer is TRUE so Win32 does not fall back to its own painting
    // (which would put the default STATIC text back on the surface).
    if (!img->gdiImage) return TRUE;
    Gdiplus::Graphics g(dis->hDC);
    // CompositingModeSourceOver — the default — blends the source with what
    // is already in the DC.
    //
    // SourceCopy was used before, but it REPLACES the destination pixels
    // instead of blending them, so a PNG with a transparent channel wrote
    // its raw alpha straight into the DC and the transparent areas came
    // out black. Blending over the background fill above gives the correct
    // result for both opaque and transparent images.
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    Gdiplus::Image* gdiImg = img->gdiImage.get();
    // The destination is the WHOLE item rectangle, expressed as a width and
    // a height.
    //
    // Using `rcItem.right` / `rcItem.bottom` as if they were the extent
    // only works while rcItem starts at the origin. The item rectangle is
    // in the control's client area, and a partially invalidated item can
    // start anywhere — so the extent has to be the DIFFERENCE.
    const Gdiplus::REAL destW = (Gdiplus::REAL)(dis->rcItem.right - dis->rcItem.left);
    const Gdiplus::REAL destH = (Gdiplus::REAL)(dis->rcItem.bottom - dis->rcItem.top);
    if (destW <= 0 || destH <= 0) return TRUE;
    Gdiplus::RectF dest(0, 0, destW, destH);
    g.DrawImage(gdiImg, dest, 0, 0,
        (Gdiplus::REAL)gdiImg->GetWidth(), (Gdiplus::REAL)gdiImg->GetHeight(),
        Gdiplus::UnitPixel);
    return TRUE;
}

// ───────────────────── Checkbox ─────────────────────

namespace detail {
    // The shared measure rule for the two "box + text" controls (Checkbox
    // and Radio). Both draw a glyph to the left of the text and nothing
    // else, so their natural size is identical.
      inline Size MeasureBoxAndText(Widget& w, const std::wstring& text) {
          w.applyDefaultGrow(0, 0);
          if (w.fixedWidthDip() > 0 || w.fixedHeightDip() > 0) {
              w.prefW_ = w.fixedWidthDip() > 0 ? w.fixedWidthDip() : 0;
              w.prefH_ = w.fixedHeightDip() > 0 ? w.fixedHeightDip() : 0;
          } else {
              // Measure in DIPs, not pixels. The whole layout engine works
              // in DIPs; a physical pixel count copied into prefW_ would
              // make the control twice as wide on a 200% monitor.
              // MeasureTextDip divides the pixel extent by the DPI scale.
              //
              // +24 DIPs covers the glyph the native control draws to the
              // left of the text.
              w.prefW_ = MeasureTextDip(text) + 24;
              w.prefH_ = kTextRowHeight;
          }
          w.minW_ = w.prefW_; w.minH_ = w.prefH_;
          return { w.prefW_, w.prefH_ };
      }
}

inline Size Checkbox::OnMeasure([[maybe_unused]] Size available) {
    return detail::MeasureBoxAndText(*this, text);
}
inline void Checkbox::OnArrange(Rect final) {
    bounds_ = final;
}
inline void Checkbox::OnCreate(HWND parent, HINSTANCE hi) {
    parentHwnd = parent;
    DWORD style = WS_CHILD | WS_VISIBLE;
    if (triState) style |= BS_AUTO3STATE;
    else style |= BS_AUTOCHECKBOX;
    if (leftText) style |= BS_LEFTTEXT;
    hwnd = CreateWindowDip(0, L"BUTTON", text.c_str(), style, bounds_, parent, hi);
    // Honor the initial state.
    //
    // `checkState` is the tristate-aware source of truth (0=unchecked,
    // 1=checked, 2=indeterminate) and `checked` is the derived bool view.
    // But both are settable through Options, and the two defaults disagree:
    // `Options{ .checked = true }` leaves checkState at its default 0.
    //
    // Reading only checkState therefore rendered a checkbox the caller had
    // explicitly checked as UNCHECKED. The reconciliation below takes the
    // non-default of the two:
    //   * checkState != 0  -> it wins (it is the more specific field, and
    //                         it is the only way to express "indeterminate")
    //   * otherwise checked wins (the caller said so)
    int initial = (checkState != 0) ? checkState : (checked ? 1 : 0);
    // An "indeterminate" initial state can only be shown by a tri-state
    // checkbox. If the widget is not in tri-state mode, the control would
    // render it as unchecked — so the MODEL has to say unchecked too,
    // otherwise the model claims "indeterminate" while the box is plainly
    // empty.
    if (initial == 2 && !triState) initial = 0;
    WORD initialWin = (initial == 1 ? BST_CHECKED
                     : initial == 2 ? BST_INDETERMINATE
                     : BST_UNCHECKED);
    ::SendMessageW(hwnd, BM_SETCHECK, initialWin, 0);
    // Keep the model consistent with what the control now shows.
    checkState = initial;
    checked = (checkState == 1);
}
inline void Checkbox::OnSync() {
    if (!hwnd) return;
    {
        if (detail::CaptionNeedsUpdate(hwnd, text)) SetWindowTextW(hwnd, text.c_str());
    }
    SyncPosAndEnable();
    // The checked state is part of the model (DESIGN.md §3.6: whatever the
    // model says, the control has to show — in BOTH directions), so a sync
    // pass has to push it.
    //
    // It used to push NOTHING. `checked` / `checkState` were write-only:
    // assigning them after construction left the native box in its old
    // state, and the two disagreed about what was ticked. Measured before
    // the fix:
    //
    //     checkbox->checked = true;  sync
    //     model checked=true   native BM_GETCHECK=BST_UNCHECKED
    //
    // Worse, the old code read the native state back FIRST, so the
    // assignment was not merely ignored — it was OVERWRITTEN: the read-back
    // saw the stale native state and reset the model to it.
    //
    // Reconcile the two model fields into the state the control should
    // show. `checkState` is the tristate-aware source of truth and
    // `checked` is the derived bool view, but both are settable through
    // Options and the two defaults disagree — this is the same
    // reconciliation OnCreate does.
    int want = (checkState != 0) ? checkState : (checked ? 1 : 0);
    // An "indeterminate" state can only be shown by a tri-state checkbox. If
    // the widget is not in tri-state mode, the control would render it as
    // unchecked — so the MODEL has to say unchecked too, otherwise the model
    // claims "indeterminate" while the box is plainly empty.
    if (want == 2 && !triState) want = 0;
    LRESULT cur = ::SendMessageW(hwnd, BM_GETCHECK, 0, 0);
    int curState = (cur == BST_CHECKED) ? 1
                 : (cur == BST_INDETERMINATE) ? 2
                 : 0;
    if (curState != want) {
        const WORD v = (want == 1 ? BST_CHECKED
                      : want == 2 ? BST_INDETERMINATE
                      : BST_UNCHECKED);
        ::SendMessageW(hwnd, BM_SETCHECK, v, 0);
    }
    ::InvalidateRect(hwnd, nullptr, TRUE);
    ::UpdateWindow(hwnd);
    // The button TYPE is a creation-time style bit and has to be
    // rewritten, not just re-checked: BS_AUTO3STATE (0x11) and
    // BS_AUTOCHECKBOX (0x03) share bits, so the type field is replaced
    // as a whole.
    //
    // `triState` used to be write-only — the control kept whatever type
    // OnCreate gave it, so a tri-state checkbox turned on after
    // construction could never show the indeterminate state.
    {
        const DWORD wantType = triState ? BS_AUTO3STATE : BS_AUTOCHECKBOX;
        const DWORD curStyle = detail::WindowStyle(hwnd);
        if ((curStyle & BS_TYPEMASK) != wantType) {
            detail::ApplyStyleBits(hwnd, BS_TYPEMASK, wantType);
        }
    }
    // BS_LEFTTEXT moves the caption to the left of the box. It is a plain
    // flag with no overlap, so it can be toggled independently.
    detail::ApplyStyleBits(hwnd, BS_LEFTTEXT, leftText ? BS_LEFTTEXT : 0);
    // Read the hwnd state into checkState (so tristate values
    // round-trip correctly across OnSync).
    cur = ::SendMessageW(hwnd, BM_GETCHECK, 0, 0);
    int newState = (cur == BST_CHECKED) ? 1
                 : (cur == BST_INDETERMINATE) ? 2
                 : 0;
    if (newState != checkState) {
        checkState = newState;
        checked = (newState == 1);
        // Push to bind target if any. Note: only fires on
        // indeterminate<->checked transitions for bindValue (Observable<bool>);
        // we map indeterminate→false for the bool binding by convention.
        if (bindValue) bindValue->set(checked);
    }
}
inline LRESULT Checkbox::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND && HIWORD(w) == BN_CLICKED && (HWND)l == hwnd) {
        LRESULT c = ::SendMessageW(hwnd, BM_GETCHECK, 0, 0);
        // Preserve tristate in checkState.
        checkState = (c == BST_CHECKED) ? 1
                   : (c == BST_INDETERMINATE) ? 2
                   : 0;
        checked = (checkState == 1);
        if (bindValue) bindValue->set(checked);
        { ChangeEvent ev; ev.sender = this; onChange.emit(ev); }
        return 0;
    }
    return 1;
}

// ───────────────────── Radio ─────────────────────

inline Size Radio::OnMeasure([[maybe_unused]] Size available) {
    return detail::MeasureBoxAndText(*this, text);
}
inline void Radio::OnArrange(Rect final) {
    bounds_ = final;
}
inline void Radio::OnCreate(HWND parent, HINSTANCE hi) {
      parentHwnd = parent;  // needed so OnWin32Message can find siblings
    DWORD style = WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON;
    if (leftText) style |= BS_LEFTTEXT;
    if (groupStart) style |= WS_GROUP;
    hwnd = CreateWindowDip(0, L"BUTTON", text.c_str(), style, bounds_, parent, hi);
    if (checked) ::SendMessageW(hwnd, BM_SETCHECK, BST_CHECKED, 0);
}
inline void Radio::OnSync() {
    if (!hwnd) return;
    {
        if (detail::CaptionNeedsUpdate(hwnd, text)) SetWindowTextW(hwnd, text.c_str());
    }
    SyncPosAndEnable();
    // The checked state is part of the model (DESIGN.md §3.6: whatever the
    // model says, the control has to show — in BOTH directions), so a sync
    // pass has to push it.
    //
    // It used to push NOTHING: `checked` was write-only. Assigning it after
    // construction left the native radio in its old state, and the two
    // disagreed about what was selected. Measured before the fix:
    //
    //     radio->checked = true;  sync
    //     model checked=true   native BM_GETCHECK=BST_UNCHECKED
    //
    // The push is conditional so a sync pass stays idempotent: re-issuing
    // BM_SETCHECK on every layout would repaint the button for no reason.
    const LRESULT cur = ::SendMessageW(hwnd, BM_GETCHECK, 0, 0);
    const bool wantChecked = checked;
    const bool isChecked  = (cur == BST_CHECKED);
    if (wantChecked != isChecked) {
        ::SendMessageW(hwnd, BM_SETCHECK,
                       wantChecked ? BST_CHECKED : BST_UNCHECKED, 0);
        // Only the radio that JUST took the selection owns the group.
        //
        // Checking one radio unchecks the others in the SAME GROUP at the
        // HWND level (Win32 does that itself — measured, and it fires no
        // BN_CLICKED, so no spurious onChange). The MODEL of those siblings
        // still says "checked", though, so the model and the screen would
        // disagree — hence the clear.
        //
        // This has to happen ONLY when the selection actually moved. The
        // siblings' models are cleared by whichever radio pushed last, and
        // a radio that was already selected did not push anything — so
        // clearing unconditionally would let a radio that was ALREADY
        // selected wipe the model of the radio the caller had just
        // selected. Measured before the fix (A selected, then the caller
        // selects B):
        //
        //     ra->checked = true;  sync   ->  A selected
        //     rb->checked = true;  sync   ->  B NOT selected
        //
        // because A's sync ran first, found its native state already
        // matching the model, and cleared B's model on the way through.
        //
        // The group boundaries are the same ones Radio::OnWin32Message
        // uses: a radio with WS_GROUP starts a new group, and the group
        // runs until the NEXT radio with WS_GROUP.
        if (wantChecked) ClearSiblingsInGroup();
    }
    // BS_LEFTTEXT moves the caption to the left of the radio. It is a
    // plain flag with no overlap, so it can be toggled independently.
    detail::ApplyStyleBits(hwnd, BS_LEFTTEXT, leftText ? BS_LEFTTEXT : 0);
    ::InvalidateRect(hwnd, nullptr, TRUE);
    ::UpdateWindow(hwnd);
}
inline LRESULT Radio::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND && HIWORD(w) == BN_CLICKED && (HWND)l == hwnd) {
        checked = true;
        if (bindValue) bindValue->set(true);
        // WS_GROUP-style auto-mutexing happens at the HWND
        // level (Win32 takes care of unchecking other BS_AUTORADIOBUTTON
        // buttons in the same group), but the model-level `checked`
        // field on every other Radio would stay at its old value. We
        // walk the sibling Radio widgets and explicitly set checked=false
        // on the ones in OUR group, so the model stays in sync with what
        // the user sees.
        // We also push the new state to bindValue (single source of
        // truth flows back to other bound widgets).
        ClearSiblingsInGroup();
        { ChangeEvent ev; ev.sender = this; onChange.emit(ev); }
        return 0;
    }
    return 1;
}
inline void Radio::ClearSiblingsInGroup() {
    if (!parentHwnd) return;
    Application* app = detail::g_currentApp;
    // Iterate children of parentHwnd and find ones that are
    // also Radio widgets — App's widgetOf map gives us O(1)
    // lookup by hwnd.
    //
    // The old code cleared EVERY sibling Radio regardless of
    // group, so two independent radio groups on one form (say
    // "Male/Female" and "Yes/No") cancelled each other in the
    // model — the UI showed one selection in each group while
    // the model claimed only one radio anywhere was checked.
    //
    // Win32's grouping rule: a radio with WS_GROUP starts a new
    // group, and the group runs until the NEXT radio with
    // WS_GROUP. A run of radios with no WS_GROUP at all is one
    // implicit group.
    //
    // So the group of THIS radio is found by walking BACKWARDS
    // from it to the nearest WS_GROUP radio (or to the first
    // radio in the parent, which starts an implicit group), and
    // it ENDS at the next WS_GROUP radio after this one.
    //
    // The walk is done in two passes over the same child list:
    // one backwards to find the group's start, one forwards to
    // clear the members.
    std::vector<Radio*> radios;
    for (HWND ch = GetWindow(parentHwnd, GW_CHILD); ch;
         ch = GetWindow(ch, GW_HWNDNEXT)) {
        Widget* wgt = app ? app->findByHwnd(ch) : nullptr;
        if (!wgt) continue;
        if (!wgt->kind() || wcscmp(wgt->kind(), L"Radio") != 0) continue;
        radios.push_back(static_cast<Radio*>(wgt));
    }
    // Where are we in that list?
    int self = -1;
    for (size_t i = 0; i < radios.size(); ++i) {
        if (radios[i] == this) { self = (int)i; break; }
    }
    if (self < 0) return;
    // The group's START: the nearest WS_GROUP radio at or
    // before us, or the first radio in the parent (the start
    // of an implicit group).
    int grpBegin = 0;
    for (int i = self; i >= 0; --i) {
        if (radios[i]->groupStart) { grpBegin = i; break; }
        if (i == 0) { grpBegin = 0; break; }
    }
    // The group's END: the next WS_GROUP radio after us.
    int grpEnd = (int)radios.size() - 1;
    for (int i = self + 1; i < (int)radios.size(); ++i) {
        if (radios[i]->groupStart) { grpEnd = i - 1; break; }
    }
    // Clear every OTHER radio in our group.
    //
    // Both the NATIVE state and the MODEL are cleared.
    //
    // The native part is what makes the group behave like a radio group
    // when the selection is moved PROGRAMMATICALLY. Win32 only clears the
    // sibling when the USER clicks (measured: a user click clears it, but
    // BM_SETCHECK does not — the two radios then both show as selected).
    // So a programmatic `rb->checked = true` has to clear A's control
    // explicitly, or the screen shows two selected radios while the model
    // claims one.
    //
    // The model part keeps the model in step with the screen: the sibling's
    // `checked` field would otherwise still say true.
    //
    // BM_SETCHECK fires no BN_CLICKED, so this fires no onChange — a
    // programmatic change stays silent (DESIGN.md §3.6).
    for (int i = grpBegin; i <= grpEnd; ++i) {
        if (radios[i] == this) continue;
        radios[i]->checked = false;
        if (radios[i]->hwnd) {
            ::SendMessageW(radios[i]->hwnd, BM_SETCHECK, BST_UNCHECKED, 0);
        }
    }
}

// ───────────────────── ComboBox ─────────────────────

inline Size ComboBox_::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    const DensityMetrics& m = ActiveMetrics();
    if (simple) {
        // CBS_SIMPLE: the list is permanently visible inline — the whole
        // control needs to be tall enough for one item + room for several.
        prefH_ = 120;
    } else {
        // CBS_DROPDOWN[LIST]: the visible control is only the CLOSED FIELD
        // (~22 DIP). The drop list is a SEPARATE POPUP window that overlays
        // whatever is below — it does not have to be reserved in the layout.
        //
        // The old code reported `editH + dropH` (94 DIP for a 3-item combo)
        // because it believed Win32 needed that space "allocated" to draw
        // the list in. It does not. Measured: the combo's closed field is
        // 24 px tall whatever the control's height is, so the extra 70 px
        // was an EMPTY WHITE RECTANGLE under the field — and because the
        // combo was the tallest thing in its row, it stretched the whole
        // row and made the layout look ragged.
        //
        // The drop list still gets its room, but from the control's
        // CREATION height instead (see ComboBox_::OnCreate).
        prefH_ = m.rowHeight - 2.0;
    }
    if (fixedWidthDip() > 0) prefW_ = fixedWidthDip();
    else                 prefW_ = m.fieldWidth;
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void ComboBox_::OnArrange(Rect final) { bounds_ = final; }
inline void ComboBox_::OnCreate(HWND parent, HINSTANCE hi) {
  DWORD style = WS_CHILD | WS_VISIBLE | WS_VSCROLL | CBS_AUTOHSCROLL;
    if (dropListOnly) style |= CBS_DROPDOWNLIST;
    else if (simple) style |= CBS_SIMPLE;
    else style |= CBS_DROPDOWN;

    // Win32 sizes the DROP LIST from the control's height AT CREATION TIME,
    // and it keeps that size for the lifetime of the control — a control
    // that is short when created gets a 2px sliver for a list, and
    // shrinking the control afterwards does NOT change it.
    //
    // Measured (PROBE L/N): a combo created 22px tall drops a 2px list on
    // EVERY open; a combo created 94px tall and then shrunk to 22px drops a
    // 66px list on every open.
    //
    // So create the control TALL (so the list gets its room), then shrink
    // it to the closed-field height. The visible control ends up the same
    // size as an Edit next to it, and the drop list is still roomy.
    //
    // This is only needed for the dropdown styles: a CBS_SIMPLE combo draws
    // its list inline, so its height IS the list's height.
    Rect createRect = bounds_;
    if (!simple) {
        const DensityMetrics& m = ActiveMetrics();
        int want = (int)items.size();
        if (want > 8) want = 8;
        if (want < 4) want = 4;
        // ~18 DIP per visible list row, plus the closed field.
        createRect.h = (m.rowHeight - 2.0) + 18.0 * want;
    }
    hwnd = CreateWindowDip(0, L"COMBOBOX", nullptr, style, createRect, parent, hi);
    // Do NOT call `UseModernVisualStyle(L"Explorer")` on ComboBox.
    // On every Windows version we've tested (10/11), once `SetWindowTheme`
    // touches a CBS_DROPDOWN[LIST] control the closed-field stops drawing
    // its selected-item text — `CB_GETCURSEL` still reports the right
    // index but `GetWindowTextW` returns an empty string, so the user
    // sees a blank box even though the model is correct. Applying the
    // "Explorer" theme to a combo is not supported by the common-controls
    // v6 anyway — Explorer-style comboboxes use the system's native
    // style, which is what we get by skipping this call.
    // detail::UseModernVisualStyle(hwnd);
    for (auto& s : items) ::SendMessageW(hwnd, CB_ADDSTRING, 0, (LPARAM)s.c_str());
    if (selectedIndex >= 0) ::SendMessageW(hwnd, CB_SETCURSEL, selectedIndex, 0);
    // The native list now matches the model — record that, so the first
    // OnSync does not treat it as a pending model change and rebuild it.
    itemsPushed_ = items;
    // The dropdown list's vertical height is computed at create
    // time from the control's height. We just created at (0,0,0,0), which
    // made the list 0px tall and clicking on the control looked like a
    // no-op ("can't drop down"). Set `CB_SETMINVISIBLE` to a sane value
    // so the drop list always has room for at least 6 items whenever the
    // user clicks it. Win32 falls back to its default if the API is
    // missing (CB_SETMINVISIBLE was added in Win10).
    if (items.size() > 0) {
        int want = (int)items.size();
        if (want > 12) want = 12;
        ::SendMessageW(hwnd, CB_SETMINVISIBLE, (WPARAM)want, 0);
    }
    // Shrink back to the closed-field height now that the list has been
    // sized. The control's visible height is now the same as an Edit's.
    //
    // At creation time bounds_ is still {0,0,0,0} (createAll runs before
    // the layout pass), so there is nothing sensible to shrink to yet — the
    // sync pass sizes the control for real a moment later. The drop list
    // keeps the height it was born with either way (measured: created
    // 0x94, resized to 180x22 -> the list still drops 50px).
    if (!simple && hwnd && bounds_.w > 0) SetWindowPosDip(hwnd, bounds_);
}
inline void ComboBox_::OnSync() {
    if (!hwnd) return;
    // The control is sized to the layout's box, which is the CLOSED FIELD
    // height (~22 DIP) — the same as an Edit next to it.
    //
    // The old code forced the control to `22 + 18 * items` DIPs (94 DIP for
    // a 3-item combo) "so the dropdown would have room to render in". That
    // was measuring the wrong thing: the drop list is a SEPARATE POPUP
    // window that overlays whatever is below the combo, and its size was
    // already fixed at creation time (see ComboBox_::OnCreate). The extra
    // 70 DIPs were an empty white rectangle under the closed field, and
    // because the combo was the tallest widget in its row it stretched the
    // whole row — which is exactly the raggedness the sample showed.
    //
    // This used to hand-roll SetWindowPos + EnableWindow + SyncOwnVisibility
    // because the combo's box IS `bounds_` and nothing extra was needed. That
    // hand-rolled path silently dropped every OTHER step the shared helper
    // performs: `visible` was lost once already (fixed by calling
    // SyncOwnVisibility explicitly), and `acceptFiles` was still lost, because
    // SyncAcceptFiles() is only reached from SyncPosAndEnable(). Routing
    // through the shared helper means a future step added there cannot be
    // missed here again.
    SyncPosAndEnable();
    LRESULT cur = ::SendMessageW(hwnd, CB_GETCURSEL, 0, 0);
    // Always sync the native selection, including to -1. When the user
    // clicks the blank area of an open CBS_DROPDOWNLIST, Win32 reports
    // CBN_SELCHANGE with CB_GETCURSEL == -1 and OnWin32Message mirrors
    // that into selectedIndex. A guard of the form `cur != selectedIndex &&
    // selectedIndex >= 0` can never CLEAR the native selection, so a stale
    // index would be pushed straight back with CB_SETCURSEL and the combo
    // would visually "snap back" to the old item instead of showing an
    // empty edit field. Validating the index against items.size() fixes
    // both the "can't clear" case and the "index past end of list" case.
    int want = selectedIndex;
    if (want < 0 || want >= (int)items.size()) want = -1;   // clamp out-of-range
    if (cur != want) {
        ::SendMessageW(hwnd, CB_SETCURSEL, (WPARAM)want, 0);
    }
    // The combo TYPE (CBS_DROPDOWN / CBS_DROPDOWNLIST / CBS_SIMPLE) is a
    // creation-time style bit, and the three overlap: CBS_DROPDOWN is
    // 0x02 and CBS_DROPDOWNLIST is 0x03 — the latter CONTAINS the
    // former's bit. So the type field (the low TWO bits) is replaced as a
    // whole rather than OR-ed into.
    //
    // The mask is 0x03, not 0x0F: CBS_AUTOHSCROLL is 0x40 and lives
    // outside the type field, and clearing it would change the control's
    // scrolling behaviour.
    //
    // `dropListOnly` and `simple` used to be write-only — the control kept
    // whatever type OnCreate gave it.
    {
        DWORD wantType = CBS_DROPDOWN;
        if (simple)           wantType = CBS_SIMPLE;
        else if (dropListOnly) wantType = CBS_DROPDOWNLIST;
        const DWORD curStyle = detail::WindowStyle(hwnd);
        if ((curStyle & 0x03) != wantType) {
            detail::ApplyStyleBits(hwnd, 0x03, wantType);
        }
    }
    // The item list is part of the model too (DESIGN.md §3.6): assigning
    // `items` directly used to leave the native drop list where OnCreate
    // put it (measured: 3 assigned, CB_GETCOUNT still 0).
    //
    // A push happens when the MODEL changed — not when the native control
    // differs from the model. The two are allowed to differ:
    //
    //   * `Dir()` fills the native list from the disk and deliberately
    //     leaves `items` alone;
    //   * the SDK's own mutators (AddItem / InsertItem / RemoveItem /
    //     Clear) update the model and the native control together.
    //
    // So the trigger is "did `items` change since the last push". A
    // comparison against the native control would instead rebuild the
    // list on every pass and wipe a Dir() listing on the next layout —
    // the state the caller asked for.
    //
    // The native control is diffed in place rather than rebuilt: a full
    // CB_RESETCONTENT per push would drop the selection the code above
    // just pushed (and flicker the drop list). Common-prefix/suffix rows
    // are left alone; only the changed middle is deleted and re-inserted.
    if (items != itemsPushed_) {
        const LRESULT nativeCount = ::SendMessageW(hwnd, CB_GETCOUNT, 0, 0);
        bool same = (nativeCount >= 0 && (size_t)nativeCount == items.size());
        for (size_t i = 0; same && i < items.size(); ++i) {
            LRESULT n = ::SendMessageW(hwnd, CB_GETLBTEXTLEN, (WPARAM)i, 0);
            if (n < 0) { same = false; break; }
            std::wstring s((size_t)n + 1, L'\0');
            LRESULT got = ::SendMessageW(hwnd, CB_GETLBTEXT, (WPARAM)i, (LPARAM)&s[0]);
            if (got < 0) { same = false; break; }
            s.resize((size_t)got);
            if (s != items[i]) same = false;
        }
        if (!same) {
            size_t head = 0;
            while (head < items.size() && (LRESULT)head < nativeCount) {
                LRESULT n = ::SendMessageW(hwnd, CB_GETLBTEXTLEN, (WPARAM)head, 0);
                if (n < 0) break;
                std::wstring s((size_t)n + 1, L'\0');
                LRESULT got = ::SendMessageW(hwnd, CB_GETLBTEXT, (WPARAM)head, (LPARAM)&s[0]);
                if (got < 0) break;
                s.resize((size_t)got);
                if (s != items[head]) break;
                ++head;
            }
            size_t tail = 0;
            while (tail < items.size() - head &&
                   tail < (size_t)nativeCount - head) {
                const size_t mi = items.size() - 1 - tail;
                const LRESULT ni = nativeCount - 1 - (LRESULT)tail;
                LRESULT n = ::SendMessageW(hwnd, CB_GETLBTEXTLEN, (WPARAM)ni, 0);
                if (n < 0) break;
                std::wstring s((size_t)n + 1, L'\0');
                LRESULT got = ::SendMessageW(hwnd, CB_GETLBTEXT, (WPARAM)ni, (LPARAM)&s[0]);
                if (got < 0) break;
                s.resize((size_t)got);
                if (s != items[mi]) break;
                ++tail;
            }
            // CB_DELETESTRING does not touch the selection; restoring the
            // model's index after the splice keeps the cursor on the same
            // row instead of wherever the control happens to land.
            // CB_DELETESTRING does NOT send CBN_SELCHANGE, so this splice
            // is silent — a programmatic change is not a user action.
            for (LRESULT i = nativeCount - 1 - (LRESULT)tail; i >= (LRESULT)head; --i)
                ::SendMessageW(hwnd, CB_DELETESTRING, (WPARAM)i, 0);
            for (size_t i = head; i + tail < items.size(); ++i)
                ::SendMessageW(hwnd, CB_INSERTSTRING, (WPARAM)i, (LPARAM)items[i].c_str());
            // The splice above can move the cursor, so the model's index
            // is re-applied after it.
            ::SendMessageW(hwnd, CB_SETCURSEL, (WPARAM)want, 0);
        }
        // The model is now reflected in the native list — remember what it
        // looked like, so the next pass only acts on a REAL change.
        itemsPushed_ = items;
    }
}
inline LRESULT ComboBox_::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND && HIWORD(w) == CBN_SELCHANGE && (HWND)l == hwnd) {
        selectedIndex = (int)::SendMessageW(hwnd, CB_GETCURSEL, 0, 0);
        if (selectedIndex >= 0 && selectedIndex < (int)items.size()) {
            if (bindText) bindText->set(items[selectedIndex]);
        } else {
            // The user cleared the selection (clicked the blank
            // area of the dropped list). bindText must be cleared too, or
            // the model and the visible UI disagree.
            if (bindText) bindText->set(std::wstring());
        }
        { SelectEvent ev; ev.sender = this; ev.index = selectedIndex; onSelect.emit(ev); }
        return 0;
    }
    return 1;
}

// ───────────────────── ListBox ─────────────────────

inline Size ListBox_::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    const DensityMetrics& m = ActiveMetrics();
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : m.listWidth * 0.8;
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : m.listWidth * 0.7;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void ListBox_::OnArrange(Rect final) { bounds_ = final; }
inline void ListBox_::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY;
    // LBS_EXTENDEDSEL and LBS_MULTICOLUMN are mutually
    // exclusive per MSDN. Only add LBS_EXTENDEDSEL for multiSelect;
    // LBS_MULTICOLUMN is not added (would require a separate multiColumn
    // field to be meaningful).
    //
    // LBS_STANDARD is `LBS_HASSTRINGS | LBS_SORT`, and LBS_SORT makes the
    // native list box keep its items in ALPHABETICAL order — it re-sorts
    // every string that is added. That silently breaks the link between
    // the index the user clicks and the index in `items`:
    //
    //     items = { Alpha, Beta, Gamma, Delta }
    //
    // is displayed as { Alpha, Beta, Delta, Gamma }. Clicking the third
    // row (Gamma) reports index 3, and `items[3]` is Delta — so the
    // selection handler reads the WRONG entry, and the app reports
    // "selected: Delta" when the user picked Gamma.
    //
    // The item list is the caller's order, and every index in this widget
    // (`selectedIndex`, `SelectEvent::index`, `items[i]`) refers to that
    // order. LBS_HASSTRINGS alone keeps the insertion order and is what
    // the rest of the code assumes.
    style |= LBS_HASSTRINGS;
    if (multiSelect) style |= LBS_EXTENDEDSEL;
    hwnd = CreateWindowDip(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr, style, bounds_, parent, hi);
    detail::UseModernVisualStyle(hwnd);
    for (auto& s : items) ::SendMessageW(hwnd, LB_ADDSTRING, 0, (LPARAM)s.c_str());
    if (selectedIndex >= 0) ::SendMessageW(hwnd, LB_SETCURSEL, selectedIndex, 0);
    // The native list now matches the model — record that, so the first
    // OnSync does not treat it as a pending model change and rebuild it.
    itemsPushed_ = items;
}
inline void ListBox_::OnSync() {
    SyncPosAndEnable();
    if (!hwnd) return;
    // Mirror programmatic selectedIndex into the native listbox so
    // changing it in code (e.g. after AddItem) moves the highlight and
    // scrolled-into-view state together. Skip when already in sync to
    // avoid re-entrant spurious LBN_SELCHANGE.
    //
    // The index is validated against the item list first: the model can
    // hold a stale index for a moment (the field is public), and pushing
    // such an index into the control would highlight an arbitrary row.
    // An out-of-range index means "no selection".
    const int want = (selectedIndex >= 0 && selectedIndex < (int)items.size())
        ? selectedIndex : -1;
    LRESULT cur = ::SendMessageW(hwnd, LB_GETCURSEL, 0, 0);
    if ((int)cur != want) ::SendMessageW(hwnd, LB_SETCURSEL, (WPARAM)want, 0);
    // LBS_EXTENDEDSEL is a creation-time style bit with no message
    // behind it, so `multiSelect` has to be pushed by rewriting the
    // style. It used to be a write-only field.
    detail::ApplyStyleBits(hwnd, LBS_EXTENDEDSEL,
                            multiSelect ? LBS_EXTENDEDSEL : 0);
    // The item list is part of the model too (DESIGN.md §3.6): assigning
    // `items` directly used to leave the native list where OnCreate put
    // it (measured: 2 assigned, LB_GETCOUNT still 0).
    //
    // Same in-place diff as ComboBox_::OnSync: the common head/tail is
    // left alone and only the changed middle is deleted and re-inserted,
    // so a full LB_RESETCONTENT per push does not drop the selection the
    // code above just pushed. LB_DELETESTRING sends no notification, so
    // the splice is silent — a programmatic change is not a user action.
    //
    // The trigger is "did `items` change since the last push" — NOT "do
    // the native list and the model differ". `Dir()` fills the native list
    // from the disk and deliberately leaves `items` alone, so a
    // difference is a legitimate state that must survive the sync.
    if (items != itemsPushed_) {
        const LRESULT nativeCount = ::SendMessageW(hwnd, LB_GETCOUNT, 0, 0);
        bool same = (nativeCount >= 0 && (size_t)nativeCount == items.size());
        for (size_t i = 0; same && i < items.size(); ++i) {
            LRESULT n = ::SendMessageW(hwnd, LB_GETTEXTLEN, (WPARAM)i, 0);
            if (n < 0) { same = false; break; }
            std::wstring s((size_t)n + 1, L'\0');
            LRESULT got = ::SendMessageW(hwnd, LB_GETTEXT, (WPARAM)i, (LPARAM)&s[0]);
            if (got < 0) { same = false; break; }
            s.resize((size_t)got);
            if (s != items[i]) same = false;
        }
        if (!same) {
            size_t head = 0;
            while (head < items.size() && (LRESULT)head < nativeCount) {
                LRESULT n = ::SendMessageW(hwnd, LB_GETTEXTLEN, (WPARAM)head, 0);
                if (n < 0) break;
                std::wstring s((size_t)n + 1, L'\0');
                LRESULT got = ::SendMessageW(hwnd, LB_GETTEXT, (WPARAM)head, (LPARAM)&s[0]);
                if (got < 0) break;
                s.resize((size_t)got);
                if (s != items[head]) break;
                ++head;
            }
            size_t tail = 0;
            while (tail < items.size() - head &&
                   tail < (size_t)nativeCount - head) {
                const size_t mi = items.size() - 1 - tail;
                const LRESULT ni = nativeCount - 1 - (LRESULT)tail;
                LRESULT n = ::SendMessageW(hwnd, LB_GETTEXTLEN, (WPARAM)ni, 0);
                if (n < 0) break;
                std::wstring s((size_t)n + 1, L'\0');
                LRESULT got = ::SendMessageW(hwnd, LB_GETTEXT, (WPARAM)ni, (LPARAM)&s[0]);
                if (got < 0) break;
                s.resize((size_t)got);
                if (s != items[mi]) break;
                ++tail;
            }
            for (LRESULT i = nativeCount - 1 - (LRESULT)tail; i >= (LRESULT)head; --i)
                ::SendMessageW(hwnd, LB_DELETESTRING, (WPARAM)i, 0);
            for (size_t i = head; i + tail < items.size(); ++i)
                ::SendMessageW(hwnd, LB_INSERTSTRING, (WPARAM)i, (LPARAM)items[i].c_str());
            // The splice above can move the cursor, so the model's index
            // is re-applied after it.
            ::SendMessageW(hwnd, LB_SETCURSEL, (WPARAM)want, 0);
        }
        // The model is now reflected in the native list — remember what it
        // looked like, so the next pass only acts on a REAL change.
        itemsPushed_ = items;
    }
}
inline LRESULT ListBox_::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND && HIWORD(w) == LBN_SELCHANGE && (HWND)l == hwnd) {
        selectedIndex = (int)::SendMessageW(hwnd, LB_GETCURSEL, 0, 0);
        { SelectEvent ev; ev.sender = this; ev.index = selectedIndex; onSelect.emit(ev); }
        return 0;
    }
    return 1;
}

// ───────────────────── ListView ─────────────────────

inline Size ListView_::OnMeasure(Size available) {
    applyDefaultGrow(0, 0);
    const DensityMetrics& m = ActiveMetrics();
    if (fixedWidthDip() > 0) prefW_ = fixedWidthDip();
    else                prefW_ = std::max(m.listWidth, available.w);
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : m.listWidth * 0.9;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void ListView_::OnArrange(Rect final) { bounds_ = final; }
inline void ListView_::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS;
    // NOTE: there is deliberately NO `LVS_CHECKBOXES` here.
    //
    // The check boxes come from the EXTENDED style (LVS_EX_CHECKBOXES,
    // set below), which is the documented way to get them. The plain
    // style has no check-box bit in modern Windows, and the constant
    // MinGW exposes under that name is not one either.
    //
    // The SDK used to define the missing `LVS_CHECKBOXES` itself as 0x4
    // — which is LVS_SINGLESEL. The effects were invisible and severe:
    //
    //   * `checkboxes = true` did nothing (the bit was already set as
    //     LVS_SINGLESEL, so no check boxes appeared);
    //   * any code that REWROTE the style with 0x4 in its mask CLEARED
    //     the single-select bit, turning the list view multi-select —
    //     which changed how the control reports selection changes and
    //     broke the selection contract (a native selection change
    //     stopped raising the signal).
    if (editable)   style |= LVS_EDITLABELS;  // in-place row label edit
    hwnd = CreateWindowDip(WS_EX_CLIENTEDGE, WC_LISTVIEWW, nullptr, style, bounds_, parent, hi);
    detail::UseModernVisualStyle(hwnd);
    DWORD ex = LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER;
    if (checkboxes) ex |= LVS_EX_CHECKBOXES;
    // LVS_EX_INFOTIP is what makes the control send LVN_GETINFOTIP. Without
    // it the `infoTip` provider could never be consulted, because the
    // notification is only sent when the extended style is set.
    ex |= LVS_EX_INFOTIP;
    ListView_SetExtendedListViewStyle(hwnd, ex);
    for (int i = 0; i < (int)columns.size(); ++i) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;
        switch (columns[i].align) {
            case Align::Center: c.fmt = LVCFMT_CENTER; break;
            case Align::Right:  c.fmt = LVCFMT_RIGHT;  break;
            case Align::Left:
            case Align::Stretch: c.fmt = LVCFMT_LEFT;   break;
        }
        // LVCOLUMNW::cx is in PHYSICAL pixels, but `width` is
        // expressed in DIPs like every other layout value in the SDK.
        // Inserting the raw DIP value would make every column too narrow on
        // a high-DPI display.
        c.cx = detail::DipToPx(columns[i].width);
        if (c.cx < 1) c.cx = 1;
        c.pszText = const_cast<wchar_t*>(columns[i].text.c_str());
        ListView_InsertColumn(hwnd, i, &c);
    }
    for (int i = 0; i < (int)items.size(); ++i) {
        pushRowToHwnd(i, items[i]);
    }
    // The native rows now match the model — record that, so the first
    // OnSync does not treat it as a pending model change and rebuild them.
    itemsPushed_ = items;
    // The native columns match the model too — same reason.
    columnsPushed_ = columns;
    // Resolve the column widths once the rows exist: an auto column can
    // only be measured against its cells, and the flex distribution needs
    // the final client width.
    ApplyColumnLayout(AvailableWidth());
}
inline void ListView_::pushRowToHwnd(int i, const ListViewRow& r) {
    if (!hwnd) return;
    LVITEMW it{};
    it.mask = LVIF_TEXT;
    it.iItem = i;
    it.iSubItem = 0;
    it.pszText = const_cast<wchar_t*>(r.cells.empty() ? L"" : r.cells[0].c_str());
    ListView_InsertItem(hwnd, &it);
    for (int c = 1; c < (int)r.cells.size(); ++c) {
        ListView_SetItemText(hwnd, i, c, const_cast<wchar_t*>(r.cells[c].c_str()));
    }
}

// ── ListView column sizing ──────────────────────────────────────────────
//
// The native list view has no concept of a weighted column, so the flex
// model is resolved here — in DIPs — and then written out one column at a
// time with LVM_SETCOLUMNWIDTH.
//
// The resolution order matters:
//
//   1. AUTO columns are measured against their widest cell (and their
//      header). They are served first, because their size does not
//      depend on how much room is left.
//   2. FIXED columns take their declared width.
//   3. FLEXIBLE columns (weight > 0) share whatever is left over, in
//      proportion to their weights. A flexible column never gets less
//      than its declared width or its minWidth.
//
// If the space left over is negative (the fixed columns alone overflow
// the control) the flexible columns collapse to their minimum and the
// list view scrolls horizontally — the same behaviour Win32 itself has.
//
// All measurements are in DIPs; the conversion to pixels happens once, at
// the LVM_SETCOLUMNWIDTH call.

inline int ListView_::GetColumnWidth(int col) const {
    if (!hwnd) return 0;
    // LVM_GETCOLUMNWIDTH reports physical pixels; the API speaks DIPs
    // (the same unit SetColumnWidth takes), so convert back.
    int px = (int)ListView_GetColumnWidth(hwnd, col);
    return (int)std::lround(detail::PxToDip((double)px));
}

inline double ListView_::AvailableWidth() const {
    if (!hwnd) return 0;
    RECT rc{};
    if (!::GetClientRect(hwnd, &rc)) return 0;
    // GetClientRect is in physical pixels; the layout works in DIPs.
    double w = detail::PxToDip((double)(rc.right - rc.left));
    // Reserve the vertical scrollbar: if the rows overflow, the control
    // shows a scrollbar, and without reserving it the columns would be
    // laid out under the scrollbar and the last one would be clipped.
    w -= detail::PxToDip((double)detail::VerticalScrollbarWidthPx(hwnd));
    return std::max(1.0, w);
}

inline void ListView_::SetColumnWidth(int col, int width) {
    if (!hwnd) return;
    // LVM_SETCOLUMNWIDTH takes pixels; the layout works in DIPs.
    int px = detail::DipToPx(width);
    if (px < 0) px = 0;
    ListView_SetColumnWidth(hwnd, col, px);
}

inline double ListView_::MeasureColumn(const ListViewColumn& c, int colIndex) const {
    // A column with autoSize wants to be as wide as its widest cell.
    // The header alone is not enough — a cell can be wider than its
    // caption, and clipping it is exactly what the caller asked to avoid.
    if (c.autoSize) {
        double widest = detail::MeasureTextDip(c.text) + 12.0;
        for (size_t r = 0; r < items.size(); ++r) {
            if (colIndex < 0 || colIndex >= (int)items[r].cells.size()) continue;
            const double w = detail::MeasureTextDip(items[r].cells[colIndex]) + 12.0;
            if (w > widest) widest = w;
        }
        if (c.minWidth > 0 && widest < c.minWidth) widest = c.minWidth;
        return widest;
    }
    double w = c.width;
    if (c.minWidth > 0 && w < c.minWidth) w = c.minWidth;
    return w;
}

inline void ListView_::ApplyColumnLayout(double availableWidth) {
    if (!hwnd || columns.empty()) return;
    if (availableWidth <= 0) availableWidth = 1;

    // Pass 1 — every column's base width.
    const int n = (int)columns.size();
    std::vector<double> widths(n, 0.0);
    double fixedTotal = 0.0;
    double totalWeight = 0.0;
    for (int i = 0; i < n; ++i) {
        widths[i] = MeasureColumn(columns[i], i);
        if (columns[i].weight > 0) {
            // A flexible column's base width is its minimum, not a
            // pre-allocation: the extra space is added in pass 2.
            totalWeight += columns[i].weight;
        } else {
            fixedTotal += widths[i];
        }
    }

    // Pass 2 — share the leftover space between the flexible columns.
    //
    // A negative leftover (the fixed columns alone overflow the control)
    // is clamped to zero, so the flexible columns keep their base width
    // and the list view scrolls horizontally — the same behaviour Win32
    // itself has.
    if (totalWeight > 0) {
        const double leftover = std::max(0.0, availableWidth - fixedTotal);
        for (int i = 0; i < n; ++i) {
            if (columns[i].weight <= 0) continue;
            widths[i] += leftover * (columns[i].weight / totalWeight);
        }
    }

    // Pass 3 — convert to pixels and write the result out.
    //
    // Each column is rounded on its own, which leaves a sub-pixel
    // residue. The residue is given to the last flexible column so the
    // columns add up to the width they were given — but never below that
    // column's own base width, which would break the guarantee that a
    // flexible column keeps the size it declared.
    //
    // When NO column is flexible the residue is NOT handed to
    // the last column. Doing so silently inflated the last FIXED column
    // by the entire leftover width: with a 900-DIP-wide list view, a
    // column declared as 80 DIPs measured 764 DIPs on screen — the
    // control was laid out so that one column swallowed everything and
    // the others were squeezed out of view.
    //
    // The documented behaviour is that with no flexible column the
    // leftover space stays empty on the right, exactly as it always was.
    std::vector<int> px(n, 1);
    int totalPx = 0;
    for (int i = 0; i < n; ++i) {
        px[i] = detail::DipToPx(widths[i]);
        if (px[i] < 1) px[i] = 1;
        totalPx += px[i];
    }
    const int targetPx = detail::DipToPx(availableWidth);
    const int diff = targetPx - totalPx;
    if (diff != 0) {
        // Only a FLEXIBLE column may absorb the residue.
        int idx = -1;
        for (int i = n - 1; i >= 0; --i) {
            if (columns[i].weight > 0) { idx = i; break; }
        }
        if (idx >= 0) {
            const int basePx = detail::DipToPx(MeasureColumn(columns[idx], idx));
            px[idx] = std::max(std::max(1, basePx), px[idx] + diff);
        }
    }
    for (int i = 0; i < n; ++i) {
        ListView_SetColumnWidth(hwnd, i, px[i]);
    }
}

inline void ListView_::OnSync() {
    SyncPosAndEnable();
    if (!hwnd) return;
    // Push the model's selection into the native control.
    //
    // An out-of-range index is treated as "no selection" — the same
    // clamp ComboBox_::OnSync applies. The model can hold a stale index
    // for a moment (a caller can assign the public field directly), and
    // pushing such an index into the control would select an arbitrary
    // row.
    const bool valid = (selectedIndex >= 0 && selectedIndex < (int)items.size());
    const LRESULT cur = ListView_GetNextItem(hwnd, -1, LVNI_SELECTED);
    if (valid) {
        if (cur != selectedIndex)
            ListView_SetItemState(hwnd, selectedIndex, LVIS_SELECTED, LVIS_SELECTED);
    } else if (cur != -1) {
        // The model says "nothing is selected" but the control still has a
        // row highlighted — clear it, so the two agree.
        ListView_SetItemState(hwnd, -1, 0, LVIS_SELECTED);
    }
    // LVS_EDITLABELS is a creation-time style bit with no message behind
    // it, so `editable` has to be pushed by rewriting the style. It used
    // to be a write-only field: enabling it after construction left the
    // control ignoring TVM_EDITLABEL, so the in-place rename never
    // happened.
    //
    // The check boxes are NOT here: they come from the EXTENDED style
    // (LVS_EX_CHECKBOXES), which is set at creation and lives in a
    // different word of the window's style.
    detail::ApplyStyleBits(hwnd, LVS_EDITLABELS,
                            editable ? LVS_EDITLABELS : 0);
    // The check boxes live in the EXTENDED style, and there IS a message
    // for them (LVM_SETEXTENDEDLISTVIEWSTYLE) — so unlike the plain
    // style bits they can be pushed without rewriting the style.
    //
    // `checkboxes` used to be a write-only field: assigning it after
    // construction left the control without check boxes.
    {
        const DWORD curEx = (DWORD)::SendMessageW(hwnd, LVM_GETEXTENDEDLISTVIEWSTYLE, 0, 0);
        const bool hasBoxes = (curEx & LVS_EX_CHECKBOXES) != 0;
        if (hasBoxes != checkboxes) {
            ::SendMessageW(hwnd, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                (LPARAM)(curEx ^ LVS_EX_CHECKBOXES));
        }
    }
    // Mirror the model's `columns` into the native list view.
    //
    // `columns` is a PUBLIC vector, so it can be replaced wholesale, and
    // the sync pass has to notice. It used to be a write-only field: the
    // model said three columns, the native header still showed the one
    // from OnCreate, and the two disagreed about what the list view had.
    //
    // The push is a rebuild rather than a diff. The native list view has
    // no way to MOVE or REORDER a column — LVM_INSERTCOLUMN only appends
    // — so any reorder would need a rebuild anyway. What the rebuild has
    // to preserve is the COLUMN COUNT relationship with the rows: the
    // rows are pushed separately, below, and a column count that
    // disagreed with the rows would leave the extra cells unreachable.
    //
    // The trigger is "did `columns` change since the last push" — the
    // same rule the rows use. Without the snapshot, every layout would
    // rebuild the columns and wipe the header's own state (the sort
    // indicator the user clicked, for one).
    if (columns != columnsPushed_) {
        // Delete the native columns from the right, so the remaining
        // indices stay valid while the list shrinks.
        const HWND hdr = (HWND)::SendMessageW(hwnd, LVM_GETHEADER, 0, 0);
        if (hdr) {
            const int have = (int)::SendMessageW(hdr, HDM_GETITEMCOUNT, 0, 0);
            for (int i = have - 1; i >= 0; --i)
                ListView_DeleteColumn(hwnd, i);
        }
        for (int i = 0; i < (int)columns.size(); ++i) {
            LVCOLUMNW lc{};
            lc.mask = LVCF_TEXT | LVCF_FMT;
            switch (columns[i].align) {
                case Align::Center: lc.fmt = LVCFMT_CENTER; break;
                case Align::Right:  lc.fmt = LVCFMT_RIGHT;  break;
                case Align::Left:
                case Align::Stretch: lc.fmt = LVCFMT_LEFT;   break;
            }
            // LVCOLUMNW::cx is in PHYSICAL pixels, but `width` is
            // expressed in DIPs like every other layout value in the SDK.
            // Inserting the raw DIP value would make every column too
            // narrow on a high-DPI display. The width itself is set by
            // ApplyColumnLayout below, which resolves the flex model —
            // so only a placeholder is needed here.
            lc.cx = detail::DipToPx(columns[i].width);
            if (lc.cx < 1) lc.cx = 1;
            lc.pszText = const_cast<wchar_t*>(columns[i].text.c_str());
            ListView_InsertColumn(hwnd, i, &lc);
        }
        columnsPushed_ = columns;
    }
    // Re-resolve the column widths on every sync. The control may have
    // been resized since the last pass (a window resize, a DPI change),
    // and a flexible column has to follow the new width.
    ApplyColumnLayout(AvailableWidth());
    // The row list is part of the model too (DESIGN.md §3.6): assigning
    // `items` directly used to leave the native rows where OnCreate put
    // them (measured: 2 assigned, LVM_GETITEMCOUNT still 0).
    //
    // Same in-place diff as ComboBox_::OnSync: the common head/tail of
    // rows is left alone and only the changed middle is deleted and
    // re-inserted — a full DeleteAllItems per push would drop the
    // selection the code above just pushed. Both delete and insert send
    // LVN_ITEMCHANGED, so the echo is suppressed for the duration of the
    // splice (the same reason RemoveRow suppresses it): the handler would
    // otherwise mirror "nothing is selected" back into the model before
    // the selection is restored below.
    //
    // The trigger is "did `items` change since the last push" — NOT "do
    // the native rows and the model differ". SortItems() reorders the
    // native rows ONLY, on purpose: that is its documented behaviour, and
    // a comparison would undo the sort on the next layout.
    if (items != itemsPushed_) {
        const LRESULT nativeCount = ::SendMessageW(hwnd, LVM_GETITEMCOUNT, 0, 0);
        bool same = (nativeCount >= 0 && (size_t)nativeCount == items.size());
        for (size_t i = 0; same && i < items.size(); ++i) {
            const ListViewRow& r = items[i];
            // A row that SHRANK has to be rebuilt, even when every cell
            // the model still has matches.
            //
            // The native control has no "how many cells does this row
            // have" query (there is no LVM_GETSUBITEMCOUNT), so the
            // head/tail diff below cannot see the extra cells: it only
            // compares the cells the model DOES have. A row that went from
            // three cells to two would compare equal and keep its third
            // cell — stale text from the old, wider row.
            //
            // The model-side evidence is the snapshot: if the row was
            // wider in the last push and is narrower now, the extra
            // columns have to go, and the only way to drop them is to
            // delete the row and insert it again.
            if (i < itemsPushed_.size() &&
                r.cells.size() < itemsPushed_[i].cells.size()) {
                same = false;
                break;
            }
            for (size_t c = 0; same && c < r.cells.size(); ++c) {
                const std::wstring native = readCellText((int)i, (int)c);
                if (native != r.cells[c]) same = false;
            }
        }
        if (!same) {
            size_t head = 0;
            while (head < items.size() && (LRESULT)head < nativeCount) {
                const ListViewRow& r = items[head];
                // The same shrink rule applies to the head scan: a row
                // that narrowed cannot be kept.
                if (head < itemsPushed_.size() &&
                    r.cells.size() < itemsPushed_[head].cells.size())
                    break;
                bool rowSame = true;
                for (size_t c = 0; rowSame && c < r.cells.size(); ++c) {
                    if (readCellText((int)head, (int)c) != r.cells[c])
                        rowSame = false;
                }
                if (!rowSame) break;
                ++head;
            }
            size_t tail = 0;
            while (tail < items.size() - head &&
                   tail < (size_t)nativeCount - head) {
                const size_t mi = items.size() - 1 - tail;
                const LRESULT ni = nativeCount - 1 - (LRESULT)tail;
                const ListViewRow& r = items[mi];
                // And to the tail scan.
                if (mi < itemsPushed_.size() &&
                    r.cells.size() < itemsPushed_[mi].cells.size())
                    break;
                bool rowSame = true;
                for (size_t c = 0; rowSame && c < r.cells.size(); ++c) {
                    if (readCellText((int)ni, (int)c) != r.cells[c])
                        rowSame = false;
                }
                if (!rowSame) break;
                ++tail;
            }
            const bool wasSuppressed = suppressSelectionNotify;
            suppressSelectionNotify = true;
            for (LRESULT i = nativeCount - 1 - (LRESULT)tail; i >= (LRESULT)head; --i)
                ListView_DeleteItem(hwnd, (WPARAM)i);
            for (size_t i = head; i + tail < items.size(); ++i)
                pushRowToHwnd((int)i, items[i]);
            suppressSelectionNotify = wasSuppressed;
            // The splice above can move the selection, so the model's
            // index is re-applied after it.
            if (valid) {
                ListView_SetItemState(hwnd, selectedIndex, LVIS_SELECTED, LVIS_SELECTED);
            } else {
                ListView_SetItemState(hwnd, -1, 0, LVIS_SELECTED);
            }
        }
        // The model is now reflected in the native rows — remember what it
        // looked like, so the next pass only acts on a REAL change.
        itemsPushed_ = items;
    }
}
  inline LRESULT ListView_::OnWin32Message([[maybe_unused]] HWND h, UINT m, [[maybe_unused]] WPARAM w, LPARAM l) {
      if (m == WM_NOTIFY) {
          NMHDR* nm = (NMHDR*)l;
          if (nm->hwndFrom != hwnd) return 1;
          if (nm->code == LVN_ITEMCHANGED) {
              // The SDK changed the selection itself (a programmatic
              // SetSelectedIndex, a row removal, a sort). That echo is not
              // a user action: it must not fire onItemSelect, and it must
              // not overwrite the model value the SDK has already
              // computed. The flag is set around every such change.
              if (suppressSelectionNotify) return 0;

              // A single user click makes the native control send a BURST
              // of LVN_ITEMCHANGED notifications, not one:
              //
              //     iItem=0 old=0x0001 new=0x0000   (the old row loses focus)
              //     iItem=0 old=0x0002 new=0x0000   (the old row is deselected)
              //     iItem=2 old=0x0000 new=0x0003   (the new row is selected)
              //
              // The middle notification arrives while the control
              // transiently has NOTHING selected, so reading
              // ListView_GetNextItem(LVNI_SELECTED) on every notification
              // reported "row -1 selected" before "row 2 selected" — the
              // application saw the selection change twice per click, the
              // first time with a meaningless index.
              //
              // Only the notification that says an item BECAME selected
              // carries the actual change, so that is the only one that is
              // reported. `uNewState` holds the item's state AFTER the
              // change, so LVIS_SELECTED in it means "this item is now
              // selected".
              NMLISTVIEW* nml = (NMLISTVIEW*)l;
              if (!(nml->uNewState & LVIS_SELECTED)) return 0;
              const int cur = ListView_GetNextItem(hwnd, -1, LVNI_SELECTED);
              // The selected item must be the one the notification is
              // about; anything else is a transient state.
              if (cur != nml->iItem) return 0;
              // The selection did not actually change.
              if (cur == selectedIndex) return 0;
              selectedIndex = cur;
              { SelectEvent ev; ev.sender = this; ev.index = cur; onItemSelect.emit(ev); }
              return 0;
          }
          if (nm->code == NM_CLICK) {
              // A click is not a selection change. When the click DID
              // change the selection, the LVN_ITEMCHANGED above already
              // reported it — and reported it once, with the right index.
              //
              // NM_CLICK is still handled because it is the only
              // notification for a click on the ALREADY-selected row: the
              // control sends no LVN_ITEMCHANGED in that case, because
              // nothing changed. If the SDK's model already agrees with
              // the clicked row there is nothing to report; if it does not
              // (the caller assigned the public `selectedIndex` field
              // directly, bypassing SetSelectedIndex), the click brings
              // the model back in step and the application is told.
              if (suppressSelectionNotify) return 0;
              NMITEMACTIVATE* ia = (NMITEMACTIVATE*)l;
              if (ia->iItem < 0) return 0;
              if (ia->iItem == selectedIndex) return 0;
              selectedIndex = ia->iItem;
              { SelectEvent ev; ev.sender = this; ev.index = ia->iItem; onItemSelect.emit(ev); }
              return 0;
          }
          // NM_DBLCLK — a double click on a row. `subIndex` carries the
          // clicked column (-1 for the row itself).
          if (nm->code == NM_DBLCLK) {
              NMITEMACTIVATE* ia = (NMITEMACTIVATE*)l;
              SelectEvent ev;
              ev.sender = this;
              ev.index    = (ia->iItem == -1) ? -1 : ia->iItem;
              ev.subIndex = (ia->iSubItem == -1) ? -1 : ia->iSubItem;
              onDoubleClick.emit(ev);
              return 0;
          }
          // LVN_ENDLABELEDIT — the user just finished renaming a row
          // in place (needs LVS_EDITLABELS, see the `editable` option).
          //
          // The notification carries the item the user edited. The NEW
          // text is NOT in the notification — it has already been written
          // into the control's edit box, so the text is read back from
          // the control and copied into the model. When the user cancels
          // the edit, iItem is -1 and nothing is emitted.
          if (nm->code == LVN_ENDLABELEDIT) {
              NMLISTVIEW* lv = (NMLISTVIEW*)l;
              if (lv->iItem >= 0 && lv->iItem < (int)items.size()) {
                  // Read the text the edit box now holds. The label of
                  // the row is column 0 for a report view.
                  //
                  // The buffer is sized from the MODEL and grown if the text
                  // turns out to be longer — a fixed 512-wchar buffer
                  // silently truncated a long label, so the model ended up
                  // holding a DIFFERENT string than the one the user typed.
                  //
                  // Use the character count LVM_GETITEMTEXTW RETURNS, not
                  // `it.cchTextMax`.
                  //
                  // cchTextMax is the buffer's CAPACITY. The control
                  // only writes the string itself, leaving the rest of the
                  // buffer untouched. Building the std::wstring from the
                  // capacity therefore appends uninitialised wchar_t
                  // values to the committed label — a read of indeterminate
                  // memory (UB) that also corrupts the model: any stray
                  // non-NUL byte inside that tail survives the find(L'\0')
                  // trim below and ends up in `cells[0]`.
                  std::wstring clean;
                  size_t cap = (size_t)std::max(1, SubItemTextLength(lv->iItem, 0)) + 1;
                  for (int attempt = 0; attempt < 8; ++attempt) {
                      std::wstring buf(cap, L'\0');
                      LVITEMW it{};
                      it.iSubItem = 0;
                      it.cchTextMax = (int)cap;
                      it.pszText = &buf[0];
                      const LRESULT copied = ::SendMessageW(hwnd, LVM_GETITEMTEXTW, lv->iItem, (LPARAM)&it);
                      if (copied < 0) break;
                      if ((size_t)copied < cap - 1) {
                          clean.assign(buf, (size_t)copied);
                          break;
                      }
                      cap = cap * 2 + 16;
                  }
                  if (!clean.empty()) {
                      // Trim the trailing NULs the control reports.
                      size_t n = clean.find(L'\0');
                      if (n != std::wstring::npos) clean.resize(n);
                      if (!items[lv->iItem].cells.empty())
                          items[lv->iItem].cells[0] = clean;
                  }
              }
              SelectEvent ev;
              ev.sender = this;
              ev.index  = lv->iItem;
              onLabelEdit.emit(ev);
              return 0;
          }
          // LVN_GETINFOTIP — the control asks for the tooltip of a row.
          // The notification arrives BEFORE the tooltip is shown, so the
          // application's provider gets to decide what it says.
          if (nm->code == LVN_GETINFOTIP) {
              NMLVGETINFOTIPW* tip = (NMLVGETINFOTIPW*)l;
              if (infoTip && tip->pszText && tip->cchTextMax > 0) {
                  const std::wstring text = infoTip(tip->iItem, tip->iSubItem);
                  if (!text.empty()) {
                      wcsncpy_s(tip->pszText, (size_t)tip->cchTextMax,
                                text.c_str(), _TRUNCATE);
                      return TRUE;
                  }
              }
              return 0;
          }
      }
      return 1;
  }

// ───────────────────── TreeView ─────────────────────

inline Size TreeView_::OnMeasure(Size available) {
    applyDefaultGrow(0, 0);
    const DensityMetrics& m = ActiveMetrics();
    if (fixedWidthDip() > 0) prefW_ = fixedWidthDip();
    else                 prefW_ = std::max(m.listWidth, available.w);
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : m.listWidth * 1.1;
    if (prefW_ > available.w) prefW_ = available.w;
    if (prefH_ > available.h) prefH_ = available.h;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void TreeView_::OnArrange(Rect final) { bounds_ = final; }

namespace detail {
inline HTREEITEM AddTreeNodeAndReturn(HWND hTv, HTREEITEM parent, const TreeNode& n) {
    TVINSERTSTRUCTW is{};
    // hParent takes the parent HTREEITEM (TVI_ROOT for top-level);
    // hInsertAfter takes a relative position such as TVI_FIRST or
    // TVI_LAST.
    is.hParent = parent;
    is.hInsertAfter = TVI_LAST;
    is.item.mask = TVIF_TEXT | TVIF_STATE;
    is.item.pszText = (LPWSTR)n.text.c_str();
    if (n.state >= 0) {
        is.item.state = n.state;
        is.item.stateMask = TVIS_STATEIMAGEMASK;
    } else if (n.checked) {
        is.item.state = INDEXTOSTATEIMAGEMASK(2);
        is.item.stateMask = TVIS_STATEIMAGEMASK;
    }
    // The bold / disabled flags come from the MODEL, so they survive a
    // rebuild. TVIS_BOLD and TVIS_CUT can be set through TVM_INSERTITEM
    // (they are plain state bits, not part of the state-image mask), so
    // they are added to the mask here.
    if (n.bold) {
        is.item.state |= TVIS_BOLD;
        is.item.stateMask |= TVIS_BOLD;
    }
    if (!n.enabled) {
        is.item.state |= TVIS_CUT;
        is.item.stateMask |= TVIS_CUT;
    }
    HTREEITEM h = TreeView_InsertItem(hTv, &is);
    for (auto& c : n.children) AddTreeNodeAndReturn(hTv, h, c);
    // Expand the node when it asked for it (`TreeNode::expanded`).
    //
    // TVIS_EXPANDED cannot be set through TVM_INSERTITEM — the state mask
    // above is TVIS_STATEIMAGEMASK, which only carries the state-image
    // index — so the only way to expand a node is a separate TVM_EXPAND
    // once the handle exists. Which is what this does.
    if (h && n.expanded) {
        TreeView_Expand(hTv, h, TVE_EXPAND);
    }
    return h;
}

// The label of a tree item, read with a buffer that is GROWN until the
// text fits.
//
// TreeView has no "how long is this item's text" message, so the only
// signal available is the read itself: TVM_GETITEM copies at most
// cchTextMax-1 characters and NUL-terminates, which means a result that
// fills the buffer to the last slot may have been cut. Treat "filled it"
// as "truncated", double the buffer, read again — the same rule
// LVM_GETITEMTEXTW needs (DESIGN.md §15).
//
// `hint` is the caller's guess at the length (the model already knows it),
// so the usual case is one read.
inline bool ReadTreeItemText(HWND hTv, HTREEITEM item, size_t hint,
                             std::wstring& out) {
    out.clear();
    if (!hTv || !item) return false;
    size_t cap = std::max<size_t>(2, hint + 1);
    for (int attempt = 0; attempt < 8; ++attempt) {
        std::wstring buf(cap, L'\0');
        TVITEMW it{};
        it.hItem      = item;
        it.mask       = TVIF_TEXT;
        it.pszText    = &buf[0];
        it.cchTextMax = (int)cap;
        if (!TreeView_GetItem(hTv, &it)) return false;
        // Size the result by the TERMINATOR, never by the capacity: the
        // control writes the string and leaves the rest of the buffer as
        // the caller initialised it.
        const size_t len = buf.find(L'\0');
        if (len == std::wstring::npos) return false;   // unterminated: unusable
        if (len + 1 < cap) {                            // fits, with room to spare
            buf.resize(len);
            out = std::move(buf);
            return true;
        }
        cap = cap * 2 + 16;
    }
    return false;
}

// TreeView model/view sync. Rebuild nodeHandles + handleIndex by
// walking the hwnd tree in DFS and the model in DFS in parallel.
// AddTreeNodeAndReturn inserts in DFS order — root, then root[0]'s
// subtree, then root[1]'s subtree, etc. — so the two walks produce
// matching sequences.
inline void RebuildTreeViewIndex(TreeView& tv) {
    tv.nodeHandles.clear();
    tv.handleIndex.clear();
    if (!tv.hwnd) return;
    // 1) collect handle list in DFS
    std::vector<HTREEITEM> hdfs;
    std::function<void(HTREEITEM)> visit = [&](HTREEITEM p) {
        for (HTREEITEM c = TreeView_GetChild(tv.hwnd, p); c;
             c = TreeView_GetNextItem(tv.hwnd, c, TVGN_NEXT)) {
            hdfs.push_back(c);
            visit(c);
        }
    };
    for (HTREEITEM r = TreeView_GetNextItem(tv.hwnd, TVI_ROOT, TVGN_ROOT);
         r; r = TreeView_GetNextItem(tv.hwnd, r, TVGN_NEXT)) {
        hdfs.push_back(r);
        visit(r);
    }
    // 2) collect model DFS count
    size_t modelCount = 0;
    std::function<void(const std::vector<TreeNode>&)> countM =
        [&](const std::vector<TreeNode>& ms) {
        for (auto& n : ms) { ++modelCount; countM(n.children); }
    };
    countM(tv.roots);
    // 3) pair them up
    size_t n = std::min(modelCount, hdfs.size());
    tv.nodeHandles.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        tv.nodeHandles.push_back(hdfs[i]);
        tv.handleIndex[hdfs[i]] = i;
    }
}
}
inline void TreeView_::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE | TVS_HASBUTTONS | TVS_HASLINES |
                  TVS_LINESATROOT | TVS_SHOWSELALWAYS;
    if (checkboxes) style |= TVS_CHECKBOXES;
    // TVS_EDITLABELS is what makes the in-place rename work at all.
    // Without it the control ignores TVM_EDITLABEL and never sends
    // TVN_ENDLABELEDIT, so `onLabelEditEnd` could never fire.
    if (editable) style |= TVS_EDITLABELS;
    hwnd = CreateWindowDip(WS_EX_CLIENTEDGE, WC_TREEVIEWW, nullptr, style, bounds_, parent, hi);
    detail::UseModernVisualStyle(hwnd);
    // Use AddTreeNodeAndReturn (returns the inserted HTREEITEM) so we
    // can rebuild the model↔handle lookup tables used by RemoveNode.
    nodeHandles.clear();
    handleIndex.clear();
    for (auto& r : roots) detail::AddTreeNodeAndReturn(hwnd, TVI_ROOT, r);
    detail::RebuildTreeViewIndex(*this);
    // The native tree now matches the model — record that, so the first
    // OnSync does not treat it as a pending model change and rebuild it.
    rootsPushed_ = roots;
}
inline void TreeView_::OnSync() {
    if (!hwnd) return;
    SyncPosAndEnable();
    // TVS_CHECKBOXES and TVS_EDITLABELS are creation-time style bits
    // with no message behind them, so `checkboxes` and `editable` have
    // to be pushed by rewriting the style. They used to be write-only
    // fields — enabling `editable` after construction left the control
    // ignoring TVM_EDITLABEL, so the in-place rename never happened.
    {
        DWORD want = 0;
        if (checkboxes) want |= TVS_CHECKBOXES;
        if (editable)   want |= TVS_EDITLABELS;
        detail::ApplyStyleBits(hwnd, TVS_CHECKBOXES | TVS_EDITLABELS, want);
    }
    // Mirror the model's `roots` into the native tree.
    //
    // `roots` is a PUBLIC vector, so it can be replaced wholesale — and
    // replacing it is the only way to swap a whole set of nodes. It used
    // to be a write-only field: the model said three nodes, the screen
    // still showed the one from OnCreate, and the two disagreed about
    // what the tree contained.
    //
    // The push is a full rebuild rather than a diff. A tree's nodes are
    // nested, and the native tree view has no way to MOVE an item to a
    // new parent or to reorder it — TreeView_InsertItem only appends.
    // A diff would therefore have to rebuild every branch that moved
    // anyway, and the only thing a careful diff buys is the selection
    // and the expansion state — which are preserved here explicitly.
    //
    // The trigger is "did `roots` change since the last push" — the same
    // rule the other list-like controls use. It matters because the
    // SDK's OWN mutators (AddNode / RemoveNode / SetNodeText) already
    // update the native tree and the model together; without the
    // snapshot, the next layout would rebuild the tree from the model
    // and throw away the expansion state the user had set.
    if (roots != rootsPushed_) {
        // Remember what the user had selected and expanded — a rebuild
        // destroys both.
        const HTREEITEM selBefore = TreeView_GetSelection(hwnd);
        // Collect the EXPANDED items in DFS order. Only the expanded ones
        // matter: expanding a collapsed node on the rebuild would change
        // what the tree looks like, and the model does not track the
        // user's expansion state.
        //
        // The DFS index of each expanded item is recorded directly (the
        // index is the model's own address for that node), so the state
        // can be restored onto the rebuilt tree without matching handles
        // that no longer exist.
        std::vector<int> expandedIndices;
        {
            int dfsIndex = 0;
            // The DFS index of a handle, found through the lookup table
            // the rebuild is about to replace.
            auto indexOf = [&](HTREEITEM h) -> int {
                for (size_t i = 0; i < nodeHandles.size(); ++i) {
                    if (nodeHandles[i] == h) return (int)i;
                }
                return -1;
            };
            std::function<void(HTREEITEM)> visit = [&](HTREEITEM p) {
                for (HTREEITEM c = TreeView_GetChild(hwnd, p); c;
                     c = TreeView_GetNextItem(hwnd, c, TVGN_NEXT)) {
                    ++dfsIndex;
                    const bool isExpanded =
                        (::SendMessageW(hwnd, TVM_GETITEMSTATE, (WPARAM)c,
                                        TVIS_EXPANDED) & TVIS_EXPANDED) != 0;
                    if (isExpanded) {
                        const int idx = indexOf(c);
                        if (idx >= 0) expandedIndices.push_back(idx);
                    }
                    visit(c);
                }
            };
            for (HTREEITEM r = TreeView_GetNextItem(hwnd, TVI_ROOT, TVGN_ROOT);
                 r; r = TreeView_GetNextItem(hwnd, r, TVGN_NEXT)) {
                ++dfsIndex;
                const bool isExpanded =
                    (::SendMessageW(hwnd, TVM_GETITEMSTATE, (WPARAM)r,
                                    TVIS_EXPANDED) & TVIS_EXPANDED) != 0;
                if (isExpanded) {
                    const int idx = indexOf(r);
                    if (idx >= 0) expandedIndices.push_back(idx);
                }
                visit(r);
            }
        }
        // The DFS index of the selected item, or -1.
        int selIndex = -1;
        if (selBefore) {
            for (size_t i = 0; i < nodeHandles.size(); ++i) {
                if (nodeHandles[i] == selBefore) { selIndex = (int)i; break; }
            }
        }
        // Rebuild the native tree from the model.
        nodeHandles.clear();
        handleIndex.clear();
        TreeView_DeleteAllItems(hwnd);
        for (auto& r : roots) detail::AddTreeNodeAndReturn(hwnd, TVI_ROOT, r);
        detail::RebuildTreeViewIndex(*this);
        // Restore the expansion state. A node the MODEL says is expanded
        // was already expanded by AddTreeNodeAndReturn; expanding it
        // again is harmless.
        for (int idx : expandedIndices) {
            if (idx < 0 || (size_t)idx >= nodeHandles.size()) continue;
            TreeView_Expand(hwnd, nodeHandles[(size_t)idx], TVE_EXPAND);
        }
        // Restore the selection. The native change must NOT be reported
        // as a user action — the same rule every other programmatic
        // selection change follows (DESIGN.md §3.6).
        if (selIndex >= 0 && (size_t)selIndex < nodeHandles.size()) {
            const bool wasSuppressed = suppressSelectNotify;
            suppressSelectNotify = true;
            TreeView_SelectItem(hwnd, nodeHandles[(size_t)selIndex]);
            suppressSelectNotify = wasSuppressed;
        }
        rootsPushed_ = roots;
    }
}
inline HTREEITEM TreeView_::AddNode(const TreeNode& n, HTREEITEM parent, int* parentRootIdx) {
    // The index is rebuilt here so RemoveNode (model-side) can find the
    // right TreeNode.
    if (parent == TVI_ROOT) {
        roots.push_back(n);
        if (parentRootIdx) *parentRootIdx = (int)roots.size() - 1;
    } else {
        // Non-root insertion: find the parent's slot in `roots` and
        // add the new node to that parent's children list so the model
        // matches the hwnd tree. We resolve `parent` via handleIndex
        // back to a nodeHandles index, then walk roots DFS to find the
        // matching TreeNode, and append to its children.
        auto it = handleIndex.find(parent);
        if (it == handleIndex.end()) {
            // Parent unknown — can't keep model in sync. Caller should
            // either pass parent=TVI_ROOT or build the chain via
            // construction-time `roots`.
            return nullptr;
        }
        size_t targetIdx = it->second;
        // Walk roots in DFS to find the targetIdx-th TreeNode.
        size_t cur = 0;
        std::function<TreeNode*(std::vector<TreeNode>&)> find =
            [&](std::vector<TreeNode>& v) -> TreeNode* {
            for (auto& nn : v) {
                if (cur == targetIdx) return &nn;
                ++cur;
                TreeNode* r = find(nn.children);
                if (r) return r;
            }
            return nullptr;
        };
        TreeNode* parentNode = find(roots);
        if (parentNode) parentNode->children.push_back(n);
    }
    if (!hwnd) return nullptr;
    HTREEITEM h = detail::AddTreeNodeAndReturn(hwnd, parent, n);
    detail::RebuildTreeViewIndex(*this);  // re-zip after insertion
    // The model and the native tree were updated together, so the
    // snapshot has to follow — otherwise the next sync would see a
    // "change" and rebuild the whole tree, throwing away the expansion
    // state the user had set.
    rootsPushed_ = roots;
    return h;
}
inline void TreeView_::RemoveNode(HTREEITEM h) {
    if (!hwnd || !h) return;
    // Locate the corresponding TreeNode via handleIndex,
    // remove it from the model, then delete the hwnd item. After
    // deletion the index needs a rebuild so callers don't hold stale
    // HTREEITEMs into a tree that's been shrunk.
    auto it = handleIndex.find(h);
    if (it != handleIndex.end()) {
        const size_t targetIdx = it->second;
        // Find the VECTOR that holds the node at DFS index `targetIdx`,
        // and the node's position in it, so the node can be erased from
        // exactly that vector.
        //
        // The old code erased with a recursive walk that compared a
        // running counter against the target index:
        //
        //     for (size_t i = 0; i < v.size(); ++i) {
        //         if (cur == targetIdx) { v.erase(v.begin() + i); return; }
        //         ++cur;
        //         removeAt(v[i].children);
        //     }
        //
        // Two things were wrong with it. The `return` only unwound ONE
        // level, so the enclosing loop carried on with `cur` still equal
        // to the target — and erased the node's SIBLING as well. And the
        // counter was never advanced past a subtree, so the index space
        // it walked was not the DFS space the rest of the SDK uses.
        //
        // Concretely: removing a node from inside a subtree also removed
        // the subtree's next sibling, and the model and the view drifted
        // apart for good.
        //
        // This walk counts exactly like `detail::TreeNodeAt` — node
        // first, then its children — so the index means the same thing
        // here as it does in the events.
        std::vector<TreeNode>* holder = nullptr;
        size_t pos = 0;
        {
            size_t cur = 0;
            std::function<bool(std::vector<TreeNode>&)> findIn =
                [&](std::vector<TreeNode>& v) -> bool {
                for (size_t i = 0; i < v.size(); ++i) {
                    if (cur == targetIdx) {
                        holder = &v;
                        pos = i;
                        return true;
                    }
                    ++cur;                       // this node
                    if (findIn(v[i].children)) return true;
                }
                return false;
            };
            findIn(roots);
        }
        if (holder) holder->erase(holder->begin() + pos);
    }
    // Deleting the selected node makes the control move the caret, which
    // fires TVN_SELCHANGED. That is a consequence of the SDK's own edit,
    // not a user choice — suppress the echo, exactly as for Select().
    // Save/restore, not clear: RemoveNode can be called from inside an
    // onSelect handler.
    {
        const bool wasSuppressed = suppressSelectNotify;
        suppressSelectNotify = true;
        TreeView_DeleteItem(hwnd, h);
        suppressSelectNotify = wasSuppressed;
    }
    // Drop our handle from the index BEFORE rebuilding, so the
    // rebuild doesn't list this dead HTREEITEM.
    handleIndex.erase(h);
    auto hit = std::find(nodeHandles.begin(), nodeHandles.end(), h);
    if (hit != nodeHandles.end()) nodeHandles.erase(hit);
    detail::RebuildTreeViewIndex(*this);
    // The model and the native tree were updated together, so the
    // snapshot has to follow — otherwise the next sync would see a
    // "change" and rebuild the whole tree for nothing.
    rootsPushed_ = roots;
}

// The model's DFS index space: index 0 is the first root, and each
// node's children follow it, depth-first.
//
// This is the same order `RebuildTreeViewIndex` uses to zip the model
// to the HWND items, and the same order the `onSelect` /
// `onLabelEditEnd` events report — so an index means the same thing
// everywhere.
namespace detail {
    // Finds the model node at DFS index `index`, or nullptr.
    inline TreeNode* TreeNodeAt(std::vector<TreeNode>& roots, int index) {
        if (index < 0) return nullptr;
        int cur = 0;
        std::function<TreeNode*(std::vector<TreeNode>&)> find =
            [&](std::vector<TreeNode>& v) -> TreeNode* {
            for (auto& n : v) {
                if (cur == index) return &n;
                ++cur;
                if (TreeNode* r = find(n.children)) return r;
            }
            return nullptr;
        };
        return find(roots);
    }
    inline const TreeNode* TreeNodeAt(const std::vector<TreeNode>& roots, int index) {
        // The const overload walks a copy-free copy of the index space
        // by using the same traversal on a const_cast of the root list.
        return TreeNodeAt(const_cast<std::vector<TreeNode>&>(roots), index);
    }
}

inline void TreeView_::SetNodeText(int index, const std::wstring& text) {
    // Update the model first. If the index is out of range there is
    // nothing to do — and the native side must not be touched either,
    // or the two would drift apart.
    TreeNode* node = detail::TreeNodeAt(roots, index);
    if (!node) return;
    node->text = text;

    // Update the native item, so the change is visible without waiting
    // for a full rebuild. The index maps to the item through
    // `nodeHandles`, which is kept in the same DFS order.
    if (hwnd && index >= 0 && (size_t)index < nodeHandles.size()) {
        TVITEMW it{};
        it.hItem = nodeHandles[(size_t)index];
        it.mask = TVIF_TEXT;
        it.pszText = const_cast<wchar_t*>(text.c_str());
        ::SendMessageW(hwnd, TVM_SETITEM, 0, (LPARAM)&it);
    }
    // The model and the native tree were updated together, so the
    // snapshot has to follow — otherwise the next sync would see a
    // "change" and rebuild the whole tree, throwing away the expansion
    // state the user had set.
    rootsPushed_ = roots;
}

inline std::wstring TreeView_::GetNodeText(int index) const {
    const TreeNode* node = detail::TreeNodeAt(roots, index);
    return node ? node->text : std::wstring();
}

inline LRESULT TreeView_::OnWin32Message([[maybe_unused]] HWND h, UINT m, [[maybe_unused]] WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY) {
        NMHDR* nm = (NMHDR*)l;
        if (nm->hwndFrom != hwnd) return 1;

        if (nm->code == TVN_SELCHANGED) {
            // Report WHICH node was selected.
            //
            // The notification carries the node that changed in
            // ((NMTREEVIEW*)l)->itemNew.hItem. That HTREEITEM is mapped
            // back to the model's DFS index through handleIndex, which is
            // the same index space `RemoveNode` and `AddNode` use — so
            // the number the handler receives lines up with the node the
            // caller sees in the model.
            //
            // Previously the event always carried index 0, which made
            // every selection look like the first node.
            SelectEvent ev;
            ev.sender = this;
            ev.index = -1;
            HTREEITEM sel = TreeView_GetSelection(hwnd);
            if (sel) {
                auto it = handleIndex.find(sel);
                if (it != handleIndex.end()) ev.index = (int)it->second;
            }
            // A selection the SDK made itself (Select() / RemoveNode()) is
            // not a user action. See DESIGN.md §3.6.
            if (!suppressSelectNotify) onSelect.emit(ev);
            return 0;
        }

        // TVN_ENDLABELEDIT — the user finished renaming a node in place.
        // Only sent when the control has TVS_EDITLABELS (the `editable`
        // option).
        //
        // The new text is not in the notification; the control has
        // already committed it to the item. It is read back from the
        // control and copied into the model so the two stay in sync.
        if (nm->code == TVN_ENDLABELEDIT) {
            NMTREEVIEW* tv = (NMTREEVIEW*)l;
            HTREEITEM item = tv->itemNew.hItem;
            int index = -1;
            if (item) {
                auto it = handleIndex.find(item);
                if (it != handleIndex.end()) index = (int)it->second;
            }
            if (index >= 0) {
                // Read the committed text back out of the control.
                //
                // The buffer is seeded from the MODEL's length and grown
                // until the read fits. A fixed 512-wchar buffer silently
                // truncated a long label, so the model ended up holding a
                // DIFFERENT string than the one the user typed — and the
                // truncation only ever showed up on labels longer than 511
                // characters, which is why a short-name test never saw it.
                // See DESIGN.md §15.
                //
                // The bool says whether the READ worked, which is a
                // different question from whether the text is empty: a
                // user who clears the label commits an empty string, and
                // that must reach the model like any other edit.
                std::wstring edited;
                if (detail::ReadTreeItemText(hwnd, item, GetNodeText(index).size(), edited))
                    SetNodeText(index, edited);
            }
            SelectEvent ev;
            ev.sender = this;
            ev.index  = index;
            onLabelEditEnd.emit(ev);
            return 0;
        }

        // TVN_BEGINDRAG — the user started dragging a node.
        if (nm->code == TVN_BEGINDRAG) {
            NMTREEVIEW* tv = (NMTREEVIEW*)l;
            int index = -1;
            if (tv->itemNew.hItem) {
                auto it = handleIndex.find(tv->itemNew.hItem);
                if (it != handleIndex.end()) index = (int)it->second;
            }
            SelectEvent ev;
            ev.sender = this;
            ev.index  = index;
            onDragBegin.emit(ev);
            return 0;
        }
    }
    return 1;
}

// ───────────────────── TabControl ─────────────────────

  inline Size TabControl_::OnMeasure(Size available) {
      // Every size below is expressed in user-DIPs and multiplied by
      // detail::g_dpiScale only at SetWindowPos time.
      //
      // A PINNED axis is not grown: `fixedWidth` means "exactly this wide",
      // so the tab control must not be handed any leftover space on that
      // axis. The VStack already honours a pinned WIDTH this way (see
      // VStack::OnArrange), so the tab control has to agree — otherwise its
      // own body box (which is derived from its size) does not match the
      // box the body is measured against.
      applyDefaultGrow(fixedWidthDip()  > 0 ? 0.0 : 1.0,
                       fixedHeightDip() > 0 ? 0.0 : 1.0);
    if (fixedWidthDip() > 0) prefW_ = fixedWidthDip();
    else                 prefW_ = std::max(200.0, available.w);
    // The tab strip is accounted for explicitly, using the same constants
    // layoutRoot applies to the body rect (kTabBodyInsetT/B).
    const double chromeH = detail::kTabBodyInsetT + detail::kTabBodyInsetB;
    const double bodyMinH = 240.0;   // minimum usable page height

    // Report the TALLEST page body, not `available.h`.
    //
    // Inside a ScrollView body that is measured deliberately unconstrained
    // (see ScrollView_::OnMeasure, which passes `parentBudget * 8.0` as the
    // height budget precisely so a nested container reports its real
    // content size), `available.h` is an inflated scaffold number that has
    // nothing to do with the visible viewport. Reporting it upward makes a
    // TabControl look like a 5000-DIP-tall widget, which starves every
    // sibling of real height.
    //
    // A TabControl is a fixed-chrome container: it shows ONE page at a time,
    // so its natural height is the tallest page plus the tab strip. That is
    // a bounded, meaningful number that a parent can plan around.
    //
    // The bodies are measured against the BODY box of the tab control's own
    // (pinned, if any) size — the box the layout pass arranges them into.
    // They used to be measured against the OFFERED box, so a TabControl
    // pinned to 300 wide inside a 500-wide parent measured its bodies
    // against 484 DIPs and then arranged them in 284 — two entirely
    // different layouts.
    //
    // The UNPINNED height has to come from `available.h` — the box the
    // parent offered — and NOT from `prefH_`.
    //
    // `prefH_` is the height the tab control REPORTS upward, and it is
    // computed FROM the bodies' measurement (the tallest page plus the tab
    // strip). Using it as the measurement input is circular: it starts at
    // the default `bodyMinH + chromeH` (280), so the first measure pass
    // measured every body against a 240-DIP box and the pages came out
    // 240 tall regardless of what they contained.
    //
    // The height a parent OFFERS is also not the height the tab control
    // will END UP with: a VStack measures its children with "what is left
    // after the children before them" and then arranges them into that
    // same slot, so the offered height IS the arranged height for the
    // stack's own children. But the stack's cross-axis is the WIDTH — the
    // tab control is STRETCHED to the stack's full content width during
    // arrange, so its width (and therefore its body's width) is only known
    // after the arrange pass.
    //
    // That is the real problem this fix addresses, and it is why the
    // measurement is re-done in the arrange pass (see TabControl_::OnArrange
    // and the body-task pass in Application::layoutRoot): the body has to
    // be measured against the box it is finally placed in.
    //
    // So the measure pass measures against the offered box — a reasonable
    // approximation, and the only thing knowable at that point — and the
    // arrange pass re-measures against the FINAL box. Both passes then
    // agree on the box that is actually used.
    const double tcW = (fixedWidthDip()  > 0) ? fixedWidthDip()  : std::max(200.0, available.w);
    const double tcH = (fixedHeightDip() > 0) ? fixedHeightDip() : available.h;
    double contentH = 0;
    for (auto& tp : tabs) {
        if (!tp.body) continue;
        detail::MeasureBodyInBox(tp.body.get(), detail::TabBodyBox(tcW, tcH));
        contentH = std::max(contentH, tp.body->prefH_);
    }
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
    else                 prefH_ = std::max(bodyMinH + chromeH, contentH + chromeH);

    // If parent offered less, accept that.
    //
    // A PINNED size is NOT clamped: the caller asked for that exact size, so
    // the same rule every other widget follows applies here too (see
    // Widget::fixedWidthDip). Clamping a pinned size to whatever the parent
    // happened to offer made `fixedWidth` a no-op whenever the parent was
    // smaller than the pin.
    if (fixedWidthDip() <= 0 && prefW_ > available.w) prefW_ = available.w;
    if (fixedHeightDip() <= 0 && prefH_ > available.h) prefH_ = available.h;
    minW_ = std::min(200.0, prefW_);
    minH_ = std::min(bodyMinH + chromeH, prefH_);
    return { prefW_, prefH_ };
}
inline void TabControl_::OnArrange(Rect final) {
    bounds_ = final;
// Note: tab body widget coordinates are NOT computed here.
// Application::layoutRoot runs a special pass that walks the tree
// and calls each TabControl's body's OnMeasure/OnArrange using the
// detail::kTabBody* insets. We only set bounds_ here; let layoutRoot
// do the body work (it must run last so no descendant OnSync can
// clobber the result).
}
inline void TabControl_::OnCreate(HWND parent, HINSTANCE hi) {
    // TabControl hwnd must NOT be created at (0,0,0,0)
    // because Windows positions 0x0 child controls at a default
    // location (observed at (6,68) 551x373) which subsequent
    // SetWindowPos calls do NOT fully overwrite (the control
    // remembers the default frame size). Use a 100x100 placeholder
    // positioned at (0,0); the first OnSync will resize to the
    // real bounds_ once the layout pass has run.
    DWORD style = WS_CHILD | WS_VISIBLE | TCS_TABS | TCS_FIXEDWIDTH;
    // Optional tab visual styles. TCS_VERTICAL rotates the strip;
    // TCS_BUTTONS uses Word-2003-style buttons; TCS_FLATBUTTONS uses
    // the modern flat look; TCS_HOTTRACK adds hover tracking;
    // TCS_OWNERDRAWFIXED lets the application paint tab labels.
    if (vertical)       style |= TCS_VERTICAL;
    if (buttons)        style |= TCS_BUTTONS;
    if (flatButtons)    style |= TCS_FLATBUTTONS;
    if (hotTrack)       style |= TCS_HOTTRACK;
    if (ownerDrawFixed) style |= TCS_OWNERDRAWFIXED;
    // The initial size is a placeholder — OnSync resizes the control to the
    // measured bounds. It is still expressed in DIPs so the control never
    // briefly appears at a size the DPI scale would have blown up.
    hwnd = CreateWindowDip(0, WC_TABCONTROLW, nullptr, style,
                           Rect{ 0, 0, 100, 100 }, parent, hi);
    detail::UseModernVisualStyle(hwnd);
    // Also forward WM_NOTIFY out of the TabControl
    // — some notifications (TCN_SELCHANGE etc.) target the parent,
    // but if a tab's body contains its own GroupBox → SysLink chain
    // and the SysLink fires, the message has to traverse both
    // GroupBox AND TabControl to reach the top window.
    detail::InstallNotifyForwarder(hwnd);
      // With TCS_FIXEDWIDTH the tab control sizes every
      // tab to the same width. Without an explicit TCM_SETITEMSIZE the
      // control falls back to a default ~140 DIP tab, and tabs that
      // don't fit just clip off the right edge — that's what made the
      // "Advanced" tab title truncate in the showcase. We compute a
      // tab width that fits all tabs plus a bit of padding, so every
      // tab label is fully visible regardless of how many tabs there
      // are.
      //
      // Measure the titles with the SDK's own memoized text measurer
      // (detail::MeasureTextPx) rather than acquiring a DC per tab: it
      // uses the application font and does not need a GetDC/ReleaseDC
      // pair for every title.
      //
      // TCM_SETITEMSIZE takes PHYSICAL pixels, and MeasureTextPx already
      // returns physical pixels (it measures with the DPI-scaled font),
      // so the result must NOT be scaled again — doing so would size
      // every tab at scale² and overflow the strip on a 200% monitor.
      int maxTextW = 0;
      for (auto& p : tabs) {
          int w = detail::MeasureTextPx(p.title).cx;
          if (w > maxTextW) maxTextW = w;
      }
      int tabW = maxTextW + 24;
      int tabH = detail::DipToPx(24);
      ::SendMessageW(hwnd, TCM_SETITEMSIZE, 0, MAKELPARAM(tabW, tabH));
    // The body's inset is the single constant detail::kTabBodyInsetT,
    // declared alongside the other container chrome metrics and referenced
    // by both this file and layoutRoot. If the tab height below ever needs
    // to grow, kTabBodyInsetT is the one number to bump.
    //
      // (the body rect itself is computed downstream by layoutRoot, using
      //  detail::kTabBodyInset* — see the note there.)
    for (int i = 0; i < (int)tabs.size(); ++i) {
        TCITEMW t{}; t.mask = TCIF_TEXT; t.pszText = (LPWSTR)tabs[i].title.c_str();
        TabCtrl_InsertItem(hwnd, i, &t);
    }
    // The native strip matches the model — record that, so the first
    // OnSync does not treat it as a pending model change and rebuild it.
    for (auto& p : tabs) tabsPushed_.push_back(p.title);
    // Create tab bodies. Parent each tab's body to the TabControl's own
    // hwnd (not the top-level window). This way:
    //   * body widgets are clipped to the TabControl's body region
    //   * show/hide the TabControl hwnd → all its bodies follow
    //   * body widget coordinates are relative to the TabControl
    //     (we still need to subtract final.x/final.y from the body's
    //      bounds_ when arranging, see OnArrange below).
    for (auto& tp : tabs) {
        detail::CreateSubtree(tp.body.get(), hwnd, hi);
    }
    // Record the native windows each body owns, so they can be destroyed
    // if the body is discarded later (see bodyWindows_).
    bodyWindows_.assign(tabs.size(), {});
    for (size_t i = 0; i < tabs.size(); ++i) {
        if (tabs[i].body) {
            bodyWindows_[i].body = tabs[i].body.get();
            bodyWindows_[i].host = hwnd;
            detail::CollectSubtreeWindows(tabs[i].body.get(), bodyWindows_[i].wins);
        }
    }
    ShowWindow(hwnd, SW_SHOW);
    // Clamp selectedIndex for the initial show pass too.
    int si = tabs.size() > 0
        ? std::clamp(selectedIndex, 0, (int)tabs.size() - 1)
        : -1;
    // Push the model's selection into the NATIVE control.
    //
    // Without this the tab strip always highlighted tab 0 (the native
    // control starts on the first item) while the body pass below showed
    // the body of `selectedIndex`. The two halves of the control then
    // disagreed: the strip highlighted one tab and the panel displayed
    // another. Setting `selectedIndex` before the window existed was
    // therefore a no-op as far as the user could see.
    //
    // TCM_SETCURSEL does not send TCN_SELCHANGE, so this does not re-enter
    // the notification handler.
    if (si >= 0) ::SendMessageW(hwnd, TCM_SETCURSEL, (WPARAM)si, 0);
    for (size_t i = 0; i < tabs.size(); ++i) {
        if (tabs[i].body) detail::WalkDeep(tabs[i].body.get(), [&](Widget& cw) {
            if (cw.hwnd) ShowWindow(cw.hwnd, (int)i == si ? SW_SHOW : SW_HIDE);
        });
    }
}
  inline int TabControl_::InsertTab(int i, const std::wstring& title) {
    if (i < 0) i = 0;
    if (i > (int)tabs.size()) i = (int)tabs.size();
    TabPage tp; tp.title = title; tp.body = nullptr;
    tabs.insert(tabs.begin() + i, std::move(tp));
    // The model and the native strip are updated together below, so the
    // snapshot has to follow — otherwise the next sync would see a
    // "change" and rebuild the whole strip.
    tabsPushed_.insert(tabsPushed_.begin() + i, title);
    // The recorded body windows follow the insertion, so the mapping stays
    // in step with `tabs`. The new tab has no body yet.
    if (i <= (int)bodyWindows_.size()) bodyWindows_.insert(bodyWindows_.begin() + i, {});
    if (hwnd) {
        TCITEMW t{}; t.mask = TCIF_TEXT; t.pszText = (LPWSTR)tabs[i].title.c_str();
        TabCtrl_InsertItem(hwnd, i, &t);
        // The new tab is only useful if it can be SEEN. Without this the
        // runtime tab is added to the strip but the control keeps showing
        // the old selection, so the user never notices it appeared.
        //
        // TCM_SETCURSEL does not send TCN_SELCHANGE, so the widget's own
        // onSelect signal is not fired from here — the body of the new tab
        // still has to be created and shown, and the caller decides what
        // "selected" means for their app.
        //
        // The model is updated FIRST and the native control second: doing
        // it the other way round left the two disagreeing for the duration
        // of the call, and the body-visibility pass (which reads the model)
        // ran against the stale index.
        if (!tabs.empty()) {
            selectedIndex = i;
            ApplySelection();
        }
    }
    return i;
}
inline void TabControl_::SetTabBody(int i, std::unique_ptr<Widget> body) {
    if (i < 0 || i >= (int)tabs.size()) return;
    // Tear down the previous body, if there was one. Its native windows
    // live under the TabControl's own hwnd, so they have to be destroyed
    // explicitly — they are not children of `tabs` and would otherwise
    // linger as invisible windows.
    if (tabs[i].body) {
        detail::WalkDeep(tabs[i].body.get(), [](Widget& cw) {
            if (cw.hwnd) DestroyWindow(cw.hwnd);
        });
    }
    tabs[i].body = std::move(body);
    if (!hwnd || !tabs[i].body) return;

    // Create the body's native windows, parented to the TabControl's own
    // hwnd — the same host OnCreate uses for a tab's body. That keeps the
    // body clipped to the tab control and makes its coordinates relative
    // to the tab control.
    Application* app = detail::g_currentApp;
    detail::CreateSubtree(tabs[i].body.get(), hwnd, app ? app->hInst : nullptr);
    // A window created here is a BLANK SLATE: no font, no event-forwarding
    // subclass, no tooltip. The creation pass (createAll) applies those,
    // but it only runs once, at WM_CREATE time — so a body created later
    // never got them. See the same note in detail::RefreshBodyWindows.
    if (app) app->setupRecreatedWidget(tabs[i].body.get());
    // Record the new body's windows, so they can be destroyed if the body
    // is discarded later.
    if (i >= (int)bodyWindows_.size()) bodyWindows_.resize(tabs.size());
    bodyWindows_[i].body = tabs[i].body.get();
    bodyWindows_[i].host = hwnd;
    bodyWindows_[i].wins.clear();
    detail::CollectSubtreeWindows(tabs[i].body.get(), bodyWindows_[i].wins);

    // Lay the body out and sync it. A freshly created body has never been
    // measured or arranged, so without this its widgets sit at (0,0) with
    // no size and the page looks empty even though the windows exist.
    //
    // The TabControl arranges its bodies itself (see OnArrange), so the
    // relayout has to go through the TabControl rather than through the
    // body — otherwise the body is measured against its own zero bounds
    // instead of against the tab control's body region.
    if (app) app->relayout(this);

    // Re-apply the body visibility for ALL tabs. The new body was just
    // created with no visibility applied, so it would stay hidden until
    // the next full layout pass — and if this tab is the selected one, the
    // panel would look blank in the meantime.
    //
    // Using the shared helper (instead of a local "is this tab selected?"
    // test) also keeps the newly created body in step with the OTHER
    // tabs, whose bodies were last toggled by an earlier pass.
    ApplyBodyVisibility();
}
inline void TabControl_::RemoveTab(int i) {
    if (i < 0 || i >= (int)tabs.size()) return;
    // Also tear down the body widget tree (its hwnds live under TabControl's hwnd)
    if (tabs[i].body) {
        detail::WalkDeep(tabs[i].body.get(), [](Widget& cw) {
            if (cw.hwnd) DestroyWindow(cw.hwnd);
        });
    }
    // Remember what was selected BEFORE the removal, because the removal
    // renumbers every later tab.
    const int oldSel = selectedIndex;
    tabs.erase(tabs.begin() + i);
    // The recorded body windows follow the removal, so the mapping stays
    // in step with `tabs`.
    if (i >= 0 && i < (int)bodyWindows_.size()) bodyWindows_.erase(bodyWindows_.begin() + i);
    // The model and the native strip are updated together below, so the
    // snapshot has to follow — otherwise the next sync would see a
    // "change" and rebuild the whole strip.
    if (i >= 0 && i < (int)tabsPushed_.size()) tabsPushed_.erase(tabsPushed_.begin() + i);
    if (hwnd) TabCtrl_DeleteItem(hwnd, i);

    // Keep `selectedIndex` pointing at the SAME TAB after the removal.
    //
    // Removing tab i shifts every later tab down by one, so a selection
    // at i+1 becomes i. Leaving selectedIndex alone would silently
    // re-point the model at a DIFFERENT tab — the page under the user
    // would change without any action on their part.
    //
    //   * i <  oldSel — the selected tab moved down one slot.
    //   * i == oldSel — the selected tab is gone; the neighbour that
    //     slides into its place (or the new last tab) takes over.
    //   * i >  oldSel — the selection is unaffected.
    if (tabs.empty()) {
        selectedIndex = 0;
    } else if (i < oldSel) {
        --selectedIndex;
    } else if (i == oldSel) {
        selectedIndex = std::min(oldSel, (int)tabs.size() - 1);
    }
    // Clamp into range. `std::clamp` is NOT used here: its preconditions
    // require lo <= hi, and with an empty tab list that is 0 <= -1 — an
    // assertion failure under _GLIBCXX_ASSERTIONS (and undefined
    // behaviour otherwise).
    if (!tabs.empty()) {
        if (selectedIndex < 0) selectedIndex = 0;
        if (selectedIndex > (int)tabs.size() - 1) selectedIndex = (int)tabs.size() - 1;
    } else {
        selectedIndex = 0;
    }

    // Re-apply the selection to the NATIVE control and re-apply the body
    // visibility.
    //
    // TCM_SETCURSEL does not fire TCN_SELCHANGE, so no notification
    // handler runs and nothing re-enters here.
    //
    // The body visibility has to be re-applied because the previous
    // OnAfterSync pass hid every body except the selected one. Removing
    // the SELECTED tab left the newly selected tab's body still hidden,
    // so the panel went blank.
    ApplySelection();
}
inline void TabControl_::SetTabTitle(int i, const std::wstring& title) {
    if (i < 0 || i >= (int)tabs.size()) return;
    tabs[i].title = title;
    // The model and the native strip are updated together, so the
    // snapshot has to follow — otherwise the next sync would see a
    // "change" and rebuild the whole strip.
    if (i < (int)tabsPushed_.size()) tabsPushed_[(size_t)i] = title;
    if (hwnd) {
        TCITEMW t{}; t.mask = TCIF_TEXT; t.pszText = (LPWSTR)title.c_str();
        TabCtrl_SetItem(hwnd, i, &t);
    }
}
inline void TabControl_::OnSync() {
    // Do NOT use SWP_FRAMECHANGED here. For a TabControl, the frame is
    // the tab strip + body, and SWP_FRAMECHANGED triggers WM_NCCALCSIZE
    // which can cause Windows to auto-resize the hwnd to "fit" the tab
    // strip — observed root TabControl ended up at (6, 68) 551x373
    // instead of the requested (0, 45) 1240x687.
    SyncPosAndEnable();
// Do NOT call TCM_SETITEMSIZE again — OnCreate already computed the
// correct per-tab width from the actual text lengths and set it
// once. Re-sending a different value (especially a raw DIP value
// that TCM interprets as pixels) would override our carefully sized
// tabs and cause the rightmost tab to clip. The tab item size only
// needs to be set once at creation.
//
// The selection is part of the model (DESIGN.md §3.6: whatever the model
// says, the control has to show — in BOTH directions), so a sync pass has
// to push it.
//
// It used to push NOTHING: `selectedIndex` was write-only. Assigning it
// after the widget existed left the native strip on the old tab AND left
// the old tab's body on screen. Measured before the fix:
//
//     tab->selectedIndex = 1;  sync
//     model selectedIndex=1   native TCM_GETCURSEL=0
//
// The push is conditional so a sync pass stays cheap: ApplySelection()
// also re-applies the body visibility, which walks every page body — that
// must not happen on every layout pass.
//
// The index is clamped against the tab list: the model is a public field,
// so it can name a tab that does not exist. An out-of-range index would
// leave the native strip on a tab the model does not describe.
const int want = tabs.empty()
    ? -1
    : std::clamp(selectedIndex, 0, (int)tabs.size() - 1);
const int cur = TabCtrl_GetCurSel(hwnd);
if (want != cur) {
    selectedIndex = want;
    ApplySelection();
}
// Mirror the model's `tabs` into the native tab strip.
//
// `tabs` is a PUBLIC vector, so it can be replaced wholesale, and the
// sync pass has to notice. It used to be a write-only field: the model
// said three tabs, the native strip still showed the one from OnCreate,
// and the panel showed a body that did not belong to any of them.
//
// The push is a rebuild. The native tab control has no way to MOVE or
// REORDER an item — TCM_INSERTITEM only appends — so any reorder needs
// a rebuild anyway.
//
// The bodies need care. A tab's body is a widget tree that lives UNDER
// the tab control's own hwnd, and it is created separately from the
// strip. So the push has to do three things, in order:
//
//   1. destroy the native tabs that are going away (and the bodies that
//      belong to them — they would otherwise linger as invisible
//      windows under the tab control);
//   2. create the bodies of the tabs that are new, and lay them out;
//   3. insert the strip items.
//
// The trigger is "did the tab TITLES change since the last push" — the
// same rule the other list-like controls use. It matters because the
// SDK's OWN mutators (InsertTab / RemoveTab / SetTabTitle) already
// update the native strip and the model together; without the snapshot,
// every layout would rebuild the strip and the bodies with it.
{
    std::vector<std::wstring> titles;
    titles.reserve(tabs.size());
    for (auto& p : tabs) titles.push_back(p.title);
    if (titles != tabsPushed_) {
        // 0. Destroy the windows the OLD bodies owned.
        //
        //    `tabs` is a public vector, so replacing it destroys the old
        //    TabPage objects — and with them the body widget trees. The
        //    Application owns the native windows and only destroys them at
        //    teardown, so the old bodies' windows SURVIVED the replacement:
        //    they stayed in the window tree and stayed visible, floating
        //    over the new pages.
        //
        //    Measured: after replacing one tab with three, the tab control
        //    had FOUR visible child windows instead of three, and the old
        //    page's label was still on screen.
        //
        //    The windows are the ones recorded at the last push
        //    (bodyWindows_). Only the windows that are still valid are
        //    destroyed: a handle can have been recycled by Windows in the
        //    meantime, and DestroyWindow on a recycled handle would take
        //    an unrelated window with it. The check is the PARENT — the
        //    window has to still be a child of THIS tab control.
        //
        //    (The Application's own registry cannot be used for the check:
        //    the old body widgets were destroyed by the vector assignment,
        //    and their destructor unregistered their handles. The windows
        //    themselves are still alive — that is the whole problem.)
        for (const auto& rec : bodyWindows_) {
            for (HWND wh : rec.wins) {
                if (!wh || !IsWindow(wh)) continue;
                if (::GetParent(wh) != hwnd) continue;
                ::DestroyWindow(wh);
            }
        }
        bodyWindows_.clear();
        // 1. Tear the native strip down. The bodies of the tabs that are
        //    going away are destroyed too — their windows live under this
        //    control's hwnd and would otherwise linger forever.
        const int have = (int)::SendMessageW(hwnd, TCM_GETITEMCOUNT, 0, 0);
        for (int i = have - 1; i >= 0; --i)
            TabCtrl_DeleteItem(hwnd, i);
        // 2. Create the bodies that have no native windows yet. A body
        //    that already has one (the common case — the tabs were
        //    replaced but their bodies were carried over) is left alone.
        Application* app = detail::g_currentApp;
        const HINSTANCE hi = app ? app->hInst : nullptr;
        for (auto& tp : tabs) {
            if (!tp.body) continue;
            bool needsCreate = false;
            detail::Walk(tp.body.get(), [&](Widget& cw) {
                if (!cw.hwnd) needsCreate = true;
            });
            if (needsCreate) {
                detail::CreateSubtree(tp.body.get(), hwnd, hi);
                // A window created here is a BLANK SLATE: no font, no
                // event-forwarding subclass, no tooltip. The creation pass
                // (createAll) applies those, but it only runs once, at
                // WM_CREATE time — so a body created later never got them.
                // See the same note in detail::RefreshBodyWindows.
                if (app) app->setupRecreatedWidget(tp.body.get());
            }
        }
        // Record the windows the new bodies own, so they can be destroyed
        // the next time the model is replaced.
        bodyWindows_.assign(tabs.size(), {});
        for (size_t i = 0; i < tabs.size(); ++i) {
            if (!tabs[i].body) continue;
            bodyWindows_[i].body = tabs[i].body.get();
            bodyWindows_[i].host = hwnd;
            detail::CollectSubtreeWindows(tabs[i].body.get(), bodyWindows_[i].wins);
        }
        // 3. Insert the strip items.
        for (int i = 0; i < (int)tabs.size(); ++i) {
            TCITEMW t{};
            t.mask = TCIF_TEXT;
            t.pszText = (LPWSTR)tabs[i].title.c_str();
            TabCtrl_InsertItem(hwnd, i, &t);
        }
        tabsPushed_ = titles;
        // The strip was rebuilt, so the selection index may no longer
        // point at the same tab, and the bodies have to be re-laid-out
        // and re-shown.
        if (selectedIndex >= (int)tabs.size()) selectedIndex = (int)tabs.size() - 1;
        if (selectedIndex < 0) selectedIndex = 0;
        ApplySelection();
        if (app) app->relayout(this);
    }
    // Bring each tab's body windows in line with the body.
    //
    // `tabs[i].body` is a PUBLIC field, so a single tab's body can be
    // replaced without the strip changing at all. The strip-rebuild branch
    // above does not run in that case (the titles are unchanged), so
    // without this the old page's window would stay on screen and the new
    // page would never appear.
    if (bodyWindows_.size() != tabs.size()) bodyWindows_.resize(tabs.size());
    {
        Application* app = detail::g_currentApp;
        const HINSTANCE hi = app ? app->hInst : nullptr;
        for (size_t i = 0; i < tabs.size(); ++i) {
            detail::RefreshBodyWindows(bodyWindows_[i], tabs[i].body.get(), hwnd, hi, this);
        }
    }
}
// The tab strip's visual style bits are creation-time only, so they are
// pushed by rewriting the style. `vertical`, `buttons`, `flatButtons`,
// `hotTrack` and `ownerDrawFixed` used to be write-only fields.
//
// This control is the ONE place where the generic style-bit helper
// cannot be used directly: SWP_FRAMECHANGED makes a tab control
// re-run WM_NCCALCSIZE, and Windows then AUTO-RESIZES the window to
// "fit" the tab strip — observed: the control jumped to (6,68) 551x373
// instead of the requested (0,45) 1240x687.
//
// So the style is written here WITHOUT the frame change, and the layout
// rectangle is re-asserted afterwards in case the strip re-laid out.
{
    DWORD wantStyle = TCS_TABS | TCS_FIXEDWIDTH;
    if (vertical)       wantStyle |= TCS_VERTICAL;
    if (buttons)        wantStyle |= TCS_BUTTONS;
    if (flatButtons)    wantStyle |= TCS_FLATBUTTONS;
    if (hotTrack)       wantStyle |= TCS_HOTTRACK;
    if (ownerDrawFixed) wantStyle |= TCS_OWNERDRAWFIXED;
    // The tab-control-specific bits all live in the LOW WORD; the high word
    // holds the WS_* bits (WS_CHILD, WS_VISIBLE, WS_TABSTOP, ...) plus bits
    // this SDK does not use. Masking the low word keeps the rest intact.
    const DWORD mask = 0x0000FFFFu;
    const DWORD curStyle = detail::WindowStyle(hwnd);
    // Compare ONLY the masked bits.
    //
    // Comparing the whole style against `wantStyle` was always true — the
    // current style carries the WS_* bits as well — so the style was
    // rewritten, and the window repositioned, on EVERY sync pass. That
    // made the push needlessly non-idempotent: every layout issued a
    // SetWindowPos for a window that had not changed.
    if ((curStyle & mask) != (wantStyle & mask)) {
        ::SetWindowLongW(hwnd, GWL_STYLE,
                         (LONG)((curStyle & ~mask) | (wantStyle & mask)));
        // Refresh WITHOUT SWP_FRAMECHANGED (see above), then re-assert
        // the layout rectangle in case the strip re-laid out.
        ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (bounds_.w > 0 && bounds_.h > 0) SetWindowPosDip(hwnd, bounds_);
    }
}

// Body visibility is enforced in OnAfterSync (below) which runs
// *last*, so it can't be clobbered by any descendant OnSync
// SetWindowPos call.
}

inline void TabControl_::OnAfterSync() {
    ApplyBodyVisibility();
}
inline void TabControl_::ApplyBodyVisibility() {
    if (!hwnd) return;
    // Enforce tab body visibility in a final pass. Doing this here
    // (after every child OnSync has run) means GroupBox::OnSync or any
    // other descendant SetWindowPos call can't accidentally re-show the
    // non-selected tab body widgets. WalkDeep (not Walk) so we recurse into
    // every nested container (GroupBox body, ScrollView body, Rebar bands,
    // Pager content, ...).
    //
    // Clamp selectedIndex to a valid range. If the user sets
    // selectedIndex=99 (typo, removed tab) or no tabs exist, an
    // `(int)i == selectedIndex` test would be false for ALL i, hiding every
    // tab body -> blank panel.
      //
      // The body walk runs ONCE: it sets visibility on the widget hwnd AND
      // immediately EnumChildWindows to also fix any OS-level grandchildren
      // (Edit's UpDown buddy, ComboBox's internal Edit, ...). Two separate
      // passes would cost 2× SetWindowPos and risk races between the
      // EnumChildWindows inner walk and the outer WalkDeep.
    int si = (int)tabs.size() > 0
        ? std::clamp(selectedIndex, 0, (int)tabs.size() - 1)
        : -1;
    // EnumChildWindows requires a non-capturing C-style callback.
    // We pass `show` via LPARAM cast to INT_PTR (1=show, 0=hide) and
    // unbox inside the callback. This avoids needing to thread any
    // captured state through the lambda.
    auto enumCb = [](HWND h, LPARAM lp) -> BOOL {
        bool show = ((INT_PTR)lp != 0);
        SetWindowPos(h, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
            (show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        return TRUE;
    };
    // Combined single pass. Previous code did the same body
    // walk TWICE — once for widget hwnd visibility, once via
    // EnumChildWindows for OS-level children (Edit UpDown, ComboBox's
    // internal Edit, DateTime UpDown, IpAddress internals, ...). The
    // duplication cost 2× SetWindowPos per widget and let an outer
    // SetWindowPos potentially clobber an inner one. Both passes now
    // happen inside the same WalkDeep callback.
    for (size_t i = 0; i < tabs.size(); ++i) {
        if (!tabs[i].body) continue;
        const bool show = ((int)i == si);
        // The OS-level children (the ones comctl32 spawned, not widgets)
        // follow the OWNING widget's visibility: a widget the
        // application hid stays hidden, and its UpDown buddy hides with
        // it.
        const bool osVisible = show && tabs[i].body->visible;
        INT_PTR lpShow = osVisible ? 1 : 0;
        detail::WalkDeep(tabs[i].body.get(), [lpShow, enumCb](Widget& cw) {
            // ApplyVisible is the single authority for "is this widget
            // shown". It handles the widget's own HWND AND any extra
            // native windows the widget owns.
            //
            // The extra windows are the reason this call exists. The
            // ScrollView has no HWND of its own — only a clipping
            // `viewport` and a `bar` (the scrollbar) — and both of those
            // are children of the TabControl's own window. The old code
            // only touched `cw.hwnd`, so the hidden page's scrollbar
            // stayed on screen and was drawn over the SELECTED page: the
            // third tab's scrollbar floating on top of the first tab's
            // list.
            cw.ApplyVisible(lpShow != 0);
            if (!cw.hwnd) return;
            // OS-level child windows (comctl32 spawned them, not widgets):
            // hide/show them too so e.g. Edit's UpDown doesn't appear
            // over a hidden tab body.
            EnumChildWindows(cw.hwnd, enumCb, (LPARAM)lpShow);
        });
    }
}
inline void TabControl_::ApplySelection() {
    if (!hwnd) return;
    // Push the model's selection into the native control. TCM_SETCURSEL
    // does NOT send TCN_SELCHANGE, so this cannot re-enter the
    // notification handler and cannot fire onSelect.
    if (!tabs.empty()) {
        ::SendMessageW(hwnd, TCM_SETCURSEL, (WPARAM)selectedIndex, 0);
    }
    // Re-apply the body visibility so the newly selected page's body
    // becomes visible and the previously selected one is hidden.
    ApplyBodyVisibility();
}
inline LRESULT TabControl_::OnWin32Message([[maybe_unused]] HWND h, UINT m, [[maybe_unused]] WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY) {
        NMHDR* nm = (NMHDR*)l;
        if (nm->hwndFrom == hwnd && nm->code == TCN_SELCHANGE) {
            int newIdx = TabCtrl_GetCurSel(hwnd);
            if (newIdx >= 0) selectedIndex = newIdx;
            OnSync();      // re-position everything
            OnAfterSync(); // enforce body visibility (last)
            { SelectEvent ev; ev.sender = this; ev.index = selectedIndex; onSelect.emit(ev); }
            return 0;
        }
    }
    return 1;
}

// ───────────────────── Slider / Progress / Scrollbar ─────────────────────

inline Size Slider::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    if (vertical) {
        prefW_ = 32;
        prefH_ = 120;
    } else {
        prefW_ = 280;
        prefH_ = 32;
    }
    if (fixedWidthDip() > 0) prefW_ = fixedWidthDip();
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void Slider::OnArrange(Rect final) { bounds_ = final; }
inline void Slider::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE;
    if (vertical) {
        style |= TBS_VERT;
    } else {
        style |= TBS_HORZ;
    }
    if (ticksTop)    style |= TBS_TOP;
    if (ticksBottom) style |= TBS_BOTTOM;
      if (noThumb)        style |= TBS_NOTHUMB;
      if (selectionRange) style |= TBS_ENABLESELRANGE;
    // TBS_AUTOTICKS conflicts with TBS_TOP/BOTTOM — if the
    // user wants manual side-positioned ticks, don't force auto-ticks.
    if (!ticksTop && !ticksBottom && ticks) style |= TBS_AUTOTICKS;
    hwnd = CreateWindowDip(0, TRACKBAR_CLASS, nullptr, style, bounds_, parent, hi);
    detail::PushTrackbarRange(hwnd, minValue, maxValue);
    ::SendMessageW(hwnd, TBM_SETPOS, TRUE, value);
    if (tickFreq > 0) ::SendMessageW(hwnd, TBM_SETTICFREQ, tickFreq, 0);
}
inline void Slider::OnSync() {
    if (!hwnd) return;
    SyncPosAndEnable();
    // The range is part of the model (DESIGN.md §3.6: whatever the model
    // says, the control has to show — in BOTH directions), so a sync pass
    // has to push it.
    //
    // It used to push only the position. `minValue` / `maxValue` were
    // write-only: assigning them after construction left the native
    // trackbar on its old range, and the two disagreed about what the
    // slider's range even was. Measured before the fix:
    //
    //     slider->minValue = 10; slider->maxValue = 50;  sync
    //     model 10..50   native 0..100
    //
    // The range is only re-sent when it actually changed. Sending it on
    // every layout pass would move the thumb and repaint the track for
    // no reason — visible as a flicker during a window resize.
    const int curMin = (int)::SendMessageW(hwnd, TBM_GETRANGEMIN, 0, 0);
    const int curMax = (int)::SendMessageW(hwnd, TBM_GETRANGEMAX, 0, 0);
    if (curMin != minValue || curMax != maxValue) {
        // A new range can strand the model's value: `value` is a public
        // field, so it may still hold a position that the new range does
        // not contain. The native control clamps the thumb to the new
        // range on its own, so without clamping the model here the two
        // would disagree for good — the model says 0, the control shows
        // the new minimum, and every later SETPOS(0) is rejected.
        //
        // Measured before the fix (range 0..100 -> 10..50, value 0):
        //
        //     model value=0   native pos=10
        //
        value = detail::ClampToRange(value, minValue, maxValue);
        detail::PushTrackbarRange(hwnd, minValue, maxValue);
    }
    int cur = (int)::SendMessageW(hwnd, TBM_GETPOS, 0, 0);
    if (cur != value) ::SendMessageW(hwnd, TBM_SETPOS, TRUE, value);
    // `tickFreq` is part of the model too: assigning it after creation
    // used to leave the native tick spacing where OnCreate put it
    // (measured: model 10, control still 101 ticks). TBM_SETTICFREQ
    // takes effect whenever it is sent, so the push is safe here — but
    // there is no TBM_GETTICFREQ to read back, hence the cached compare
    // keeps a sync pass idempotent.
    if (tickFreq != appliedTickFreq_) {
        if (tickFreq > 0) ::SendMessageW(hwnd, TBM_SETTICFREQ, tickFreq, 0);
        appliedTickFreq_ = tickFreq;
    }
    // The trackbar's style bits are creation-time only, so they are
    // pushed by rewriting the style. `noThumb` was write-only: the
    // thumb stayed draggable after `noThumb = true`.
    {
        DWORD want = 0;
        if (ticksTop)    want |= TBS_TOP;
        if (ticksBottom) want |= TBS_BOTTOM;
        if (noThumb)        want |= TBS_NOTHUMB;
        if (selectionRange) want |= TBS_ENABLESELRANGE;
        // TBS_AUTOTICKS conflicts with TBS_TOP/BOTTOM — if the model wants
        // manual side-positioned ticks, auto-ticks must be off.
        if (!ticksTop && !ticksBottom && ticks) want |= TBS_AUTOTICKS;
        // TBS_HORZ / TBS_VERT are mutually exclusive and share the low
        // bit, so the orientation is written separately.
        const DWORD orient = vertical ? TBS_VERT : TBS_HORZ;
        detail::ApplyStyleBits(hwnd,
            TBS_TOP | TBS_BOTTOM | TBS_NOTHUMB | TBS_ENABLESELRANGE |
            TBS_AUTOTICKS | TBS_VERT | TBS_HORZ,
            want | orient);
    }
}
inline LRESULT Slider::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if ((m == WM_HSCROLL || m == WM_VSCROLL) && (HWND)l == hwnd) {
        int code = LOWORD(w);
        // Only emit onChange on terminal scroll events.
        // SB_THUMBTRACK fires ~60-120x/sec during drag and causes
        // spam for user handlers + redundant bind updates. Emit only on
        // step/page buttons and thumb-drop/end-of-drag.
        switch (code) {
            case SB_THUMBPOSITION:
            case SB_ENDSCROLL:
            case SB_LINEDOWN:
            case SB_LINEUP:
            case SB_PAGEDOWN:
            case SB_PAGEUP:
                value = (int)::SendMessageW(hwnd, TBM_GETPOS, 0, 0);
                if (bindValue) bindValue->set(value);
                { ChangeEvent ev; ev.sender = this; onChange.emit(ev); }
                return 0;
            default:
                return 0; // consume SB_THUMBTRACK etc silently
        }
    }
    return 1;
}

inline Size Progress::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    if (vertical) {
        prefW_ = 18;
        prefH_ = 280;
    } else {
        prefW_ = 280;
        prefH_ = 18;
    }
    if (fixedWidthDip() > 0) prefW_ = fixedWidthDip();
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void Progress::OnArrange(Rect final) { bounds_ = final; }
inline void Progress::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE | PBS_SMOOTH;
    if (vertical) style |= PBS_VERTICAL;
    if (marquee) style |= PBS_MARQUEE;
    hwnd = CreateWindowDip(0, PROGRESS_CLASS, nullptr, style, bounds_, parent, hi);
    detail::PushProgressRange(hwnd, minValue, maxValue);
    ::SendMessageW(hwnd, PBM_SETPOS, value, 0);
    if (marquee) ::SendMessageW(hwnd, PBM_SETMARQUEE, TRUE, marqueeMs);
    marqueeApplied_ = marquee;
    marqueeMsApplied_ = marquee ? marqueeMs : 0;
}
  inline void Progress::OnSync() {
      if (!hwnd) return;
      SyncPosAndEnable();
      // The range is part of the model (DESIGN.md §3.6), so it has to be
      // pushed here too — `minValue` / `maxValue` used to be write-only:
      // assigning them after construction left the native bar on its old
      // range. Measured before the fix:
      //
      //     progress->minValue = 10; progress->maxValue = 50;  sync
      //     model 10..50   native 0..100
      //
      // The range is only re-sent when it changed: PBM_SETRANGE32 resets
      // the bar's position, so issuing it on every layout pass would fight
      // with the position push below and show up as a flicker.
      //
      // PBM_GETRANGE writes TWO DWORDs through the lParam pointer (the low
      // limit first, then the high limit) and returns the high limit as the
      // message's result. Handing it the address of a single DWORD is an
      // out-of-bounds write — it overwrites whatever follows the variable
      // on the stack. So the buffer has to hold both.
      DWORD curRange[2] = { 0, 0 };
      const LRESULT curHigh = ::SendMessageW(hwnd, PBM_GETRANGE, 0, (LPARAM)curRange);
      if ((int)curRange[0] != minValue || (int)curHigh != maxValue) {
          // A new range can strand the model's value: `value` is a public
          // field, so it may still hold a position outside the new range.
          // PBM_SETPOS clamps against the control's range, so an
          // out-of-range model value is silently rejected and the model
          // and the bar disagree for good.
          //
          // Measured before the fix (range 0..100 -> 10..50, value 0):
          //
          //     model value=0   native pos=10
          //
          value = detail::ClampToRange(value, minValue, maxValue);
          detail::PushProgressRange(hwnd, minValue, maxValue);
      }
      // Only push to hwnd if the value actually changed. Without
      // this, every layout pass (e.g. window resize, DPI change) re-issued
      // PBM_SETPOS and erased any in-flight Step()/Delta() animation,
      // making the progress bar flicker when the user did anything that
      // caused a layout. We pull the current value with PBM_GETPOS before
      // comparing — PBM_GETPOS is cheap (no message overhead beyond a
      // window-message round trip).
      LRESULT cur = ::SendMessageW(hwnd, PBM_GETPOS, 0, 0);
      if ((int)cur != value) ::SendMessageW(hwnd, PBM_SETPOS, value, 0);
      // `marquee` / `marqueeMs` are part of the model too: toggling them
      // after creation used to leave the bar in its old mode (measured:
      // model marquee=true, PBS_MARQUEE bit still 0).
      //
      // PBS_MARQUEE is a style bit, so the flip goes through
      // SetWindowLong + SWP_FRAMECHANGED, then PBM_SETMARQUEE (re)starts
      // the animation at the new interval; clearing it stops the
      // animation first and removes the bit. The cached compare keeps a
      // sync pass idempotent — re-issuing PBM_SETMARQUEE on every layout
      // restarts the animation each time.
      if (marquee != marqueeApplied_ ||
          (marquee && marqueeMs != marqueeMsApplied_)) {
          if (marquee) {
              LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
              if ((style & PBS_MARQUEE) == 0) {
                  ::SetWindowLongW(hwnd, GWL_STYLE, style | PBS_MARQUEE);
                  ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
              }
              ::SendMessageW(hwnd, PBM_SETMARQUEE, TRUE, marqueeMs);
          } else {
              ::SendMessageW(hwnd, PBM_SETMARQUEE, FALSE, 0);
              LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
              if ((style & PBS_MARQUEE) != 0) {
                  ::SetWindowLongW(hwnd, GWL_STYLE, style & ~PBS_MARQUEE);
                  ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
              }
          }
          marqueeApplied_ = marquee;
          marqueeMsApplied_ = marquee ? marqueeMs : 0;
      }
      // The orientation is a creation-time style bit, and it used to be a
      // write-only field: assigning `vertical` left the native bar
      // horizontal. Measured: a fresh vertical progress bar reads back
      // PBS_VERTICAL, but after `vertical = true` plus a sync pass the
      // style word still had the bit clear.
      //
      // The progress bar keeps a rewritten style (measured: the bit
      // survives SetWindowLongW plus SWP_FRAMECHANGED and a repaint), so
      // a style rewrite is enough — no rebuild.
      detail::ApplyStyleBits(hwnd, PBS_VERTICAL, vertical ? PBS_VERTICAL : 0);
  }

inline Size Scrollbar_::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    if (vertical) {
        prefW_ = 18;
        prefH_ = 40;
    } else {
        prefW_ = 240;
        prefH_ = 18;
    }
    if (fixedWidthDip() > 0) prefW_ = fixedWidthDip();
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void Scrollbar_::OnArrange(Rect final) { bounds_ = final; }
inline void Scrollbar_::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE | (vertical ? SBS_VERT : SBS_HORZ);
    hwnd = CreateWindowDip(0, L"SCROLLBAR", nullptr, style, bounds_, parent, hi);
    SetScrollInfo(minValue, maxValue, page, value);
}
inline void Scrollbar_::OnSync() {
    SyncPosAndEnable();
    if (!hwnd) return;
    // The orientation is a creation-time style bit, and it used to be a
    // write-only field: assigning `vertical` left the native scrollbar
    // horizontal. Measured: a fresh vertical scrollbar reads back
    // SBS_VERT, but after `vertical = true` plus a sync pass the style
    // word still had the bit clear.
    //
    // Unlike the common controls, a plain SCROLLBAR keeps the rewritten
    // style (measured: the bit survives SetWindowLongW plus
    // SWP_FRAMECHANGED), so a style rewrite is enough — no rebuild.
    detail::ApplyStyleBits(hwnd, SBS_VERT, vertical ? SBS_VERT : 0);
    // Range + page + position have to go out together through
    // SBM_SETSCROLLINFO.
    //
    // SetScrollRange + SetScrollPos cannot express nPage — there is no
    // SB_CTL call for it. So nPage stays at 0, and with nPage == 0 Win32
    // draws a thumb as long as the whole track and gives it NO travel: the
    // thumb never moves when dragged and can never reach either end.
    // Pushing all three fields together lets the control size the thumb
    // proportionally and give it the correct range.
    //
    // We only re-issue when something actually changed: doing it on every
    // layout pass would force the thumb to repaint, which shows up as a
    // visible flicker during a window resize.
    SCROLLINFO cur{}; cur.cbSize = sizeof(cur); cur.fMask = SIF_ALL;
    if (!GetScrollInfo(hwnd, SB_CTL, &cur)) return;
    const int pg = std::clamp(page, 1, std::max(1, maxValue - minValue));
    if (cur.nMin != minValue || cur.nMax != maxValue ||
        (int)cur.nPage != pg || cur.nPos != value) {
        SetScrollInfo(minValue, maxValue, pg, value);
    }
}
inline LRESULT Scrollbar_::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if ((m == WM_HSCROLL || m == WM_VSCROLL) && (HWND)l == hwnd) {
        const int code = (int)LOWORD(w);
        SCROLLINFO si{}; si.cbSize = sizeof(si); si.fMask = SIF_ALL;
        if (!GetScrollInfo(hwnd, SB_CTL, &si)) return 0;

        // The last REACHABLE position is nMax - nPage, not nMax: the
        // content is nMax units tall and nPage of them are on screen, so
        // nMax - nPage is the last offset that still shows content at the
        // bottom edge. Allowing nMax lets the widget be parked at a
        // position where the entire viewport is past the last row.
        const int lo = si.nMin;
        const int hi = std::max(si.nMin, si.nMax - (int)si.nPage);

        // Trust the control's OWN committed position for every code.
        //
        // A standalone SCROLLBAR control updates its nPos itself BEFORE it
        // notifies the parent, for arrow clicks, track clicks and thumb
        // drags alike — GetScrollInfo is the authoritative "where the user
        // actually put it". Reading nPos and clamping it is both simpler
        // and correct for every code: HIWORD(w) is only meaningful for the
        // thumb codes, and it saturates for any range above 32767.
        // applied.
        const int pos = si.nPos;
        const int newPos = std::clamp(pos, lo, hi);

        if (newPos != pos || pos != value) {
            if (newPos != pos)
                SetScrollPos(hwnd, SB_CTL, newPos, TRUE);
            if (newPos != value) {
                value = newPos;
                // Write back to the bound Observable BEFORE emitting the
                // event, so the observer reads the up-to-date value —
                // the same ordering `Slider` uses.
                if (bindValue) bindValue->set(value);
                { ScrollEvent ev; ev.sender = this; ev.value = newPos; ev.code = code; onScroll.emit(ev); }
            }
        }
        return 0;
    }
    return 1;
}

// ───────────────────── Hotkey / DateTime / IpAddress / MonthCalendar ─────────────────────

inline Size Hotkey::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : 180.0;
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : 22.0;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void Hotkey::OnArrange(Rect final) { bounds_ = final; }
inline void Hotkey::OnCreate(HWND parent, HINSTANCE hi) {
    hwnd = CreateWindowDip(0, HOTKEY_CLASS, nullptr, WS_CHILD | WS_VISIBLE, bounds_, parent, hi);
    ::SendMessageW(hwnd, HKM_SETHOTKEY, MAKEWORD(vkey, modifiers), 0);
}
inline void Hotkey::OnSync() {
    SyncPosAndEnable();
    // Only push the hotkey combo back to the HWND when it actually differs
    // from what we last read out of it. Pushing unconditionally on every
    // layout pass generates a spurious EN_CHANGE — HKM_SETHOTKEY makes the
    // hotkey control fire EN_CHANGE whenever the combo it was displaying
    // changes, even if the same combo was re-set — which turns into a
    // layout-induced onChange emission on every window resize.
    if (hwnd) {
        WORD current = (WORD)::SendMessageW(hwnd, HKM_GETHOTKEY, 0, 0);
        WORD want    = MAKEWORD(vkey, modifiers);
        if (current != want) ::SendMessageW(hwnd, HKM_SETHOTKEY, want, 0);
    }
}
inline LRESULT Hotkey::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND && HIWORD(w) == EN_CHANGE && (HWND)l == hwnd) {
        WORD r = (WORD)::SendMessageW(hwnd, HKM_GETHOTKEY, 0, 0);
        vkey = LOBYTE(r); modifiers = HIBYTE(r);
        { ChangeEvent ev; ev.sender = this; onChange.emit(ev); }
        return 0;
    }
    return 1;
}

inline Size DateTimePicker::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : 180.0;
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : 22.0;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void DateTimePicker::OnArrange(Rect final) { bounds_ = final; }
inline void DateTimePicker::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE;
    if (kind_ == Kind::Time)     style |= DTS_TIMEFORMAT;
    else if (kind_ == Kind::Date) style |= (longFormat ? DTS_LONGDATEFORMAT : DTS_SHORTDATEFORMAT);
    // Kind::DateTime combines DTS_SHORTDATEFORMAT and DTS_TIMEFORMAT so
    // the picker actually shows both date AND time components.
    else                          style |= DTS_SHORTDATEFORMAT | DTS_TIMEFORMAT;
    // Optional spin-button mode (DTS_UPDOWN) and null-state mode
    // (DTS_SHOWNONE). With DTS_SHOWNONE the user can clear the picker;
    // the resulting value is read back as GDT_NONE.
    if (showUpDown) style |= DTS_UPDOWN;
    if (showNone)   style |= DTS_SHOWNONE;
      if (rightAlign) style |= DTS_RIGHTALIGN;
    hwnd = CreateWindowDip(0, DATETIMEPICK_CLASS, nullptr, style, bounds_, parent, hi);
    if (value.wYear) DateTime_SetSystemtime(hwnd, GDT_VALID, &value);
    // Apply custom format string after creation (only when user
    // provided one; default format is the locale-default).
    if (!customFormat.empty()) ::SendMessageW(hwnd, DTM_SETFORMAT, 0, (LPARAM)customFormat.c_str());
    // The cache has to record what was actually applied, or the first
    // sync pass would re-issue DTM_SETFORMAT for nothing.
    formatApplied_ = customFormat;
}
inline void DateTimePicker::OnSync() {
    SyncPosAndEnable();
    if (!hwnd) return;
    // The picker BEHAVIOUR bits are creation-time style bits:
    // DTS_UPDOWN (spin buttons instead of a drop-down), DTS_SHOWNONE
    // (the "no date" state) and DTS_RIGHTALIGN.
    //
    // They used to be write-only fields: assigning them after creation
    // left the control with whatever OnCreate had set.
    //
    // They CANNOT be pushed with a style rewrite: SysDateTimePick32
    // re-asserts its own style when it sees WM_STYLECHANGED, so the
    // SetWindowLongW is silently undone. Measured: the style word reads
    // back exactly as it was before the rewrite. The only way to change
    // these bits is to create the control again — see
    // detail::RecreateWidget.
    {
        DWORD want = 0;
        if (kind_ == Kind::Time)         want |= DTS_TIMEFORMAT;
        else if (kind_ == Kind::Date)     want |= (longFormat ? DTS_LONGDATEFORMAT : DTS_SHORTDATEFORMAT);
        else                              want |= DTS_SHORTDATEFORMAT | DTS_TIMEFORMAT;
        if (showUpDown) want |= DTS_UPDOWN;
        if (showNone)   want |= DTS_SHOWNONE;
        if (rightAlign) want |= DTS_RIGHTALIGN;

        // Only the BEHAVIOUR bits force a rebuild. The format bits can be
        // changed with DTM_SETFORMAT (a message), which is what the
        // customFormat path below uses — so a plain `longFormat` flip
        // does not have to recreate the window.
        constexpr DWORD kBehaviour = DTS_UPDOWN | DTS_SHOWNONE | DTS_RIGHTALIGN;
        const DWORD cur = detail::WindowStyle(hwnd);
        if (((cur & kBehaviour) != (want & kBehaviour))) {
            // Recreate with the new style. The model already holds
            // everything the control needs (value, customFormat), and
            // OnCreate applies them.
            if (detail::RecreateWidget(*this, parentHwnd,
                                        detail::g_currentApp ? detail::g_currentApp->hInst : nullptr)) {
                // OnCreate pushed the value and the format already.
                return;
            }
            // The rebuild failed — fall through and keep the old window.
        }
    }
    // The display FORMAT is part of the model too. `customFormat` is
    // pushed through DTM_SETFORMAT, which has a message behind it, so
    // it does not need a style rewrite.
    //
    // It used to be write-only: assigning it after construction left the
    // control on its creation-time format.
    if (customFormat != formatApplied_) {
        // An empty format means "the locale default". DTM_SETFORMAT with
        // an empty string would produce an empty field, so the format is
        // CLEARED with a null pointer instead — that is the documented
        // way to go back to the default format.
        ::SendMessageW(hwnd, DTM_SETFORMAT, 0,
            customFormat.empty() ? (LPARAM)nullptr : (LPARAM)customFormat.c_str());
        formatApplied_ = customFormat;
    }
    // Mirrors the model into the control, both directions.
    //
    // Reading the control back first is what makes a sync pass cheap AND
    // idempotent: re-issuing DTM_SETSYSTEMTIME on every layout pass rebuilt
    // the internal field text for an unchanged value, the same class of
    // defect Hotkey::OnSync documents for HKM_SETHOTKEY.
    //
    // A widget without DTS_SHOWNONE cannot represent "no date". If the model
    // is empty there, there is nothing to push and nothing to compare — the
    // write is skipped rather than re-issued every pass (DTM_SETSYSTEMTIME
    // with GDT_NONE on such a control is silently ignored, so retrying it
    // forever would be pure waste).
    SYSTEMTIME cur{};
    const DWORD read = (DWORD)::SendMessageW(hwnd, DTM_GETSYSTEMTIME, 0, (LPARAM)&cur);
    const bool wantValid = value.wYear != 0;
    const bool isValid   = (read == GDT_VALID);

    if (!wantValid) {
        if (!showNone || !isValid) return;   // nothing to clear, or cannot
        DateTime_SetSystemtime(hwnd, GDT_NONE, nullptr);
        return;
    }
    if (!isValid) {
        DateTime_SetSystemtime(hwnd, GDT_VALID, &value);
        return;
    }
    // Both valid: compare what the control actually displays. Second and
    // millisecond are included because the SDK exposes them.
    if (cur.wYear   != value.wYear   || cur.wMonth  != value.wMonth  ||
        cur.wDay    != value.wDay    || cur.wHour   != value.wHour   ||
        cur.wMinute != value.wMinute || cur.wSecond != value.wSecond ||
        cur.wMilliseconds != value.wMilliseconds) {
        DateTime_SetSystemtime(hwnd, GDT_VALID, &value);
    }
}
inline LRESULT DateTimePicker::OnWin32Message([[maybe_unused]] HWND h, UINT m, [[maybe_unused]] WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY) {
        NMHDR* nm = (NMHDR*)l;
        if (nm->hwndFrom == hwnd && nm->code == DTN_DATETIMECHANGE) {
            DateTime_GetSystemtime(hwnd, &value);
            { ChangeEvent ev; ev.sender = this; onChange.emit(ev); }
            return 0;
        }
    }
    return 1;
}

inline Size IpAddress_::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    // Composite widget: 4 edit fields + 3 dot separators + padding.
    // Honour an explicit fixedWidth / fixedHeight if the caller set one.
    //
    // The natural width is DERIVED from the parts, not guessed as 170.
    // The field width depends on the font and the DPI scale, so a
    // hard-coded total could be too narrow (and the HStack's overflow-shrink
    // pass would then squeeze the fields until the octets were unreadable).
    if (fixedWidthDip() > 0) {
        prefW_ = fixedWidthDip();
    } else {
        // The natural width is DERIVED from the parts, not guessed as 170.
        // The field width depends on the font and the DPI scale, so a
        // hard-coded total could be too narrow (and the HStack's
        // overflow-shrink pass would then squeeze the fields until the
        // octets were unreadable).
        prefW_ = detail::IpRowNaturalWidthDip() + 8.0;   // + breathing room
    }
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : 22.0;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void IpAddress_::OnArrange(Rect final) {
    // Recurse into the composite row and arrange its children within the
    // widget's bounds. Without this the Edit/Label children stay at their
    // (0,0,0,0) initial size and the row is painted invisibly.
  bounds_ = final;
    if (auto* row = detail::ipCompositeRow[this]) {
        row->OnMeasure({ bounds_.w, bounds_.h });
        // Arrange the row at its NATURAL width, left-aligned. Handing it
        // the widget's full width made the HStack stretch the four fields
        // and the three dots across the whole box, so the dots looked like
        // they were floating far away from the fields they belong to.
        //
        // IMPORTANT: read prefW_, not the Size returned by OnMeasure.
        // HStack::OnMeasure returns { minW_, prefH_ }, and an HStack's
        // minW_ is 0 by design ("a stack may be squeezed"). Taking that 0
        // as the row's width handed the row a zero-width box, which made
        // HStack::OnArrange run its overflow-shrink pass and squeeze the
        // four Edit fields from their natural ~34 DIPs down to 28.7 DIPs
        // — enough to clip "255" at high DPI scales.
        const double rowW = std::min(bounds_.w, row->prefW_);
        //
        // The row is arranged at the CONTAINER-LOCAL origin (0,0), NOT at
        // bounds_.x / bounds_.y.
        //
        // The four Edit fields and the three dot Labels are parented to the
        // IpAddress's OWN container HWND (the transparent STATIC created in
        // OnCreate) — not to the top-level window. SetWindowPos interprets a
        // child's coordinates against its parent's client area, so a child
        // must be positioned relative to the container. bounds_.x/.y are the
        // IpAddress's position in the TOP-WINDOW coordinate space, so using
        // them here displaced every field by the widget's own offset.
        //
        // The bug was invisible at the origin (bounds_ == (0,0)) and obvious
        // anywhere else: measured with a 216-DPI monitor, an IpAddress at
        // (20.9, 20.0) DIP put its first field at container-client offset
        // (47, 45) px instead of (0, 0) — the whole group of four fields
        // sat below and to the right of the box they belong to.
        row->OnArrange({ 0.0, 0.0, rowW, row->prefH_ });
    }
}
inline void IpAddress_::OnCreate(HWND parent, HINSTANCE hi) {
    // OnCreate must be IDEMPOTENT.
    //
    // The SDK's widget-tree walk calls OnCreate on every widget, and the
    // IpAddress pushes its composite HStack into `children`. The walk then
    // descends into that HStack and calls OnCreate on the four Edits — and
    // the IpAddress ALSO calls CreateSubtree(row, ...) itself. Without the
    // guard below, the same four Edits would be created twice, leaving
    // orphaned strays in the window tree that still paint over the live
    // ones. The composite must not depend on Application::createAll's own
    // guard — it may legitimately be created through another path.
    if (hwnd) {
        // Already built — do NOT create anything a second time. Just
        // re-assert the geometry (the parent may have changed) and let
        // OnSync position the four fields.
        OnSync();
        return;
    }

    // The four Edit fields need a HWND parent to live in, so the composite
    // row gets a real, transparent STATIC container — mirroring what
    // ScrollView_ does for its viewport. Without it the fields ended up
    // positioned at (0,0)-(0,0) and their text never rendered.
    //
    // WS_VISIBLE is REQUIRED. Every other container in the SDK creates its
    // host window with it (GroupBox_, ScrollView_'s viewport, ...). Without
    // it the four Edit fields were invisible — a child window can only be
    // shown if every ancestor is shown — so the whole control rendered as
    // an empty band. The container is a plain STATIC with no SS_* style, so
    // it paints nothing itself; it exists only to be a clipping parent.
    const detail::RectPx host = detail::ToPx(bounds_);
    hwnd = CreateWindowExW(0, L"STATIC", nullptr,
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        host.x, host.y, host.w, host.h, parent, nullptr, hi, nullptr);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)this);
    detail::InstallNotifyForwarder(hwnd);

    // The IP address widget is built as a self-contained HStack of 4 Edit
    // fields separated by '.' Labels.
    //
    // This deliberately does NOT use the system SysIPAddress32 class. On
    // hosts running only the v5 ComCtl32 it either silently dropped
    // IPM_SETADDRESS/IPM_GETADDRESS, or — once SetWindowTheme had been
    // applied — had child Edits with duplicate control IDs (all 0) and a
    // 96px default height, which made the IPM messages unreachable and
    // leaked the heap on window teardown. Driving four plain Win32 EDITs
    // directly is predictable on every Windows version.
    //
    // The user-visible API (a/b/c/d fields, SetValue(), onChange signal) is
    // unchanged, so callers cannot tell the difference.
    auto* row = new HStack();
    row->spacing = detail::kIpRowSpacingDip;

    Edit* fields[4] = { nullptr, nullptr, nullptr, nullptr };
    const uint8_t octets[4] = { a, b, c, d };
    for (int i = 0; i < 4; ++i) {
        auto* e   = new Edit();
          // The field must be wide enough for THREE digits plus the Edit's
          // own left/right margins — see detail::IpFieldWidthDip().
          // fixedWidth is in whole user-DIPs, so round the measured value.
          e->fixedWidth = (int)std::lround(detail::IpFieldWidthDip());
        e->number     = true;    // rejects paste of non-digits
        e->maxChars   = 3;       // hard cap, no scrolling inside the field
        e->text = std::to_wstring(octets[i]);
        row->Add(std::unique_ptr<Edit>(e));
        fields[i] = e;

        if (i < 3) {
            auto* dot = new Label();
            dot->text = L".";
            dot->frameBlackRect = false;   // no sunken frame around a "."
            // The separator is an INLINE element — it must claim only as
            // much width as a "." needs. Without this the Label reported a
            // fixed 200 DIPs (see Label::OnMeasure) and the three dots
            // reserved 600 of the control's ~170 DIPs.
            dot->fixedWidth = (int)std::lround(detail::kIpDotWidthDip);
            row->Add(std::unique_ptr<Label>(dot));
        }
    }

    // Each field feeds back into its own octet and re-emits onChange.
    for (int i = 0; i < 4; ++i) {
        Edit* f = fields[i];
        f->onChange.connect([this, f, i](const ChangeEvent&) {
            // The field holds digits only (Edit::number), so parse it
            // directly; anything unparseable becomes 0.
            const std::wstring& raw = f->text;
            long v = raw.empty() ? 0 : std::wcstol(raw.c_str(), nullptr, 10);
            v = std::clamp(v, 0L, 255L);

            // Normalise what is on screen: clamp "300" -> "255", "-1" ->
            // "0", "" -> "0". Assigning back through SetText would re-enter
            // this handler, so only write when the text actually differs.
            std::wstring norm = std::to_wstring(v);
            if (norm != f->text) f->SetText(norm);

            switch (i) {
                case 0: a = (uint8_t)v; break;
                case 1: b = (uint8_t)v; break;
                case 2: c = (uint8_t)v; break;
                case 3: d = (uint8_t)v; break;
            }
            ChangeEvent ev; ev.sender = this; onChange.emit(ev);
        });
    }

    detail::ipCompositeRow[this]      = row;
    detail::ipCompositeFields[this]   = { fields[0], fields[1], fields[2], fields[3] };
    children.push_back(std::unique_ptr<Widget>(row));
    if (hwnd) detail::CreateSubtree(row, hwnd, hi);
}
inline void IpAddress_::OnSync() {
    if (!hwnd) return;
    // The composite's own host window is exactly `bounds_`, so the shared
    // helper covers every per-widget step: position, `enabled`, `visible` and
    // `acceptFiles`.
    //
    // This used to hand-roll SetWindowPos + SyncOwnVisibility. That dropped
    // `enabled` entirely — `ip->enabled = false` left all four octet fields
    // editable, because nothing in the file ever called EnableWindow on the
    // host — and it also dropped `acceptFiles`, which is only applied from
    // SyncAcceptFiles(). Both are now inherited from the shared path.
    SyncPosAndEnable();
    // The octet values ARE pushed into the four fields here.
    //
    // Positioning and visibility of the fields are still left to the
    // WalkDeepSync walk (see below) — but nothing in that walk maps
    // a/b/c/d into the fields' `text`: direct assignment of the octets
    // used to be write-only (model 10.0.0.1, first field still "0").
    //
    // SetValue assigns the same model values back (a no-op) and pushes
    // each octet's text into its field, which also writes the HWND
    // immediately — so the fields' own OnSync later in the same pass
    // sees matching text and stays a no-op. And the push is silent: the
    // EN_CHANGE echo SetText generates reads back the same text the
    // field already holds, so no onChange fires for a programmatic set
    // (§3.6: programmatic changes do not signal).
    SetValue(a, b, c, d);
    // The four Edit fields are NOT *positioned* from here.
    //
    // The composite pushes its private HStack (`row`) into its own `children`
    // vector, so Application::syncAll's WalkDeepSync reaches the four Edits
    // and the three dots itself. Walking `row` here as well gave every field
    // TWO SetWindowPos calls per sync pass — measured: 2 per pass on one Edit
    // HWND, which is the same double-sync defect the WalkDeepSync split fixed
    // for GroupBox / ScrollView / Pager bodies.
    //
    // The children still get positioned exactly once, by the walk.
}

inline void IpAddress_::SetValue(uint8_t a_, uint8_t b_, uint8_t c_, uint8_t d_) {
    a = a_; b = b_; c = c_; d = d_;
    auto it = detail::ipCompositeFields.find(this);
    if (it == detail::ipCompositeFields.end()) return;
    const uint8_t vals[4] = { a, b, c, d };
    for (int i = 0; i < 4; ++i) {
        Edit* f = it->second[i];
        if (!f) continue;
        wchar_t buf[8];
        std::swprintf(buf, 8, L"%u", (unsigned)vals[i]);
        if (f->text != buf) f->SetText(buf);
    }
}

inline IpAddress_::~IpAddress_() {
    // The composite row is owned via unique_ptr<Widget> and would have been
    // destroyed by Widget's default destructor walking its children. We only
    // need to remove the dangling THIS-keyed map entries here.
    detail::ipCompositeRow.erase(this);
    detail::ipCompositeFields.erase(this);
}

inline LRESULT IpAddress_::OnWin32Message(HWND /*h*/, UINT /*m*/, WPARAM /*w*/, LPARAM /*l*/) {
    // The IpAddress widget has no HWND of its own — changes propagate
    // through the 4 Edit children's `onChange` signal, which is wired
    // to update a/b/c/d and re-emit our onChange. Nothing to handle here.
    return 1;
}

inline Size MonthCalendar_::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : 220;
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : 190;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void MonthCalendar_::OnArrange(Rect final) { bounds_ = final; }
inline void MonthCalendar_::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE | MCS_NOTODAY;
    if (multiSelect) style |= MCS_MULTISELECT;
    hwnd = CreateWindowDip(0, MONTHCAL_CLASS, nullptr, style, bounds_, parent, hi);
    ApplyRange();
    // Apply the initial selection.
    //
    // `value` is a documented field (it exists in Options and as a public
    // widget field, and SetSelection() writes it), but nothing ever sent it
    // to the control: OnCreate applied the range and stopped. So
    // Options{ .value = someDate } was a no-op and the calendar opened on
    // TODAY instead of the requested month. SetSelection() appeared to work
    // only because it issues MCM_SETCURSEL itself.
    //
    // The message depends on the selection mode: MCM_SETCURSEL is ignored
    // on a multi-select calendar (measured), so a multi-select control
    // would open with no selection at all even though `value` was set.
    if (multiSelect) {
        if (value.wYear) {
            SYSTEMTIME r[2] = { value, valueEnd.wYear ? valueEnd : value };
            ::SendMessageW(hwnd, MCM_SETSELRANGE, 0, (LPARAM)r);
        }
    } else if (value.wYear) {
        ::SendMessageW(hwnd, MCM_SETCURSEL, 0, (LPARAM)&value);
    }
}
inline void MonthCalendar_::OnSync() {
    SyncPosAndEnable();
    if (!hwnd) return;
    // MCS_MULTISELECT is a creation-time style bit with no message behind
    // it, so `multiSelect` has to be pushed by changing the control's
    // style — and it used to be a write-only field.
    //
    // It CANNOT be pushed with a style rewrite: SysMonthCal32 re-asserts
    // its own style when it sees WM_STYLECHANGED, so the SetWindowLongW
    // is silently undone. Measured: the style word reads back exactly as
    // it was before the rewrite. The only way to change the bit is to
    // create the control again — see detail::RecreateWidget.
    {
        const DWORD cur = detail::WindowStyle(hwnd);
        const bool hasIt = (cur & MCS_MULTISELECT) != 0;
        if (hasIt != multiSelect) {
            // Recreate with the new style. The model already holds
            // everything the control needs (value, range), and OnCreate
            // applies them.
            if (detail::RecreateWidget(*this, parentHwnd,
                                        detail::g_currentApp ? detail::g_currentApp->hInst : nullptr)) {
                return;    // OnCreate pushed the selection and range
            }
            // The rebuild failed — fall through and keep the old window.
        }
    }
    // Mirror the model's `rangeMin` / `rangeMax` into the control.
    //
    // Both are public fields, and SetRange() writes them, so assigning
    // them directly has to reach the control too — otherwise they are
    // write-only fields. Measured: after a direct assignment MCM_GETRANGE
    // still answered "no range", while SetRange() made it answer with
    // the requested bounds.
    //
    // MCM_GETRANGE reports the bounds the control actually enforces, so
    // the comparison keeps a sync pass idempotent — re-issuing
    // MCM_SETRANGE on every layout would reset the scroll position.
    {
        SYSTEMTIME cur[2] = {};
        const DWORD have = (DWORD)::SendMessageW(hwnd, MCM_GETRANGE, 0, (LPARAM)cur);
        const bool wantMin = rangeMin.wYear != 0;
        const bool wantMax = rangeMax.wYear != 0;
        const bool same = (wantMin == ((have & GDTR_MIN) != 0)) &&
                          (wantMax == ((have & GDTR_MAX) != 0)) &&
                          (!wantMin || (cur[0].wYear == rangeMin.wYear &&
                                        cur[0].wMonth == rangeMin.wMonth &&
                                        cur[0].wDay == rangeMin.wDay)) &&
                          (!wantMax || (cur[1].wYear == rangeMax.wYear &&
                                        cur[1].wMonth == rangeMax.wMonth &&
                                        cur[1].wDay == rangeMax.wDay));
        if (!same) ApplyRange();
    }
    // Mirror the model's `value` into the control, but only when it
    // actually DIFFERS.
    //
    // OnSync used to do nothing but position the window, so assigning the
    // public `value` field after construction never reached the native
    // control — the model and the calendar drifted apart, which §3.6
    // forbids for every two-sided control. Reading the control back and
    // comparing first keeps a sync pass idempotent (an unconditional
    // MCM_SETCURSEL on every layout pass would scroll the view back to the
    // selected month on every resize, undoing the user's browsing).
    //
    // Which message to use depends on the selection mode. MCM_GETCURSEL
    // fails on a multi-select calendar and MCM_GETSELRANGE fails on a
    // single-select one, so the wrong pairing reads back zeroed data and
    // makes the sync look like a no-op (measured).
    if (multiSelect) {
        if (!value.wYear) return;               // nothing to apply
        SYSTEMTIME cur[2] = {};
        if (!::SendMessageW(hwnd, MCM_GETSELRANGE, 0, (LPARAM)cur))
            return;                             // control refused to answer
        const SYSTEMTIME wantEnd = valueEnd.wYear ? valueEnd : value;
        if (cur[0].wYear == value.wYear && cur[0].wMonth == value.wMonth &&
            cur[0].wDay == value.wDay &&
            cur[1].wYear == wantEnd.wYear && cur[1].wMonth == wantEnd.wMonth &&
            cur[1].wDay == wantEnd.wDay)
            return;                             // already showing it
        SYSTEMTIME r[2] = { value, wantEnd };
        ::SendMessageW(hwnd, MCM_SETSELRANGE, 0, (LPARAM)r);
        return;
    }
    if (!value.wYear) return;               // nothing to apply
    SYSTEMTIME cur{};
    if (!::SendMessageW(hwnd, MCM_GETCURSEL, 0, (LPARAM)&cur))
        return;                             // control refused to answer
    if (cur.wYear == value.wYear && cur.wMonth == value.wMonth &&
        cur.wDay == value.wDay)
        return;                             // already showing it
    ::SendMessageW(hwnd, MCM_SETCURSEL, 0, (LPARAM)&value);
}
inline LRESULT MonthCalendar_::OnWin32Message([[maybe_unused]] HWND h, UINT m, [[maybe_unused]] WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY) {
        NMHDR* nm = (NMHDR*)l;
        // MCN_SELCHANGE is the right event: it fires only when the
        // *selected* date actually changes, avoiding duplicate onSelect
        // emissions.
        if (nm->hwndFrom == hwnd && nm->code == MCN_SELCHANGE) {
            // Read the selection back in the mode the control is in.
            // MonthCal_GetCurSel is ignored on a multi-select calendar, so
            // using it there would leave `value` zeroed out — the model
            // would lose the very selection the user just made.
            SYSTEMTIME from{}, to{};
            GetSelection(from, to);
            value = from;
            valueEnd = to;
            SelectEvent ev; ev.sender = this; ev.index = 0; onSelect.emit(ev);
            return 0;
        }
    }
    return 1;
}

// ───────────────────── Toolbar / Statusbar / Rebar / Pager / Animate ─────────────────────

inline Size Toolbar_::OnMeasure(Size available) {
    applyDefaultGrow(0, 0);
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : std::max(100.0, available.w);

    // The height the toolbar's CONTENT needs.
    //
    // A native toolbar always autosizes itself to its content: it ignores
    // a taller window rectangle and keeps only what its button row needs.
    // So the layout has to reserve exactly what the control settles on —
    // reserve less and the row is clipped, reserve more and there is a
    // dead strip between the toolbar and the content below it.
    //
    // The content height depends on the button size, which the SDK drives
    // explicitly (TB_SETBUTTONSIZE) so that it follows the DPI, and on
    // the font, which the control measures for itself. Rather than
    // hard-coding comctl32's border metrics — which are NOT DPI-scaled
    // and are not part of any documented contract — the SDK asks the
    // control how tall it settled on and reserves that.
    double rowDip = fixedHeightDip();
    if (rowDip <= 0) {
        rowDip = ContentHeightDip();
        if (rowDip <= 0) rowDip = 28.0;   // fallback: before the control exists
    }

    prefH_ = rowDip;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void Toolbar_::OnArrange(Rect final) { bounds_ = final; }
inline void Toolbar_::OnCreate(HWND parent, HINSTANCE hi) {
    DWORD style = WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | CCS_NODIVIDER;
      if (textRightOfIcon) style |= TBSTYLE_LIST;
    hwnd = CreateWindowDip(0, TOOLBARCLASSNAMEW, nullptr, style, bounds_, parent, hi);
    detail::UseModernVisualStyle(hwnd);
    // The toolbar owns the button windows, so it has to answer the
    // WM_CTLCOLOR* messages they send it.
    detail::InstallNotifyForwarder(hwnd);
    ::SendMessageW(hwnd, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    RebuildButtons();
}

// The height the toolbar's content needs, in DIPs.
//
// Returns 0 when the control does not exist yet (the very first measure,
// before OnCreate), in which case the caller falls back to a default.
inline double Toolbar_::ContentHeightDip() {
    if (!hwnd) return 0.0;

    // Make sure the button size matches the current DPI before asking the
    // control for its height — the height is a function of the button size.
    EnsureButtonSize();

    // Let the control settle onto its content height. TB_AUTOSIZE is what
    // the control itself uses, so this reports the height it will keep.
    ::SendMessageW(hwnd, TB_AUTOSIZE, 0, 0);

    RECT r{};
    if (!GetWindowRect(hwnd, &r)) return 0.0;
    int hPx = r.bottom - r.top;
    if (hPx <= 0) return 0.0;
    return detail::PxToDip((double)hPx);
}

// Make the button size match the current DPI.
//
// The toolbar's default button size is a fixed 16x16 physical pixels, so
// on a high-DPI display the buttons stay tiny and the row stays short.
// Driving TB_SETBUTTONSIZE explicitly is what makes the toolbar scale.
//
// When the DPI changed, the icons have to be re-rendered at the new size
// too — a list built at the old size would be scaled up by the control and
// look blurry — so the image list is rebuilt as well.
inline void Toolbar_::EnsureButtonSize() {
    if (!hwnd) return;

    int wantIcon = detail::ToolbarIconPx();
    if (iconPx != wantIcon) {
        // The DPI changed (or the list was never built): re-render the
        // icons at the new size and rebuild the buttons that use them.
        //
        // RebuildButtons() calls RebuildImageList() itself, so the list is
        // NOT built here — doing it here as well built it twice on every
        // DPI change (the second build throwing away the first list).
        RebuildButtons();
        return;
    }

    int wantButton = detail::ToolbarButtonPx(iconPx);
    if (buttonPx != wantButton) {
        buttonPx = wantButton;
        ::SendMessageW(hwnd, TB_SETBUTTONSIZE, 0, MAKELPARAM(buttonPx, buttonPx));
    }
}
inline void Toolbar_::RebuildImageList() {
    if (!hwnd) return;

    // Collect the distinct icons the buttons use.
    std::vector<StockIcon> wanted;
    for (auto& b : buttons) {
        if (b.icon == StockIcon::None) continue;
        if (b.bitmapIndex >= 0) continue;   // the caller supplies their own image
        bool have = false;
        for (auto s : wanted) { if (s == b.icon) { have = true; break; } }
        if (!have) wanted.push_back(b.icon);
    }

    // Tear down the previous list BEFORE building the new one. The
    // toolbar keeps a pointer to the list it was given, and the list is
    // owned by this widget — so the old one has to go when it is
    // replaced, or every rebuild leaks it.
    if (imageList) {
        ::SendMessageW(hwnd, TB_SETIMAGELIST, 0, (LPARAM)nullptr);
        ImageList_Destroy(imageList);
        imageList = nullptr;
    }
    iconIndex.clear();

    iconPx = detail::ToolbarIconPx();

    if (!wanted.empty()) {
        HIMAGELIST il = detail::BuildToolbarImageList(wanted, iconPx, iconPx, iconIndex);
        if (il) {
            imageList = il;
            ::SendMessageW(hwnd, TB_SETIMAGELIST, 0, (LPARAM)il);
        }
    }

    // Drive the button size explicitly, so the row height follows the
    // DPI. Without this the toolbar uses its default 16x16 buttons
    // regardless of the scale, and the row stays 26 physical pixels tall
    // even on a 225% display.
    buttonPx = detail::ToolbarButtonPx(iconPx);
    ::SendMessageW(hwnd, TB_SETBUTTONSIZE, 0, MAKELPARAM(buttonPx, buttonPx));
}
inline void Toolbar_::RebuildButtons() {
    if (!hwnd) return;
    // If any button has text, enable text labels.
    bool anyText = false;
    for (auto& bb : buttons) { if (!bb.text.empty()) { anyText = true; break; } }
    if (anyText) {
        // TB_SETEXTENDEDSTYLE's wParam is a MASK of the bits to change,
        // and lParam carries the new values for those bits. Passing a
        // mask of 0 would tell the toolbar to CLEAR every extended
        // style, so the flag has to be set in BOTH parameters.
        ::SendMessageW(hwnd, TB_SETEXTENDEDSTYLE,
                     TBSTYLE_EX_MIXEDBUTTONS, TBSTYLE_EX_MIXEDBUTTONS);
    }

    // The native buttons are rebuilt from scratch. That is the only way
    // to renumber them: a toolbar button's command id is fixed at
    // insert time, and neither TB_SETBUTTONINFO with TBIF_COMMAND nor
    // any other message changes it afterwards (verified against
    // comctl32 v6). Since the command id is what the WM_COMMAND handler
    // maps back to `buttons[id - 3000]`, the ids must follow the model
    // whenever a button is inserted or removed.
    //
    // Rebuilding is cheap — a toolbar holds a handful of buttons — and
    // it keeps the native control and the model in exact agreement.
    while (::SendMessageW(hwnd, TB_BUTTONCOUNT, 0, 0) > 0) {
        ::SendMessageW(hwnd, TB_DELETEBUTTON, 0, 0);
    }

    // Button text goes into the toolbar's OWN string pool via
    // TB_ADDSTRING, and a button refers to its text by INDEX. The
    // alternative — putting a pointer to the caller's string into
    // TBBUTTON::iString — dangles, because the caller's buffer may die
    // before the toolbar is destroyed. TB_ADDSTRING copies the string, so
    // the caller's buffer may die immediately. It returns the base index
    // of the string it added.
    //
    // The buttons' pictures come from the toolbar's OWN image list:
    // TBBUTTON::iBitmap is an INDEX into the attached list, not a resource
    // id and not a bitmap handle. The comctl32 "standard toolbar bitmap"
    // indices (STD_FILEOPEN, STD_PRINT, ...) are not usable here — those
    // address the comctl32 standard bitmaps, which are not loadable
    // resources on modern Windows (comctl32.dll v6 exposes no RT_BITMAP
    // resources).
    //
    // So the SDK builds the list itself from the shell's stock icon set,
    // at the DPI-appropriate size, and attaches it.
    RebuildImageList();

    std::vector<TBBUTTON> tbs;
    tbs.reserve(buttons.size());
    for (size_t i = 0; i < buttons.size(); ++i) {
        TBBUTTON b{};
        // Look the icon up in the list the SDK just built. A button whose
        // icon is missing (or None) gets I_IMAGENONE, which makes it a
        // text-only button.
        auto it = iconIndex.find(buttons[i].icon);
        b.iBitmap = (it != iconIndex.end()) ? it->second : I_IMAGENONE;
        // The enabled/hidden state comes from the MODEL, not from a
        // hard-coded "enabled" — the rebuild has to restore whatever the
        // caller had set through EnableButton / HideButton.
        b.fsState = 0;
        if (buttons[i].enabled) b.fsState |= TBSTATE_ENABLED;
        // There is no "disabled" state bit — a disabled button is one whose
        // TBSTATE_ENABLED bit is absent, which is why the flag is set above
        // rather than cleared here.
        if (buttons[i].hidden)    b.fsState |= TBSTATE_HIDDEN;
        if (buttons[i].checked)   b.fsState |= TBSTATE_CHECKED;
        if (buttons[i].pressed)   b.fsState |= TBSTATE_PRESSED;
        b.fsStyle = BTNS_BUTTON;
        if (buttons[i].dropdown) b.fsStyle = BTNS_DROPDOWN;
        // Toolbar IDs in 3000-range to avoid collision
        // with MenuBar (5000-range) and Statusbar (100-range).
        b.idCommand = CmdId((int)i);
        if (!buttons[i].text.empty()) {
            b.iString = ::SendMessageW(hwnd, TB_ADDSTRING, 0,
                                     (LPARAM)buttons[i].text.c_str());
        } else {
            b.iString = (INT_PTR)-1;   // I_IMAGENONE: an icon-only button
        }
        tbs.push_back(b);
    }
    if (!tbs.empty()) {
        ::SendMessageW(hwnd, TB_ADDBUTTONS, (WPARAM)tbs.size(), (LPARAM)tbs.data());
    }
    ::SendMessageW(hwnd, TB_AUTOSIZE, 0, 0);
    // The native row now matches the model — record that, so the next
    // sync does not rebuild it for nothing. Every caller of this function
    // has already updated the model, so the snapshot is taken here
    // rather than at each call site.
    buttonsPushed_ = Signature();
}
inline void Toolbar_::OnSync() {
    if (!hwnd) return;
    SyncPosAndEnable();
    // TBSTYLE_LIST is a creation-time style bit, and it changes how the
    // buttons are LAID OUT (the text moves from below the icon to beside
    // it), so flipping it needs the buttons rebuilt afterwards.
    //
    // `textRightOfIcon` used to be a write-only field: assigning it
    // after construction left the toolbar on the old layout.
    {
        const DWORD curStyle = detail::WindowStyle(hwnd);
        const bool hasList = (curStyle & TBSTYLE_LIST) != 0;
        if (hasList != textRightOfIcon) {
            detail::ApplyStyleBits(hwnd, TBSTYLE_LIST,
                                    textRightOfIcon ? TBSTYLE_LIST : 0);
            // The existing buttons keep the OLD layout, so they have to
            // be rebuilt for the new style to show.
            RebuildButtons();
        }
    }
    // Mirror the model's `buttons` into the native row.
    //
    // `buttons` is a PUBLIC vector, so it can be replaced wholesale, and
    // the sync pass has to notice. It used to be a write-only field: the
    // model said three buttons, the native row still showed the one
    // from OnCreate.
    //
    // The push is a rebuild — the command ids are fixed at insert time,
    // so a toolbar cannot be patched in place (see RebuildButtons).
    //
    // The trigger is "did the button set change since the last push" —
    // the same rule the other list-like controls use. It matters because
    // the SDK's OWN mutators (InsertButton / RemoveButton / the state
    // setters) already update the native row and the model together;
    // without the snapshot, every layout would rebuild the row.
    {
        const std::vector<ButtonSignature> sig = Signature();
        if (sig != buttonsPushed_) {
            RebuildButtons();
            buttonsPushed_ = sig;
        }
    }
    // TB_AUTOSIZE re-lays-out the toolbar's buttons to fit the new
    // bounds. Without this, after a window resize the toolbar keeps
    // its old button-row size and leaves a blank row or clips.
    ::SendMessageW(hwnd, TB_AUTOSIZE, 0, 0);
}
inline void Toolbar_::InsertButton(int i, const ToolbarButton& b) {
    if (i < 0) i = 0;
    if (i > (int)buttons.size()) i = (int)buttons.size();
    buttons.insert(buttons.begin() + i, b);
    // The command ids are 3000 + position, so inserting in the middle
    // shifts every following button and the native buttons have to be
    // rebuilt to match.
    RebuildButtons();
}

inline LRESULT Toolbar_::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND) {
        int id = LOWORD(w);
        // Cast to int first so subtraction can't wrap in size_t.
        // id is always a small positive value (toolbar IDs are 3000+).
        int idx = (id >= CmdIdBase) ? (id - CmdIdBase) : -1;
        if (idx >= 0 && (size_t)idx < buttons.size()) {
            // A check/press button toggles its own visual state, and the
            // control's WM_COMMAND does not tell us which way it went. Read
            // it back into the model, or a rebuild would restore the state
            // the button had BEFORE the user clicked it.
            //
            // TB_GETSTYLE takes an INDEX while TB_ISBUTTONCHECKED takes a
            // command id — the two are deliberately not interchangeable.
            const LRESULT bs = ::SendMessageW(hwnd, TB_GETSTYLE, (WPARAM)idx, 0);
            if ((bs & (BTNS_CHECK | BTNS_CHECKGROUP)) != 0) {
                buttons[idx].checked =
                    ::SendMessageW(hwnd, TB_ISBUTTONCHECKED, (WPARAM)CmdId(idx), 0) != 0;
                // The model now matches the native row (the control
                // toggled itself), so the snapshot has to follow —
                // otherwise the next sync would see a "change" and
                // rebuild the whole row, undoing the user's click.
                buttonsPushed_ = Signature();
            }
            if (!buttons[idx].onClick.empty()) {
                ClickEvent ev; ev.sender = this;
                // Same as for a Button: a WM_COMMAND carries no modifier state,
                // so the currently-held keys are the only source.
                ev.modifiers = detail::CurrentModifiers();
                DWORD mp = GetMessagePos();
                ev.screenPos.x = (double)(short)LOWORD(mp);
                ev.screenPos.y = (double)(short)HIWORD(mp);
                buttons[idx].onClick.emit(ev);
            }
            return 0;
        }
    }
    if (m == WM_NOTIFY) {
        NMHDR* nm = (NMHDR*)l;
        if (nm->hwndFrom == hwnd && nm->code == TBN_DROPDOWN) {
            NMTOOLBAR* nmtb = (NMTOOLBAR*)l;
            // iItem is the index of the button whose dropdown arrow was
            // clicked. Guard against a stale index (the model may have
            // changed between the click and the notification).
            int idx = nmtb->iItem;
            if (idx >= 0 && (size_t)idx < buttons.size() && !onDropdown.empty()) {
                SelectEvent ev; ev.sender = this; ev.index = idx;
                onDropdown.emit(ev);
                return 0;
            }
        }
    }
    return 1;
}

inline Size Statusbar_::OnMeasure(Size available) {
    applyDefaultGrow(0, 0);
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : std::max(100.0, available.w);
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : 20.0;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void Statusbar_::OnArrange(Rect final) { bounds_ = final; }
inline void Statusbar_::OnCreate(HWND parent, HINSTANCE hi) {
    hwnd = CreateWindowDip(0, STATUSCLASSNAMEW, nullptr,
        WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, bounds_, parent, hi);
    SyncParts();
}
inline void Statusbar_::SyncParts() {
    if (!hwnd) return;
    const int n = (int)parts.size();
    if (n <= 0) return;

    // SB_SETPARTS expects physical pixels, not user DIPs.
    // bounds_.w and parts[i].width are in user DIPs and need DPI scaling
    // before being passed to the native control. Without this, the same
    // configuration renders as different physical widths on 100%-DPI vs
    // 200%-DPI monitors.
    //
    // SB_SETPARTS takes an array of n+1 RIGHT EDGES, not widths:
    //
    //     { 100, 250, -1 }
    //
    // means "part 0 ends at x=100, part 1 ends at x=250, part 2 runs to
    // the right edge". The array is cumulative — the width of part i is
    // edges[i+1] - edges[i] — so the edges have to be built by ACCUMULATING
    // the declared widths.
    //
    // The old code wrote the distance from the right edge
    // (wPx - width) and used an equal-split formula for the middle parts,
    // neither of which is a right edge. With two parts the first one came
    // out as "window width minus 520" instead of 520, and with three or
    // more parts the boundaries were simply wrong.
    //
    // The last edge is -1, which is how Win32 is told "this part takes the
    // rest of the bar".
    const double s = detail::Scale();
    const int wPx = (int)std::lround(bounds_.w * s);
    std::vector<int> pp(n + 1);
    // The right edge is built in DIPs and converted ONCE, instead of converting
    // each part's width and adding up the results.
    //
    // SB_SETPARTS wants a cumulative boundary, so rounding per part carries
    // every part's rounding residue into all the boundaries after it. A bar of
    // five parts 72.5/88.5/64.5/96.5/55.5 DIPs wide is described by its author
    // as ending at 378 DIPs, but adding up lround(w * s) puts the last boundary
    // at 380 even at 100% DPI — the final part is 2 px narrower than declared
    // and its text runs into the separator. Accumulating `edgeDip` and rounding
    // the boundary keeps every part's error local to that one boundary, which
    // is the same rule detail::ToPx applies to every other layout rectangle.
    double edgeDip = 0.0;
    int edge = 0;
    for (int i = 0; i < n; ++i) {
        if (parts[i].width > 0) {
            // A declared width in DIPs — advance the edge by it.
            edgeDip += parts[i].width;
            edge = detail::DipToPx(edgeDip);
        } else if (i == n - 1) {
            // The last part with no declared width takes the rest.
            edge = -1;
        } else {
            // A part with no declared width that is NOT the last one:
            // give it an equal share of what is left, so the remaining
            // parts still have somewhere to go. This happens entirely in
            // pixels because it is a split of the leftover pixel budget.
            int rest = wPx - edge;
            int share = rest / (n - i);
            if (share < 1) share = 1;
            edge += share;
            // Keep the DIP cursor in step so a later declared width is
            // measured from where this share actually landed.
            edgeDip = s > 0.0 ? (double)edge / s : (double)edge;
        }
        pp[i] = edge;
    }
    pp[n] = -1;   // the right edge of the whole bar
    ::SendMessageW(hwnd, SB_SETPARTS, (WPARAM)n, (LPARAM)pp.data());

    // Push the part text too — user code that mutates parts[i].text after
    // construction (the common case) needs its edits to reach the HWND.
    for (int i = 0; i < n; ++i) {
        ::SendMessageW(hwnd, SB_SETTEXT, (WPARAM)i, (LPARAM)parts[i].text.c_str());
        // The icon is pushed every time, including the "no icon" case.
        // SB_SETICON with a null handle REMOVES the icon, so skipping the
        // call when the model says "no icon" would leave the previous
        // icon on screen — the model and the control would disagree.
        HICON hi = (parts[i].icon == StockIcon::None)
            ? nullptr
            : detail::StockIconHandle(parts[i].icon);
        ::SendMessageW(hwnd, SB_SETICON, (WPARAM)i, (LPARAM)hi);
    }
}
inline void Statusbar_::OnSync() {
    if (!hwnd) return;
    SyncPosAndEnable();
    // Re-issue SB_SETPARTS on resize/DPI change so the part boundaries
    // track the new width and DPI scale.
    SyncParts();
}

inline Size Rebar_::OnMeasure(Size available) {
    applyDefaultGrow(0, 0);
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : std::max(100.0, available.w);
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : 56.0;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void Rebar_::OnArrange(Rect final) { bounds_ = final; }
inline void Rebar_::OnCreate(HWND parent, HINSTANCE hi) {
    // NOTE: no RBS_AUTOSIZE here.
    //
    // RBS_AUTOSIZE makes the rebar size ITSELF to the height of its bands
    // — which is a chicken-and-egg problem: a rebar with no bands yet
    // has height 0, and RB_INSERTBAND REFUSES to insert a band into a
    // rebar that has no room for it. So the insert fails, no band ever
    // gets in, and the rebar stays 0 pixels tall and completely empty.
    //
    // Measured: with RBS_AUTOSIZE the sample's two bands (a Toolbar and
    // a Label) produced RB_GETBANDCOUNT == 0 and a 2087x0 window.
    //
    // The SDK manages the rebar's height itself — the rebar is a pinned
    // overlay at the top of the window, sized by fixedHeight or by the
    // 56-DIP default — so the native control must keep the height it is
    // given instead of overriding it.
    hwnd = CreateWindowDip(0, REBARCLASSNAMEW, nullptr,
        WS_CHILD | WS_VISIBLE | CCS_TOP | CCS_NODIVIDER, bounds_, parent, hi);
    detail::UseModernVisualStyle(hwnd);
    // The rebar owns its band children, so it has to answer the
    // WM_CTLCOLOR* messages they send it.
    detail::InstallNotifyForwarder(hwnd);
    REBARINFO ri{}; ri.cbSize = sizeof(ri);
    ::SendMessageW(hwnd, RB_SETBARINFO, 0, (LPARAM)&ri);
    // Bands are children of the Rebar (hwnd), not the top-level window
    // (parent). This makes RB_INSERTBAND work correctly and lets
    // TabControl's body-hide pass find and hide them.
    //
    // The CHILD WINDOWS are created here, but the native bands are
    // inserted later — in OnSync, once the rebar has a real size.
    //
    // RB_INSERTBAND on a rebar that is still 0x0 (which is the case
    // during the creation pass: bounds_ is {0,0,0,0} until the layout
    // runs) FAILS. The call returns 0 and RB_GETBANDCOUNT stays 0, so
    // the rebar renders as an empty strip and every band the user
    // declared is simply gone — with no error anywhere.
    //
    // Win32 needs room to lay a band out, and a band with no room is
    // rejected outright. Inserting the bands once the control has been
    // given its real size makes the insert succeed.
    for (auto& band : bands) {
        if (!band.child) continue;
        detail::CreateSubtree(band.child.get(), hwnd, hi);
    }
}

// Bring the native bands in line with the model.
//
// `bands` is a PUBLIC vector, so a caller can replace it wholesale. It
// used to be a write-only field: `inserted_` only ever counted FORWARD,
// so a replaced band list left the native rebar showing the OLD bands and
// the new ones were never inserted at all.
//
// The native rebar can insert and delete bands but cannot REORDER them
// and cannot change a band's child, so the sync is a diff:
//
//   * a band whose (title, child) is unchanged keeps its native band;
//   * a band that is new is inserted;
//   * a band that is gone is deleted;
//   * a band that MOVED is deleted and re-inserted at its new index.
//
// The comparison is by (title, child): the title is what the gripper
// shows, and the child is the band itself. The sizes are NOT part of the
// identity, so changing a band's width does not throw the band away.
inline void Rebar_::SyncBands() {
    if (!hwnd) return;
    const std::vector<BandSignature> sig = Signature();
    const int nativeCount = (int)::SendMessageW(hwnd, RB_GETBANDCOUNT, 0, 0);
    // Nothing to do when the model and the native control agree.
    if (sig == bandsPushed_ && nativeCount == (int)bands.size()) return;

    // The native band count is the starting point. It can be larger than
    // the model's band count (a band was removed) or smaller (a band was
    // added).
    //
    // Rebuild from the model, keeping the native bands that did not move.
    //
    // The simplest correct approach is to work out the longest common
    // prefix and the longest common suffix of the pushed and the current
    // signature lists, and rebuild only the middle. Everything outside the
    // middle keeps its native band, so a band that did not change is never
    // destroyed — and destroying it would destroy its CHILD WINDOW too,
    // because the child is parented to the rebar.
    size_t prefix = 0;
    while (prefix < sig.size() && prefix < bandsPushed_.size() &&
           sig[prefix] == bandsPushed_[prefix]) {
        ++prefix;
    }
    size_t suffix = 0;
    while (suffix < sig.size() - prefix &&
           suffix < bandsPushed_.size() - prefix &&
           sig[sig.size() - 1 - suffix] == bandsPushed_[bandsPushed_.size() - 1 - suffix]) {
        ++suffix;
    }
    // The bands in the middle are gone: delete their native bands.
    //
    // The deletion runs from the BACK, so the index of a band that is still
    // to be deleted does not shift when an earlier one goes. Going from the
    // front deleted the WRONG bands: removing three native bands deleted
    // the ones at indices 0, 1 and 2 of a SHRINKING list — which is the
    // band at 0 twice and the band at 1 — leaving the last band in place.
    //
    // RB_DELETEBAND removes the BAND but leaves the band's CHILD WINDOW
    // alone: the child is parented to the rebar, not to the band, so
    // deleting the band does not destroy it. The window then survives as
    // an orphan — still in the window tree, still on screen, floating over
    // whatever replaced the band.
    //
    // So the removed children's windows are destroyed explicitly. They are
    // recorded at the last push (bandChildWindows_), and only the ones
    // that are still children of THIS rebar are destroyed (a handle can
    // have been recycled by Windows, and destroying a recycled handle
    // would take an unrelated window with it).
    const int oldMiddle = (int)(bandsPushed_.size() - prefix - suffix);
    for (int i = oldMiddle - 1; i >= 0; --i) {
        const int at = (int)prefix + i;
        if (at < (int)bandChildWindows_.size()) {
            for (HWND wh : bandChildWindows_[(size_t)at]) {
                if (!wh || !IsWindow(wh)) continue;
                if (::GetParent(wh) != hwnd) continue;
                ::DestroyWindow(wh);
            }
        }
        if (at < nativeCount) {
            ::SendMessageW(hwnd, RB_DELETEBAND, (WPARAM)at, 0);
        }
    }
    // The recorded windows are re-indexed to follow the model: the
    // unchanged prefix and suffix keep their records, the new middle gets
    // fresh ones.
    //
    // (Rebuilding the whole vector instead would lose the records of the
    // bands that did NOT change — and those are exactly the ones whose
    // windows would then be orphaned when they are removed later.)
    {
        std::vector<std::vector<HWND>> nextWindows(bands.size());
        for (size_t i = 0; i < prefix && i < bandChildWindows_.size(); ++i) {
            nextWindows[i] = bandChildWindows_[i];
        }
        for (size_t i = 0; i < suffix; ++i) {
            const size_t from = bandsPushed_.size() - suffix + i;
            const size_t to   = sig.size() - suffix + i;
            if (from < bandChildWindows_.size() && to < nextWindows.size()) {
                nextWindows[to] = bandChildWindows_[from];
            }
        }
        bandChildWindows_ = std::move(nextWindows);
    }
    // The bands in the middle are new: insert them at their place.
    for (size_t i = prefix; i < sig.size() - suffix; ++i) {
        RebarBand& band = bands[i];
        // A band with no child still needs a native band (it is a spacer
        // with a title), but REBARBANDINFO needs a child window to host.
        // A band without a child is skipped — there is nothing to show.
        if (!band.child) continue;
        Widget* b = band.child.get();
        if (!b->hwnd) {
            // The child's window does not exist yet (the band was added
            // after the rebar was created). Create it now, parented to the
            // rebar — the same host OnCreate uses.
            Application* app = detail::g_currentApp;
            detail::CreateSubtree(b, hwnd, app ? app->hInst : nullptr);
            if (!b->hwnd) continue;
            // A window created here is a BLANK SLATE: no font, no
            // event-forwarding subclass, no tooltip. The creation pass
            // (createAll) applies those, but it only runs once, at
            // WM_CREATE time — so a band child created later never got
            // them. See the same note in detail::RefreshBodyWindows.
            if (app) app->setupRecreatedWidget(b);
        }
        REBARBANDINFO rb{}; rb.cbSize = sizeof(rb);
        rb.fMask = RBBIM_STYLE | RBBIM_CHILD | RBBIM_CHILDSIZE | RBBIM_SIZE | RBBIM_TEXT;
        rb.fStyle = RBBS_CHILDEDGE | RBBS_GRIPPERALWAYS;
        rb.hwndChild = b->hwnd;
        // Per-band sizes come from RebarBand, falling back to the
        // defaults 200 / 24 / 400.
        //
        // REBARBANDINFO's cxMinChild / cyMinChild / cx are in
        // PHYSICAL pixels, while RebarBand expresses them in DIPs
        // like every other size in the SDK — so they are converted
        // on the way out. Passing the raw DIP value would make
        // every band half as wide on a 200%-DPI display.
        rb.cxMinChild = detail::DipToPx(band.minWidth  > 0 ? band.minWidth  : 200);
        rb.cyMinChild = detail::DipToPx(band.minHeight > 0 ? band.minHeight : 24);
        rb.cx        = detail::DipToPx(band.initialCx > 0 ? band.initialCx : 400);
        // Per-band title. If the user didn't set one, fall back to
        // "Band N" so it's still descriptive — never L"" which
        // RBS_UNDOC_CHEVRON-styles would render as an ugly blank
        // gripper.
        std::wstring titleText = band.title;
        if (titleText.empty()) titleText = L"Band";
        rb.lpText = (LPWSTR)titleText.c_str();
        ::SendMessageW(hwnd, RB_INSERTBAND, (WPARAM)(INT_PTR)i, (LPARAM)&rb);
        // Record the windows the band's child owns, so they can be
        // destroyed when the band is removed.
        bandChildWindows_[i].clear();
        detail::CollectSubtreeWindows(b, bandChildWindows_[i]);
    }
    bandsPushed_ = sig;
}
inline void Rebar_::OnSync() {
    SyncPosAndEnable();
    if (!hwnd) return;
    // Bring the native bands in line with the model.
    //
    // The bands go in here, not in OnCreate: by now the rebar has been
    // given its real size, which is what RB_INSERTBAND needs to accept a
    // band. See the note in OnCreate.
    //
    // This is also what makes `bands` (a PUBLIC vector) reach the native
    // control when it is replaced wholesale.
    SyncBands();
    SyncBandChildBounds();
}

// Mirror the rectangle the NATIVE rebar gave each band child into the widget
// tree.
//
// A band child's geometry is decided by the rebar control (gripper width,
// band padding, row height on a wrapped rebar), not by the SDK layout. But the
// child is also a Widget, and the sync walk reaches it through
// Rebar::bands -> OnSync -> SyncPosAndEnable -> SetWindowPosDip(hwnd,
// bounds_). Nothing ever WROTE bounds_ for a band child: layoutRoot hands body
// tasks to GroupBox / TabControl / Pager but not to Rebar, and
// Rebar_::OnArrange only stores the rebar's own rect.
//
// So bounds_ stayed {0,0,0,0} and every sync pass collapsed the band child to
// the rebar's origin at 1x1 px — the rebar then had a band with an invisible
// child in it. Measured: a Label in a band ended up 2x2 at the rebar's
// top-left, while the native band reported 865x32 for it.
//
// Reading the real rect back makes the two agree without second-guessing the
// control: the child's own OnSync then re-applies exactly the rectangle the
// rebar chose, so a sync pass is idempotent instead of destructive. It also
// gives a band child that is a CONTAINER (a VStack, say) a correct bounds_, so
// its own children are positioned relative to the band rather than to (0,0).
void Rebar_::SyncBandChildBounds() {
    if (!hwnd) return;
    for (auto& band : bands) {
        if (!band.child || !band.child->hwnd) continue;
        RECT r{};
        if (!::GetWindowRect(band.child->hwnd, &r)) continue;
        // GetWindowRect is in screen coordinates; the widget tree — like
        // SetWindowPos on a child — works in the host's client coordinates.
        ::MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<POINT*>(&r), 2);
        band.child->bounds_ = Rect{
            detail::PxToDip((double)r.left),
            detail::PxToDip((double)r.top),
            detail::PxToDip((double)(r.right - r.left)),
            detail::PxToDip((double)(r.bottom - r.top))
        };
    }
}

// Defined out of line because it needs detail::CreateSubtree, which is
// declared further down the header.
inline int Rebar_::AddBand(std::unique_ptr<Widget> child, const std::wstring& title) {
    if (!child) return -1;
    RebarBand b;
    b.child  = std::move(child);
    b.title  = title;
    bands.push_back(std::move(b));
    const int idx = (int)bands.size() - 1;
    // A band added while the rebar is already on screen has to be pushed
    // into the native control right away — the next sync pass would do it
    // too, but until then the band would exist in the model and nowhere
    // on screen, and the child widget would have no native window at all.
    if (hwnd) {
        Widget* c = bands[(size_t)idx].child.get();
        if (c && !c->hwnd) {
            Application* app = detail::g_currentApp;
            detail::CreateSubtree(c, hwnd, app ? app->hInst : nullptr);
            // A window created here is a BLANK SLATE: no font, no
            // event-forwarding subclass, no tooltip. The creation pass
            // (createAll) applies those, but it only runs once, at
            // WM_CREATE time — so a band child created later never got
            // them. See the same note in detail::RefreshBodyWindows.
            if (app && c->hwnd) app->setupRecreatedWidget(c);
        }
        SyncBands();
    }
    return idx;
}

inline Size Pager_::OnMeasure(Size available) {
    applyDefaultGrow(0, 0);
    prefW_ = std::max(100.0, available.w);
    prefH_ = 48;
    // Respect explicit fixedHeight / fixedWidth so callers can
    // constrain the viewport to a specific size. Without this the Pager
    // always claims a 48 DIP-tall, full-width rect, even when the host
    // layout wants something else (and the user ends up with a non-
    // scrollable viewport that never scrolls because the body fits).
    if (fixedWidthDip() > 0) prefW_ = fixedWidthDip();
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();

    // The CONTENT is measured here.
    //
    // It used to never be measured at all: the Pager reported a hard-coded
    // 48-DIP height and the content was only ever ARRANGED (by
    // Application::layoutRoot's body pass). So the content's own size was
    // never known, and the pager's scroll position — which is derived from
    // the content's measured extent (see SendPagerPos) — had nothing to
    // report.
    //
    // The content is measured against the CONTENT box (the pager's own box
    // minus its chrome), which is the box the body pass arranges it into.
    if (content) {
        // Measured through the shared helper, so the content is measured
        // ONCE per box — the body-task pass in layoutRoot measures it
        // again only if the box it is arranged into is different.
        detail::MeasureBodyInBox(content.get(), { std::max(1.0, prefW_),
                                                  std::max(1.0, prefH_) });
        // The content's natural size is what the pager scrolls over. It is
        // recorded on the widget so SendPagerPos can report it.
        contentSize_ = Size{ content->prefW_, content->prefH_ };
    }

    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
// OnArrange is defined further down (after OnCreate) so that the
// content-aware measure/arrange logic isn't split across two places.
inline void Pager_::OnCreate(HWND parent, HINSTANCE hi) {
    hwnd = CreateWindowDip(0, WC_PAGESCROLLERW, nullptr,
        WS_CHILD | WS_VISIBLE | (horizontal ? PGS_HORZ : PGS_VERT), bounds_, parent, hi);
    // The pager owns its content, so it has to answer the WM_CTLCOLOR*
    // messages they send it.
    detail::InstallNotifyForwarder(hwnd);
    detail::CreateSubtree(content.get(), hwnd, hi);
    // Record the windows the content owns, so a content REPLACED at
    // runtime can have its old windows destroyed. See
    // detail::RefreshBodyWindows.
    contentWindows_.body = content.get();
    contentWindows_.host = hwnd;
    contentWindows_.wins.clear();
    detail::CollectSubtreeWindows(content.get(), contentWindows_.wins);
    // Tell the pager where the content is.
    //
    // A pager control does NOT show its child windows until it is given a
    // scroll position: the documented contract is that the parent sends
    // PGM_SETPOS with the scroll offset, and only then does the pager
    // position and reveal the children.
    //
    // Without this message the pager stays an empty frame — the child
    // windows exist and are even moved to the right coordinates by the
    // SDK's own sync pass, but the pager never displays them, so the
    // content is simply invisible.
    //
    // The SDK does not implement the pager's scroll-coordinate model (the
    // content is laid out as a plain frame that fills the pager), so the
    // position it reports is the neutral one: the content's own size, so
    // the pager shows it from its top-left corner.
    SendPagerPos();
}

// Report the content's position to the pager control.
//
// The pager's coordinate space is "scroll offset -> content extent". The
// SDK lays the content out as a simple frame that fills the pager, so the
// offset is (0,0) and the extent is the content's measured size.
inline void Pager_::SendPagerPos() {
    if (!hwnd) return;
    RECT client{}; GetClientRect(hwnd, &client);
    const int cw = client.right - client.left;
    const int ch = client.bottom - client.top;
    // The content's own size, in the pager's scroll units. When the
    // content has not been measured yet, fall back to the client size so
    // the pager still has a sane extent.
    int cwContent = cw, chContent = ch;
    if (content) {
        // The content's own size, in the pager's scroll units.
        //
        // The pager compares these against the client size to decide whether
        // it has to offer scrolling, so the number has to be the SAME number
        // the layout used when it sized the content — otherwise the pager
        // thinks the content is a pixel wider than the frame it was given and
        // offers a scrollbar for a page that fits.
        //
        // detail::ToPx is the rule the layout uses (it rounds the edges, not
        // the size), so the content's extent is measured the same way here.
        // Falling back to the client size when the content has not been
        // measured yet keeps the pager sane.
        if (content->prefW_ > 0) cwContent = detail::ToPx(Rect{ 0, 0, content->prefW_, 1 }).w;
        if (content->prefH_ > 0) chContent = detail::ToPx(Rect{ 0, 0, 1, content->prefH_ }).h;
    }
    PAGERPOS pos{};
    pos.cbSize   = sizeof(pos);
    pos.pos.x    = 0;
    pos.pos.y    = 0;
    pos.cx       = std::max(cw, cwContent);
    pos.cy       = std::max(ch, chContent);
    ::SendMessageW(hwnd, PGM_SETPOS, 0, (LPARAM)&pos);
}
// Pager's content widgets need to be measured/arranged inside the
// Pager's bounds AND those bounds need to be propagated to their
// position via SetWindowPos. Without this, content widgets stayed at
// their initial (0,0) SetWindowPos from creation — invisible (because
// (0,0) might be outside the client area) or stacked at the top-left.
inline void Pager_::OnArrange(Rect final) {
    bounds_ = final;
    // The content is laid out by Application::layoutRoot's container-body pass,
    // which owns the content rect for every body-owning container.
    //
    // This function used to ALSO measure and arrange `content` here, and the
    // comment above the Pager branch in layoutRoot claimed it did not — so both
    // passes ran, the second overwriting the first. The rects happened to be
    // identical, which is why nothing looked wrong, but it meant every Pager
    // content subtree was measured twice per frame. Keeping ONE authority (the
    // body pass) makes the invariant the comment states actually true.
}
inline void Pager_::OnSync() {
    if (!hwnd) return;
    SyncPosAndEnable();
    // PGS_HORZ / PGS_VERT is a creation-time style bit, and it decides
    // which axis the pager scrolls on — so `horizontal` used to be a
    // write-only field: assigning it after construction left the pager
    // scrolling the way it was created.
    //
    // It CANNOT be pushed with a style rewrite: the pager control
    // re-asserts its own style when it sees WM_STYLECHANGED, so the
    // SetWindowLongW is silently undone. The only way to change the axis
    // is to create the control again — see detail::RecreateWidget.
    {
        const DWORD cur = detail::WindowStyle(hwnd);
        const bool isHorz = (cur & PGS_HORZ) != 0;
        if (isHorz != horizontal) {
            // The pager OWNS its content: the content widgets are children
            // of the pager's window, so they die with it. Their stale
            // HWNDs have to be cleared, or the creation path would skip
            // them and the new pager would come up empty.
            if (detail::RecreateWidget(*this, parentHwnd,
                                        detail::g_currentApp ? detail::g_currentApp->hInst : nullptr,
                                        [this] {
                                            if (!content) return;
                                            detail::WalkDeep(content.get(), [](Widget& cw) {
                                                cw.hwnd = nullptr;
                                            });
                                        })) {
                return;    // OnCreate rebuilt the content subtree
            }
            // The rebuild failed — fall through and keep the old window.
        }
    }
    // The content is NOT synced from here.
    //
    // WalkDeepSync (the OnSync walk) already descends into Pager::content,
    // so walking it here too ran every content widget's OnSync twice per
    // frame. The old comment claimed WalkDeep did not recurse into
    // `content`; it does — see detail::WalkDeep.
    //
    // Bring the content's windows in line with the content.
    //
    // `content` is a PUBLIC field, so it can be replaced at runtime. The
    // creation pass only runs once, so a content assigned later has no
    // native window at all and never appears; and the OLD content's
    // windows survive the replacement as orphans, still on screen.
    detail::RefreshBodyWindows(contentWindows_, content.get(), hwnd,
                                detail::g_currentApp ? detail::g_currentApp->hInst : nullptr,
                                this);
    //
    // Re-report the position: the pager decides whether its children are
    // visible from this message, so it has to be sent again whenever the
    // pager was resized.
    SendPagerPos();
}

inline Size Animate_::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : 200;
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : 80;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void Animate_::OnArrange(Rect final) { bounds_ = final; }
inline void Animate_::OnCreate(HWND parent, HINSTANCE hi) {
      // ACS_AUTOPLAY is conditional: setting autoPlay=false means no
      // autostart.
      DWORD style = WS_CHILD | WS_VISIBLE;
    if (autoPlay) style |= ACS_AUTOPLAY;
    hwnd = CreateWindowDip(0, ANIMATE_CLASS, nullptr, style, bounds_, parent, hi);
    if (!filePath.empty()) {
        Animate_Open(hwnd, filePath.c_str());
        openedPath_ = filePath;
    }
    if (autoPlay) Animate_Play(hwnd, 0, -1, -1);
}
inline void Animate_::OnSync() {
    if (!hwnd) return;
    SyncPosAndEnable();
    // `filePath` is part of the model, so it has to be pushed here too.
    //
    // It used to be read once, at creation. Assigning a different path
    // after the widget existed left the control playing the OLD clip —
    // a write-only field.
    //
    // Re-opening is only done when the path actually changed: Animate_Open
    // resets the control, so doing it on every sync pass would restart the
    // animation on every layout pass (resize, DPI change, tab switch).
    if (filePath != openedPath_) {
        // Opening an empty path closes the current clip (Animate_Open with
        // NULL is Animate_Close), so an empty filePath clears the control
        // rather than leaving the old animation running.
        if (filePath.empty()) {
            Animate_Open(hwnd, nullptr);
        } else {
            Animate_Open(hwnd, filePath.c_str());
        }
        openedPath_ = filePath;
        // The new clip starts at frame 0, so the autoplay state has to be
        // re-asserted — otherwise a control that was autoplaying silently
        // stops after a path change.
        if (autoPlay) { Animate_Play(hwnd, 0, -1, -1); playingApplied_ = true; }
        else          { playingApplied_ = false; }
    }
    // `autoPlay` itself is a public, mutable field, and ACS_AUTOPLAY is a
    // creation-time style bit with no message behind it — so flipping the
    // field after construction left the control stopped.
    //
    // The style bit alone is not enough: ACS_AUTOPLAY tells the control to
    // start when a clip is opened, but it does not start a clip that is
    // already open. So the play/stop call has to follow the style change.
    if (autoPlay != playingApplied_) {
        detail::ApplyStyleBits(hwnd, ACS_AUTOPLAY, autoPlay ? ACS_AUTOPLAY : 0);
        if (autoPlay) Animate_Play(hwnd, 0, -1, -1);
        else          Animate_Stop(hwnd);
        playingApplied_ = autoPlay;
    }
}

// ───────────────────── RichEdit ─────────────────────

inline Size RichEdit_::OnMeasure([[maybe_unused]] Size available) {
    applyDefaultGrow(0, 0);
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : 300;
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : 190;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void RichEdit_::OnArrange(Rect final) { bounds_ = final; }
inline void RichEdit_::OnCreate(HWND parent, HINSTANCE hi) {
    // Use RICHEDIT50W (MsftEdit) if msftedit.dll was
    // loaded by the Application constructor. If LoadLibraryW failed (e.g.
    // on Windows Server Core / stripped environments) we fall back to the
    // standard EDIT class, but formatting runs (bold/italic/underline)
    // will silently do nothing — the text appears plain. In practice on
    // any standard Windows 10/11 desktop, msftedit.dll is always present.
    Application* app = detail::g_currentApp;
    HMODULE hRich = app ? app->hRichEditModule : nullptr;
    // Always try to load msftedit.dll if not yet loaded — some EXEs
    // may create RichEdit before the Application ctor ran, or on older
    // Windows versions where the DLL was pre-loaded by another component.
    if (!hRich) {
        hRich = GetModuleHandleW(L"msftedit.dll");
        // If still null, load it now (deferred load is fine — this is
        // the first RichEdit being created in this process lifetime).
        if (!hRich) hRich = LoadLibraryW(L"msftedit.dll");
    }
    LPCWSTR cls = hRich ? MSFTEDIT_CLASS : L"EDIT";
    // Falling back to L"EDIT" makes a RichEdit behave like a plain Edit —
    // text appears without formatting and the caller gets zero diagnostic.
    // Surface this loudly: warn via DbgLog, and if there's any custom run
    // configured, also assert in debug builds so the failure is impossible
    // to ship without noticing.
    if (!hRich) {
        DbgLog(L"RichEdit: msftedit.dll NOT loaded — falling back to plain EDIT (formatting runs will be IGNORED)");
#ifndef NDEBUG
        if (!runs.empty()) {
            assert(false && "RichEdit fallback to plain EDIT will ignore formatting; msftedit.dll should always be present on Windows 10/11.");
        }
#endif
    }
    DWORD style = WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_NOHIDESEL;
    if (readOnly) style |= ES_READONLY;
hwnd = CreateWindowDip(WS_EX_CLIENTEDGE, cls, text.c_str(), style, bounds_, parent, hi);
// Formatting runs are applied in OnSync, not here. At OnCreate time
// `bounds_` is still (0,0,0,0) and the freshly-created RichEdit hasn't
// laid out its first line yet, so EM_SETCHARFORMAT against an
// empty/range-less buffer silently no-ops the b/i/u attributes. They
// come back once the control has a real size and its document has been
// parsed (which is what OnSync implies).
}
inline void RichEdit_::OnSync() {
    SyncPosAndEnable();
    if (!hwnd) return;
    // Mirror model -> native text.
    //
    // This is the same mirror `Edit::OnSync` performs, with the same
    // `applyingModel` guard: SetWindowTextW replaces the whole text and
    // drops the caret, so a sync running mid-echo must not rewrite the
    // control.
    //
    // Without this, `text` was write-only: assigning it after the widget
    // existed left the native control showing the old text. Measured:
    //
    //     rich->text = L"hello rich";  sync
    //     model "hello rich"   native ""
    //
    // The text goes out BEFORE the runs below: the run-application is
    // keyed on the text length, so a changed text invalidates the cache
    // and the runs are re-applied onto the new content.
    if (!applyingModel) {
        if (detail::WindowCaption(hwnd) != text) SetWindowTextW(hwnd, text.c_str());
    }
    // `readOnly` is part of the model too. ES_READONLY is a creation-time
    // style bit that cannot be flipped with SetWindowLong, but
    // EM_SETREADONLY toggles the same behaviour at runtime — the same
    // push `Edit::OnSync` performs.
    {
        const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
        const bool nativeRO = (style & ES_READONLY) != 0;
        if (nativeRO != readOnly) {
            ::SendMessageW(hwnd, EM_SETREADONLY, readOnly ? TRUE : FALSE, 0);
        }
    }
    // Apply `runs` formatting. Until the control has a real non-zero size,
    // EM_SETCHARFORMAT against the empty/unparsed buffer silently no-ops
    // the b/i/u attributes — so we wait until bounds_ is settled.
    //
    // The runs are re-applied when EITHER the model changed OR the text
    // changed under them:
    //
    //   * the model changed — the caller reassigned `runs` (bold off, a new
    //     underline, a different font). The old condition keyed on the text
    //     length alone, so a formatting-only change was never pushed and
    //     `runs` was a write-only field;
    //   * the text changed — the user edited the control in place, which
    //     bumps `text` (and its length) without touching `runs`.
    bool mustApplyRuns = bounds_.w > 0 && bounds_.h > 0
        && !runs.empty()
        && (runs != runsPushed_ || runsAppliedForTextLen_ != text.size() || !runsApplied_);
    if (mustApplyRuns) {
        // Clear the formatting of the whole text first, so the new runs are
        // applied onto a clean base. Without this a run that shrank or lost
        // its attributes would keep the old ones (a bold run that is now
        // plain would stay bold).
        if (runs != runsPushed_ && runsApplied_) {
            CHARRANGE whole{ 0, (LONG)text.size() };
            ::SendMessageW(hwnd, EM_EXSETSEL, 0, (LPARAM)&whole);
            CHARFORMAT2W clear{};
            clear.cbSize = sizeof(clear);
            clear.dwMask = CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_FACE | CFM_SIZE;
            clear.dwEffects = 0;
            clear.yHeight = 0;
            clear.szFaceName[0] = L'\0';
            ::SendMessageW(hwnd, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&clear);
        }
        for (const auto& r : runs) {
            if (r.end <= r.start) continue;
            int s = std::max(0, r.start);
            int e = std::min((int)text.size(), r.end);
            if (e <= s) continue;
            ::SendMessageW(hwnd, EM_SETSEL, (WPARAM)s, (LPARAM)e);
            CHARFORMAT2W cf{}; cf.cbSize = sizeof(cf);
            DWORD mask = 0, effects = 0;
            if (r.bold)      { mask |= CFM_BOLD;      effects |= CFE_BOLD; }
            if (r.italic)    { mask |= CFM_ITALIC;    effects |= CFE_ITALIC; }
            if (r.underline) { mask |= CFM_UNDERLINE; effects |= CFE_UNDERLINE; }
            if (!r.fontName.empty()) mask |= CFM_FACE;
            if (r.fontSize > 0)      mask |= CFM_SIZE;
            cf.dwMask = mask;
            cf.dwEffects = effects;
            if (!r.fontName.empty()) {
                wcsncpy_s(cf.szFaceName, r.fontName.c_str(), _TRUNCATE);
            }
            if (r.fontSize > 0) cf.yHeight = r.fontSize;
            ::SendMessageW(hwnd, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        }
        ::SendMessageW(hwnd, EM_SETSEL, 0, 0);
        runsPushed_ = runs;
        runsApplied_ = true;
        runsAppliedForTextLen_ = text.size();
    }
    // Tell anyone who's listening that buffered content can now be flushed.
    // This is what `EventLog` uses to render pre-show lines.
    if (!readyEmitted_ && bounds_.w > 0 && bounds_.h > 0) {
        readyEmitted_ = true;
        ChangeEvent ev; ev.sender = this; onReady.emit(ev);
    }
}
inline LRESULT RichEdit_::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY) {
        NMHDR* nm = (NMHDR*)l;
        // EN_LINK — fires when user clicks on text that was formatted with CFE_LINK.
        if (nm->hwndFrom == hwnd && nm->code == EN_LINK) {
            ENLINK* el = (ENLINK*)l;
            if (el->msg == WM_LBUTTONUP) {
                int start = el->chrg.cpMin, end = el->chrg.cpMax;
                std::wstring url; url.resize(end - start + 1);
                TEXTRANGEW tr{ el->chrg, url.data() };
                ::SendMessageW(hwnd, EM_GETTEXTRANGE, 0, (LPARAM)&tr);
                url.pop_back();
                { ChangeEvent ev; ev.sender = this; onLinkClick.emit(ev); }
            }
            return 0;
        }
    }
    if (m == WM_COMMAND && HIWORD(w) == EN_CHANGE && (HWND)l == hwnd) {
        std::wstring buf = detail::WindowCaption(hwnd);
        if (buf != text) {
            text = std::move(buf);
            // Propagate to the bound Observable BEFORE emitting onChange,
            // so the observer's callback reads the up-to-date value —
            // the same ordering `Edit` uses.
            //
            // The write-back is guarded by `applyingModel` for the same
            // reason as in `Edit`: the model's echo comes back as a
            // watcher that calls SetText(), and SetText() replaces the
            // whole control text — which drops the caret position and
            // the selection. Without the guard the caret jumped back to
            // the start of the field after every keystroke.
            if (bindText) {
                applyingModel = true;
                bindText->set(text);
                applyingModel = false;
            }
            { ChangeEvent ev; ev.sender = this; onChange.emit(ev); }
        }
        return 0;
    }
    return 1;
}

// ───────────────────── MenuBar ─────────────────────

inline Size MenuBar_::OnMeasure(Size available) {
    applyDefaultGrow(0, 0);
    prefW_ = std::max(100.0, available.w);
    prefH_ = 0;
    minW_ = prefW_; minH_ = 0;
    return { prefW_, 0 };
}
inline void MenuBar_::OnArrange(Rect final) { bounds_ = final; }
inline void MenuBar_::OnCreate(HWND parent, [[maybe_unused]] HINSTANCE hi) {
    // The menu lives on the TOP-LEVEL window, not on a child control, so
    // the MenuBar widget itself has no HWND of its own.
    //
    // `menuParent_` records where the menu was installed, so a later
    // rebuild can put it back in the same place.
    menuParent_ = parent;
    RebuildMenu();
    menuSignature_ = Signature();
}

// Build the native menu from the model and install it.
//
// Split out of OnCreate so the SAME code can run again when the model
// changes: `menus` is a public, mutable field, and the menu used to be
// built exactly once, so assigning to it after construction did
// nothing — a write-only field.
void MenuBar_::RebuildMenu() {
    if (!menuParent_) return;

    // The old menu has to go first, or the window would keep showing it.
    // DestroyMenu also destroys the popup submenus it owns.
    if (HMENU old = ::GetMenu(menuParent_)) {
        ::SetMenu(menuParent_, nullptr);
        ::DestroyMenu(old);
    }

    HMENU hMenu = CreateMenu();
    for (size_t i = 0; i < menus.size(); ++i) {
        HMENU hSub = CreatePopupMenu();
        for (size_t j = 0; j < menus[i].items.size(); ++j) {
            // kindId returns -1 for an item outside the addressable id
            // space. Appending it with that id would create an item whose
            // command never matches anything the dispatcher knows, so the
            // item is skipped and reported instead of silently going dead.
            const int id = kindId((int)i, (int)j);
            if (id < 0) {
                wchar_t b[160];
                swprintf(b, 160,
                         L"  MenuBar: item %zu of menu %zu is outside the "
                         L"addressable id space and was not created",
                         j, i);
                DbgLog(b);
                continue;
            }
            AppendMenuW(hSub, MF_STRING, (UINT)id, menus[i].items[j].text.c_str());
        }
        AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hSub, menus[i].text.c_str());
    }
    ::SetMenu(menuParent_, hMenu);
    ::DrawMenuBar(menuParent_);
}

inline void MenuBar_::OnSync() {
    // Rebuild the menu when the model changed.
    //
    // The model is compared by CONTENT, not by identity: the caller
    // usually assigns a fresh vector, so the same menu would look
    // "changed" every pass and the menu would be rebuilt (and flicker)
    // on every layout.
    //
    // The comparison covers the text of every menu and every item — the
    // text is what the user sees, and what the id is derived from. The
    // item SIGNALS are not compared: the handler lives in the caller's
    // own closure, and the dispatch is by id, so the connection does not
    // depend on the native menu object.
    const MenuSignature sig = Signature();
    if (sig == menuSignature_) return;
    RebuildMenu();
    menuSignature_ = sig;
}

// A handful of widgets declare OnWin32Message in gui.hpp without a
// dedicated implementation here (they don't need to handle any custom
// message). Provide a default stub that forwards to the base class
// (which returns -1 to indicate "not handled").
inline LRESULT Progress::OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l)      { return Widget::OnWin32Message(h, m, w, l); }
inline LRESULT Statusbar_::OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l)    { return Widget::OnWin32Message(h, m, w, l); }
inline LRESULT Rebar_::OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l)        { return Widget::OnWin32Message(h, m, w, l); }
inline LRESULT Pager_::OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l)        { return Widget::OnWin32Message(h, m, w, l); }
inline LRESULT Animate_::OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l)      { return Widget::OnWin32Message(h, m, w, l); }
inline LRESULT MenuBar_::OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l)      { return Widget::OnWin32Message(h, m, w, l); }

} // namespace gui

#endif // GUI_HPP
