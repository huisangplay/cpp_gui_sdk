# Samples

Twelve standalone Win32 GUI programs, each focused on one part of the SDK.
Every one of them builds to a `.exe` next to its source, carries the
`gui.manifest` (ComCtl32 v6 + Per-Monitor-V2 DPI), and reports what happens
in a status bar at the bottom of its window.

## Build and run

```bat
build_samples.bat          :: build every sample
build_samples.bat 07       :: build only the ones whose name starts with "07"

samples\07_childwindows.exe
```

The build is a single `g++` invocation per sample:

```
g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Wsign-compare -municode -mwindows ^
    -I. samples\07_childwindows.cpp -o samples\07_childwindows.exe ^
    -lcomctl32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lshlwapi -luxtheme ^
    -lgdiplus -lole32 -luuid
```

The samples are meant to be **clicked through**. Read the "What to look for"
block at the top of each source file — it says which behaviour to check, so
you do not have to guess what a given control is supposed to do.

## The samples

| Sample | Focus |
|---|---|
| `01_controls` | control catalog with FilePickers, collapsible groups, tray icon/menu and a scrollable layout |
| `02_binding` | `Observable<T>` models driving the UI, and the UI writing back |
| `03_views` | ListView, TreeView, TabControl, RichEdit |
| `04_layout` | draggable keyboard-accessible Splitter; stacks, Grid tracks, flex ratios, spacing, padding, densities |
| `05_menu_events` | the MenuBar, the Toolbar, and every event source |
| `06_scrolling` | `ScrollView` (a container) vs `Scrollbar` (a plain control) |
| `07_childwindows` | containers that own a native window, and runtime additions |
| `08_media` | `Image` (GDI+ raster) and `Animate` (AVI playback) |
| `09_appfeatures` | application options, tooltips, file drop, hotkeys |
| `10_dynamic` | mutating the collections and the toolbar at runtime |
| `11_windows` | child windows, owned top-level windows, and modal dialogs |
| `12_background` | a long job on a worker thread, reporting into a live log |

### 01_controls — the catalog

Every basic control at once: labels (plain, aligned, with a stock icon, as a
link), buttons (normal, primary, disabled), edits (plain, password, numeric
with a spin control), a combo, a list box, checkboxes (including tristate),
radio groups, an IP address, a date picker, a hotkey, a month calendar, a
slider and a progress bar.

Use it to eyeball that everything renders with the v6 visual style and sizes
itself to its content. It is the "is a specific control broken?" sample.

### 02_binding — model ↔ view

An `Observable<std::wstring>` for the name, one for the subscription flag,
one for the volume, one for the selection, and a derived `greeting`.

Type in the name field and the greeting updates; the mirror label shows the
same value from a second widget; the slider drives the progress bar.

Two attachment styles are used side by side:

```cpp
edit->bindText = &model;                       // native -> model
edit->watch(&model, [edit](const std::wstring& s){ edit->SetText(s); });
```

`watch()` applies the model's **current** value immediately, so a bound
widget is never blank at start-up.

### 03_views — the composite views

The widgets that manage their own content model:

* **ListView** — a flexible third column that absorbs the leftover width,
  in-place renaming, and a row tooltip supplied by an `infoTip` *provider*
  (a callback that returns a string, because the control asks the
  application for one).
* **TreeView** — expand / collapse, checkboxes, in-place renaming.
* **TabControl** — each page owns a body tree; only the selected body is
  visible, and the bodies are clipped by the control.
* **RichEdit** — formatted runs: bold, italic and underlined ranges.

### 04_layout — the layout engine

* `Grid` with all four track units: `Auto`, `Fixed`, `Fill` and `Percent`,
  plus a cell that spans two columns.
* `flexGrow` as a **ratio** — the middle widget of a row takes twice the
  leftover space of the outer ones.
* A `fixedWidth` child keeping its width inside a `VStack` instead of being
  stretched to the stack's width.
