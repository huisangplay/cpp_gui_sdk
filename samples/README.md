# Samples

Standalone sample applications that exercise the SDK's widget set. Each one
is a separate program with a single focus, so you can tell which part of the
SDK is responsible for a problem you see.

| Sample | Source | Focus |
| --- | --- | --- |
| 01 — Controls | `01_controls.cpp` | Every basic control: labels, buttons, edits, combo box, list box, checkboxes, radios, IP address, date/time, hotkey, month calendar, slider, progress bar, group box. |
| 02 — Binding | `02_binding.cpp` | `Observable<T>` models driving the UI, and the UI writing back into the model. |
| 03 — Views | `03_views.cpp` | Composite views: ListView, TreeView, TabControl, RichEdit, Toolbar, ScrollView. |
| 04 — Menu & Events | `04_menu_events.cpp` | A multi-level `MenuBar` (nested submenus, separators, checkable items, runtime-built submenus) plus every widget event source, all reporting into the status bar. |
| 05 — Scrolling | `05_scrolling.cpp` | `ScrollView` (container, wheel + keyboard + arrows) and the standalone `Scrollbar` control (range / page / position, two-way binding). |
| 06 — Child windows | `06_childwindows.cpp` | Container nesting: GroupBox inside GroupBox, TabControl pages, ScrollView bodies, `Grid` with column spans, and adding widgets at runtime. |

## Building

```bat
build_samples.bat
```

The script compiles each `samples\*.cpp` into a matching `.exe` next to it,
then embeds `gui.manifest` into the executable's resource section and
verifies the result. To rebuild a single sample:

```bat
build_samples.bat 04
```

The manifest is what makes the process use the modern common controls
(ComCtl32 v6) and Per-Monitor-V2 DPI awareness. Without it the controls
render in the flat grey Win95 style, and `SysIPAddress32` / `SysLink` do
not exist at all — so the IP address and the link label would silently
fail to appear.

## What to check in each sample

### 01_controls

- Every control is visible, and no two of them overlap.
- The combo box drops down with room for its list.
- The IP address shows four separate, readable fields; typing `300` in a
  field clamps it back to `255`.
- The password field masks its content; the spin control only accepts
  digits.
- The primary button is drawn as the default button.
- Clicking anything updates the status bar at the bottom.

### 02_binding

- Type in the name field — the greeting and the mirror label both follow.
- The `Rename to Ada` and `Clear` buttons change the model, and every view
  of that model updates at once.
- Tick the checkbox — the second (mirror) checkbox follows.
- Drag the slider — the progress bar and the percentage label follow.
- Pick an item in the list — the details line updates.
- Nothing flickers or oscillates: the two-way bindings do not loop.

### 03_views

- The ListView's third column is flexible: resize the window and it grows
  to absorb the leftover width, while the first two columns keep their
  declared widths.
- The TreeView expands and collapses, and its checkboxes toggle.
- Switching tabs swaps the body; only the active body is visible.
- The RichEdit renders the bold and italic runs.
- The ScrollView scrolls its long body, and its scrollbar only appears
  when the content actually overflows.
- The Toolbar buttons work and the status bar reports the last action.

### 04_menu_events

- The File / Edit / View / Help menus open. Every item does what its
  caption says.
- `File → Recent files` is a submenu that was **built at runtime** — open it
  and the entries listed there are the ones the status bar reports.
- Submenus nest more than one level deep; hovering a submenu opens it to
  the side, and the arrow keys walk the tree.
- Separators are drawn as a line and cannot be picked.
- The **Word wrap** item is checkable: clicking it toggles the tick, and
  the tick state survives opening the menu again.
- A disabled item is greyed out and does not fire.
- Toolbar buttons and menu items report the **same** action in the status
  bar, so the two routes are interchangeable.
- Clicking anything else — button, checkbox, radio, tristate, edit, combo
  entry, list row, tree node, tab — updates the status bar with the
  widget's name and its new value.
- Hovering a control shows its tooltip.

### 05_scrolling

- The vertical `ScrollView` scrolls with the mouse wheel, with the arrow
  buttons, and with PageUp / PageDown / Home / End.
- Its scrollbar appears **only** once the content is taller than the
  viewport, and the thumb length is proportional to the visible fraction.
- The standalone horizontal `Scrollbar`'s thumb actually **travels** — it is
  not a full-length, immovable thumb. Drag it and the label follows.
- The `Home` / `Up` / `Down` / `End` buttons move the position, and the
  two scrollbars stay in sync with the model.
- The standalone vertical `Scrollbar` behaves the same way.
- The horizontal `ScrollView` scrolls left to right, and its bar sits at the
  **bottom** of the widget, not the side.

### 06_childwindows

- A button inside a `GroupBox` inside a `GroupBox` still receives its
  click — the click is forwarded up the parent chain, so the status bar
  reports it even though it is three levels deep.
- The tab body is clipped by the `TabControl`, and only the selected page
  is visible.
- The `ScrollView`'s body is clipped by its viewport and scrolls.
- The `Grid`'s cells line up, and a cell can span several columns.
- Clicking **Add widget** puts a live button into an already-displayed
  `GroupBox`, in the right place, and it is immediately clickable.

## Notes

The samples use the SDK's two ways of configuring a widget:

```cpp
gui::Button b{ gui::Button::Options{ .text = L"OK", .primary = true } };
```

and the two ways of attaching a view to a model:

```cpp
widget->bind(&obs);                    // typed one-liner
widget->watch(&obs, [](const T& v){});  // general form
```

`bind` is the built-in widget's own overload and wires both directions.
`watch` is the general form on `Widget`, for when the view needs a custom
update — formatting, a derived value, or a widget with no built-in binding.
