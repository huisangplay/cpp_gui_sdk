// gui.hpp — header-only modern C++ Win32 GUI SDK (single header).
// Includes gui_detail.hpp at the bottom which contains all the implementation.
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
// command line, and the README's documented build line does NOT pass it, so
// the header must establish the invariant itself — before <windows.h> is
// first pulled in. Defining it here (guarded) is correct for both MSVC and
// MinGW-w64 and is a no-op if the user already defined it.
//
// Note this must come AFTER any user-provided UNICODE/_UNICODE decision,
// hence the #ifndef guards: an explicit -DUNICODE=0 / -D_ANSI_CODEPAGE by
// the consumer still wins and we honour it.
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
// Every widget in this SDK can be configured two ways:
//
//   1. by assigning to its public fields, and
//   2. by handing it an `Options` struct.
//
// The second form exists because the fields are numerous and a long
// run of `w->x = ...` assignments is easy to get wrong (and impossible
// to share between two widgets). An `Options` struct is an aggregate,
// so it supports C++20 designated initializers:
//
//   gui::Button b{ gui::Button::Options{ .text = L"OK", .primary = true } };
//
// WHY THE WIDGETS THEMSELVES ARE NOT AGGREGATES
// ----------------------------------------------
// `Widget` owns virtual functions (OnMeasure / OnArrange / OnCreate /
// OnSync / OnWin32Message), and a class with virtual functions is NOT an
// aggregate in C++20. A derived widget therefore cannot be
// brace-initialized with designated initializers:
//
//   gui::Button b{ .text = L"OK" };      // DOES NOT COMPILE
//
// The `Options` struct is the supported replacement, and it is an
// aggregate precisely because it has no virtual functions.
//
// WHAT BELONGS IN AN `Options` STRUCT
// -----------------------------------
// An `Options` struct must stay a COPYABLE aggregate so it can be used
// with designated initializers. That rules out any field that owns a
// widget:
//
//   gui::GroupBox g{ gui::GroupBox::Options{ .title = L"Info" } };
//   g.body = std::make_unique<gui::VStack>();   // assigned after
//
// The same rule applies to `ScrollView_::body`, `Pager_::content`,
// `TabControl_::tabs`, `Rebar_::bands` and `RichEdit_::runs`. A widget
// that owns children therefore either has no `Options` struct at all
// (Rebar) or keeps its owned children out of it.
//
// AN `Options` STRUCT MUST NOT SHADOW A BASE-CLASS FIELD
// -------------------------------------------------------
// `Widget` already declares `fixedWidth` / `fixedHeight` as `int`. A
// derived widget that re-declares them (even with a different type)
// SHADOWS the base field: `Options::common.fixedWidth` is written to
// the base, but the derived `OnMeasure` reads the shadowing one — and
// the requested size is silently dropped. Always use the inherited
// field.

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
// Defined in gui_detail.hpp (it needs the current Application pointer);
// declared here because the widget structs below resolve their inherited
// spacing / padding through it.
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
    // It lives HERE (and not in gui_detail.hpp) so that the inline widget
    // bodies in this header can convert sizes too — a control whose
    // Win32 API takes pixels must not be handed a raw DIP value.
    //
    // thread_local so per-thread window creation does not race when the user
    // uses worker threads. Window procedures run on their creating thread in
    // Win32, which is the natural granularity.
    inline thread_local double g_dpiScale = 1.0;  // updated by Window::show

    // The two conversions the SDK needs. Every DIP -> pixel and
    // pixel -> DIP boundary in the code goes through these, so the
    // rounding rule is stated once instead of at every call site.
    //
    // The scale is clamped to a sane minimum: a zero or negative scale
    // would make every conversion divide by zero or collapse every
    // control to zero size.
    inline double Scale() { return g_dpiScale > 0.25 ? g_dpiScale : 1.0; }

    // DIP -> physical pixels (for Win32 APIs that take pixels).
    inline int DipToPx(double dip) {
        return (int)std::lround(dip * Scale());
    }
    // Physical pixels -> DIP (for values read back from Win32).
    inline double PxToDip(double px) {
        return px / Scale();
    }

    // A DIP rectangle converted to physical pixels, ready to be handed to
    // CreateWindowExW (which takes x, y, w, h as four separate ints).
    //
    // Every widget's OnCreate needs this, so the conversion is stated
    // once here instead of being repeated at each call site — where a
    // forgotten scale factor on ONE axis produces a widget that is
    // correctly sized but misplaced.
    struct RectPx { int x = 0, y = 0, w = 0, h = 0; };
    inline RectPx ToPx(const Rect& r) {
        return { DipToPx(r.x), DipToPx(r.y),
                 DipToPx(std::max(1.0, r.w)), DipToPx(std::max(1.0, r.h)) };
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
    // Defined in gui_detail.hpp, which needs the complete Application type.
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

struct ClickEvent  { Widget* sender = nullptr; Point screenPos{}; uint8_t modifiers = 0; };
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
    ~Observable() {
        if (shared_) {
            shared_->orphaned = true;
            shared_->slots.clear();
            shared_->alive.clear();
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
        if (id < 0 || id >= (int)shared_->alive.size()) return;
        shared_->alive[id] = false;
        shared_->slots[id] = nullptr;   // also release the closure's captures
    }

    // Snapshot the watcher closures before iterating. A watcher that
    // disconnects or re-enters notify() during its execution would otherwise
    // mutate the storage the loop is reading (UB on resize / clear).
    //
    // Only `slots` is copied. `alive` is read through the shared_ptr, so a
    // handler that disconnects itself during this same notify() is honoured
    // immediately (its slot is skipped) — without paying for a second
    // vector allocation on every set().
    void notify() {
        if (shared_->orphaned) return;
        std::vector<std::function<void(const T&)>> snap = shared_->slots;
        for (size_t i = 0; i < snap.size(); ++i) {
            if (shared_->alive[i] && snap[i]) snap[i](value_);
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
    double growX_ = 0, growY_ = 0;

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
    // Only file-system objects are supported — for OLE drag-drop of arbitrary
    // payloads see the `oleDropTargets` extension point.
    bool acceptFiles = false;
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
    void setFlexGrow(double v)  { growX_ = (v < 0) ? 0 : v; }
    void setFlexGrowY(double v) { growY_ = (v < 0) ? 0 : v; }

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
        if (o.flexGrow  > 0) growX_ = o.flexGrow;
        if (o.flexGrowY > 0) growY_ = o.flexGrowY;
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
    // Defined in gui_detail.hpp — it needs the complete Application type
    // to call unregisterHWND().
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
        int id = obs->connect(std::forward<F>(apply));
        // Apply the current value so the widget starts in sync. The
        // closure that was just stored is invoked directly — keeping a
        // second copy of the caller's lambda just for this one call
        // would duplicate the caller's captured state.
        if (id >= 0 && id < (int)obs->shared_->slots.size() &&
            obs->shared_->slots[id]) {
            obs->shared_->slots[id](obs->get());
        }
        std::weak_ptr<typename Observable<T>::WatcherMap> weak = obs->shared_;
        Binding b;
        // Clear the slot directly rather than going through
        // Observable::disconnect(): the Observable may already be gone by
        // the time this Binding is destroyed, and `weak` is the only handle
        // left. Mirrors disconnect()'s bookkeeping (alive flag + release
        // the closure) so a destroyed widget's captured state is freed
        // instead of leaking for the Observable's lifetime.
        b.unbind = [weak, id] {
            if (auto sp = weak.lock()) {
                sp->alive[id] = false;
                sp->slots[id] = nullptr;
            }
        };
        binds_.push_back(std::move(b));
        return *this;
    }

    // Convenience: bind a read-only mirror. `apply` is called when obs changes.
    // User can also write back to obs manually with obs->set(...).
    template<class T, class Apply>
    Widget& bind(Observable<T>* obs, Apply&& apply) {
        return watch(obs, std::forward<Apply>(apply));
    }

    // Shared OnSync body. The implementation lives in gui_detail.hpp
    // (because it needs the `detail::` namespace's g_dpiScale). Subclasses
    // call this from their own OnSync after handling any extra Win32
    // messages their control needs (TBM_SETPOS, PBM_SETPOS, etc.).
    void SyncPosAndEnable();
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

  inline double DpiScale(int dpi) { return dpi / 96.0; }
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

// ───────────────────── concrete widget structs ─────────────────────
//
// IMPORTANT: these structs are public-data aggregates (no user-declared ctor).
// They are inheriting from Widget which has virtuals — that is fine for
// designated-initializer syntax in C++20.

// ===== Layout containers =====

struct VStack : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
        spacing = o.spacing;
        paddingLeft = o.paddingLeft;
        paddingTop = o.paddingTop;
        paddingRight = o.paddingRight;
        paddingBottom = o.paddingBottom;
        align = o.align;
    }

    double spacing = 0;
    double paddingLeft = 0, paddingTop = 0, paddingRight = 0, paddingBottom = 0;
    Align  align = Align::Stretch;
    const wchar_t* kind() const override { return L"VStack"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
};

struct HStack : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
        double wrapSpacing = 0;
    };

    HStack() = default;
    explicit HStack(const Options& o) {
        applyCommon(o.common);
        spacing = o.spacing;
        paddingLeft = o.paddingLeft;
        paddingTop = o.paddingTop;
        paddingRight = o.paddingRight;
        paddingBottom = o.paddingBottom;
        align = o.align;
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

struct Grid : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
    struct CellHint { int col = 0, row = 0, colSpan = 1, rowSpan = 1; };
    std::unordered_map<Widget*, CellHint> cellHints;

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
        if (ptr) attach(*ptr, col, row, colSpan, rowSpan);
        return *ptr;
    }

    const wchar_t* kind() const override { return L"Grid"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
};

struct GroupBox_ : Widget {  // conflict with BS_GROUPBOX control; we name as GroupBox_
    // ── Options (see the note above `WidgetOptions`) ──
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
    const wchar_t* kind() const override { return L"GroupBox"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
};
// Public alias:
using GroupBox = GroupBox_;

struct ScrollView_ : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
};
using ScrollView = ScrollView_;

// ===== Basic widgets =====

struct Button : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
    //
    // A Button's width is measured from its caption, so changing the
    // caption needs a layout pass — otherwise the control keeps the
    // width the old caption needed and the new caption is clipped.
    void SetText(const std::wstring& s) {
        if (text == s) return;
        text = s;
        if (hwnd) {
            ::SetWindowTextW(hwnd, s.c_str());
            requestRelayout();
        }
    }
    // Bind Observable<wstring> to button label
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
    void SelectNone() { if (hwnd) ::SendMessageW(hwnd, EM_SETSEL, -1, 0); }
    void Select(int start, int end) { if (hwnd) ::SendMessageW(hwnd, EM_SETSEL, start, end); }
    int GetSelStart() const { return (int)(hwnd ? LOWORD(::SendMessageW(hwnd, EM_GETSEL, 0, 0)) : 0); }
    int GetSelEnd()   const { return (int)(hwnd ? HIWORD(::SendMessageW(hwnd, EM_GETSEL, 0, 0)) : 0); }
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
        wchar_t buf[1024]{};
        // EM_GETLINE reads its max-length from the first `int` slot of the
        // buffer. The buffer is a wchar_t array, so write those 4 bytes
        // through memcpy rather than a `*((int*)buf)` cast — the cast
        // breaks both alignment and strict aliasing (and, at only 2-byte
        // wchar_t, would also clobber the neighbouring element on
        // big-endian or misaligned access).
        int lineLimit = 1023;
        std::memcpy(buf, &lineLimit, sizeof(lineLimit));
        int n = (int)::SendMessageW(hwnd, EM_GETLINE, line, (LPARAM)buf);
        if (n < 0) n = 0; else if (n > 1023) n = 1023;
        return std::wstring(buf, (size_t)n);
    }

    // ── scroll / zoom / redraw ──
    void ScrollCaret() { if (hwnd) ::SendMessageW(hwnd, EM_SCROLLCARET, 0, 0); }
    void SetZoom(int numer, int denom) { if (hwnd) ::SendMessageW(hwnd, EM_SETZOOM, numer, denom); }
    void DisableZoom() { if (hwnd) ::SendMessageW(hwnd, EM_SETZOOM, 0, 0); }
    void SuspendRedraw() { if (hwnd) ::SendMessageW(hwnd, WM_SETREDRAW, FALSE, 0); }
    void ResumeRedraw() { if (hwnd) { ::SendMessageW(hwnd, WM_SETREDRAW, TRUE, 0); ::InvalidateRect(hwnd, nullptr, TRUE); } }
};

