# gui.hpp — Win32 GUI SDK

A single-header, declarative Win32 GUI library. Native controls, v6 visual
styles, per-monitor DPI.

## Getting started

`gui.hpp` is self-contained — a single include is all you need.

```cpp
#include "gui.hpp"
using namespace gui;

int main() {
    Application app;

    Window window;
    window.title = L"Demo";
    window.size  = { 800, 600 };

    auto v = std::make_unique<VStack>();
    v->Add(Label{ Label::Options{ .text = L"Hello" } });

    Button btn{ Button::Options{ .text = L"Click me" } };
    btn.onClick.connect([](const ClickEvent&){
        MessageBoxW(nullptr, L"hi", L"x", 0);
    });
    v->Add(std::move(btn));

    window.content = std::move(v);

    window.show(app);
    return app.Run();
}
```

### Configuring a widget

Every widget takes an `Options` struct that embeds a `WidgetOptions` as its
`common` member, plus the fields specific to that widget:

```cpp
gui::Button b{ gui::Button::Options{
    .common  = { .fixedWidth = 120, .tooltip = L"Save the file" },
    .text    = L"Save",
    .primary = true,
} };
```

`Options` is an aggregate, so C++20 designated initializers work. The
widget types themselves are **not** aggregates — they have virtual
functions — so `gui::Button{ .text = L"x" }` does not compile.

Assigning to the public fields directly works too, and is equivalent:

```cpp
gui::Button b;
b.text        = L"Save";
b.fixedWidth  = 120;
```

### Units

All sizes are in **user-DIPs** (96-DPI units). The SDK converts to physical
pixels using the window's own DPI, so a `fixedWidth = 120` is 120 logical
pixels regardless of the monitor's scale factor.

Set `physicalSize = true` on a widget whose size should be interpreted as
raw physical pixels instead (raster assets that should not be upscaled). This
applies to every widget, not just `Image`:

```cpp
gui::Image img{ gui::Image::Options{
    .common = { .fixedWidth = 32, .fixedHeight = 32, .physicalSize = true },
    .filePath = L"icon.png" } };
```

## Widgets

| Widget | Description | Owns HWND? |
|---|---|---|
| `VStack` | Vertical layout container | No |
| `HStack` | Horizontal layout container (supports flex-wrap) | No |
| `Grid` | CSS-Grid-inspired table | No |
| `GroupBox` | Framed group with a title | Yes |
| `ScrollView` | Scrollable viewport with a real scrollbar | No |
| `Label` | Static text (supports `<a href>` link markup) | Yes |
| `Button` | Push button | Yes |
| `Edit` | Single-line text input | Yes |
| `RichEdit` | Multi-line rich text input | Yes |
| `Checkbox` | Auto checkbox (supports tristate) | Yes |
| `Radio` | Auto radio (`groupStart = true` marks the first radio of a group) | Yes |
| `ComboBox` | `CBS_DROPDOWN` by default; `dropListOnly` → `CBS_DROPDOWNLIST`, `simple` → `CBS_SIMPLE` | Yes |
| `ListBox` | Listbox with LBS_NOTIFY | Yes |
| `ListView` | Report-mode list view | Yes |
| `TreeView` | Tree view | Yes |
| `TabControl` | WC_TABCONTROL + page bodies | Yes |
| `Statusbar` | Status bar | Yes |
| `Toolbar` | Toolbar with bands | Yes |
| `Rebar` | Rebar with bands | Yes |
| `Pager` | Pager (scrollable frame) | Yes |
| `Scrollbar` | SB_CTL scrollbar | Yes |
| `Slider` | Trackbar | Yes |
| `Progress` | Progress bar | Yes |
| `Hotkey` | Hotkey control | Yes |
| `DateTime` | DateTimePicker | Yes |
| `MonthCalendar` | Month calendar | Yes |
| `IpAddress` | Composite: four Edits + three dot Labels | Yes |
| `Image` | GDI+ raster image (PNG/JPEG/BMP) | Yes |
| `Animate` | Animation control | Yes |
| `MenuBar` | Native HMENU menu bar | No |

## Key APIs

### Signals and observables

`Signal<T>` is one-to-many; `Observable<T>` is a bindable value.

```cpp
btn.onClick.connect([](const ClickEvent& e){ /* ... */ });

gui::Observable<std::wstring> name{ L"world" };
edit.bindText = &name;                    // native -> model
edit.watch(&name, [](const std::wstring& v){ /* model -> native */ });
```

