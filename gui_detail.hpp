// gui_detail.hpp — implementation for gui.hpp.
// All method bodies live here so the public gui.hpp stays readable.

#ifndef GUI_DETAIL_HPP
#define GUI_DETAIL_HPP

#include <cstdio>  // diagnostic logs (DbgLog uses fopen)
#include <algorithm>
#include <functional>
#include <unordered_map>
#include <vector>
#include <array>
#include <cstring>

// _RICHEDIT_VER and WINAPI_FAMILY must be set before <windows.h> is
// pulled in for the first time. gui.hpp handles that, but if a user
// includes this header directly (rare), reassert the values here.
#ifndef _RICHEDIT_VER
#  define _RICHEDIT_VER 0x0400
#endif
#ifndef WINAPI_FAMILY
#  define WINAPI_FAMILY WINAPI_FAMILY_DESKTOP_APP
#endif

namespace gui {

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
template<class Fn>
inline Fn GetProcFn(const wchar_t* moduleName, const char* procName) {
    HMODULE h = GetModuleHandleW(moduleName);
    if (!h) return nullptr;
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
// helpers live in gui.hpp, next to the widget declarations that use them.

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

inline int StdToolbarIconId(StockIcon s) {
    // Map the SDK's high-level StockIcon values onto the system standard
    // toolbar bitmaps (STD_*).  These bitmaps are part of comctl32 and
    // available to every app.
    //
    // NOTE: this mapping is retained only for callers that attach their own
    // image list and want the classic STD_* indices. The Toolbar control
    // itself no longer uses it — see ToolbarImageList() below. On modern
    // Windows the comctl32 standard bitmaps are no longer loadable as
    // RT_BITMAP resources, and a TBBUTTON::iBitmap is only meaningful as an
    // index into an ATTACHED image list, so these raw indices never
    // rendered anything on their own.
    switch (s) {
    case StockIcon::Info:     return STD_FILEOPEN;
    case StockIcon::Warning:  return STD_FILESAVE;
    case StockIcon::App:      return STD_FIND;
    case StockIcon::Search:   return STD_FIND;
    case StockIcon::Print:    return STD_PRINT;
    case StockIcon::Question: return STD_HELP;
    case StockIcon::Undo:     return STD_UNDO;
    case StockIcon::Redo:     return STD_REDOW;
    case StockIcon::Cut:      return STD_CUT;
    case StockIcon::Copy:     return STD_COPY;
    case StockIcon::Paste:    return STD_PASTE;
    case StockIcon::Delete:   return STD_DELETE;
    case StockIcon::Error:    return STD_PRINT;  // no STD_ERROR; use PRINT as fallback
    default: return -1;
    }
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
// VStack/HStack/Grid all need the same two quantities — "how much total gap
// do I owe" and "how much gap do I advance per child".
//
// Callers MUST use GapBudget::Total for budget arithmetic (fitting children
// into a box) and GapBudget::PerChild for cursor advancement (placing them).
// Keeping the two derivations adjacent makes the "total vs per-child"
// distinction impossible to miss.

struct GapBudget {
    double total    = 0.0;  // space consumed by ALL gaps
    double perChild = 0.0;  // space consumed between two adjacent children

    // `visibleCount` counts only children that will actually be placed;
    // hidden children must not contribute a gap or the row ends up with a
    // phantom gap the cursor then walks through.
    static GapBudget Make(int visibleCount, double spacing) {
        if (visibleCount < 2) return { 0.0, 0.0 };
        double total = spacing * (double)(visibleCount - 1);
        return { total, total / (double)(visibleCount - 1) };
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
    const double s = detail::Scale();
    SetWindowPos(h, nullptr,
        (int)std::lround(r.x * s),
        (int)std::lround(r.y * s),
        (int)std::lround(std::max(1.0, r.w) * s),
        (int)std::lround(std::max(1.0, r.h) * s),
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
    // Apply the `visible` flag to the native window.
    //
    // The cache is what makes this cheap: ShowWindow is only issued when
    // the state actually CHANGED. Re-issuing SW_SHOW on every sync would
    // fight the TabControl's own show/hide pass and make hidden tab
    // bodies flicker on each layout.
    if (visibleApplied_ != visible) {
        ShowWindow(hwnd, visible ? SW_SHOW : SW_HIDE);
        visibleApplied_ = visible;
    }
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
    if (owner_ && hwnd) owner_->unregisterHWND(hwnd);
    // The children are destroyed by the container's own destructor, but a
    // widget that owns its body through a unique_ptr (GroupBox, ScrollView,
    // Pager, Rebar) has to let the body unregister itself first — and the
    // body is destroyed by the member's destructor, which runs AFTER this
    // body. Destroying the children explicitly here is therefore wrong.
    // What matters is only that the HWND stops being routable, which the
    // unregister above has already achieved.
    hwnd = nullptr;
}

// ───────────────────── Application ─────────────────────

// Each thread keeps its current `Application*` here so AppWndProc can
// route messages to the right instance without having to thread the
// pointer through CreateWindowExW. Two Applications on different threads
// (e.g. a worker that opens a popup) each get their own routing without
// touching the other's state.
namespace detail { inline thread_local Application* g_currentApp = nullptr; }

// The density metrics of the running Application.
//
// A widget that was constructed before its Application existed still has
// to resolve its inherited spacing, so this falls back to the built-in
// Comfortable defaults rather than returning a null reference.
const DensityMetrics& ActiveMetrics() {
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
    for (auto& w : windows) {
        if (w->tooltip) { DestroyWindow(w->tooltip); w->tooltip = nullptr; }
        if (w->hwnd && IsWindow(w->hwnd)) DestroyWindow(w->hwnd);
        if (w->windowFont) { DeleteObject(w->windowFont); w->windowFont = nullptr; }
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
    hwnds[w] = h;
    widgetOf[h] = w;
    // Remember the owner so the widget can unregister itself when it is
    // destroyed (see ~Widget). Without this the map keeps a dangling
    // pointer and the next message for that window is dispatched to freed
    // memory.
    if (w) w->owner_ = this;
    SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(w));
}
inline void Application::unregisterHWND(HWND h) {
    auto it = widgetOf.find(h);
    if (it != widgetOf.end()) {
        Widget* w = it->second;
        hwnds.erase(w);
        widgetOf.erase(it);
        // The widget is no longer routable, so it must not try to
        // unregister itself again when it is destroyed.
        if (w) w->owner_ = nullptr;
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

    for (auto& win : windows) {
        if (!win->root) continue;
        detail::WalkDeep(win->root, [&](Widget& w) {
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
            if (cw.acceptFiles) ::DragAcceptFiles(cw.hwnd, TRUE);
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
    HFONT fontToUse = w.windowFont ? w.windowFont : defaultFont;
    for (auto& kv : hwnds) {
        if (kv.first == nullptr) continue;
        if (kv.second && fontToUse) ::SendMessageW(kv.second, WM_SETFONT, (WPARAM)fontToUse, TRUE);
    }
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
    // All three need the owning window's tooltip control, so that window
    // has to be found first.
    //
    // The setup applies to the whole subtree, not just to `w` itself: a
    // widget added at runtime may carry children (or be a container with a
    // body), and those descendants need the same treatment they would have
    // received had they been present when the window was first shown.
    for (auto& win : windows) {
        if (!win->tooltip) continue;
        // Only touch widgets that live under THIS window.
        bool inThisWindow = false;
        detail::WalkDeep(win->root, [&](Widget& cw) {
            if (cw.hwnd == w->hwnd && w->hwnd) inThisWindow = true;
        });
        if (!inThisWindow) continue;

        HFONT fontToUse = win->windowFont ? win->windowFont : defaultFont;

        // WalkDeep, so descendants behind a container's body field are
        // reached too — same reason createAll uses WalkDeep here.
        detail::WalkDeep(w, [&](Widget& cw) {
            if (!cw.hwnd) return;
            if (cw.acceptFiles) ::DragAcceptFiles(cw.hwnd, TRUE);
            if (!cw.tooltip.empty()) {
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
    for (auto& win : windows) {
        bool found = false;
        if (win->root == w) {
            found = true;
        } else if (win->root) {
            detail::WalkDeep(win->root, [&](Widget& cw) {
                if (&cw == w) found = true;
            });
        }
        if (!found) continue;
        layoutRoot(*win);
        syncAll(*win);
        return;
    }
}


inline void Application::syncAll(Win& w) {
    // Two passes per tree: OnSync (SetWindowPos + state messages) then
    // OnAfterSync (tab-body visibility, anything that must win over any
    // descendant SetWindowPos). OnAfterSync running last is what stops a
    // GroupBox::OnSync from re-showing widgets that belong to an unselected
    // tab — the visibility flip is the very last operation.
    auto syncWalk = [&](Widget* root) {
        if (!root) return;
        detail::WalkDeep(root, [&](Widget& cw) { cw.OnSync(); });
        detail::WalkDeep(root, [&](Widget& cw) { cw.OnAfterSync(); });
    };
    syncWalk(w.root);
    for (auto& c : w.children) syncWalk(c.get());
}

inline void Application::layoutRoot(Win& w) {
    if (!w.root) return;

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
            Size cs = c->OnMeasure({ (double)cw, (double)(ch - menuH - topH) });
            bottomH += (int)std::lround(cs.h);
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
        Rect    localRect;
    };
    std::vector<ContainerBodyTask> bodyTasks;
    detail::WalkDeep(w.root, [&](Widget& childW) {
        const wchar_t* k = childW.kind();
        if (!k) return;
        const Rect r = childW.bounds_;
        if (wcscmp(k, L"GroupBox") == 0) {
            auto& gb = static_cast<GroupBox_&>(childW);
            if (gb.body) {
                // Use the shared detail:: constants so this pass and
                // GroupBox_::OnArrange agree. Both emit GroupBox-CLIENT
                // (container-local) coordinates because the body's
                // widgets are parented to the GroupBox's own HWND
                // (see GroupBox_::OnCreate) — adding childW.bounds_.x/y
                // here would shift every nested GroupBox body by its
                // parent's accumulated offset.
                bodyTasks.push_back({ &childW, gb.body.get(),
                    { detail::kGroupBoxSideInset,
                      detail::kGroupBoxChromeTop,
                      std::max(0.0, r.w - 2 * detail::kGroupBoxSideInset),
                      std::max(0.0, r.h - detail::kGroupBoxChrome) } });
            }
        } else if (wcscmp(k, L"TabControl") == 0) {
            auto& tc = static_cast<TabControl_&>(childW);
            // Use the shared kTabBody* constants instead of hardcoded
            // 8/32/-16/-40. See detail:: for why.
            Rect bodyR{
                detail::kTabBodyInsetL,
                detail::kTabBodyInsetT,
                std::max(0.0, r.w - detail::kTabBodyInsetL - detail::kTabBodyInsetR),
                std::max(0.0, r.h - detail::kTabBodyInsetT - detail::kTabBodyInsetB)
            };
            for (auto& tp : tc.tabs) {
                if (tp.body) {
                    bodyTasks.push_back({ &childW, tp.body.get(), bodyR });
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
                bodyTasks.push_back({ &childW, pg.content.get(),
                    { 0.0, 0.0, r.w, r.h } });
            }
        }
    });
    for (auto& t : bodyTasks) {
// The rect here is container-local — every body task emits
// coordinates relative to the owning container's HWND client area
// (GroupBox/TabControl/ScrollView/Pager all parent their body
// widgets to their own HWND; see their OnCreate implementations).
#ifndef NDEBUG
        if (detail::TraceEnabled()) {
            wchar_t b[320];
            swprintf(b, 320, L"  body of %ls -> OnMeasure(%d,%d)+OnArrange(%d,%d %dx%d)",
                t.container->kind(),
                (int)t.localRect.w, (int)t.localRect.h,
                (int)t.localRect.x, (int)t.localRect.y,
                (int)t.localRect.w, (int)t.localRect.h);
            DbgLog(b);
        }
#endif
        t.body->OnMeasure({ t.localRect.w, t.localRect.h });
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
        // already in app.windows but its hwnd field is still null. Find
        // the placeholder entry, populate its hwnd, and use it.
        for (auto& w : app->windows) {
            if (!w->hwnd) { w->hwnd = hWnd; owningWin = w.get(); break; }
        }
    }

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
            // Update the global g_dpiScale so every subsequent
            // OnSync's SetWindowPos uses the right multiplier. Without this,
            // dragging a 4K-launched window to a 1080p monitor would have
            // every widget still multiplied by 2.25x, ballooning them.
            detail::g_dpiScale = newScale;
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
            for (auto& kv : app->hwnds) {
                if (kv.second) ::SendMessageW(kv.second, WM_SETFONT,
                    (WPARAM)(owningWin->windowFont ? owningWin->windowFont
                                                   : app->defaultFont), TRUE);
            }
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
            // Scan this window's MenuBar (at most one per window) for the
            // matching menu item. The id space is owned by MenuBar::kindId,
            // so the dispatcher here stays a pure lookup, no guessing.
            for (auto& w : app->windows) {
                if (w->hwnd != hWnd) continue;
                for (auto& c : w->children) {
                    if (!c->kind() || wcscmp(c->kind(), L"MenuBar") != 0) continue;
                    auto* mb = static_cast<MenuBar*>(c.get());
                    for (size_t i = 0; i < mb->menus.size(); ++i) {
                        for (size_t j = 0; j < mb->menus[i].items.size(); ++j) {
                            if ((int)id != mb->kindId((int)i, (int)j)) continue;
                            ClickEvent ev;
                            ev.sender = mb;
                            ev.screenPos = {(double)(short)LOWORD(lParam),
                                            (double)(short)HIWORD(lParam)};
                            ev.modifiers = (uint8_t)((wParam & 0xFFFF) >> 16);
                            if (!mb->menus[i].items[j].onClick.empty())
                                mb->menus[i].items[j].onClick.emit(ev);
                            return 0;
                        }
                    }
                    return 0;  // id was in menu range but no match — drop it
                }
            }
            return 0;          // no MenuBar registered for this window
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
    // control's background. The default answer is the stock
    // COLOR_BTNFACE brush (grey), which does NOT match the SDK's window
    // surface — so every static text, checkbox caption, radio caption and
    // group-box title ended up sitting on a visible grey rectangle.
    //
    // The fix is the standard Win32 one: answer with a brush of the
    // window's own background colour, and set the text colour explicitly
    // so the caption does not inherit the theme's grey-on-grey default.
    //
    // The background mode differs per message, and getting it wrong is
    // what produces the classic artefacts:
    //
    //   * STATIC / BTN / DLG paint their caption over the parent's
    //     surface. TRANSPARENT would avoid a rectangle of its own, but a
    //     STATIC in TRANSPARENT mode does NOT erase its background — it
    //     only paints the glyphs. So when the control is resized (which
    //     happens whenever its text changes and the SDK re-measures it)
    //     the parent's erase wipes the old text but the control never
    //     repaints its surroundings: the old glyphs stay half-erased and
    //     holes appear in the middle of the string. OPAQUE makes the
    //     control erase and repaint its whole rectangle, which is what a
    //     text control needs.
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
        Widget* sender = app->findByHwnd(nm->hwndFrom);
        if (sender && sender->OnWin32Message(hWnd, msg, wParam, lParam) == 0) return 0;
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    case WM_DRAWITEM: {
        // Image widgets use SS_OWNERDRAW + GDI+ for DPI-aware rendering.
        // Image::OnWin32Message returns 0 (not handled) so we handle it here.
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
        sv->scrollBy(horizontal ? notches * ScrollView::kWheelStep : 0,
                     horizontal ? 0 : notches * ScrollView::kWheelStep);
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
    case WM_DROPFILES: {
        // Per-widget file drop target (Shell drag-and-drop).
        // Routing: WM_DROPFILES is sent to the hwnd that accepted the drop.
        // We forward to a registered handler if the widget has onDropFiles
        // wired; otherwise pass through to the default handler.
        POINT pt; DragQueryPoint((HDROP)wParam, &pt);
        UINT n = DragQueryFileW((HDROP)wParam, 0xFFFFFFFF, nullptr, 0);
        Widget* sender = app->findByHwnd(hWnd);
        if (sender && sender->acceptFiles && !sender->onDropFiles.empty()) {
            std::vector<std::wstring> paths;
            paths.reserve(n);
            wchar_t buf[MAX_PATH];
            for (UINT i = 0; i < n; ++i) {
                if (DragQueryFileW((HDROP)wParam, i, buf, MAX_PATH))
                    paths.emplace_back(buf);
            }
            sender->onDropFiles.emit(paths);
            DragFinish((HDROP)wParam);
            return 0;
        }
        DragFinish((HDROP)wParam);
        return 0;
    }
    case WM_CONTEXTMENU: {
        // Right-click context menu notification. If the widget has a
        // onContextMenu handler wired, emit it; otherwise let Win32 show
        // the control's built-in context menu (Edit/SysLink/etc).
        // wParam is the widget's hwnd; lParam is the click coords in screen space.
        HWND wh = (HWND)wParam;
        Widget* sender = app->findByHwnd(wh);
        if (sender && !sender->onContextMenu.empty()) {
            ClickEvent ev;
            ev.sender = sender;
            int x = (short)LOWORD(lParam), y = (short)HIWORD(lParam);
            ev.screenPos = {(double)x, (double)y};
            sender->onContextMenu.emit(ev);
            return 0;
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    case WM_DESTROY: {
        app->unregisterHWND(hWnd);
        // Post quit only when the *top-level* window is destroyed
        if (owningWin && hWnd == owningWin->hwnd) {
            PostQuitMessage(0);
        }
        return 0;
    }
    case WM_SETCURSOR: {
        if (LOWORD(lParam) == HTCLIENT) {
            POINT pt; GetCursorPos(&pt);
            ScreenToClient(hWnd, &pt);
            HWND child = ChildWindowFromPointEx(hWnd, pt, CWP_SKIPINVISIBLE);
            if (child && child != hWnd) {
                Widget* sender = app->findByHwnd(child);
                if (sender && sender->cursor != 0) {
                    HCURSOR hc = (HCURSOR)LoadImageW(nullptr, MAKEINTRESOURCEW(sender->cursor),
                        IMAGE_CURSOR, 0, 0, LR_SHARED);
                    if (hc) { SetCursor(hc); return TRUE; }
                }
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
    inline void UseModernVisualStyle(HWND h) {
        if (h && pSetWindowTheme) pSetWindowTheme(h, L"Explorer", nullptr);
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

inline int Window::show(Application& app) {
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
    // When maximized, add WS_MAXIMIZE to the create style so the
    // window is born maximized (Windows positions+sizes it on the
    // monitor before first paint).
    if (maximized) style |= WS_MAXIMIZE;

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
    HMONITOR dpiMon = nullptr;
    {
        POINT ptZero{ 0, 0 };
        EnumDisplayMonitors(nullptr, nullptr,
            [](HMONITOR m, HDC, LPRECT, LPARAM data) -> BOOL {
                MONITORINFO mi; mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(m, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY)) {
                    *reinterpret_cast<HMONITOR*>(data) = m;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&dpiMon));
        if (!dpiMon) dpiMon = MonitorFromPoint(ptZero, MONITOR_DEFAULTTOPRIMARY);
    }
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
    HMONITOR mon = nullptr;
    POINT ptZero{ 0, 0 };
    EnumDisplayMonitors(nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT, LPARAM data) -> BOOL {
            MONITORINFO mi; mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(m, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY)) {
                *reinterpret_cast<HMONITOR*>(data) = m;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&mon));
    if (!mon) mon = MonitorFromPoint(ptZero, MONITOR_DEFAULTTOPRIMARY);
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
    // WS_EX_LAYOUTRTL for Arabic/Hebrew reading order.
    DWORD exStyle = rightToLeft ? WS_EX_LAYOUTRTL : 0;
    HWND h = CreateWindowExW(exStyle, L"GuiSdkWindow", title.c_str(), style,
        x, y, w, hgt, nullptr, nullptr, app.hInst, nullptr);
    if (!h) {
        if (app.windows.back()->windowFont) {
            DeleteObject(app.windows.back()->windowFont);
            app.windows.back()->windowFont = nullptr;
        }
        app.windows.pop_back();
        return -1;
    }
    app.windows.back()->hwnd = h;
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
    ShowWindow(h, maximized ? SW_SHOWMAXIMIZED : SW_SHOW);
    UpdateWindow(h);
    return 0;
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

} // namespace detail

inline Size Grid::OnMeasure(Size available) {
    // Resolve the `kInherit` sentinels of the spacing / padding against
    // the application's density (see VStack::OnMeasure).
    {
        const DensityMetrics& m = ActiveMetrics();
        spacingX = ResolveMetric(spacingX, m.spacing);
        spacingY = ResolveMetric(spacingY, m.spacing);
        paddingLeft = ResolveMetric(paddingLeft, m.padding);
        paddingTop = ResolveMetric(paddingTop, m.padding);
        paddingRight = ResolveMetric(paddingRight, m.padding);
        paddingBottom = ResolveMetric(paddingBottom, m.padding);
    }
    if (columns.empty()) columns.push_back({});
    if (rows.empty()) rows.push_back({});

    int nc = (int)columns.size();
    int nr = (int)rows.size();

    // Per-cell content minimums, taken from each child's preferred size and
    // spread evenly across the cells it spans.
    std::vector<std::vector<double>> colMin(nc, std::vector<double>(nr, 0.0));
    std::vector<std::vector<double>> rowMin(nr, std::vector<double>(nc, 0.0));

    for (auto& child : children) {
        if (!child->visible) continue;
        auto it = cellHints.find(child.get());
        int col = 0, row = 0, csp = 1, rsp = 1;
        if (it != cellHints.end()) { col = it->second.col; row = it->second.row; csp = it->second.colSpan; rsp = it->second.rowSpan; }
        Size cs = child->OnMeasure(available);
        int colEnd = std::min(col + csp, nc);
        int rowEnd = std::min(row + rsp, nr);
        for (int r = row; r < rowEnd; ++r)
            for (int c = col; c < colEnd; ++c) {
                colMin[c][r] = std::max(colMin[c][r], cs.w / (double)csp);
                rowMin[r][c] = std::max(rowMin[r][c], cs.h / (double)rsp);
            }
    }

    const double innerW = available.w - paddingLeft - paddingRight;
    const double innerH = available.h - paddingTop - paddingBottom;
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
    contentW = std::min(contentW, std::max(0.0, available.w));
    contentH = std::min(contentH, std::max(0.0, available.h));

    prefW_ = contentW; prefH_ = contentH;
    minW_ = prefW_; minH_ = prefH_;
    // Honour a caller-pinned size so a grid can be sized directly instead of
    // relying on Fixed rows to pin it.
    if (fixedHeightDip() > 0) { prefH_ = fixedHeightDip(); minH_ = prefH_; }
    if (fixedWidthDip()  > 0) { prefW_ = fixedWidthDip();  minW_ = prefW_; }
    growX_ = 0; growY_ = 0;
    return { prefW_, prefH_ };
}

inline void Grid::OnArrange(Rect final) {
    bounds_ = final;
    if (columns.empty()) columns.push_back({});
    if (rows.empty()) rows.push_back({});
    const int nc = (int)columns.size(), nr = (int)rows.size();

    // Track sizing goes through the SAME GridSizer::Resolve that OnMeasure
    // uses, so the two passes can never disagree about where a cell starts.
    //
    // Arrange seeds the sizer with each child's declared minimum rather than
    // re-measuring: OnMeasure already ran in this same pass (see below) and
    // wrote minW_/minH_, so re-measuring would recurse for nested grids.
    OnMeasure({ final.w, final.h });

    std::vector<std::vector<double>> colMin(nc, std::vector<double>(nr, 0.0));
    std::vector<std::vector<double>> rowMin(nr, std::vector<double>(nc, 0.0));
    for (auto& ch : children) {
        if (!ch->visible) continue;
        auto h = cellHints.find(ch.get());
        if (h == cellHints.end()) continue;
        const int col = h->second.col, row = h->second.row;
        const int csp = std::max(1, h->second.colSpan), rsp = std::max(1, h->second.rowSpan);
        const int colEnd = std::min(col + csp, nc);
        const int rowEnd = std::min(row + rsp, nr);
        if (row < 0 || col < 0 || row >= nr || col >= nc) continue;
        for (int r = row; r < rowEnd; ++r)
            for (int c = col; c < colEnd; ++c) {
                colMin[c][r] = std::max(colMin[c][r], ch->minW_ / (double)csp);
                rowMin[r][c] = std::max(rowMin[r][c], ch->minH_ / (double)rsp);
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

    // Map each cell to the widget that OWNS it (starts there), plus the set
    // of cells a span covers. A widget that starts at (c,r) but spans right
    // is placed once at its origin and the cursor jumps to colEnd, so it can
    // never be drawn twice or collide with its neighbour.
    std::vector<std::vector<Widget*>> owner(nr, std::vector<Widget*>(nc, nullptr));
    for (auto& ch : children) {
        if (!ch->visible) continue;
        auto h = cellHints.find(ch.get());
        if (h == cellHints.end()) continue;
        const int col = h->second.col, row = h->second.row;
        if (row < 0 || col < 0 || row >= nr || col >= nc) continue;
        owner[row][col] = ch.get();     // first claimant wins; later duplicates are skipped
    }

    for (int r = 0; r < nr; ++r) {
        int c = 0;
        while (c < nc) {
            Widget* child = owner[r][c];
            if (!child) { ++c; continue; }

            auto hit = cellHints.find(child);
            const int csp = std::max(1, hit != cellHints.end() ? hit->second.colSpan : 1);
            const int rsp = std::max(1, hit != cellHints.end() ? hit->second.rowSpan : 1);
            const int colEnd = std::min(c + csp, nc);
            const int rowEnd = std::min(r + rsp, nr);

            // Span box = from this cell's origin to the far edge of the last
            // spanned cell (exclusive of any trailing gap).
            const double x = colX[c];
            const double y = rowY[r];
            const double spanW = std::max(0.0, colX[colEnd - 1] + colW[colEnd - 1] - x);
            const double spanH = std::max(0.0, rowY[rowEnd - 1] + rowH[rowEnd - 1] - y);

            child->OnArrange({ x, y, spanW, spanH });

            // Blank out the cells this widget consumed so a later row/column
            // pass cannot place it again.
            for (int rr = r; rr < rowEnd; ++rr)
                for (int cc = c; cc < colEnd; ++cc)
                    if (owner[rr][cc] == child) owner[rr][cc] = nullptr;

            c = colEnd;
        }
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
    double availH = available.h;
    if (fixedHeightDip() > 0) availH = fixedHeightDip() - paddingTop - paddingBottom;
    double availW = available.w;
    if (fixedWidthDip()  > 0) availW = fixedWidthDip()  - paddingLeft - paddingRight;

    double totalFixedH = paddingTop + paddingBottom;
    double maxW = paddingLeft + paddingRight;
    double totalGrow = 0;
    int nVisible = 0;
    for (auto& c : children) {
        if (!c->visible) continue;
        ++nVisible;
        Size childAvail{ availW, availH - totalFixedH };
        Size cs = c->OnMeasure(childAvail);
        if (cs.h <= 0) cs.h = 0;
        if (cs.w <= 0) cs.w = 0;
        totalFixedH += cs.h;
        if (cs.w > maxW) maxW = cs.w;
        totalGrow += c->growY_;
    }
    // Gap budget must be derived from the VISIBLE child count:
    // n visible children get n-1 gaps, not n.
    totalFixedH += detail::GapBudget::Make(nVisible, spacing).total;
    prefW_ = (maxW > 0 ? maxW : 0);
    prefH_ = totalFixedH;
    minW_  = prefW_;
    minH_  = 0;
    // A pinned height wins over the measured content height. This is
    // what lets a caller reserve exactly N DIPs for a stack (and, combined
    // with the overflow logic in OnArrange, clip/shrink the content to fit)
    // instead of having to fake it with a Grid.
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
    if (fixedWidthDip()  > 0) prefW_ = fixedWidthDip();
    growX_ = 1;     // a stack typically wants all available width
    // Preserve a caller-set growY_; only default to 0 when the caller said
    // nothing. Without this guard, VStack silently discarded
    // setFlexGrowY() on every measure pass.
    if (totalGrow == 0 && growY_ == 0) growY_ = 0;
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
    // Give each child the FULL remaining height when measuring
    // so it can declare its preferred (or min) height, instead of
    // shrinking `available` greedily and giving later children 0.
    std::vector<Size> childSizes;
    childSizes.reserve(children.size());
    for (auto& c : children) {
        if (!c->visible) { childSizes.push_back(Size{0,0}); continue; }
        Size cs = c->OnMeasure({ innerW, remaining });
        childSizes.push_back(cs);
    }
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
        Size& cs = childSizes[idx];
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
    double availW = available.w;
    double availH = available.h;
    if (fixedWidthDip() > 0) availW = fixedWidthDip() - paddingLeft - paddingRight;
    if (fixedHeightDip() > 0) availH = fixedHeightDip() - paddingTop - paddingBottom;
    if (availW < 1) availW = 1;
    if (availH < 1) availH = 1;

    double totalFixedW = paddingLeft + paddingRight;
    double maxH = paddingTop + paddingBottom;
    if (!wrap) {
        double totalGrow = 0;
        int nVisible = 0;
        for (auto& c : children) {
            if (!c->visible) continue;
            ++nVisible;
            Size childAvail{ availW - totalFixedW, availH - paddingTop - paddingBottom };
            Size cs = c->OnMeasure(childAvail);
            if (cs.w <= 0) cs.w = 0;
            if (cs.h <= 0) cs.h = 0;
            totalFixedW += cs.w;
            if (cs.h > maxH) maxH = cs.h;
            totalGrow += c->growX_;
        }
        // Derive the gap budget from the VISIBLE child count — n visible
        // children produce n-1 gaps. Counting hidden children here reserved
        // extra gaps that the arrange pass (which skips them) never spends.
        totalFixedW += detail::GapBudget::Make(nVisible, spacing).total;
        prefW_ = totalFixedW; prefH_ = maxH; minW_ = 0; minH_ = maxH;
        // A caller-pinned size wins over the measured content size.
        if (fixedHeightDip() > 0) { prefH_ = fixedHeightDip(); minH_ = prefH_; }
        if (fixedWidthDip() > 0) { prefW_ = fixedWidthDip(); minW_ = prefW_; }
        // Preserve a caller-set growX_; only default to 0 when the caller
        // did not ask for it. (`growX_ = totalGrow > 0 ? 1 : 0` discarded
        // setFlexGrow() on every measure pass before that, so an HStack
        // could never actually be told to absorb leftover width.)
        if (totalGrow == 0) growX_ = 0;
        growY_ = 0;
        return { minW_, prefH_ };
    }

    // Wrap mode — greedy line-breaking
    std::vector<Size> childSizes;
    childSizes.reserve(children.size());
    for (auto& c : children) {
        if (!c->visible) { childSizes.push_back({0, 0}); continue; }
        // Measure with full available width so child can use it
        Size cs = c->OnMeasure({availW, availH});
        childSizes.push_back(cs);
    }

    struct Row { double width = 0, height = 0; std::vector<size_t> indices; };
    std::vector<Row> rows;
    Row currentRow;
    for (size_t i = 0; i < children.size(); ++i) {
        if (!children[i]->visible) continue;
        double cw = childSizes[i].w;
        double ch = childSizes[i].h;
        double rowW = currentRow.width;
        double gap = (currentRow.indices.empty() ? 0 : spacing);
        if (!currentRow.indices.empty() && rowW + gap + cw > availW && availW > 0) {
            rows.push_back(currentRow);
            currentRow = Row{};
        }
        currentRow.indices.push_back(i);
        currentRow.width += (currentRow.indices.size() > 1 ? spacing : 0) + cw;
        if (ch > currentRow.height) currentRow.height = ch;
    }
    if (!currentRow.indices.empty()) rows.push_back(currentRow);

    double totalW = paddingLeft + paddingRight;
    double totalH = paddingTop + paddingBottom;
    double maxRowW = 0;
    for (auto& row : rows) {
        maxRowW = std::max(maxRowW, row.width);
        totalH += row.height;
        if (&row != &rows.back()) totalH += wrapSpacing;
    }
    // Stretch reports the full available width (each row stretches to fill
    // it during arrange), so parent containers give us enough room not to
    // wrap again on the next measure pass.
    if (align == Align::Stretch) {
        totalW = available.w;
        growX_ = 1;
    } else {
        totalW += maxRowW;
        growX_ = 0;
    }
    prefW_ = totalW; prefH_ = totalH; minW_ = 0; minH_ = 0;
    // Honour a caller-pinned size in wrap mode as well, and stop clobbering
    // a caller-set growX_ (see the no-wrap branch above).
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
    if (fixedWidthDip() > 0) { prefW_ = fixedWidthDip(); growX_ = 0; }
    growY_ = 0;
    return { prefW_, prefH_ };
}

inline void HStack::OnArrange(Rect final) {
    bounds_ = final;
    double availW = final.w - paddingLeft - paddingRight;
    if (!wrap) {
        // Original no-wrap arrange (lines 1157-1266 equivalent)
        double x = final.x + paddingLeft;
        double innerH = final.h - paddingTop - paddingBottom;
        std::vector<Size> childSizes;
        childSizes.reserve(children.size());
        for (auto& c : children) {
            if (!c->visible) { childSizes.push_back({0,0}); continue; }
            Size cs = c->OnMeasure({availW, innerH});
            childSizes.push_back(cs);
        }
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
            Size& cs = childSizes[idx];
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
    std::vector<Size> childSizes;
    childSizes.reserve(children.size());
    for (auto& c : children) {
        if (!c->visible) { childSizes.push_back({0,0}); continue; }
        Size cs = c->OnMeasure({availW, final.h - paddingTop - paddingBottom});
        childSizes.push_back(cs);
    }

    struct Row { double width = 0, height = 0; std::vector<size_t> indices; };
    std::vector<Row> rows;
    Row curRow;
    for (size_t i = 0; i < children.size(); ++i) {
        if (!children[i]->visible) continue;
        double cw = childSizes[i].w;
        double ch = childSizes[i].h;
        if (!curRow.indices.empty() && curRow.width + spacing + cw > availW && availW > 0) {
            rows.push_back(curRow);
            curRow = Row{};
        }
        curRow.indices.push_back(i);
        curRow.width += (curRow.indices.size() > 1 ? spacing : 0) + cw;
        if (ch > curRow.height) curRow.height = ch;
    }
    if (!curRow.indices.empty()) rows.push_back(curRow);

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
    Size inner{ available.w, std::max(0.0, available.h - detail::kGroupBoxChrome) };
    if (body) {
        // The call is needed for its side effect: it sets the body's own
        // prefW_ / prefH_, which is what we read below.
        body->OnMeasure(inner);
        // Read prefW_, NOT the Size that OnMeasure returned.
        //
        // A body that is an HStack reports { minW_, prefH_ } — and an
        // HStack's minW_ is 0 by design ("a stack may be squeezed"). Using
        // that returned width therefore set the GroupBox's own preferred
        // width to 0, so a GroupBox in an HStack collapsed to nothing. (The
        // IpAddress hit the same trap for its composite row — see
        // IpAddress_::OnArrange.)
        prefW_ = body->prefW_;
        prefH_ = body->prefH_ + detail::kGroupBoxChrome;
        minW_ = body->prefW_;
        minH_ = 0;
    } else { prefW_ = prefH_ = 0; }
    growX_ = 1; growY_ = 0;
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
        body->OnMeasure({ bodyRect.w, bodyRect.h });
        body->OnArrange(bodyRect);
    }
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
    }
}
inline void GroupBox_::OnSync() {
    if (hwnd) {
        SetWindowTextW(hwnd, title.c_str());
        SyncPosAndEnable();
    }
    if (body) detail::Walk(body.get(), [&](Widget& cw) { cw.OnSync(); });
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

inline Size ScrollView_::OnMeasure(Size available) {
    if (!body) {
        // No content yet: honour pinned dimensions or fall back to available space.
        // Returning (0,0) breaks parent containers that try to measure us.
        prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : available.w;
        prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : available.h;
        minW_ = 0; minH_ = 0; growX_ = 1;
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

    // Measure content unconstrained on the scrolling axis so we learn its
    // true size instead of a value clamped by the viewport we are about to
    // create. The height budget is large so a nested ScrollView still
    // reports its real content upward. The reported size is then clamped
    // to (parent budget * 8) so a runaway content size does not produce
    // a 1e6-page Win32 scrollbar whose thumb pixel moves sub-pixel.
    const double parentBudget = std::isfinite(available.h) ? available.h : 8000.0;
    Size bs = body->OnMeasure({ std::max(1.0, available.w - gutW), parentBudget * 8.0 });
    contentW_ = std::min(bs.w, 65535.0);
    contentH_ = std::min(bs.h, 65535.0);

    double viewW = std::max(1.0, available.w - gutW);
    double viewH = std::max(1.0, available.h - gutH);
    minW_ = 0; minH_ = 0; growX_ = 1;

    if (fixedWidthDip() > 0 || fixedHeightDip() > 0) {
        // Pinned: report exactly what the caller asked for. The remaining
        // axis falls back to the space the parent offered (plus the gutter
        // we reserved for the scrollbar, so the content keeps its width).
        prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : (viewW + gutW);
        prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : (viewH + gutH);
        return { minW_, prefH_ };
    }

    prefW_ = viewW + gutW;
    prefH_ = (contentH_ + gutH <= available.h) ? contentH_ + gutH : viewH;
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
    body->OnMeasure({ contentRect.w, contentRect.h });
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

    const double s = detail::Scale();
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
                    HDWP next = DeferWindowPos(hdwp, cw.hwnd, nullptr,
                        (int)std::lround(cw.bounds_.x * s),
                        (int)std::lround(cw.bounds_.y * s),
                        (int)std::lround(cw.bounds_.w * s),
                        (int)std::lround(cw.bounds_.h * s),
                        SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
                    if (next) hdwp = next;
                });
                EndDeferWindowPos(hdwp);
            }
        }

        detail::Walk(body.get(), [&](Widget& cw) { cw.OnSync(); });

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
    const bool vis = show && visible;
    auto apply = [vis](HWND h) {
        if (!h) return;
        ::SetWindowPos(h, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
            (vis ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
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
      growX_ = expandWidth ? 1 : 0;
      growY_ = expandHeight ? 1 : 0;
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
        wchar_t buf[512]{};
        GetWindowTextW(hwnd, buf, 512);
        const std::wstring want = bindText ? bindText->get() : text;
        if (want != buf) SetWindowTextW(hwnd, want.c_str());
    }
    SyncPosAndEnable();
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
        onClick.emit(ev);
        return 0;
    }
    return 1;
}

// ───────────────────── Edit ─────────────────────

  inline Size Edit::OnMeasure([[maybe_unused]] Size available) {
      growX_ = 0; growY_ = 0;
      const DensityMetrics& m = ActiveMetrics();
      // `fixedHeight` / `fixedWidth` are the base-class fields (user-DIPs).
      // Edit deliberately does NOT shadow them: a shadowing copy would be
      // written by `Options::common` but never read here, silently dropping
      // the requested size.
      if (fixedHeightDip() > 0) { prefH_ = fixedHeightDip(); }
      else { prefH_ = multiline ? m.rowHeight * 2.0 : m.rowHeight - 2.0; }
      prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : m.fieldWidth;
      if (expandWidth) growX_ = 1;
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
        int len = GetWindowTextLengthW(hwnd);
        std::wstring cur(len + 1, L'\0');
        GetWindowTextW(hwnd, &cur[0], len + 1);
        cur.resize(len);
        if (cur != text) SetWindowTextW(hwnd, text.c_str());
    }
    // Re-assert the cue banner whenever the model says "empty". OnCreate
    // only set EM_SETCUEBANNER once, at creation time. After that the
    // banner lives inside the native edit control and Win32 hides it as
    // soon as the user types — it does NOT come back on its own when the
    // text is cleared programmatically (SetText(L"") / EM_SETSEL+Del),
    // leaving the user staring at a blank box. Re-issuing
    // EM_SETCUEBANNER on each sync while `text` is empty restores the
    // hint; it's a cheap no-op when the banner is already shown.
    if (!placeholder.empty() && text.empty()) {
        ::SendMessageW(hwnd, EM_SETCUEBANNER, TRUE, (LPARAM)placeholder.c_str());
    }
    SyncPosAndEnable();
}
inline LRESULT Edit::OnWin32Message([[maybe_unused]] HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND && HIWORD(w) == EN_CHANGE && (HWND)l == hwnd) {
        // Use a dynamic std::wstring sized to the actual text length so we
        // support up to Edit's 32 KB text limit (EM_LIMITTEXT, default
        // ~30000).
        int len = GetWindowTextLengthW(hwnd);
        std::wstring cur(len + 1, L'\0');
        GetWindowTextW(hwnd, &cur[0], len + 1);
        cur.resize(len);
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
    growX_ = 0; growY_ = 0;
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
        wchar_t buf[512]{};
        GetWindowTextW(hwnd, buf, 512);
        if (s != buf) SetWindowTextW(hwnd, s.c_str());
    } else {
        wchar_t buf[512]{};
        GetWindowTextW(hwnd, buf, 512);
        if (text != buf) SetWindowTextW(hwnd, text.c_str());
    }
    SyncPosAndEnable();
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
    growX_ = 0; growY_ = 0;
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
// widget's physical size. The traditional LoadImage path for
// resource-only bitmaps is preserved as fallback.
inline void Image::OnArrange(Rect final) { bounds_ = final; }
inline void Image::OnCreate(HWND parent, HINSTANCE hi) {
    // Empty state is silent visually (the ImageDrawItem handler already
    // returns FALSE when gdiImage is null) but worth logging so a caller
    // who forgot to assign a source gets a hint in the debug log.
    if (filePath.empty() && resourceName.empty()) {
        wchar_t b[256];
        swprintf(b, 256, L"  Image: no filePath or resourceName set — control will be blank");
        DbgLog(b);
    }
    hwnd = CreateWindowDip(0, L"STATIC", nullptr,
        WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, bounds_, parent, hi);
    if (!filePath.empty()) {
        // Gdiplus::Image is owned by std::unique_ptr, auto-deleted on
        // Image widget destruction.
        Gdiplus::Image* raw = Gdiplus::Image::FromFile(filePath.c_str());
        if (raw && raw->GetLastStatus() == Gdiplus::Ok) {
            gdiImage.reset(raw);
        } else {
            if (raw) delete raw;
            gdiImage.reset();
        }
    }
}
inline void Image::OnSync() {
    SyncPosAndEnable();
    SyncInvalidate();
}
inline LRESULT ImageDrawItem(HWND h, WPARAM, LPARAM l) {
    DRAWITEMSTRUCT* dis = (DRAWITEMSTRUCT*)l;
    if (!dis || dis->CtlType != ODT_STATIC) return FALSE;
    Widget* wgt = (Widget*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!wgt) return FALSE;
    Image& img = wgt->as<Image>();
    if (!img.gdiImage) return FALSE;
    Gdiplus::Graphics g(dis->hDC);
    g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    Gdiplus::Image* gdiImg = img.gdiImage.get();
    Gdiplus::RectF dest(0, 0, (Gdiplus::REAL)dis->rcItem.right, (Gdiplus::REAL)dis->rcItem.bottom);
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
          w.growX_ = 0; w.growY_ = 0;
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
    WORD initialWin = (initial == 1 ? BST_CHECKED
                     : initial == 2 && triState ? BST_INDETERMINATE
                     : BST_UNCHECKED);
    ::SendMessageW(hwnd, BM_SETCHECK, initialWin, 0);
    // Keep the model consistent with what the control now shows.
    checkState = initial;
    checked = (checkState == 1);
}
inline void Checkbox::OnSync() {
    if (!hwnd) return;
    {
        wchar_t buf[512]{};
        GetWindowTextW(hwnd, buf, 512);
        if (text != buf) SetWindowTextW(hwnd, text.c_str());
    }
    SyncPosAndEnable();
    ::InvalidateRect(hwnd, nullptr, TRUE);
    ::UpdateWindow(hwnd);
    // Read the hwnd state into checkState (so tristate values
    // round-trip correctly across OnSync).
    LRESULT cur = ::SendMessageW(hwnd, BM_GETCHECK, 0, 0);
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
        wchar_t buf[512]{};
        GetWindowTextW(hwnd, buf, 512);
        if (text != buf) SetWindowTextW(hwnd, text.c_str());
    }
    SyncPosAndEnable();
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
        // walk the sibling Radio widgets (those whose hwnd is a child
        // of the same parent HWND) and explicitly set checked=false
        // on each so the model stays in sync with what the user sees.
        // We also push the new state to bindValue (single source of
        // truth flows back to other bound widgets).
        if (parentHwnd) {
            Application* app = detail::g_currentApp;
            // Iterate children of parentHwnd and find ones that are
            // also Radio widgets — App's widgetOf map gives us O(1)
            // lookup by hwnd.
            HWND ch = GetWindow(parentHwnd, GW_CHILD);
            for (; ch; ch = GetWindow(ch, GW_HWNDNEXT)) {
                Widget* wgt = app ? app->findByHwnd(ch) : nullptr;
                if (!wgt) continue;
                if (wgt == this) continue;
                if (wgt->kind() && wcscmp(wgt->kind(), L"Radio") == 0) {
                    // Setting checked=false on every sibling Radio
                    // (regardless of group) is conservative; WS_GROUP
                    // already enforces the visible UI so this only
                    // affects the SDK's model.
                    static_cast<Radio*>(wgt)->checked = false;
                }
            }
        }
        { ChangeEvent ev; ev.sender = this; onChange.emit(ev); }
        return 0;
    }
    return 1;
}

// ───────────────────── ComboBox ─────────────────────

inline Size ComboBox_::OnMeasure([[maybe_unused]] Size available) {
    growX_ = 0; growY_ = 0;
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
    SetWindowPosDip(hwnd, bounds_);
    EnableWindow(hwnd, enabled);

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
    growX_ = 0; growY_ = 0;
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
}
inline void ListBox_::OnSync() {
    SyncPosAndEnable();
    if (!hwnd) return;
    // Mirror programmatic selectedIndex into the native listbox so
    // changing it in code (e.g. after AddItem) moves the highlight and
    // scrolled-into-view state together. Skip when already in sync to
    // avoid re-entrant spurious LBN_SELCHANGE.
    LRESULT cur = ::SendMessageW(hwnd, LB_GETCURSEL, 0, 0);
    if ((int)cur != selectedIndex) ::SendMessageW(hwnd, LB_SETCURSEL, (WPARAM)selectedIndex, 0);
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
    growX_ = 0; growY_ = 0;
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
    // Some MinGW headers still gate LVS_CHECKBOXES — define if missing.
#ifndef LVS_CHECKBOXES
#define LVS_CHECKBOXES 0x4
#endif
    if (checkboxes) style |= LVS_CHECKBOXES;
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
    if (selectedIndex >= 0) {
        LRESULT cur = ListView_GetNextItem(hwnd, -1, LVNI_SELECTED);
        if (cur != selectedIndex) ListView_SetItemState(hwnd, selectedIndex, LVIS_SELECTED, LVIS_SELECTED);
    }
    // Re-resolve the column widths on every sync. The control may have
    // been resized since the last pass (a window resize, a DPI change),
    // and a flexible column has to follow the new width.
    ApplyColumnLayout(AvailableWidth());
}
  inline LRESULT ListView_::OnWin32Message([[maybe_unused]] HWND h, UINT m, [[maybe_unused]] WPARAM w, LPARAM l) {
      if (m == WM_NOTIFY) {
          NMHDR* nm = (NMHDR*)l;
          if (nm->hwndFrom != hwnd) return 1;
          if (nm->code == LVN_ITEMCHANGED || nm->code == NM_CLICK) {
              selectedIndex = ListView_GetNextItem(hwnd, -1, LVNI_SELECTED);
              { SelectEvent ev; ev.sender = this; ev.index = selectedIndex; onItemSelect.emit(ev); }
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
                  wchar_t buf[512]{};
                  LVITEMW it{};
                  it.iSubItem = 0;
                  it.cchTextMax = 512;
                  it.pszText = buf;
                  if (::SendMessageW(hwnd, LVM_GETITEMTEXTW, lv->iItem, (LPARAM)&it)) {
                      const std::wstring edited(buf, (size_t)it.cchTextMax);
                      // Trim the trailing NULs the control reports.
                      size_t n = edited.find(L'\0');
                      std::wstring clean = (n == std::wstring::npos) ? edited : edited.substr(0, n);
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
    growX_ = 0; growY_ = 0;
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
    HTREEITEM h = TreeView_InsertItem(hTv, &is);
    for (auto& c : n.children) AddTreeNodeAndReturn(hTv, h, c);
    return h;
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
}
inline void TreeView_::OnSync() {
    if (!hwnd) return;
    SyncPosAndEnable();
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
        size_t targetIdx = it->second;
        size_t cur = 0;
        std::function<void(std::vector<TreeNode>&)> removeAt =
            [&](std::vector<TreeNode>& v) {
            for (size_t i = 0; i < v.size(); ++i) {
                if (cur == targetIdx) {
                    v.erase(v.begin() + i);
                    return;
                }
                ++cur;
                removeAt(v[i].children);
            }
        };
        removeAt(roots);
    }
    TreeView_DeleteItem(hwnd, h);
    // Drop our handle from the index BEFORE rebuilding, so the
    // rebuild doesn't list this dead HTREEITEM.
    handleIndex.erase(h);
    auto hit = std::find(nodeHandles.begin(), nodeHandles.end(), h);
    if (hit != nodeHandles.end()) nodeHandles.erase(hit);
    detail::RebuildTreeViewIndex(*this);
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
            onSelect.emit(ev);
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
                wchar_t buf[512]{};
                TVITEMW it{};
                it.hItem = item;
                it.mask = TVIF_TEXT;
                it.pszText = buf;
                it.cchTextMax = 512;
                if (TreeView_GetItem(hwnd, &it)) {
                    std::wstring edited(buf);
                    size_t nul = edited.find(L'\0');
                    if (nul != std::string::npos) edited.resize(nul);
                    SetNodeText(index, edited);
                }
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
      growX_ = 1; growY_ = 1;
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
    double contentH = 0;
    for (auto& tp : tabs) {
        if (!tp.body) continue;
        Size ps = tp.body->OnMeasure({ std::max(1.0, available.w -
                                        detail::kTabBodyInsetL - detail::kTabBodyInsetR),
                                      std::max(1.0, available.h - chromeH) });
        contentH = std::max(contentH, ps.h);
    }
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
    else                 prefH_ = std::max(bodyMinH + chromeH, contentH + chromeH);

    // If parent offered less, accept that
    if (prefW_ > available.w) prefW_ = available.w;
    if (prefH_ > available.h) prefH_ = available.h;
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
    ShowWindow(hwnd, SW_SHOW);
    // Clamp selectedIndex for the initial show pass too.
    int si = tabs.size() > 0
        ? std::clamp(selectedIndex, 0, (int)tabs.size() - 1)
        : -1;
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
    if (hwnd) {
        TCITEMW t{}; t.mask = TCIF_TEXT; t.pszText = (LPWSTR)tabs[i].title.c_str();
        TabCtrl_InsertItem(hwnd, i, &t);
    }
    return i;
}
inline void TabControl_::RemoveTab(int i) {
    if (i < 0 || i >= (int)tabs.size()) return;
    // Also tear down the body widget tree (its hwnds live under TabControl's hwnd)
    if (tabs[i].body) {
        detail::WalkDeep(tabs[i].body.get(), [](Widget& cw) {
            if (cw.hwnd) DestroyWindow(cw.hwnd);
        });
    }
    tabs.erase(tabs.begin() + i);
    if (hwnd) TabCtrl_DeleteItem(hwnd, i);
    if (selectedIndex >= (int)tabs.size())
        selectedIndex = tabs.empty() ? 0 : (int)tabs.size() - 1;
}
inline void TabControl_::SetTabTitle(int i, const std::wstring& title) {
    if (i < 0 || i >= (int)tabs.size()) return;
    tabs[i].title = title;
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
// Body visibility is enforced in OnAfterSync (below) which runs
// *last*, so it can't be clobbered by any descendant OnSync
// SetWindowPos call.
}

inline void TabControl_::OnAfterSync() {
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
    growX_ = 0; growY_ = 0;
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
    ::SendMessageW(hwnd, TBM_SETRANGE, TRUE, MAKELONG(minValue, maxValue));
    ::SendMessageW(hwnd, TBM_SETPOS, TRUE, value);
    if (tickFreq > 0) ::SendMessageW(hwnd, TBM_SETTICFREQ, tickFreq, 0);
}
inline void Slider::OnSync() {
    if (!hwnd) return;
    SyncPosAndEnable();
    int cur = (int)::SendMessageW(hwnd, TBM_GETPOS, 0, 0);
    if (cur != value) ::SendMessageW(hwnd, TBM_SETPOS, TRUE, value);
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
    growX_ = 0; growY_ = 0;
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
    ::SendMessageW(hwnd, PBM_SETRANGE, 0, MAKELONG(minValue, maxValue));
    ::SendMessageW(hwnd, PBM_SETPOS, value, 0);
    if (marquee) ::SendMessageW(hwnd, PBM_SETMARQUEE, TRUE, marqueeMs);
}
  inline void Progress::OnSync() {
      if (!hwnd) return;
      SyncPosAndEnable();
      // Only push to hwnd if the value actually changed. Without
      // this, every layout pass (e.g. window resize, DPI change) re-issued
      // PBM_SETPOS and erased any in-flight Step()/Delta() animation,
      // making the progress bar flicker when the user did anything that
      // caused a layout. We pull the current value with PBM_GETPOS before
      // comparing — PBM_GETPOS is cheap (no message overhead beyond a
      // window-message round trip).
      LRESULT cur = ::SendMessageW(hwnd, PBM_GETPOS, 0, 0);
      if ((int)cur != value) ::SendMessageW(hwnd, PBM_SETPOS, value, 0);
  }

inline Size Scrollbar_::OnMeasure([[maybe_unused]] Size available) {
    growX_ = 0; growY_ = 0;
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
    growX_ = 0; growY_ = 0;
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
    growX_ = 0; growY_ = 0;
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
}
inline void DateTimePicker::OnSync() {
    SyncPosAndEnable();
    // Re-push the value so programmatic changes after construction
    // take effect (DateTime_SetSystemtime only fired once in OnCreate).
    if (hwnd && value.wYear) DateTime_SetSystemtime(hwnd, GDT_VALID, &value);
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
    growX_ = 0; growY_ = 0;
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
    const double s = detail::Scale();
    const int px = (int)std::lround(bounds_.x * s);
    const int py = (int)std::lround(bounds_.y * s);
    const int pw = (int)std::lround(std::max(1.0, bounds_.w) * s);
    const int ph = (int)std::lround(std::max(1.0, bounds_.h) * s);

    hwnd = CreateWindowExW(0, L"STATIC", nullptr,
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        px, py, pw, ph, parent, nullptr, hi, nullptr);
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
    SetWindowPosDip(hwnd, bounds_);
    // The four Edit fields are children of the container HWND, not of the
    // top-level window, so the generic tree walk never reaches them.
    if (auto* row = detail::ipCompositeRow[this]) {
        detail::Walk(row, [](Widget& w) { w.OnSync(); });
    }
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
    growX_ = 0; growY_ = 0;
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
    if (rangeMin.wYear && rangeMax.wYear) {
        SYSTEMTIME range[2] = { rangeMin, rangeMax };
        MonthCal_SetRange(hwnd, GDTR_MIN | GDTR_MAX, range);
    }
}
inline void MonthCalendar_::OnSync() {
    SyncPosAndEnable();
}
inline LRESULT MonthCalendar_::OnWin32Message([[maybe_unused]] HWND h, UINT m, [[maybe_unused]] WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY) {
        NMHDR* nm = (NMHDR*)l;
        // MCN_SELCHANGE is the right event: it fires only when the
        // *selected* date actually changes, avoiding duplicate onSelect
        // emissions.
        if (nm->hwndFrom == hwnd && nm->code == MCN_SELCHANGE) {
            MonthCal_GetCurSel(hwnd, &value);
            SelectEvent ev; ev.sender = this; ev.index = 0; onSelect.emit(ev);
            return 0;
        }
    }
    return 1;
}

// ───────────────────── Toolbar / Statusbar / Rebar / Pager / Animate ─────────────────────

inline Size Toolbar_::OnMeasure(Size available) {
    growX_ = 0; growY_ = 0;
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
        RebuildImageList();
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
    // TB_ADDSTRING, and a button refers to its text by INDEX.
    //
    // The alternative — putting a pointer to the caller's string into
    // TBBUTTON::iString — is what this code used to do, and it was
    // broken in two ways:
    //   * the strings were collected in a local std::vector<wstring>,
    //     so every pointer dangled the moment OnCreate returned;
    //   * std::vector reallocates as it grows, which invalidates the
    //     pointers of all but the last element — so even before the
    //     vector died, all but the last button had already lost its
    //     text.
    //
    // TB_ADDSTRING copies the string into the toolbar, so the caller's
    // buffer may die immediately. It returns the base index of the
    // string it added.
    // The buttons' pictures come from the toolbar's OWN image list:
    // TBBUTTON::iBitmap is an INDEX into the attached list, not a resource
    // id and not a bitmap handle. The old code put the comctl32 "standard
    // toolbar bitmap" indices (STD_FILEOPEN, STD_PRINT, ...) straight into
    // iBitmap while never attaching a list, so every button drew nothing.
    //
    // It could not have worked either way: those STD_* indices address the
    // comctl32 standard bitmaps, which are not loadable resources on
    // modern Windows (comctl32.dll v6 exposes no RT_BITMAP resources).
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
        b.fsState = TBSTATE_ENABLED;
        b.fsStyle = BTNS_BUTTON;
        if (buttons[i].dropdown) b.fsStyle = BTNS_DROPDOWN;
        // Toolbar IDs in 3000-range to avoid collision
        // with MenuBar (5000-range) and Statusbar (100-range).
        b.idCommand = (int)(3000 + i);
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
}
inline void Toolbar_::OnSync() {
    if (!hwnd) return;
    SyncPosAndEnable();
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
        int idx = (id >= 3000) ? (id - 3000) : -1;
        if (idx >= 0 && (size_t)idx < buttons.size() && !buttons[idx].onClick.empty()) {
            ClickEvent ev; ev.sender = this;
            buttons[idx].onClick.emit(ev);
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
    growX_ = 0; growY_ = 0;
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
    const double s = detail::Scale();
    const int wPx = (int)std::lround(bounds_.w * s);
    std::vector<int> pp(n + 1);
    for (int i = 0; i < n; ++i) {
        if (parts[i].width > 0) pp[i] = wPx - (int)std::lround(parts[i].width * s);
        else if (i == n - 1)  pp[i] = -1;
        else                  pp[i] = wPx / n * (n - i);
    }
    ::SendMessageW(hwnd, SB_SETPARTS, (WPARAM)n, (LPARAM)pp.data());

    // Push the part text too — user code that mutates parts[i].text after
    // construction (the common case) needs its edits to reach the HWND.
    for (int i = 0; i < n; ++i) {
        ::SendMessageW(hwnd, SB_SETTEXT, (WPARAM)i, (LPARAM)parts[i].text.c_str());
        if (parts[i].icon != StockIcon::None) {
            HICON hi = detail::StockIconHandle(parts[i].icon);
            if (hi) ::SendMessageW(hwnd, SB_SETICON, (WPARAM)i, (LPARAM)hi);
        }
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
    growX_ = 0; growY_ = 0;
    prefW_ = fixedWidthDip() > 0 ? fixedWidthDip() : std::max(100.0, available.w);
    prefH_ = fixedHeightDip() > 0 ? fixedHeightDip() : 56.0;
    minW_ = prefW_; minH_ = prefH_;
    return { prefW_, prefH_ };
}
inline void Rebar_::OnArrange(Rect final) { bounds_ = final; }
inline void Rebar_::OnCreate(HWND parent, HINSTANCE hi) {
    hwnd = CreateWindowDip(0, REBARCLASSNAMEW, nullptr,
        WS_CHILD | WS_VISIBLE | CCS_TOP | CCS_NODIVIDER | RBS_AUTOSIZE, bounds_, parent, hi);
    detail::UseModernVisualStyle(hwnd);
    // The rebar owns its band children, so it has to answer the
    // WM_CTLCOLOR* messages they send it.
    detail::InstallNotifyForwarder(hwnd);
    REBARINFO ri{}; ri.cbSize = sizeof(ri);
    ::SendMessageW(hwnd, RB_SETBARINFO, 0, (LPARAM)&ri);
      // Bands are children of the Rebar (hwnd), not the top-level window
      // (parent). This makes RB_INSERTBAND work correctly and lets
      // TabControl's body-hide pass find and hide them.
      for (auto& band : bands) {
        if (!band.child) continue;
        Widget* b = band.child.get();
        detail::CreateSubtree(b, hwnd, hi);
        if (b->hwnd) {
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
              rb.cxMinChild = detail::DipToPx(band.minWidth   > 0 ? band.minWidth   : 200);
              rb.cyMinChild = detail::DipToPx(band.minHeight  > 0 ? band.minHeight  : 24);
              rb.cx        = detail::DipToPx(band.initialCx  > 0 ? band.initialCx  : 400);
            // Per-band title. If the user didn't set one, fall back to
            // "Band N" so it's still descriptive — never L"" which
            // RBS_UNDOC_CHEVRON-styles would render as an ugly blank
            // gripper.
            std::wstring titleText = band.title;
            if (titleText.empty()) {
                titleText = L"Band";
            }
            rb.lpText = (LPWSTR)titleText.c_str();
            ::SendMessageW(hwnd, RB_INSERTBAND, -1, (LPARAM)&rb);
        }
    }
}
inline void Rebar_::OnSync() {
    SyncPosAndEnable();
}

inline Size Pager_::OnMeasure(Size available) {
    growX_ = 0; growY_ = 0;
    prefW_ = std::max(100.0, available.w);
    prefH_ = 48;
    // Respect explicit fixedHeight / fixedWidth so callers can
    // constrain the viewport to a specific size. Without this the Pager
    // always claims a 48 DIP-tall, full-width rect, even when the host
    // layout wants something else (and the user ends up with a non-
    // scrollable viewport that never scrolls because the body fits).
    if (fixedWidthDip() > 0) prefW_ = fixedWidthDip();
    if (fixedHeightDip() > 0) prefH_ = fixedHeightDip();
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
}
// Pager's content widgets need to be measured/arranged inside the
// Pager's bounds AND those bounds need to be propagated to their
// position via SetWindowPos. Without this, content widgets stayed at
// their initial (0,0) SetWindowPos from creation — invisible (because
// (0,0) might be outside the client area) or stacked at the top-left.
inline void Pager_::OnArrange(Rect final) {
    bounds_ = final;
    if (content) {
        // Give the content a "fits inside Pager" rect. We don't try to
        // emulate the full PagerControl scrollable-coord model here —
        // that's a much larger feature. Instead we treat Pager like
        // a simple frame: content fills the Pager's client area, may
        // overflow, and the user can wrap in ScrollView if they need
        // real scrolling.
        content->OnMeasure({ final.w, final.h });
        content->OnArrange({ 0, 0, final.w, final.h });
    }
}
inline void Pager_::OnSync() {
    if (!hwnd) return;
    SyncPosAndEnable();
    // The content's own OnSync (called by WalkDeep from syncAll) handles
    // SetWindowPos for each child widget relative to Pager's hwnd. But
    // WalkDeep doesn't recurse through `content` field — so explicitly
    // walk content here too. Without this, content widgets stay at
    // their (0,0,0,0) initial position.
    if (content) detail::WalkDeep(content.get(), [](Widget& cw) { cw.OnSync(); });
}

inline Size Animate_::OnMeasure([[maybe_unused]] Size available) {
    growX_ = 0; growY_ = 0;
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
    if (!filePath.empty()) Animate_Open(hwnd, filePath.c_str());
    if (autoPlay) Animate_Play(hwnd, 0, -1, -1);
}
inline void Animate_::OnSync() {
    SyncPosAndEnable();
}

// ───────────────────── RichEdit ─────────────────────

inline Size RichEdit_::OnMeasure([[maybe_unused]] Size available) {
    growX_ = 0; growY_ = 0;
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
    // Apply `runs` formatting. Until the control has a real non-zero size,
    // EM_SETCHARFORMAT against the empty/unparsed buffer silently no-ops
    // the b/i/u attributes — so we wait until bounds_ is settled.
    //
    // Once applied, the runs stay correct as long as the text length has
    // not changed. So we re-apply only on text-length change OR if we have
    // never applied them; this is also correct when the user subsequently
    // edits the text in-place via RichEdit's own UI (EN_CHANGE re-enters
    // OnWin32Message and updates `text`, which is what bumps the length).
    bool mustApplyRuns = bounds_.w > 0 && bounds_.h > 0
        && !runs.empty()
        && (!runsApplied_ || runsAppliedForTextLen_ != text.size());
    if (mustApplyRuns) {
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
        // Use GetWindowTextLengthW + a sized std::wstring to support up to
        // RichEdit's 64KB limit.
        int len = GetWindowTextLengthW(hwnd);
        std::wstring buf(len + 1, L'\0');
        GetWindowTextW(hwnd, &buf[0], len + 1);
        buf.resize(len);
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
    growX_ = 0; growY_ = 0;
    prefW_ = std::max(100.0, available.w);
    prefH_ = 0;
    minW_ = prefW_; minH_ = 0;
    return { prefW_, 0 };
}
inline void MenuBar_::OnArrange(Rect final) { bounds_ = final; }
inline void MenuBar_::OnCreate(HWND parent, [[maybe_unused]] HINSTANCE hi) {
    HMENU hMenu = CreateMenu();
    for (size_t i = 0; i < menus.size(); ++i) {
        HMENU hSub = CreatePopupMenu();
        for (size_t j = 0; j < menus[i].items.size(); ++j) {
            AppendMenuW(hSub, MF_STRING, kindId((int)i, (int)j), menus[i].items[j].text.c_str());
        }
        AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hSub, menus[i].text.c_str());
    }
    SetMenu(parent, hMenu);
    DrawMenuBar(parent);
}
inline void MenuBar_::OnSync() {}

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

// (DbgLog is defined in the detail namespace near the top of the file so
// layoutRoot, createAll, etc. can call it before they are defined below.)

} // namespace gui

#endif // GUI_DETAIL_HPP