struct Edit : TextEditBase {
    // ── Options (see the note above `WidgetOptions`) ──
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
    // ── Options (see the note above `WidgetOptions`) ──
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
        if (hwnd) {
            // A Label's width is MEASURED from its text, so the control
            // still has the width the previous text needed. Without a
            // layout pass the new text is clipped — a Label that grew
            // from "" to "selected: Gamma" kept its 8-DIP width and
            // showed only the first two characters.
            //
            // The text itself is pushed to the native control by OnSync(),
            // which is the single place that owns the native caption. Doing
            // it here as well meant TWO SetWindowTextW calls per change —
            // each one invalidating the old ink rectangle — which is what
            // produced the "hole in the middle of the label" artefact: the
            // invalidation from the text change and the one from the
            // resulting resize landed on two offset rectangles, and the
            // characters in the gap between them were never drawn.
            requestRelayout();
        }
    }
    Label& bind(Observable<std::wstring>* obs) {
        return static_cast<Label&>(Widget::bind<std::wstring>(obs,
            [this](const std::wstring& s) { SetText(s); }));
    }
};

// ===== Image (SS_BITMAP / SS_ICON from resource) =====
struct Image : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
        Gdiplus::Image* raw = Gdiplus::Image::FromFile(path.c_str());
        if (raw && raw->GetLastStatus() == Gdiplus::Ok) {
            gdiImage.reset(raw);
        } else {
            gdiImage.reset();
            if (raw) delete raw;
        }
        if (hwnd) ::InvalidateRect(hwnd, nullptr, FALSE);
    }
    void SetImageResource(const std::wstring& name) {
        resourceName = name;
        filePath.clear();
        gdiImage.reset();
        if (hwnd) ::InvalidateRect(hwnd, nullptr, FALSE);
    }
};

