# gui.hpp — Win32 GUI SDK

A single-header, declarative Win32 GUI library. Native controls, v6 visual
styles, per-monitor DPI.

## Tray icon and collapsible groups

`TrayIcon` owns a hidden notification host and removes its shell icon on
destruction. Keep it alive through `app.Run()`. `Show(icon, tooltip, owner)` adds
or updates the icon (null icon uses the application stock icon), `Remove()`
hides it, and `Notify(title, text)` requests a shell balloon; system notification
settings determine whether a balloon is displayed. HICON is borrowed.
Use on the UI thread; the class is noncopyable. The icon is re-added after
Explorer restarts. `menu` accepts existing `MenuItem` values including disabled,
checked, radio and separator states. Right-click opens the native menu;
`onClick` and `onDoubleClick` report activation. Closing the application window
still exits normally: hiding to tray is an application decision.

`CollapsibleGroup(Options{.title = L"Advanced"})` provides a clickable header.
Add content through `Body().Add(...)`; use `SetExpanded()` and `IsExpanded()`.
`onChange` reports expansion changes. Collapsing removes body layout space and
hides descendants while preserving their state and individual visibility.

Sample 01 demonstrates tray icons and collapsible groups.

## Default spacing, Splitter and messages

Windows reserve a density-aware content inset by default: 12/16/24 DIP for
Compact/Comfortable/Spacious. `Window::contentPadding = 0` opts into edge-to-edge
content. Menu and overlay bars retain their edge positions. HStack, VStack and
Grid gaps inherit 6/8/12 DIP respectively; explicit zero disables the gap.
Nested container padding remains zero to avoid accumulating insets. Existing
explicit container padding adds to the window inset.

`Splitter` accepts two panes via `Add(first, second)`. Its options are
`horizontal` (true for left/right, false for top/bottom), `ratio`, `minFirst`,
`minSecond`, `handleWidth` (8 DIP), and `paneSpacing` (density default on each
side of the handle; set 0 for flush panes). Pane minimums exclude these gaps.
Drag the handle or focus it with Tab and
use arrows (2%), Home or End. `SetRatio()` clamps to [0,1] and emits `onChange`
when the requested ratio changes. If the space is smaller than both minimums,
panes shrink proportionally without overlap. Child index 0 is the internal
handle; pane indices are 1 and 2. The component retains HStack traversal identity.

`ShowMessage(MessageOptions)` wraps the native message box with a parent HWND,
text, title, `MessageIcon` and `MessageButtons` (OK, OKCancel, YesNo, YesNoCancel).
It returns `MessageResult` (OK, Cancel, Yes, No or Error).
`Confirm(text, owner, title)` returns an explicit Yes/No result. Confirmation
boxes initially focus the second button. Call these synchronous functions on
the UI thread and pass the owner HWND. Samples 01 and 04 demonstrate messages
and Splitter respectively.

## File dialogs and FilePicker

`OpenFile(options)`, `OpenFiles(options)`, `SaveFile(options)` and
`SelectFolder(options)` use Windows native filesystem dialogs. Call on the UI
thread. `FileDialogOptions` provides `owner`, `title`, `initialDirectory`,
`fileName`, `defaultExtension` (without a dot) and `filters` (name/pattern pairs).
`FileDialogResult` contains `status` (`Accepted`, `Cancelled`, `Error`), an
HRESULT `error`, and a `paths` vector. Cancellation leaves paths empty; saving
returns a destination and does not write a file. Pass the application HWND as
`owner` when using the functions directly. Existing STA initialization is
balanced; an incompatible COM apartment is returned as an error.

`FilePicker` combines a single-line Edit and a browse Button. Its options include
`path`, `placeholder`, `buttonText`, `mode` (`FilePickerMode::Open`, `Save`,
`Folder`), `dialog`, `readOnly` and `bindPath` (an `Observable<std::wstring>*`).
Use `GetPath()`, `SetPath()`, `SetReadOnly()` and `bind()` at runtime. `onChange`
reports user edits and successful browsing changes, with the picker as sender;
programmatic `SetPath()` updates bindings without emitting a user event.
`onError` exposes dialog failures through `lastResult`; cancellation preserves
the existing path and emits no event. `Browse()` derives the owner window from
the input when none is supplied. Paths use wide strings without a fixed
MAX_PATH buffer. FilePicker keeps the normal HStack layout identity and shares
Edit/Button density, DPI, disabled-state and tab-order behavior.

See `samples/01_controls.cpp` for all three picker modes. `OpenFiles()` is a
standalone multi-selection interface; FilePicker deliberately holds one path.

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
| `Label` | Static text (supports `<a href>` link markup; `wrap = true` breaks it across lines) | Yes |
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

A widget can also be **bound in the expression that builds it** — the
`Options` struct takes the model directly:

```cpp
gui::Observable<std::wstring> name{ L"world" };
v->Add(Label{ Label::Options{ .text = L"ignored", .bindText = &name } });
v->Add(Edit{  Edit::Options{  .bindText = &name } });
```

The model's value **wins** over the literal in the options: once a widget
is bound, its content belongs to the model. The binding is established
by the constructor, so the widget shows the model's current value from
the moment it exists — there is no window in which it shows the stale
literal.

Every widget that can show a model carries the same pointer member, so
the same code works for all of them:

| Widget | Member | Model type | Value |
|---|---|---|---|
| `Label` | `bindText` | `Observable<std::wstring>` | the caption |
| `Button` | `bindText` | `Observable<std::wstring>` | the caption |
| `Edit` | `bindText` | `Observable<std::wstring>` | the text |
| `RichEdit` | `bindText` | `Observable<std::wstring>` | the text |
| `ComboBox` | `bindText` | `Observable<std::wstring>` | the selected item's text |
| `Checkbox` | `bindValue` | `Observable<bool>` | the checked state |
| `Radio` | `bindValue` | `Observable<bool>` | the checked state |
| `Slider` | `bindValue` | `Observable<int>` | the position |
| `Scrollbar` | `bindValue` | `Observable<int>` | the position |
| `Progress` | `bindValue` | `Observable<int>` | the value |
| `ListBox` | `bindValue` | `Observable<int>` | the selected index |
| `ListView` | `bindValue` | `Observable<int>` | the selected row index |
| `TabControl` | `bindValue` | `Observable<int>` | the selected tab index |
| `TreeView` | `bindValue` | `Observable<std::wstring>` | the selected node's **path** |
| `DateTime` | `bindValue` | `Observable<std::wstring>` | the date, `"2026-10-30"` |
| `MonthCalendar` | `bindValue` | `Observable<std::wstring>` | the date, `"2026-10-30"` |
| `Hotkey` | `bindValue` | `Observable<std::wstring>` | the combo, `"Ctrl+Shift+S"` |
| `IpAddress` | `bindValue` | `Observable<std::wstring>` | the address, `"192.168.0.1"` |