`Widget::watch()` holds a `std::weak_ptr` to the observable's watcher
table, so an observable that is destroyed first makes the binding's unbind
a harmless no-op instead of a use-after-free.

`Observable<T>` has **value semantics** for copying and **transfer
semantics** for moving:

| Operation | Value | Watchers |
|---|---|---|
| copy | copied to the new observable | **not** copied — they stay with the original |
| move | moved to the new observable | **moved** along, so a moved model still notifies |
| assign | assigned | the destination's own watchers are **replaced**, not merged |

The copy rule is the one that matters in practice: a model that is copied
into another scope cannot be orphaned by the original's destruction, and
the two never fire each other's watchers. The merge rule is deliberate —
a `Binding` addresses its slot by index in the table it was registered
against, so a merged slot could never be unbound correctly.

`ClickEvent::modifiers` is the set of modifier keys that were held down
when the event was produced. The values are the Win32 `MK_*` bits, and the
SDK names them so a handler does not have to write raw numbers:

```cpp
btn.onClick.connect([](const ClickEvent& e){
    if (e.modifiers & gui::ModifierControl) { /* Ctrl-click */ }
    if (e.modifiers & gui::ModifierShift)   { /* Shift-click */ }
});
```

Every event source reports the same way — buttons, toolbar buttons, link
labels, menu items and context menus. A `WM_COMMAND` carries no modifier
state of its own, so the SDK reads the live key state at dispatch time,
which is the state the user was in when they triggered the event.

`ClickEvent::screenPos` is in **screen** coordinates and is the cursor
position at the moment of the event. A menu command carries no position of
its own, so it reports where the pointer was.

`watch()` applies the observable's **current** value immediately, so a
bound widget starts in sync with the model instead of blank until the
model changes for the first time.

Two details worth knowing:

* **The caret survives typing.** An `Edit` that writes back to a bound
  observable would otherwise have its whole text rewritten by the model's
  echo, and `SetWindowText` drops the caret position and the selection —
  so the caret jumped back to the start of the field after every
  keystroke. The SDK suppresses that echo when the value came from the
  control itself.
* **A label re-measures when its text changes.** A `Label`'s width is
  measured from its text, so changing the text needs a layout pass;
  otherwise the control keeps the width the old text needed and the new
  text is clipped.

Text is measured with the **same font the control renders with** — the
per-window font, sized for the monitor the window is on. The
application-wide fallback font is sized for the system DPI, and using it
for measurement made the measured width disagree with the rendered
width wherever those two differ (a scaled secondary display, a remote
desktop session), which clipped the tail of every text label.

The per-window font exists **before** the window's first layout pass —
`CreateWindowExW` fires `WM_CREATE` synchronously, and that handler
runs a full measure/arrange/sync, so a font created afterwards would
leave the first pass measuring with the wrong font. The same guard
covers the creation pass itself, where a composite widget may size its
children from measured text.

### Adding widgets at runtime

`Widget::Add(...)` creates the native window on the spot if the container
is already on screen, then runs one layout pass:

```cpp
vstack.Add(Button{ Button::Options{ .text = L"Later" } });
vstack.Add(a, b, c);   // one layout pass for the whole batch
```

The new window is parented to the same native window the container's own
children live in, so a widget added to a `GroupBox` body lands inside the
GroupBox.

### Layout

Flexbox-style sizing hints on every widget:

```cpp
w.setFlexGrow(2.0);     // take a share of the leftover space
w.setFlexGrowY(1.0);
```

`flexGrow` is a ratio: a child with `flexGrow = 2` gets twice the share of
a child with `flexGrow = 1`. Only children that opted in receive leftover
space, so a `fixedWidth` child is never silently widened.

A `fixedWidth` is honoured in **both** stack directions. A `VStack`
stretches its children across the width by default, but a child that
pinned its own width keeps it instead of being widened to the stack's
width — otherwise a raster widget would be stretched to fill the window:

```cpp
auto img = std::make_unique<Image>(Image::Options{
    .filePath = L"assets\\checker.png" });
img->fixedWidth  = 64;    // stays 64 DIPs wide inside a VStack
img->fixedHeight = 64;
```