struct Checkbox : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
        checkState = (s < 0 ? 0 : (s > 2 ? 2 : s));
        checked = (checkState == 1);
        if (!hwnd) return;
        WORD v = (checkState == 1 ? BST_CHECKED
                : checkState == 2 ? (triState ? BST_INDETERMINATE : BST_UNCHECKED)
                : BST_UNCHECKED);
        ::SendMessageW(hwnd, BM_SETCHECK, v, 0);
    }
    // A Checkbox's width is measured from its caption, so changing the
    // caption needs a layout pass — otherwise the control keeps the
    // width the old caption needed and the new caption is clipped.
    void SetText(const std::wstring& s) {
        if (text == s) return;
        text = s;
        if (hwnd) {
            ::SetWindowTextW(hwnd, s.c_str());
            requestRelayout();
        }
    }
    Checkbox& bind(Observable<bool>* obs) {
        bindValue = obs;
        return static_cast<Checkbox&>(Widget::bind<bool>(obs,
            [this](const bool& v) { SetChecked(v); }));
    }
};

struct Radio : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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

    void SetChecked(bool v) {
        checked = v;
        if (hwnd) ::SendMessageW(hwnd, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    // A Radio's width is measured from its caption, so changing the
    // caption needs a layout pass — otherwise the control keeps the
    // width the old caption needed and the new caption is clipped.
    void SetText(const std::wstring& s) {
        if (text == s) return;
        text = s;
        if (hwnd) {
            ::SetWindowTextW(hwnd, s.c_str());
            requestRelayout();
        }
    }
    Radio& bind(Observable<bool>* obs) {
        bindValue = obs;
        return static_cast<Radio&>(Widget::bind<bool>(obs,
            [this](const bool& v) { SetChecked(v); }));
    }
};

// ===== Inputs =====

struct ComboBox_ : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
    Signal<SelectEvent> onSelect;
    Observable<std::wstring>* bindText = nullptr;
    const wchar_t* kind() const override { return L"ComboBox"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    void SetSelectedIndex(int i) {
        selectedIndex = i;
        if (hwnd) ::SendMessageW(hwnd, CB_SETCURSEL, i, 0);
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
    }
    void RemoveItem(int i) {
        if (i < 0 || i >= (int)items.size()) return;
        items.erase(items.begin() + i);
        if (selectedIndex >= (int)items.size()) selectedIndex = (int)items.size() - 1;
        if (hwnd) {
            ::SendMessageW(hwnd, CB_DELETESTRING, (WPARAM)i, 0);
            // after removal, the selected index of items >=i drops by 1.
            // If selectedIndex was being shown as the same item, track it.
            if (selectedIndex >= 0 && selectedIndex >= i && hwnd)
                ::SendMessageW(hwnd, CB_SETCURSEL, (WPARAM)selectedIndex, 0);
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
    std::wstring GetItemText(int i) const { wchar_t buf[256]{}; if (hwnd) ::SendMessageW(hwnd, CB_GETLBTEXT, (WPARAM)i, (LPARAM)buf); return buf; }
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
    // ── Options (see the note above `WidgetOptions`) ──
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
    Signal<SelectEvent> onSelect;
    const wchar_t* kind() const override { return L"ListBox"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    void SetSelectedIndex(int i) {
        selectedIndex = i;
        if (hwnd) ::SendMessageW(hwnd, LB_SETCURSEL, i, 0);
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
    }
    void RemoveItem(int i) {
        if (i < 0 || i >= (int)items.size()) return;
        items.erase(items.begin() + i);
        if (selectedIndex >= (int)items.size()) selectedIndex = (int)items.size() - 1;
        if (hwnd) ::SendMessageW(hwnd, LB_DELETESTRING, (WPARAM)i, 0);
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
    bool IsSelected(int i) const { return hwnd ? (::SendMessageW(hwnd, LB_GETSEL, (WPARAM)i, 0) > 0) : false; }
    int  GetItemCount() const { return hwnd ? (int)::SendMessageW(hwnd, LB_GETCOUNT, 0, 0) : 0; }
    int  GetSelectedCount() const { return hwnd ? (int)::SendMessageW(hwnd, LB_GETSELCOUNT, 0, 0) : 0; }
    int  GetCaretIndex() const { return hwnd ? (int)::SendMessageW(hwnd, LB_GETCARETINDEX, 0, 0) : -1; }
    void SetCaretIndex(int i, bool fullyVisible = true) { if (hwnd) ::SendMessageW(hwnd, LB_SETCARETINDEX, (WPARAM)i, fullyVisible ? MAKELPARAM(0, 0) : MAKELPARAM(0, 1)); }
    int  GetTopIndex() const { return hwnd ? (int)::SendMessageW(hwnd, LB_GETTOPINDEX, 0, 0) : 0; }
    void SetTopIndex(int i) { if (hwnd) ::SendMessageW(hwnd, LB_SETTOPINDEX, (WPARAM)i, 0); }
    int  ItemFromPoint(int x, int y) const { return hwnd ? (int)::SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, MAKELPARAM(x, y)) : -1; }
    std::wstring GetItemText(int i) const { wchar_t buf[512]{}; if (hwnd) ::SendMessageW(hwnd, LB_GETTEXT, (WPARAM)i, (LPARAM)buf); return buf; }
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
struct ListView_ : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
    Signal<SelectEvent> onItemSelect;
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

      void AddColumn(const ListViewColumn& c) {
        columns.push_back(c);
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
        if (selectedIndex >= (int)items.size()) selectedIndex = (int)items.size() - 1;
        if (hwnd) ListView_DeleteItem(hwnd, (WPARAM)i);
    }
    void ClearRows() {
        items.clear();
        selectedIndex = -1;
        if (hwnd) ListView_DeleteAllItems(hwnd);
    }

    // Selection API — programmatic select/check/state
    void SetSelectedIndex(int i) {
        selectedIndex = i;
        if (hwnd) ListView_SetItemState(hwnd, i, LVIS_FOCUSED | LVIS_SELECTED, 0x0F);
    }
    int GetSelectedIndex() const {
        return hwnd ? ListView_GetNextItem(hwnd, -1, LVNI_SELECTED) : -1;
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
        wchar_t buf[512];
        for (int i = first; i < count; ++i) {
            LVITEMW it{};
            it.iSubItem = col;
            it.cchTextMax = 512;
            it.pszText = buf;
            if (!::SendMessageW(hwnd, LVM_GETITEMTEXTW, i, (LPARAM)&it)) continue;
            if (std::wstring(buf, (size_t)it.cchTextMax).find(text) != std::wstring::npos)
                return i;
        }
        return -1;
    }
    // Sort — pass a callback: cmp(lhs_index, rhs_index, client_data) returns <0/>0/=0
    // where the two indices are lParam values from the items themselves
    // (see AddItem, which takes an `itemData` for exactly this purpose).
    typedef int (*SortFn)(LPARAM, LPARAM, LPARAM);
    void SortItems(SortFn cmp, LPARAM ctx = 0) {
        if (hwnd) ::SendMessageW(hwnd, LVM_SORTITEMSEX, ctx, (LPARAM)cmp);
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
    int  state = -1;             // -1 = derive from `checked`; else explicit TVIS_*

    // Constructor so callers can write `TreeNode{ L"label", isChecked }`
    // without having to spell out an empty `children` vector (and without
    // tripping -Wmissing-field-initializers on the `state` field).
    TreeNode() = default;
    TreeNode(std::wstring t, bool isChecked = false, int explicitState = -1)
        : text(std::move(t)), checked(isChecked), state(explicitState) {}

    // Constructor that takes the children, so a whole subtree can be
    // written as one nested literal:
    //
    //   TreeNode{ L"Documents", false, -1, {
    //       TreeNode{ L"report.docx" },
    //   }}
    //
    // `children` is a vector, so the initialiser list is copied into it.
    TreeNode(std::wstring t, bool isChecked, int explicitState,
             std::vector<TreeNode> kids)
        : text(std::move(t)), children(std::move(kids)),
          checked(isChecked), state(explicitState) {}
};
struct TreeView_ : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
    // Programmatic selection
    void Select(HTREEITEM h) { if (hwnd) ::SendMessageW(hwnd, TVM_SELECTITEM, TVGN_CARET, (LPARAM)h); }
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
    void SetItemBold(HTREEITEM h, bool bold) { SetItemState(h, bold ? TVIS_BOLD : 0, TVIS_BOLD); }
    void SetItemEnabled(HTREEITEM h, bool on) { SetItemState(h, on ? 0 : TVIS_CUT, TVIS_CUT); }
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
    // ── Options (see the note above `WidgetOptions`) ──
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
    int  GetTabCount() const { return (int)tabs.size(); }
    // Programmatic selection
    void SetSelectedIndex(int i) {
        if (i >= 0 && i < (int)tabs.size()) {
            selectedIndex = i;
            if (hwnd) ::SendMessageW(hwnd, TCM_SETCURSEL, i, 0);
        }
    }
    int GetSelectedIndex() const { return hwnd ? (int)::SendMessageW(hwnd, TCM_GETCURSEL, 0, 0) : -1; }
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

struct Slider : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
        value = v;
        if (hwnd) ::SendMessageW(hwnd, TBM_SETPOS, TRUE, v);
    }
      void SetRange(int mn, int mx) {
        if (mn >= mx) mx = mn + 1;
        minValue = mn; maxValue = mx;
        if (value < mn) value = mn;
        if (value > mx) value = mx;
        if (hwnd) {
            ::SendMessageW(hwnd, TBM_SETRANGE, TRUE, MAKELONG(minValue, maxValue));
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
    // ── Options (see the note above `WidgetOptions`) ──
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
    const wchar_t* kind() const override { return L"Progress"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    void SetValue(int v) {
        value = v;
        if (hwnd) ::SendMessageW(hwnd, PBM_SETPOS, v, 0);
    }
    // Programmatic range change for progress.
    void SetRange(int mn, int mx) {
        if (mn >= mx) mx = mn + 1;
        minValue = mn; maxValue = mx;
        if (value < mn) value = mn;
        if (value > mx) value = mx;
        if (hwnd) {
            ::SendMessageW(hwnd, PBM_SETRANGE32, mn, mx);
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
    int  Step() { value += GetStep(); if (value > maxValue) value = maxValue; if (hwnd) ::SendMessageW(hwnd, PBM_STEPIT, 0, 0); return value; }
    int  Delta(int d) { value += d; if (value < minValue) value = minValue; if (value > maxValue) value = maxValue; if (hwnd) ::SendMessageW(hwnd, PBM_DELTAPOS, (WPARAM)d, 0); return value; }
    enum class State { Normal = 0, Error = 1, Paused = 2 };
    void SetState(State s) { if (hwnd) ::SendMessageW(hwnd, PBM_SETSTATE, (WPARAM)(int)s, 0); }
    State GetState() const { return hwnd ? (State)(int)::SendMessageW(hwnd, PBM_GETSTATE, 0, 0) : State::Normal; }
    void StartMarquee(int intervalMs = 30) { if (hwnd) ::SendMessageW(hwnd, PBM_SETMARQUEE, TRUE, (LPARAM)intervalMs); }
    void StopMarquee() { if (hwnd) ::SendMessageW(hwnd, PBM_SETMARQUEE, FALSE, 0); }
};

struct Scrollbar_ : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
        value = v;
        if (hwnd) ::SetScrollPos(hwnd, SB_CTL, v, TRUE);
    }
    // Programmatic range change for scrollbar.
    void SetRange(int mn, int mx) {
        if (mn >= mx) mx = mn + 1;
        minValue = mn; maxValue = mx;
        if (value < mn) value = mn;
        if (value > mx) value = mx;
        if (hwnd) ::SetScrollRange(hwnd, SB_CTL, mn, mx, FALSE);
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
        value = std::clamp(pos, mn, std::max(mn, mx - pg));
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
    // ── Options (see the note above `WidgetOptions`) ──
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
    // ── Options (see the note above `WidgetOptions`) ──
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
    Signal<ChangeEvent> onChange;
    const wchar_t* kind() const override { return L"DateTime"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;
    // Programmatic setter.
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
    // Clear (GDT_NONE)
    void Clear() { if (hwnd) DateTime_SetSystemtime(hwnd, GDT_NONE, nullptr); }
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
    // ── Options (see the note above `WidgetOptions`) ──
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
    // ── Options (see the note above `WidgetOptions`) ──
    struct Options {
        using WidgetType = MonthCalendar_;
        WidgetOptions common{};
        SYSTEMTIME value = {};
        SYSTEMTIME rangeMin = {};
        SYSTEMTIME rangeMax = {};
        bool multiSelect = false;
    };

    MonthCalendar_() = default;
    explicit MonthCalendar_(const Options& o) {
        applyCommon(o.common);
        value = o.value;
        rangeMin = o.rangeMin;
        rangeMax = o.rangeMax;
        multiSelect = o.multiSelect;
    }

    SYSTEMTIME value{};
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
    void SetSelection(const SYSTEMTIME& date) {
        value = date;
        if (hwnd) ::SendMessageW(hwnd, MCM_SETCURSEL, 0, (LPARAM)&date);
    }
    void GetSelection(SYSTEMTIME& from, SYSTEMTIME& to) const {
        if (hwnd) ::SendMessageW(hwnd, MCM_GETCURSEL, 0, (LPARAM)&from);
        if (multiSelect) {
            SYSTEMTIME st[2] = {};
            if (hwnd) ::SendMessageW(hwnd, MCM_GETSELRANGE, 0, (LPARAM)st);
            to = st[1];
        } else {
            to = from;
        }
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
    // Range re-set
    void SetRange(const SYSTEMTIME& minD, const SYSTEMTIME& maxD) {
        rangeMin = minD; rangeMax = maxD;
        if (hwnd) {
            SYSTEMTIME st[2] = { minD, maxD };
            ::SendMessageW(hwnd, MCM_SETRANGE, GDTR_MIN | GDTR_MAX, (LPARAM)st);
        }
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
};
struct Toolbar_ : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
    void EnableButton(int index, bool on) { if (hwnd) ::SendMessageW(hwnd, TB_ENABLEBUTTON, index, on ? TRUE : FALSE); }
    void HideButton(int index, bool on) { if (hwnd) ::SendMessageW(hwnd, TB_HIDEBUTTON, index, on ? TRUE : FALSE); }
    void CheckButton(int index, bool on) { if (hwnd) ::SendMessageW(hwnd, TB_CHECKBUTTON, index, on ? TRUE : FALSE); }
    void PressButton(int index, bool on) { if (hwnd) ::SendMessageW(hwnd, TB_PRESSBUTTON, index, on ? TRUE : FALSE); }
    // Row count / button size
    //
    // TB_SETBUTTONSIZE takes PHYSICAL pixels, so the size is converted
    // on the way in. TB_SETROWS takes a row COUNT, not a size, so it is
    // passed through unchanged.
    void SetRows(int rows) { if (hwnd) ::SendMessageW(hwnd, TB_SETROWS, MAKEWPARAM(rows, TRUE), (LPARAM)&rows); }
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
    // ── Options (see the note above `WidgetOptions`) ──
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
    std::wstring GetPartText(int i) const {
        wchar_t buf[256]{}; if (hwnd) ::SendMessageW(hwnd, SB_GETTEXT, (WPARAM)i, (LPARAM)buf);
        return buf;
    }
    int GetPartTextLength(int i) const { return hwnd ? (int)::SendMessageW(hwnd, SB_GETTEXTLENGTH, (WPARAM)i, 0) : 0; }
    void SetPartIcon(int i, StockIcon icon) {
        if (i < 0 || i >= (int)parts.size()) return;
        parts[i].icon = icon;
    // Icon resolution requires detail::StockIconHandle which lives in gui_detail.hpp.
    // The on-screen update is applied in Statusbar_::OnSync or by calling RequestSync().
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
    const wchar_t* kind() const override { return L"Rebar"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;

    // Ergonomic helper so existing user code that did
    //   r.Add(std::move(toolbarPtr));
    // continues to compile by transparently wrapping into a RebarBand.
    Widget& Add(std::unique_ptr<Widget> w) {
        RebarBand b; b.child = std::move(w);
        bands.push_back(std::move(b));
        return *b.child;
    }

    // Band manipulation
    void ShowBand(int i, bool show) { if (hwnd) ::SendMessageW(hwnd, RB_SHOWBAND, i, show ? TRUE : FALSE); }
    void MaximizeBand(int i) { if (hwnd) ::SendMessageW(hwnd, RB_MAXIMIZEBAND, i, FALSE); }
    void MinimizeBand(int i) { if (hwnd) ::SendMessageW(hwnd, RB_MINIMIZEBAND, i, FALSE); }
    int  GetBandCount() const { return hwnd ? (int)::SendMessageW(hwnd, RB_GETBANDCOUNT, 0, 0) : 0; }
};
using Rebar = Rebar_;

struct Pager_ : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
};
using Pager = Pager_;

struct Animate_ : Widget {
    // ── Options (see the note above `WidgetOptions`) ──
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
    };
    std::vector<CharRun> runs;
    // ── Options (see the note above `WidgetOptions`) ──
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
    // True once the current `runs` have been applied to the underlying HWND.
    // Used by OnSync to skip re-issuing `EM_SETSEL`/`EM_SETCHARFORMAT`
    // round-trips when the runs and the text length have not changed.
    // `runsAppliedForTextLen_` caches the text size that was current the
    // last time runs were pushed; if `text` grows or shrinks in between
    // (e.g. an EN_CHANGE landed and the caller updated `text`), the
    // cached length becomes stale and runs must be re-applied.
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
    // ── Options (see the note above `WidgetOptions`) ──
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
    const wchar_t* kind() const override { return L"MenuBar"; }
    Size OnMeasure(Size available) override;
    void  OnArrange(Rect final) override;
    void  OnCreate(HWND parent, HINSTANCE hi) override;
    void  OnSync() override;
    LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l) override;
    // Helper for stable per-item command IDs
    // Bumped MenuBar base to 5000 so it can't collide with
    // Toolbar (which uses 3000+i) when a window has both. StatusBar
    // is in WM_COMMAND, IDs 100-200 (kept low to avoid menu/toolbar).
    int   kindId(int mi, int ii) { return 5000 + mi * 100 + ii; }
};
using MenuBar = MenuBar_;

// ───────────────────── Application & Window ─────────────────────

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
};

} // namespace gui

#include "gui_detail.hpp"

#endif // GUI_HPP