`Label` is a read-only mirror — it shows the model and never writes back,
because it has no user input. Every other widget is two-way: the widget
writes the user's edit back into the model.

**A change made in code writes back too.** A bound model owns the value,
so whoever changes it has to say so — including the app itself:

```cpp
slider->SetValue(42);      // the bound Observable<int> becomes 42
checkbox->SetChecked(true);
listBox->SetSelectedIndex(2);
```

This used to hold for `Progress` only. The other value-bearing widgets
wrote to the control and left the model stale, so the two disagreed the
moment the app moved a widget itself. Now every one of them follows the
same rule, and the write-back uses `set_if_different` — a setter call
that does not actually move the value notifies nobody.

#### Values that are not plain text

Four widgets carry a value whose natural type is a Windows type — a
`SYSTEMTIME`, four bytes, a modifier word plus a virtual key. They bind
to a `std::wstring` instead, and the SDK owns the text format so that
every such widget speaks the **same** format:

| Widget | Text form | Empty means |
|---|---|---|
| `DateTime` (date) | `"2026-10-30"` | no date |
| `DateTime` (date & time) | `"2026-10-30 15:04"` | no date |
| `DateTime` (time only) | `"15:04"` | no time |
| `MonthCalendar` | `"2026-10-30"`, or `"2026-10-30 .. 2026-11-05"` for a range | no selection |
| `Hotkey` | `"Ctrl+Shift+S"` | no hotkey |
| `IpAddress` | `"192.168.0.1"` | — |

The hotkey's modifiers always appear in the same order (Ctrl, Alt,
Shift, Win), so the same combo always produces the same string.

Parsing is strict — the whole string has to be consumed. The IP parser
used `swscanf`, which reports success for the four conversions it managed
and ignores the rest, so `"1.2.3.4x"` and `"1.2.3.4.5"` were both
accepted with the tail silently dropped. It now rejects both.

The hotkey parser is strict the same way, and it agrees with the
formatter in both directions:

- `"F1abc"` is rejected. The suffix used to be read with `_wtoi`, which
  stops at the first non-digit, so `"F1abc"` parsed as F1 — a malformed
  hotkey was silently accepted as a different, valid one.
- `"F1"` … `"F24"` all parse. The old limit was F18, but the formatter
  spells the whole `F1`–`F24` range, so a hotkey the formatter produced
  could not be parsed back.
- A key the formatter cannot spell is written as `"0x1D"`, and that form
  parses back. Without it a hotkey could be formatted but never parsed,
  and the model rewrote the text to something the parser rejected.

#### `TreeView` binds a path, not an index

A tree node's DFS index changes whenever a sibling is added or removed.
A **path** — the node's labels joined with `/`, e.g. `"Documents/report.docx"` —
does not. So `TreeView` binds the path, and a tree bound that way survives
a change to its shape.

#### A selection that waits for its items

`ListBox`, `ListView` and `TabControl` bind an **index**, and an index can
only mean something once the items exist. If the model says "row 2" before
the rows are there, the selection is **deferred** and applied as soon as
they arrive — it is not lost.

A **stale** index is a different thing: the item list is public, so the app
can replace it wholesale and leave the model pointing at a row that is no
longer there. The sync pass clamps that to "no selection" on both sides —
pushing it into the control would highlight an arbitrary row. (A **bound**
model keeps its index: that is the deferral above, and the rows are
expected to come back.)

`SetSelectedIndex(-1)` clears the selection on every selection-bearing
widget. On `TabControl` it used to be a no-op — the guard was
`if (i >= 0 && i < tabs.size())`, so `-1` was skipped and the old tab
stayed selected. The sync pass then clamped `-1` back up to `0`, undoing
the clear a second time. Both halves are fixed: the model says `-1`, every
tab body is hidden, and the native strip stays where it is — Win32's tab
strip has no "nothing selected" state.

A cleared tab control stays cleared. Two other paths used to force it
back to the first tab: rebuilding the strip (any title change, or adding
a tab) and removing a tab. Both now leave a `-1` alone, because `-1` is a
real state and not an error.

#### Changing a collection moves the selection, so the model follows

`ListBox`, `ListView` and `ComboBox` can have their items added, inserted
or removed at runtime. Those operations **move the selected index**, and
the bound model moves with it:

```cpp
lb->SetSelectedIndex(2);        // the model becomes 2
lb->InsertItem(0, L"new");      // the selection slides to 3
// the model becomes 3 too
```

This used to leave the model at the old index, so the next sync pushed
it back and undid the caller's change. `ComboBox` binds the selected
item's **text**, so its model follows the item that is now selected.

`ListView` also re-derives the bound path when a node is removed, so the
model never names a node that is gone.

`TabControl` follows the same rule: removing a tab renumbers the later
ones, so the bound selection moves with them — and inserting a tab into a
**cleared** tab control (`-1`, "no tab is selected") leaves it cleared
rather than silently selecting the new tab.

#### A range change that clamps the position moves the model

`Slider`, `Progress` and `Scrollbar` clamp their position when the range
changes. That clamp is a change to the value, so the bound model moves
with it:

```cpp
Observable<int> model(50);
slider->bind(&model);
slider->SetRange(0, 10);   // 50 is out of the new range
// model becomes 10 — the same position the control shows
```

Without this the model kept the out-of-range value and the next sync
pushed it back, and the control rejected it — the two disagreed for good.

A range change that does **not** move the position stays silent: no
watcher is called.

`Scrollbar` clamps to the **reachable** maximum (`maxValue - page`), not
to `maxValue` — the content is `maxValue` units tall and `page` of them
are on screen.

`DateTimePicker::Clear()` follows the same rule: clearing empties the
bound model, so the next sync does not write the old date straight back.

`Widget::watch()` holds a `std::weak_ptr` to the observable's watcher
table, so an observable that is destroyed first makes the binding's unbind
a harmless no-op instead of a use-after-free.

#### A radio group is one radio

`Radio` widgets that sit next to each other form a group, and a group
has exactly one selected radio. The rule holds whichever way the
selection moves:

```cpp
a->SetChecked(true);
b->SetChecked(true);    // b wins; a is cleared
```

Clearing a radio clears its **model** too, so a bound radio never leaves
the model claiming a selection the screen does not show. This is the one
place where the SDK clears a widget the app did not touch — that is what
a group means.

Two independent groups on one form stay independent: a radio with
`groupStart` starts a new group, and the group runs until the next one.

The group is found through the **widget tree**, so it works before the
window exists — which matters, because the SDK builds and binds the
radios before the window is shown. (Finding the group through the native
child windows alone did not work at that point, and the whole group ended
up selected.)