Containers expose `spacing` and `paddingLeft/Top/Right/Bottom`. A value of
`-1` means "inherit the application's density"; an explicit value (including
`0`) always wins.

### Density

```cpp
gui::Application app{ gui::ApplicationOptions{ .density = gui::Density::Compact } };
```

`Density::Compact` / `Comfortable` / `Spacious` set the default spacing,
padding, row height, field width and list width.

### Background colour

```cpp
gui::Application app{ gui::ApplicationOptions{
    .background = RGB(240, 244, 248),
    .textColor  = RGB(20, 20, 20),
} };
```

Every child control that paints its own caption — static text, checkbox
and radio captions, group-box titles — asks its parent for a background
brush through `WM_CTLCOLOR*` before it draws. The SDK answers with
`background`, so the caption blends into the window surface instead of
sitting on a rectangle of a different colour.

`background` and `textColor` are plain RGB values (`RGB(r, g, b)`), *not*
`COLOR_*` system-colour indices — `COLOR_WINDOW` is the index 5, and
passing it straight to `CreateSolidBrush` would paint the window
near-black.

Text controls are painted **opaque**: each one erases and repaints its
own rectangle with the background colour. A transparent static control
would draw only its glyphs and never erase what was underneath, so
resizing it (which happens whenever its text changes and the SDK
re-measures it) left the old glyphs half-erased and holes in the middle
of the string.

## Build

The SDK is header-only — add `gui.hpp` to your project and compile your
translation unit against it:

```powershell
g++ -std=c++20 -O2 -municode myapp.cpp -o myapp.exe `
    -lcomctl32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lshlwapi `
    -luxtheme -lgdiplus -lole32 -luuid
```

The SDK compiles clean under `-Wall -Wextra -Wshadow -Wsign-compare`.

### The application manifest

For the v6-only control classes (`SysIPAddress32`, `SysLink`, `SysPager`)
to exist at all, and for controls to render with the modern visual style,
the exe must carry the **application manifest** in `gui.manifest`, which
declares a dependency on `Microsoft.Windows.Common-Controls 6.0`.

Without it the Windows loader binds `comctl32.dll` to **v5.81**, the
controls render in the flat grey Win95 style, and the IpAddress / link /
Pager widgets silently never appear.

The manifest is wired in two ways:

| | how | when to use |
|---|---|---|
| **link time** | `windres -i gui.rc -o gui_res.o` then link `gui_res.o` | normal builds |
| **post link** | `embed_manifest.bat myapp.exe` | an exe that is already built |

`embed_manifest.bat` uses `tools\embed_manifest.exe`, a small PE resource
injector written for this repo: the Windows SDK's `mt.exe` is not part of a
MinGW-w64 toolchain, and GNU `objcopy` cannot rewrite a PE resource
directory.

> **Note on link time vs post link.** MinGW's CRT already links a manifest
> of its own, so linking `gui_res.o` into the same image makes the linker
> report `multiple non-default manifests` and the winner is not obvious.
> The post-link path is unambiguous: the injector *replaces* the
> `RT_MANIFEST` resource (id 1, `CREATEPROCESS_MANIFEST_RESOURCE_ID`), so
> the loader can only ever find one. `build_samples.bat` uses the post-link
> path, and `tools\check_manifest.exe` verifies the result.

### Samples

`samples/` holds eleven standalone sample programs, each focused on a
different part of the SDK:

| Sample | Focus |
|---|---|
| `01_controls` | every basic control, and its events |
| `02_binding` | `Observable<T>` models driving the UI, and the UI writing back |
| `03_views` | ListView, TreeView, TabControl, RichEdit |
| `04_layout` | stacks, Grid tracks, flex ratios, spacing, padding, densities |
| `05_menu_events` | the MenuBar, the Toolbar, and every event source |
| `06_scrolling` | `ScrollView` (a container) vs `Scrollbar` (a plain control) |
| `07_childwindows` | containers that own a native window, and runtime additions |
| `08_media` | `Image` (GDI+ raster) and `Animate` (AVI playback) |
| `09_appfeatures` | application options, tooltips, file drop, hotkeys |
| `10_dynamic` | mutating the collections and the toolbar at runtime |
| `11_windows` | child windows, owned top-level windows, and modal dialogs |

```bat
build_samples.bat          :: build all eleven
build_samples.bat 01       :: build only the ones whose name starts with "01"
```