* `kInherit` spacing (the application's density) vs. an explicit `0`
  (no gap at all).
* `HStack` with `wrap = true` breaking onto new lines.
* `physicalSize = true` for a widget sized in raw pixels.

### 05_menu_events — the event layer

A full `MenuBar` (a real `HMENU`), a `Toolbar`, and every widget's event
source wired to the status bar. The File menu's *recent files* entry is
populated at runtime.

The point of the sample: a menu item and a toolbar button report the
**same** action through two different routes — the menu bar drives by
command id, everything else by HWND — and both land in the same signal.

### 06_scrolling — two ways to scroll

* A **`ScrollView`** is a *container*: it owns a body, measures it, and
  shows a scrollbar only when the content overflows. It scrolls with the
  wheel, the arrows, and PageUp / PageDown / Home / End.
* A **`Scrollbar`** is a plain *control*: it has a range, a page and a
  position, and it is up to you to give it something to scroll. Two of
  them share one `Observable<int>`, so they can never disagree.

The nested `ScrollView` shows that the wheel scrolls the **innermost**
scroller under the cursor.

### 07_childwindows — native windows and runtime additions

The containers that own a native window — `GroupBox`, `TabControl`,
`ScrollView`, `Rebar`, `Pager` — parent their body to **themselves**, so
the body is clipped by the container and moves with it. A pure layout
container (`VStack` / `HStack` / `Grid`) owns no window at all.

The second half of the sample adds widgets **after** the window is up: a
button appears immediately, is laid out with the others, and is clickable.
A widget added to a `GroupBox` body lands *inside* the group box.

### 08_media — images and animations

* `Image` renders a PNG through GDI+, scaled to its box with bicubic
  filtering.
* Three copies of the same picture at three sizes show the difference
  between DIP sizes and `physicalSize = true` (raw pixels).
* `Animate` plays an AVI through the Win32 animation control.

> The animation control only plays **uncompressed** (`BI_RGB` / `BI_RLE8`)
> files. A compressed AVI is refused *silently* — the control just stays
> blank, with no error to trace. `samples/assets/spinner.avi` is
> uncompressed for exactly that reason, and `tools/avinfo.exe` reports
> what any given AVI actually contains.

### 09_appfeatures — application-level options

`ApplicationOptions` — density, font, background colour, scroll-track
colour, visual styles, Per-Monitor-V2 DPI — plus the per-widget
features that are not tied to a control's content:

* **tooltips** (hover a button or an edit),
* **file drop** from Explorer (`acceptFiles` + `onDropFiles`),
* **hotkeys**,
* **context menus** (`onContextMenu`).

### 10_dynamic — mutating content at runtime

Every widget keeps a *model* next to the native control, and every mutating
method updates both:

* `ComboBox` — `AddItem` / `InsertItem` / `RemoveItem` / `Clear`
* `ListBox` — multi-select with `SelectRange`
* `ListView` — `AddRow` / `SetCell` / `RemoveRow`
* `TreeView` — `AddNode` / `Collapse` / `RemoveNode`
* `TabControl` — `InsertTab` / `RemoveTab` / `SetTabTitle`
* `Toolbar` — `InsertButton` / `RemoveButton`

The toolbar is the interesting one: a toolbar button's command id is
`3000 + position`, so inserting a button in the middle shifts every
following id. The SDK rebuilds the native buttons whenever the model
changes, so the ids and the model always agree.

### 11_windows — child, owned and modal windows

The three kinds of window the SDK can open, side by side:

* a **child window** — a `GroupBox` or `TabControl` owns a real HWND and
  parents its body to it. That HWND is clipped by the container and moves
  with it; it is not a separate window on screen.
* an **owned top-level window** — `show(app, owner)` opens a second window
  that belongs to the main one: it floats above it, minimises with it and
  has no taskbar button.
* a **modal dialog** — `showModal(app, owner)` disables the main window
  until the dialog is closed, and does not return until then.

### 12_background — a long job with a live log

The "click a button, run a method that takes ten minutes, and watch its log
scroll by" pattern, in full:

* the job runs on a **worker thread**, so the window stays responsive —
  a job on the UI thread freezes the message loop and Windows paints
  "Not Responding" over the window;
* the worker never touches a widget — it writes **models**. A model write
  is safe from any thread: the value lands immediately, and the SDK pushes
  it into the widget **on the UI thread**, automatically;
* the model is the **channel** — the log text, the progress value and the
  status line are all `Observable`s the widgets are bound to;
* things that are **not** values (enabling a button) go through
  `Application::postToUi`, which marshals them to the thread that owns the
  windows;
* **Cancel** stops the job — the worker checks an atomic flag between
  steps, which is the only thing it reads from the UI's side.

While it runs, drag the window, resize it, scroll the log — it all works.

## Assets

`samples/assets/` holds the media the samples load:

| File | Used by |
|---|---|
| `checker.png` | `08_media` (`Image`) |
| `spinner.avi` | `08_media` (`Animate`) |

They are looked up relative to the **executable**, not the current
directory, so the samples run the same way no matter where they are
launched from.

Regenerate them with:

```powershell
powershell -ExecutionPolicy Bypass -File tools\make_assets.ps1
```

## Checking a sample without clicking through it

`tools/smoke.exe` launches a sample, waits, and reports whether the window
exists and how many child controls were created:

```bat
tools\smoke.exe samples\07_childwindows.exe 1500
```

```
hwnd=0000000000424090e exited=1 code=259 alive=1
child windows = 19
```

`tools/snap.exe` does the same and writes a PNG of the window:

```bat
tools\snap.exe samples\07_childwindows.exe shots\07.png 1500
```