The **native** grouping follows the same rule, so the screen and the model
always agree about which radios are in one group. Win32 groups radio
buttons by the `WS_GROUP` style bit, and the SDK puts that bit on the
**model's** group start — the first radio of the run when no earlier radio
carries `groupStart`. Putting it only on the radios that declare
`groupStart` left the first group unbounded, and Win32 then put the first
radio into the *last* group's bucket: the model said two groups while the
screen said one, so clicking one radio cleared a radio the model still
claimed was selected.

`groupStart` can be changed at runtime, and the native grouping follows:
call `app.RequestSync(root)` (the sync pass — `RequestLayout` only
measures and arranges) and the `WS_GROUP` bits are reapplied. Win32
honours a runtime change of the bit, so no re-creation is needed.

Style bits that are changed at runtime are split into two kinds, because
they are not equally expensive to apply:

- **behaviour** bits change how a control *responds* — `ES_NUMBER`,
  `ES_UPPERCASE`, `ES_WANTRETURN`, `BS_AUTO3STATE`, `WS_GROUP`,
  `WS_TABSTOP`, `ACS_AUTOPLAY`. They take effect from the style word
  alone, so the SDK applies them without recomputing the non-client
  layout.
- **appearance** bits change how a control *draws* — the caption's
  alignment, `TVS_CHECKBOXES`, `BS_LEFTTEXT`, the orientation bits on a
  scroll bar / progress bar / slider. These do need the non-client layout
  recomputed, so the SDK pays for it there.

The difference is measurable: recomputing the non-client layout costs
10–14× a plain style write (measured: 398 µs vs 33 µs on a button, 405 µs
vs 27 µs on a list view). See DESIGN.md §16.39.

### A layout pass only touches what changed

The cost of a layout pass is dominated by the controls that did **not**
change — they are the overwhelming majority. The SDK therefore keeps a sync
pass idempotent:

- the repaint is issued only when something that is **drawn** changed (the
  caption, the check state, an appearance style bit, or the size) — the
  invalidate + `UpdateWindow` pair costs ~208 µs, and it used to be paid for
  every widget on every pass;
- the `SetWindowPos` is skipped when the pixel rectangle is unchanged — a
  no-op one still costs ~6.7 µs;
- reading a caption for comparison does not allocate — the length is
  compared first, and a short caption is compared in a stack buffer;
- `EnableWindow`, the tab-page visibility pass, the `ScrollView`'s two
  windows and the edit control's cue banner are all cached the same way.

Measured on a 16-control tree, one idempotent layout+sync pass:

| Control | Before | After |
|---|---|---|
| `Radio` | 214.3 µs | 3.2 µs (**67×**) |
| `Checkbox` | 156.4 µs | 3.0 µs (**52×**) |
| `Button` | 220.5 µs | 2.0 µs (**110×**) |
| `Label` | 90.8 µs | 1.7 µs (**53×**) |

See DESIGN.md §16.40.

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

The `Grid` keeps a separate gap per axis (`spacingX` / `spacingY`), because
a table's column gap and row gap are often different. `Grid::SetSpacing(v)`
sets both at once, for the common case where they are the same.

### Row heights

The controls that sit in a form row agree on their heights, so the row is not
ragged: a `Label` and an `Edit` side by side are both "one line of text".

Both heights follow the application's density, so switching the density moves
every control in the form together:

| | height |
|---|---|
| a text row (`Label`, `Checkbox`, `Radio`) | `rowHeight - 4` |
| a field row (`Edit`, `ComboBox`, `Hotkey`, `DateTimePicker`, `IpAddress`) | `rowHeight - 2` |

The field row is two DIPs shorter on purpose — the native edit control draws a
3D frame that reaches a pixel or two beyond its text, and giving the frame
that room is what makes the row look aligned instead of the input box poking
out of it.

### Baseline alignment

The controls in a row line up on their **text baseline**, not on their box
edges. The native classes disagree about where their own text sits inside
their box — a `STATIC` puts its caption at the top of its client area, an
`EDIT` at the top of its (inset) client area, and a `BUTTON` centres its
caption — so a `Label` next to a text field would be a few pixels apart.

The SDK measures each class's real behaviour and aligns the rows:

```cpp
auto row = std::make_unique<HStack>();
row->Add(std::make_unique<Label>(Label::Options{ .text = L"Name" }));
row->Add(std::make_unique<Edit>());
row->Add(std::make_unique<Button>(Button::Options{ .text = L"OK" }));
```

The `HStack` (and the wrapped `HStack`, and each `Grid` row) picks one
baseline for the row and moves the controls that sit above it down to
reach it. The row's own `align` still applies — the baseline alignment is
layered on top of it.

The offsets are in **physical** pixels, because a sunken frame is a fixed
number of pixels at every DPI, so a DIP count would be wrong on every
monitor but one. They are re-measured when the font changes, so a DPI
change keeps the alignment.

A widget that draws no single line of text (a container, a list, a
multi-line field) takes no part in the alignment.

### Wrapping text

A `Label` does **not** wrap by default. A Win32 `STATIC` control draws its
string in a single `DrawText` call and clips whatever does not fit, so a
long caption in a narrow window is simply cut off.

`wrap = true` makes the SDK break the text itself, at word boundaries, and
push the pre-broken text to the control — a `STATIC` honours an explicit
`"\r\n"` as a line break:

```cpp
v->Add(Label{ Label::Options{
    .text = L"A long caption that will be broken across several lines "
            L"when the window is narrow enough.",
    .wrap = true,
} });
```

The label's height follows from the width it is given, so the caption
re-wraps as the window is resized. A `fixedWidth` pins the wrap width:

```cpp
auto lbl = std::make_unique<Label>(Label::Options{
    .text = L"Long caption ...", .wrap = true });
lbl->fixedWidth = 200;   // wraps at 200 DIPs, whatever the window does
```

The breaking is greedy, the same way CSS wraps by default: as many words
as fit on each line, then a break. A word longer than the limit is broken
mid-word, and a `"\r\n"` in the source text is always honoured as a hard
break.

Because the SDK only breaks the text and leaves the drawing to the native
control, everything the control already did keeps working — the icon, the
frame style, the alignment and the hyperlink behaviour. A `link` label is
the one exception: a `SysLink` interprets its text as HTML, so a link stays
a single row.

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

### Widget events

Every widget carries the same event signals, so a handler can be wired
the same way whatever the control is:

```cpp
edit.onKeyDown.connect([](const gui::KeyEvent& e){ /* e.vkey */ });
edit.onChar.connect([](const gui::KeyEvent& e){ /* e.ch */ });
edit.onKeyUp.connect([](const gui::KeyEvent& e){ /* e.vkey */ });
edit.onFocus.connect([](const gui::FocusEvent& e){ /* e.focused */ });
edit.onBlur.connect([](const gui::FocusEvent& e){ /* !e.focused */ });
edit.onMouseEnter.connect([](const gui::HoverEvent& e){ /* entered */ });
edit.onMouseLeave.connect([](const gui::HoverEvent& e){ /* left */ });
```