Each sample compiles to a `.exe` next to its source, with `gui.manifest`
embedded and verified. See `samples/README.md` for what to look for in
each one.

`samples/assets/` holds the image and animation files the samples load.
They are looked up relative to the **executable**, not the current
directory, so the samples run the same way no matter where they are
launched from. Regenerate them with:

```powershell
powershell -ExecutionPolicy Bypass -File tools\make_assets.ps1
```

### Release tooling

`tools/` holds the release tooling and the sample's asset generator:

| Tool | Purpose |
|------|---------|
| `tools/embed_manifest.cpp` | injects `gui.manifest` into a built `.exe` as an RT_MANIFEST resource |
| `tools/check_manifest.cpp` | reads an `.exe`'s RT_MANIFEST resource and reports whether it declares ComCtl32 v6 and Per-Monitor-V2 |
| `tools/verify_manifest.cpp` | probes whether **the running process** got ComCtl32 v6 |
| `tools/avinfo.cpp` | dumps an AVI's headers (frame rate, geometry, codec) |
| `tools/smoke.cpp` | launches a sample and reports whether its window and controls exist |
| `tools/snap.cpp` | launches a sample and writes a PNG of its window |
| `tools/snap.ps1` | the same, as a PowerShell script that can also crop and scale the capture |
| `tools/make_assets.ps1` | generates `samples/assets/checker.png` and `spinner.avi` |

`embed_manifest.bat` drives the first one. To rebuild them by hand:

```powershell
g++ -std=c++20 -O2 tools/embed_manifest.cpp -o tools/embed_manifest.exe
g++ -std=c++20 -O2 tools/check_manifest.cpp  -o tools/check_manifest.exe  -luser32
g++ -std=c++20 -O2 tools/verify_manifest.cpp -o tools/verify_manifest.exe -lversion -lcomctl32 -luser32 -lshell32
g++ -std=c++20 -O2 tools/avinfo.cpp         -o tools/avinfo.exe
```

`check_manifest.exe` is an **image-level** check: it opens the `.exe` with
`LOAD_LIBRARY_AS_DATAFILE` (so no code in the target runs), reads the
`RT_MANIFEST` resource the Windows loader would use, and reports whether
it declares the ComCtl32 v6 dependency and Per-Monitor-V2 DPI awareness.

`verify_manifest.exe` is a **process-level** check, not an exe inspector: it
reports which `comctl32.dll` the loader bound and tries to create the
v6-only classes (`SysLink`, `SysIPAddress32`, `SysPager`). Run it *from*
an app that carries the manifest — its verdict mirrors into
`probe_manifest.out.log`.

### Media assets: `Image` and `Animate`

`Image` loads PNG/JPEG/BMP/GIF/TIFF through GDI+ and draws the bitmap
into the control's client rect, so the image fills whatever box the
layout gives it. Declare an explicit size when the aspect ratio matters.

`Animate` drives the Win32 `ANIMATE_CLASS` control, which plays a
**uncompressed** AVI only — `BI_RGB` or `BI_RLE8`. A file with a
compressed codec (H.264, MJPEG, DivX, …) is refused *silently*: the
control simply stays blank, with no error to trace.

`tools/avinfo.exe` reports what a given AVI actually contains:

```powershell
tools\avinfo.exe samples\assets\spinner.avi
```

```
    stream type  : 'vids'
    handler/fcc  : 'DIB '
    scale/rate   : 1/12 -> 12.00 fps
    length frames: 12
    bitmap       : 32 x 32, 24 bpp, compression=0 (BI_RGB)
```

`BI_RGB` and `BI_RLE8` are the two codecs the control accepts, which is
why `samples/assets/spinner.avi` plays.

### Regression probes

`tools/probe_*.cpp` are small, self-contained programs that exercise one
behaviour of the SDK and print a PASS / FAIL line per check. They are the
regression net for the fixes that are easy to break again — the ones whose
symptom is "something is subtly wrong" rather than "it does not compile".

```bat
run_probes.bat
```