`onKeyDown` fires for the key going down, `onChar` for the character the
key produced (with the keyboard layout applied), `onKeyUp` for the key
coming up. `onFocus` and `onBlur` are the two halves of the focus change
— `onBlur` reports `focused == false`.

`FocusEvent` also carries `viaTab`: it is true when the focus moved
because the user pressed `Tab`. The flag is raised on `WM_KEYDOWN(VK_TAB)`
and consumed by the `WM_SETFOCUS` that follows, so a delayed focus
transition still reports it correctly.

The mouse-enter / mouse-leave pair needs the control to ask for
`WM_MOUSELEAVE` explicitly — the system only delivers it to a window
that called `TrackMouseEvent` with `TME_LEAVE`. The SDK does that on the
widget's behalf the first time the pointer enters.

### Context menus

`onContextMenu` only *reports* a right-click. The menu itself is a
model, the same way the menu bar's is:

```cpp
edit.contextMenu = {
    gui::MenuItem{ L"Cut",    [](const gui::ClickEvent&){ } },
    gui::MenuItem{ L"Copy",   [](const gui::ClickEvent&){ } },
    gui::MenuItem{ L"Paste" },                        // no handler
    gui::MenuItem{ L"Delete", [](const gui::ClickEvent&){ }, /*checked*/ false },
};
```

The SDK builds the native `HMENU` from the model, shows it with
`TrackPopupMenu` and dispatches the pick back to the item's handler. A
`MenuItem` can be `checked`, `radio`, `disabled` or a `separator`.

A radio item always carries `MFT_RADIOCHECK`, even when it is *not*
checked — otherwise an unchecked radio item loses the bullet placeholder
and the group looks broken.

A menu item's `checked` is part of the **model**, so picking an item moves
it: the picked item becomes checked, and a picked radio item unchecks the
other radio items of the same menu. This holds for the menu bar and for a
context menu alike — both dispatch paths apply the same rule.

`Widget::ShowContextMenu(screenPos)` shows the menu at an explicit
screen position. The call is **blocking**: it runs a modal loop until
the user picks an item, and the picked item's handler runs before the
call returns. It returns the picked item's index, or -1.

### Multi-select list boxes
```cpp
auto lb = std::make_unique<gui::ListBox>(gui::ListBox::Options{
    .items = { L"One", L"Two", L"Three" },
    .multiSelect = true,
});
```

A multi-select list box has **two** positions, and they are different
questions:

| Member | Model type | Meaning |
|---|---|---|
| `bindValue` | `Observable<int>` | the **caret** — where the highlight is |
| `bindSelection` | `Observable<std::vector<int>>` | the **selected set** — what is ticked |

The two are independent: `bindValue` says where the caret is,
`bindSelection` says what is selected.

The imperative API mirrors the models:

```cpp
lb->SetSelectedIndices({ 0, 2, 5 });   // tick three rows
std::vector<int> sel = lb->GetSelectedIndices();
```

Indices outside the item list are ignored — a model must never point at
an item that does not exist.

A multi-select list box ignores `LB_SETCURSEL` — the message returns
`LB_ERR`. The caret has to be moved with `LB_SETCARETINDEX` instead,
and the message needs `MAKELPARAM(0, 1)` so the control scrolls the
caret into view. The SDK does this through `detail::SetListBoxCaret`,
which picks the right message based on the `LBS_EXTENDEDSEL` style bit.

The same split applies to the **selected set**: `LB_GETSELCOUNT` and
`LB_GETSEL` are multi-select messages, and a single-select list box
answers `LB_GETSELCOUNT` with `-1`. So `GetSelectedIndices()` reads the
one selected item in single-select mode and the whole set in multi-select
mode — it always answers with the list's real selection, whichever mode
the control is in.

The set model is a **model** like any other, so it follows the SDK's own
mutators: inserting a row shifts every later selected index up by one,
removing a row drops it from the set and shifts the rest down, and
clearing the list empties the set. Without that the model would keep
naming rows by their **old** indices — naming the wrong rows entirely.

Every API that changes the selection moves the models with it, because a
bound model **owns** the selection — the same rule as `Slider::SetValue`:

```cpp
lb->ClearSelection();   // the caret model goes to -1, the set model empties
lb->SelectString(L"Ap"); // both models follow the pick
lb->SelectRange(0, 2);  // both models follow the range
```

Without that the control and the models disagree, and the next sync pass
pushes the stale model back — undoing the caller's change. (For example
`ClearSelection()` used to leave the set model naming the rows that were
just unticked, and the next sync re-selected them.)

`SelectRange` is the one case with a catch: `LB_SELITEMRANGE` is a
**multi-select** message, so on a single-select list box it does nothing.
The models therefore do **not** move there — otherwise they would claim a
selection the control does not have.

The caret and the set are two different questions in a **multi-select**
list box, but the same question in a **single-select** one (there is only
one selected item, and it is the caret item). So `SetSelectedIndex()`:

- in **single-select** mode, sets the set model to `{ caret }` (empty when
  the caret is -1);
- in **multi-select** mode, leaves the set model **alone** — moving the
  caret must not drop the rows the user ticked with Ctrl.

The mode is decided by the control's `LBS_EXTENDEDSEL` **style bit**, not
by the SDK's `multiSelect` field — the field is set first and the style is
rewritten on the next sync pass, so the two can briefly disagree.

### A bound value that arrives before its item

A bound value names an *item* — an index for `ListBox` / `ListView` /
`TabControl`, a text for `ComboBox`. The items may not have arrived yet, so
the value is **deferred**, not dropped:

```cpp
Observable<int> pick{ 2 };
lb->bind(&pick);                   // the model says "row 2"
lb->AddItem(L"A");                 // ...and the rows arrive later
lb->AddItem(L"B");
lb->AddItem(L"C");
// -> row 2 IS selected, once the row exists
```

The same holds for a `ComboBox`'s bound **text**:

```cpp
Observable<std::wstring> pick{ L"Cherry" };
cb->bind(&pick);                   // the model says "Cherry"
cb->items = { L"Apple", L"Banana" };
cb->AddItem(L"Cherry");            // now it IS here
// -> "Cherry" IS selected
```

Two things make this work, and both matter:

* the deferred value is applied by the **mutator** as well as by the sync
  pass. The SDK's own mutators do not trigger a layout pass, so waiting for
  `OnSync` alone would lose the value;
* deferring is **not** clearing. A value that names nothing yet leaves the
  control showing "no selection", but the **model keeps its value** — the
  item may arrive in a moment. Clearing the model would read "not here yet"
  as "never mind".

A deferred value is a model→control landing, not a user action, so it does
not fire `onSelect`.

The same applies to the **selected set** of a multi-select list box — it is
a second, independent model and it needs its own deferral. Two details
matter there:

* the write-back of the control's real selection must **not** fire when the
  request names rows the list does not have *yet*. The control's real
  selection is empty in that case — not because nothing was asked for, but
  because the rows have not arrived — and writing that back would clear
  the model's request;
* a request is never **partly** applied. Applying the half that exists
  would show a selection the model did not ask for.

`LBS_EXTENDEDSEL` is a **creation-time** style bit: it decides whether the
control can express a selected set at all (`LB_GETSELCOUNT` answers -1 and
`LB_SETSEL` is ignored without it), and it cannot be changed by a style
rewrite — only by creating the control again. So flipping `multiSelect` at
runtime rebuilds the list box and restores the selection.

### The "already pushed" snapshot

The collection widgets remember what they last pushed to the native
control, and the sync pass uses that to decide whether there is anything to
push. The SDK's own mutators advance that snapshot after pushing their one
item — but only when the native list really did match the model **before**
the call.

`items` is a public field, so a caller can replace it wholesale, and that
replacement does not reach the control until the next layout pass. The
native list can therefore be stale when a mutator runs, and advancing the
snapshot blindly would make it **lie** — the snapshot would claim the
control holds every row while it holds one, and no layout pass would ever
repair it:

```cpp
cb->items = { L"Apple", L"Banana" };   // model: 2, control: 0
cb->AddItem(L"Cherry");               // control: 1
// the next layout pass pushes EVERYTHING and the list is right again
```

### Sorted combo boxes

```cpp
auto cb = std::make_unique<gui::ComboBox>(gui::ComboBox::Options{
    .items = { L"Zebra", L"Apple" },
    .sort  = true,
});
```

`sort = true` gives the control `CBS_SORT`, so the **drop list** is kept
sorted by the native control itself.

The model's `items` keeps the caller's order — the control is allowed to
hold its own sorted copy, the same split `Dir()` uses. `CBS_SORT` is a
**creation-time** style bit: a style rewrite changes the style *word* but
not the control's *behaviour* — measured, the drop list stayed unsorted —
so flipping `sort` at runtime **rebuilds** the combo box.

Because the control holds its own sorted copy, a **native row number** and
a **model index** are two different numbers. The model's index always
names an *item*, never a row: picking the third row of the drop list
puts that item's index in `selectedIndex` and that item's text in the
bound model. `ModelIndexOfNativeRow` and `NativeRowOfModelIndex` convert
between the two. `FindString` and `SelectString` are thin wrappers over
the native messages and answer with a **native row number**.

The SDK's own mutators (`AddItem` / `InsertItem` / `RemoveItem` /
`Clear`) address the model by index and reach the control through the
message that keeps the sort intact — `CB_ADDSTRING`, which lets the
control place the item where its text belongs. `CB_INSERTSTRING` does
**not** sort: it drops the item at the row it was given, so a sorted
control would end up unsorted.

A sync pass never re-orders a sorted drop list. The SDK compares a
sorted control's list as a **set** (the same items, in whatever order the
control chose) rather than position by position — a positional comparison
would always fail on a sorted list and rebuild it in the model's order,
undoing the sort on every layout pass.

`SelectString` selects an item, so the bound text model follows it — a
bound model owns the selection. With `CBS_SORT` the answer is a **native
row**, not the model's index, so the model is resolved by text
(`ModelIndexOfNativeRow`): the row number names the sorted position, and
the model names the item.

### Tab close buttons

```cpp
auto tc = std::make_unique<gui::TabControl>(gui::TabControl::Options{
    .tabs = { L"First", L"Second" },
    .closeButton = true,
});
tc->onTabClose.connect([](const gui::SelectEvent& e){ /* e.index */ });
```

Windows' own close-button support is **reserved but not implemented**:
the `TCS_EX_CLOSEBUTTON` bit is accepted and stored, but no `X` is ever
drawn — a tab strip with the bit set renders pixel for pixel like one
without it. The bit is also an **extended** style (`TCM_SETEXTENDEDSTYLE`),
not an ordinary one, so it cannot go into the `WS_*` bits.

The SDK therefore draws the `X` itself, over the tab control's own
rendering, via `NM_CUSTOMDRAW`. The button is a small square at the
tab's right edge, and its size comes from the DPI — not from the tab's
height, because a button as tall as the tab would swallow the tab's
right half and a click on the tab's text would close it.

Clicking the `X` does **not** move the selection, and does **not** fire
`onSelect`. A Win32 tab control selects the tab under the pointer as soon
as the mouse button goes *down*, so the SDK swallows the press when it
lands on a `X` — otherwise closing the second tab would select it first,
and an app that removed the closed tab would be left with the selection
pointing at a tab that is no longer there.

### Keyboard accelerators

Accelerators are a model too:

```cpp
gui::Application::Accelerator save;
save.vkey  = 'S';
save.flags = FCONTROL;      // the Win32 accelerator modifier bits
save.cmd   = 4001;
app.accelerators = { save };
app.RebuildAccelerators();
```

The native table (`HACCEL`) is rebuilt from the list whenever it
changes, so shortcuts can be changed at runtime. The message loop asks
the table first whether a key is an accelerator: if it is, the command
is dispatched and the key never reaches the focused control — which is
the whole point, because without the table `Ctrl+S` would type an "s"
into whatever text field the user was in.

The command id has to fit in **16 bits**: a `WM_COMMAND` carries it in
the low word of `wParam`, and the native `ACCEL` table stores it in a
`WORD`. An id above `0xFFFF` is **skipped** (and logged) rather than
truncated — a truncated id would not merely fail to match, it would
land on some *other* command's id and fire that one instead.

### Tab navigation

`Tab` moves the focus to the next control, `Shift+Tab` to the previous
one. The traversal covers the whole window, including the controls
nested inside a `GroupBox`, a `ScrollView`, a `TabControl` page, a
`Rebar` band and a `Pager`.

Two rules make that work the way it does in a native application:

- a **radio group is one stop** — `Tab` steps past the whole group, and
  the arrow keys move between the radios inside it. Only the group's
  first radio is a stop — the one with `groupStart = true`, or the first
  radio of the run when no earlier radio starts a group;
- **hidden and disabled controls are skipped** — so a control on a tab
  page that is not selected never takes the focus.

`onFocus` / `onBlur` report the move, and `FocusEvent::viaTab` says
whether it came from the keyboard or from a mouse click.

> A plain top-level window has **no** built-in Tab navigation — that
> belongs to the dialog manager — so the SDK drives the traversal
> itself. See DESIGN.md §16.26.

### Timers

```cpp
auto id = app.StartTimer(500, []{ /* tick */ });       // app-level
auto id2 = app.StartTimer(500, []{ /* tick */ }, hwnd); // window-level
app.StopTimer(id);
```

A timer fires a callback every N milliseconds until it is stopped. A
timer with no window is an **application** timer: it fires even when no
window has the focus. Ids are unique and never reused, so a stopped
timer's id cannot fire a later timer. A widget's timers are stopped
with the widget.