| Probe | What it pins down |
|---|---|
| `probe_observable` | destroying an `Observable` from inside its own `notify()` must not read freed memory |
| `probe_observable_copy` | an `Observable`'s copy and move semantics: copies get their own watcher table, moves carry theirs |
| `probe_observable_unbind` | a `Binding` must not write out of bounds when the observable it watches dies first |
| `probe_watch_uaf` | a `watch()` callback may destroy the observable it is watching without a use-after-free |
| `probe_signal` | a `Signal::emit` survives a handler that connects or disconnects during the dispatch |
| `probe_clickevent` | the `Modifier` constants are the Win32 `MK_*` bits, and a key-state word decodes correctly |
| `probe_grid_bounds` | a `Grid` cell index outside the grid must not corrupt memory |
| `probe_listview_sort` | `ListView::SortRows` keeps the selected *row* selected, even with duplicate rows |
| `probe_treeview_remove` | `TreeView::RemoveNode` removes exactly one model node, not the node's siblings too |
| `probe_treeview_add` | `TreeView::AddNode` adds the child to the right parent |
| `probe_menubar` | a `MenuBar` in the content tree receives its commands, and reports a real position and modifier set |
| `probe_menubar_id_range` | every menu item gets a distinct command id, every id fits the 16 bits a `WM_COMMAND` carries, and none lands in the toolbar's range |

The probes are built with `-D_GLIBCXX_ASSERTIONS`, so an out-of-bounds
`std::vector` access aborts instead of silently corrupting the heap.

The `Grid` probe is the interesting one: `Grid::attach()` takes the cell
indices from the caller, so an out-of-range index is a caller error the SDK
has to survive. Before the fix, `Grid::OnMeasure` wrote
`colMin[negative][row]` for a negative row index — an out-of-bounds write
on a `std::vector`, which asserts in a debug build and silently corrupts
the heap in a release one.

The three `Observable` probes cover heap writes that were just as real.

`~Observable` used to clear the watcher table's vectors, which left every
surviving `Binding`'s unbind writing `alive[id]` into an **empty** vector
— an out-of-bounds write that aborts under `_GLIBCXX_ASSERTIONS`. The
destructor no longer empties the table; it only marks it orphaned, so the
slot indices stay valid.

`Widget::watch` used to read `obs->shared_` *after* invoking the caller's
callback, so a callback that destroyed the observable — "the model is
gone, so tear the view down" — left the next line reading freed memory.
The table and the value are now captured before the callback runs.