### Long-running jobs: the model is the channel

A button that kicks off a job which takes ten minutes **cannot** run it
on the UI thread — the message loop stops, the window stops repainting,
and Windows paints "Not Responding" over it. The job has to go to
another thread.

The SDK gives you **two** ways to get information from that worker back
onto the screen, and the first one is usually the right one.

#### 1. Set the model — `Observable::set` is thread-safe

A bound model is the channel. The worker writes the model; the SDK
pushes it into the widget **on the UI thread, automatically**:

```cpp
gui::Observable<int>          progress{ 0 };
gui::Observable<std::wstring> logText{ L"" };

auto* bar = new gui::Progress(gui::Progress::Options{ .minValue = 0, .maxValue = 100 });
bar->bind(&progress);

auto* log = new gui::Edit(gui::Edit::Options{ .text = L"", .multiline = true });
log->bind(&logText);

start->onClick.connect([&](gui::ClickEvent&) {
    std::thread worker([&] {
        for (int i = 1; i <= 100; ++i) {
            const std::wstring line = DoOneStep(i);       // pure computation

            // SAFE from this thread. The value lands immediately; the
            // push into the widget is marshalled onto the UI thread.
            logText.set(logText.get() + line + L"\r\n");
            progress.set(i);

            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    });
    worker.detach();
});
```

Why this is safe, and why it matters:

- The **value** is written immediately, under a lock — so a worker can
  read back what it just wrote, and a `std::wstring` is never torn.
- The **push into the widget** is moved to the UI thread. A cross-thread
  `SendMessage` would *block* the worker until the UI thread pumped —
  and if the UI thread was waiting for that worker (a `join()`), the two
  would wait for each other and the application would **deadlock**.
  That deadlock was real, and it is now a regression test
  (`probe_worker_model_write`).
- On the UI thread the push happens **in place**, not on the next pump —
  so `model.set(x)` followed by reading the widget back gives you `x`.

#### 2. `Application::postToUi(fn)` — for everything that is not a value

Enabling a button, closing a window, showing a menu — those are not
values, so they need a callback:

```cpp
app.postToUi([&] {
    start->enabled = true;
    cancel->enabled = false;
});
```

- **`Application::postToUi(fn)`** — queue `fn` to run on the UI thread.
  Safe to call from **any** thread. Callbacks run in posting order, one
  at a time, and never re-entrantly (a call from the UI thread itself
  runs on the next pump, not inside `postToUi`). If no window exists
  yet, the callback waits in the queue and runs as soon as one appears.
  `Widget::postToUi(fn)` is the same thing, for a callback that is about
  that widget.

> The lifetime of anything your callback captures is **your**
> responsibility: the callback is asynchronous, so the `Application`
> may be gone before it runs. The SDK drops queued callbacks when the
> `Application` is destroyed (rather than running them against a
> half-destroyed app), but a worker that keeps posting after that needs
> its own cancellation. See DESIGN.md §17.

#### What is NOT safe from a worker thread

Every **widget** setter — `Widget::SetValue(...)`, `SetText(...)`,
`SetChecked(...)`, `SetSelectedIndex(...)` — touches the widget's HWND,
which belongs to the UI thread. Call them from the UI thread only. Set
the **model** from a worker instead.

### One name for every value: `Widget::SetValue`

Every value-bearing widget answers to the same three overloads, so a
helper that holds a `Widget*` does not have to know which widget it is
holding:

```cpp
widget->SetValue(L"Ada Lovelace");   // text
widget->SetValue(42);                // a number or an index
widget->SetValue(true);              // a flag
```

| Overload | Widgets that answer to it |
|---|---|
| `const std::wstring&` | `Button`, `Label`, `Edit`, `RichEdit`, `ComboBox`, `Hotkey`, `DateTime`, `MonthCalendar`, `IpAddress` |
| `int` | `Slider`, `Progress`, `Scrollbar`, `ListBox`, `ListView`, `TabControl`, `ComboBox` |
| `bool` | `Checkbox`, `Radio` |

A widget that has no value of the requested kind **ignores** the call —
it is a no-op, not an error. That is deliberate: a generic helper that
walks a list of widgets should not have to switch on the type first.

A **narrow** literal is applied as **text**, not as a flag. `SetValue("x")`
would otherwise land on the `bool` overload — `const char*` converts to
`bool` as a standard conversion, and a standard conversion beats the
user-defined conversion to `std::wstring`. (The wide `SetValue(L"x")` has
the same shape, which is why there is a `const wchar_t*` overload too.)