And a copied `Observable` shared the original's watcher table, so
destroying the original silently orphaned the copy and left the copy's
bindings pointing into an emptied table. A copy now gets its own table;
see [Signals and observables](#signals-and-observables).

The `probe_menubar` probe drives a real window and posts the `WM_COMMAND`
a menu item produces. The menu dispatcher used to look for the `MenuBar`
only in `Window::extras`, so a `MenuBar` placed in the content tree — a
`VStack` holding one, which is a natural thing to write — never received
its commands, and every item silently did nothing.

The `probe_menubar_id_range` probe covers the id scheme behind that
dispatch. `MenuBar::kindId` packs the menu index and the item index into
one command id, and the stride between menus used to be 100 — so a menu
with more than 100 items overflowed into the next menu's range and two
different items shared an id.

The stride is 512 now, and the whole id space is sized to fit inside the
16 bits a `WM_COMMAND` can carry. The old scheme handed out
`5000 + menu * 1000 + item`, which reached 65536 at the 61st menu — one
past the limit. An id above `0xFFFF` is truncated by the `WM_COMMAND` low
word and arrives as a different number, and a truncated menu id can land
inside the toolbar's `3000+` range, so clicking a menu item would fire a
toolbar button. `MenuBar::kindId` now returns `-1` for a pair outside the
addressable space, and the item is reported instead of created.

The `probe_menubar_id_range` probe covers that boundary directly.

The `probe_listview_sort` probe covers a quieter bug. `ListView::SortRows`
reorders the model, so the selected row's index changes — the selection
has to follow the row. The old code identified the row by its cell
*contents*, which found the first row with equal cells; with duplicate
rows the highlight jumped onto a row the user never picked. The sort now
permutes an index vector, so each row's identity travels with it.

The `probe_treeview_remove` probe covers a model-corruption bug.
`TreeView::RemoveNode` erased the model node with a recursive walk whose
`return` unwound only one level, so removing a node from inside a subtree
also erased that node's sibling — and the model's index space no longer
matched the view's, permanently. The walk now finds the exact vector and
position to erase from, counting in the same DFS order the rest of the
SDK uses.

### Trace logging

Tracing is **off by default**. To turn it on:

```powershell
$env:GUI_SDK_TRACE = "1"     # per-shell
```

or, from code:

```cpp
gui::detail::EnableDbgLog(true);
// ...
gui::detail::FlushDbgLog();  // make the log readable without exiting
```

Lines are buffered and flushed in blocks, so enabling tracing is far cheaper
than writing one line per child, but it is still real I/O — leave it off in
normal builds.

## Design notes

### Why `Options` instead of designated initializers on the widget?

A widget has virtual functions (`OnMeasure` / `OnArrange` / `OnCreate` /
`OnSync` / `OnWin32Message`), and a class with virtual functions is not an
aggregate in C++20. `Options` is a separate aggregate struct, so it
supports designated initializers while the widget itself stays polymorphic.

### DPI

The process opts into Per-Monitor V2 DPI awareness, and each window gets
its own font created at that monitor's DPI. Sizes are expressed in
user-DIPs and converted per window, so no per-widget DPI math leaks into
the layout code.

The thread's DPI awareness context is established **before** the
monitor's DPI is queried. `GetDpiForMonitor` answers with the *system*
DPI when the calling context is not DPI-aware, so querying first and
switching afterwards silently scaled every layout by the wrong factor —
the widget boxes came out at one size while the text rendered at
another, and the overflow was clipped. Because the overflow depends on
each string's width, the symptom looked random: a letter missing in the
middle of a label, or its whole tail gone.

When the window moves to a display with a different scale, the suggested
rectangle is rescaled by the ratio between the old and the new DPI, and
the layout is followed by a **sync** pass — the layout pass only
recomputes the widget bounds, while the sync pass is what actually
moves and resizes the native windows.

### Native window parenting

Containers that own their own HWND (`GroupBox`, `TabControl`, `ScrollView`,
`Rebar`, `Pager`) parent their body widgets to **their own** window, not to
the top-level window. Body coordinates are therefore container-local, and the
same code path works whether the container sits at the top level or is
nested three levels deep inside other containers.

### `Widget::Add(child)` returns the container

`Add` returns `*this` (the container) so calls chain, **not** the child.
Writing `static_cast<Label&>(v.Add(std::make_unique<Label>()))` downcasts
the *container* and silently corrupts it. Keep your own typed reference to
the child instead:

```cpp
auto lbl = std::make_unique<Label>();
lbl->text = L"hello";
lbl->fixedHeight = 30;
vstack.Add(std::move(lbl));
```

`Grid::AddCell<W>(col, row)` **does** return the added child, so
`static_cast<Label&>(grid.AddCell<Label>(0, 0))` is fine there.

`Rebar::Add(child)` follows the same rule as every other container — it
returns the **rebar**, not the added child. Use `Rebar::AddBand(child,
title)` when you want to configure the band itself; it returns the band's
**index** (a reference into the `bands` vector would dangle as soon as the
next band is added).

### Containers that need a size before they can show their content

Three of the native containers refuse to show their children until they
have been given a real size, so their size has to come from the layout:

* **Rebar** — a rebar with `RBS_AUTOSIZE` sizes itself to its bands, and
  a rebar with no bands has height 0; `RB_INSERTBAND` then rejects every
  band because there is no room for it. The SDK therefore does *not* use
  `RBS_AUTOSIZE`: the rebar keeps the height the layout gives it
  (`fixedHeight`, or 56 DIPs by default) and the bands are inserted once
  that height is known.
* **Pager** — a pager control does not display its child windows until it
  receives a `PGM_SETPOS` message, so the SDK sends one after every sync.
  Without it the pager renders as an empty frame.
* **GroupBox** — the frame is drawn by the OS at the control's own edges,
  so a group box shorter than its caption shows the caption cut in half.
  `fixedHeight` / `fixedWidth` are honoured by `GroupBox::OnMeasure`, so
  pinning the size also guarantees the frame is drawn completely.

## Known issues / TODO

- [ ] No keyboard navigation between radio groups (Win32 handles this
      automatically with WS_GROUP but layout may not be optimal).
- [ ] `SetWindowTheme` on individual controls (not `SetThemeAppProperties`)
      works without a manifest but only on Vista+. XP users will see
      classic controls.
- [ ] No `OnVisibleChanged` callback — `visible` is applied on the next
      sync pass, so there is no notification when it actually takes effect.

See `DESIGN.md` for the internal architecture.