The precise setters (`SetText`, `SetChecked`, `SetSelectedIndex`, and
each widget's own `SetValue(int)`) all still work exactly as before.
`SetValue` is the *generic* spelling; the others are the *precise* ones.

### Reading a value back: `Widget::GetValue*`

The mirror of `SetValue` — a helper that holds a `Widget*` can also ask
what it holds:

```cpp
std::wstring caption = widget->GetValueText();
int          index   = widget->GetValueInt();
bool         flag    = widget->GetValueBool();
```

A widget with no value of the requested kind answers with a **neutral**
value — an empty string, `0`, or `false`. That is the mirror of the setter's
rule: "a widget that has no value of this kind ignores the set".

Each widget's read matches its write:

| Widget | `GetValueText()` | `GetValueInt()` | `GetValueBool()` |
|---|---|---|---|
| `Button` / `Edit` / `RichEdit` / `Label` | the caption / text | — | — |
| `Checkbox` / `Radio` | the caption | — | the checked state |
| `ComboBox` | the **selected item's caption** | the selected index | — |
| `ListBox` / `ListView` / `TabControl` | — | the selected index | — |
| `TreeView` | the **selected node's path** | — | — |
| `Slider` / `Progress` / `Scrollbar` | — | the value | — |
| `Hotkey` | the combo text | — | — |
| `DateTime` / `MonthCalendar` | the date text | — | — |
| `IpAddress` | the address text | — | — |

### Clipboard

```cpp
gui::Clipboard::SetText(L"hello");
std::wstring s = gui::Clipboard::GetText();
bool has = gui::Clipboard::HasText();
```

`SetText(L"")` **clears** the clipboard: no format is registered and
`HasText()` reports false. That is what a "cut" with nothing selected
does, and it is what the platform does too.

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

`samples/` holds twelve standalone sample programs, each focused on a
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
| `12_background` | a long job on a worker thread, reporting into a live log |

```bat
build_samples.bat          :: build all twelve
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
| `tools/strip_comments.cpp` | writes a comment-free, blank-line-free copy of a header that still compiles and behaves the same |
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

The probe list lives in `probe_list.txt` — one name per line. It is a file
rather than a `set` variable because it is a long line, and a long `set`
line is exactly the kind of thing `cmd` truncates. `run_probes_min.bat`
reads the same file, so the two runners can never drift apart.

| Probe | What it pins down |
|---|---|
| `probe_observable` | destroying an `Observable` from inside its own `notify()` must not read freed memory |
| `probe_observable_copy` | an `Observable`'s copy and move semantics: copies get their own watcher table, moves carry theirs |
| `probe_observable_unbind` | a `Binding` must not write out of bounds when the observable it watches dies first |
| `probe_watch_uaf` | a `watch()` callback may destroy the observable it is watching without a use-after-free |
| `probe_signal` | a `Signal::emit` survives a handler that connects or disconnects during the dispatch |
| `probe_signal_ub` | the callable a `Signal::emit` is running through is not destroyed or moved by a handler that mutates the handler list mid-dispatch |
| `probe_post_to_ui` | a callback posted from a worker thread runs on the UI thread, in order; a worker-thread model write reaches the widget, and `Widget::SetValue` is the generic entry point |
| `probe_worker_model_write` | a bound model can be written from a worker thread without deadlocking against a `join()`, and the value is readable immediately |
| `probe_set_value_api` | `Widget::SetValue` sets text, numbers and flags on the widgets that hold them, a widget ignores a value kind it does not have, and a narrow literal is applied as text rather than as a flag |
| `probe_set_value_generic` | every value-bearing widget writes back to its bound model the same way the generic spelling does, and `Widget::GetValue*` reads back what `SetValue` wrote |
| `probe_observable_threadsafe` | a worker thread writing a model while the UI thread binds or unbinds a widget does not corrupt the watcher table, and a concurrent read always sees a whole value |
| `probe_crypto` | the crypto module: the AES-256-CBC and AES-256-GCM round trips, a wrong key being rejected, a fresh salt making every ciphertext unique, and the container format round trip |
| `probe_crypto_tool` | the crypto tool's own encrypt/decrypt round trip: a typed key and a generated key behave the same, and one key does not open the other's ciphertext |
| `probe_edit_limit` | `Edit::maxChars` reaches the native control in both directions, and `0` lifts the cap instead of locking the field |
| `probe_field_scanner2` | a generic scanner over the ordinary controls: every public model field changes the native control when it is assigned |
| `probe_tab_order` | the Tab key moves the focus between the SDK's controls, descends into a container, and treats a radio group as one stop |
| `probe_tab_order_containers` | the Tab traversal reaches the controls inside a `GroupBox`, a `ScrollView` and a `TabControl` |
| `probe_accel_cmd_range` | an accelerator whose command id does not fit in 16 bits is skipped, not silently truncated onto another command's id |
| `probe_radio_tab_stop` | exactly one radio in a group carries the tab stop — the group's start, for an explicit group, an implicit group and two groups in one parent |
| `probe_tab_in_textfield` | Tab leaves a single-line text field, and a multi-line field keeps the Tab as an indent |
| `probe_tab_multiline_order` | the Tab traversal steps over a multi-line text field instead of stopping on it |
| `probe_datetime_format` | a time-only picker carries `DTS_TIMEFORMAT` and no spin buttons, a date-and-time picker shows both parts, `longFormat` / `kind_` are live, and a clock reaches a time-only control |
| `probe_datetime_range` | a date-time picker's selectable range lives in the model and survives a control rebuild |
| `probe_monthcalendar_writeback` | a calendar's programmatic selection reaches both the bound model and the control — the write-back does not report the selection from before the call |
| `probe_monthcalendar_model_fields` | a calendar's first-day-of-week, its "today" and its bolded dates live in the model and survive a control rebuild; the day-of-week getter returns the day, not the packed flag word |
| `probe_clickevent` | the `Modifier` constants are the Win32 `MK_*` bits, and a key-state word decodes correctly |
| `probe_grid_bounds` | a `Grid` cell index outside the grid must not corrupt memory |
| `probe_listview_sort` | `ListView::SortRows` keeps the selected *row* selected, even with duplicate rows |
| `probe_treeview_remove` | `TreeView::RemoveNode` removes exactly one model node, not the node's siblings too |
| `probe_treeview_add` | `TreeView::AddNode` adds the child to the right parent |
| `probe_menubar` | a `MenuBar` in the content tree receives its commands, and reports a real position and modifier set |
| `probe_menubar_id_range` | every menu item gets a distinct command id, every id fits the 16 bits a `WM_COMMAND` carries, and none lands in the toolbar's range |
| `probe_label_wrap` | a wrapping `Label` breaks its text at word boundaries, measures one row per line, and re-wraps when the width changes; every bindable widget records its model in the same member |
| `probe_radio_group` | a radio group mutexes on a click **and** on a programmatic selection, and the cleared sibling's model follows |
| `probe_radio_uncreated` | a radio group mutexes before the native window exists — the SDK builds and binds the radios before the window is shown |
| `probe_hotkey_text` | `FormatHotkey` and `ParseHotkey` are symmetric: F1–F24 round-trip, `F1abc` is rejected, and the `0xNN` fallback parses |
| `probe_writeback_matrix` | every value-bearing widget writes a programmatic change back to its bound model, and an unchanged value notifies nobody |
| `probe_range_clamp_model` | a range change that clamps the position moves the bound model too, and a range change that does not stays silent |
| `probe_tab_clear` | a `TabControl`'s `-1` ("no tab selected") survives a strip rebuild, a tab addition and a tab removal |
| `probe_tab_selection_model` | removing a tab moves the bound selection with it, and inserting a tab does not steal a cleared selection |
| `probe_listbox_mutate` | inserting, removing and clearing list items shift the bound selection and the bound text |
| `probe_tree_remove_model` | deleting a selected tree node updates or clears the bound path |
| `probe_listview_checkstate` | a `ListView` checkbox column reports and toggles its check state |
| `probe_treeview_checkstate` | a `TreeView` node's check state is read back from the native state image |
| `probe_listbox_multiselect` | a multi-select `ListBox` keeps its caret and its selected set apart, and moves the caret with `LB_SETCARETINDEX` |
| `probe_widget_events` | the keyboard, focus and hover signals fire with the right payloads, and `viaTab` survives a delayed focus change |
| `probe_menu_features` | a menu item's `checked` / `radio` / `disabled` / `separator` state reaches the native menu, and a context menu reports the pick |
| `probe_clipboard_timer_accel` | a tab's close button is drawn and hit-tested, a combo box sorts, an empty clipboard clears, an accelerator table dispatches, and a timer stops with its widget |
| `probe_tab_close_selection` | clicking a tab's close button closes the tab without moving the selection and without firing `onSelect` |
| `probe_focus_viatab_leak` | the `viaTab` flag does not survive a focus change onto a widget with no focus listener |
| `probe_menu_checked_sync` | picking a menu bar item moves the model's `checked`, and a picked radio item unchecks its siblings |
| `probe_contextmenu_checked` | picking a context menu item moves the model's `checked` too — the same rule as the menu bar's |
| `probe_listbox_singlesel_set` | `SetSelectedIndices` and `GetSelectedIndices` work in single-select mode, and the bound set model follows |
| `probe_listbox_caret_sync` | in multi-select mode the caret and the ticked rows stay apart, and a sync pass respects both |
| `probe_combo_sort_index` | with `CBS_SORT` the model's index names the picked *item*, not the native row |
| `probe_combo_sort_mutators` | with `CBS_SORT` the mutators add and remove the right *item*, not the row that happens to share its index |
| `probe_combo_sort_sync` | a sync pass leaves a sorted drop list sorted |
| `probe_combo_sort_sync2` | a mutator's result survives the next sync pass — the sort is not undone |
| `probe_listbox_setmodel_mutators` | the bound selection *set* follows the row insertions, removals and the clear |
| `probe_listview_mutator_snapshot` | a row mutator's result survives the next sync pass |
| `probe_sync_repaint_idempotent` | an unchanged tree paints nothing on a sync pass, and a changed caption, check state, alignment or size does paint |
| `probe_sync_cache` | an unchanged tree neither repaints nor moves its controls, a changed layout does both, and the caption comparison is correct for a short and a long caption |
| `probe_sync_bench` | measures an idempotent layout+sync pass (the numbers in DESIGN.md §16.40 come from it) |
| `probe_strip_comments` | the comment stripper's edge cases: a `//` inside a string literal, a `/*` inside a string, a division that is not a comment, a raw string that spans lines, a `#if` block's nesting |
| `probe_row_align_final` | the controls in a row share ONE text baseline — the ink is measured, and the measured baselines must coincide |
| `probe_combo_row` | a combo box shares the row's baseline, in both of its native modes (`CBS_DROPDOWN` and `CBS_DROPDOWNLIST`) |
| `probe_grid_baseline` | the widgets in one grid row share one baseline, and each row gets its own |
| `probe_font_band_final` | the height of the text band that the native classes centre — measured across five font sizes and five box heights |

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

### The crypto module

`encrypt/` holds a header-only Windows CNG (BCrypt) wrapper, separate from
`gui.hpp` — the SDK is a GUI library and has no business carrying a crypto
API.

| Header | What it is |
|---|---|
| `encrypt/crypto_win.hpp` | the raw module: random bytes, SHA-1/256/384/512, HMAC, AES-256-CBC / AES-256-GCM, PBKDF2, RSA sign/verify, RSA-OAEP, DPAPI |
| `encrypt/crypto_format.hpp` | the **container format** the tool uses: a ciphertext packed with its salt, nonce and cipher, hex-encoded — plus `GenerateKey()` |
| `encrypt/crypto_tool.cpp` | the GUI front-end over the module |

```cpp
#include "encrypt/crypto_format.hpp"

using namespace utils::crypto;

// Encrypt. The salt and the nonce are drawn fresh every time, so the same
// passphrase never produces the same ciphertext twice.
auto hex = EncryptToHex(SymCipher::AesGcm, "attack at dawn", L"my passphrase");

// Decrypt.
auto plain = DecryptFromHex(*hex, L"my passphrase", SymCipher::AesGcm);
```

Two libraries have to be linked:

```powershell
-lbcrypt   # BCryptGenRandom, AES, PBKDF2
-lcrypt32  # DPAPI (CryptProtectData)
```

> **Note on the compiler differences.** MSVC's `<bcrypt.h>` declares
> `BCryptGetProperty` and `BCryptExportKey` with an extra parameter that
> the real DLL does not have, and `BCryptCloseAlgorithmProvider` with a
> different arity than MinGW's. `crypto_win.hpp` hides that behind a
> `bcapi` namespace that picks the right signature per compiler. The
> compat layer used to be a separate `bcrypt_compat.hpp` — it was merged
> in, because it had exactly one user and the split only added an include
> path that could be wrong.

#### The crypto tool

`encrypt/crypto_tool.cpp` is a small GUI front-end over the module:

```bat
build_crypto_tool.bat
```

It takes a key, lets you pick **AES-256-CBC** or **AES-256-GCM**, and
encrypts or decrypts the text in the input pane. The result is the
hex-encoded container.

The **key is shown in plain text** — the field is not a password field. A
key you cannot read cannot be copied, and a key you cannot copy cannot be
pasted back in to decrypt, which would make the tool useless for its own
purpose. The **Generate** button fills the field with a fresh random key
drawn from the CSPRNG, so you do not have to invent one. The generated
alphabet deliberately excludes the four ambiguous characters (`l`, `1`,
`O`, `0`) — they are the ones people mistype when they read a key off a
screen.

The tool is also a demo of the SDK's worker-thread pattern: the cipher runs
on a worker thread, and the result comes back through an `Observable`, so
the window stays responsive while a large input is encrypted. See
`samples/12_background.cpp` for the same pattern explained in full.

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

### The stripped header

`gui.hpp` carries a lot of prose: the reasoning behind a fix, the Win32
behaviour that was measured, the alternatives that were rejected. That
prose is worth keeping in the repository — but it is not worth shipping
to a machine that only compiles the header.

`build_min_header.bat` produces a **comment-free, blank-line-free copy**:

```bat
build_min_header.bat
```

The result is a drop-in replacement — same declarations, same behaviour,
no comments and no empty lines:

| | lines | bytes |
|---|---|---|
| `gui.hpp` | 28 182 | 1 385 857 |
| `gui_min.hpp` | 12 518 | 503 623 |

The stripper tokenizes the source rather than pattern-matching, so it
knows the difference between a comment and a `//` inside a string
literal, a `/` inside a division, or a `/*` inside a raw string. The
preprocessor directives are copied verbatim, because the preprocessor
does not understand `//` and an `#if`/`#endif` block has to keep its
nesting.

`run_probes_min.bat` builds and runs the whole probe suite against the
stripped copy — the same 201 probes, the same checks, only a different
`gui.hpp` on the include path. That is what makes the claim "the
stripped header behaves identically" a tested one rather than a hopeful
one.

`gui_min.hpp` is a build artefact, so it is not checked in — run
`build_min_header.bat` to produce it.

**To use it**, drop it next to your project and include it under the same
name, or include it directly:

```cpp
#include "gui_min.hpp"   // instead of "gui.hpp"
```

Nothing else changes — the namespace, the widget names and the whole API
are identical.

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

- [ ] The arrow keys do not move between radio groups — only within one
      group, which is Win32's own behaviour for `BS_AUTORADIOBUTTON`. The
      groups themselves are separate `Tab` stops (see "Tab navigation"
      above), so a keyboard user can still reach every group.
- [ ] `SetWindowTheme` on individual controls (not `SetThemeAppProperties`)
      works without a manifest but only on Vista+. XP users will see
      classic controls.
- [ ] No `OnVisibleChanged` callback — `visible` is applied on the next
      sync pass, so there is no notification when it actually takes effect.

See `DESIGN.md` for the internal architecture.
