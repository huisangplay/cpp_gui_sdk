# Samples

Four standalone sample applications that exercise the SDK's widget set.
Each one is a separate program with a single focus, so you can tell which
part of the SDK is responsible for a problem you see.

| Sample | Source | Focus |
| --- | --- | --- |
| 01 — Controls | `01_controls.cpp` | Every basic control: labels, buttons, edits, combo box, list box, checkboxes, radios, IP address, date/time, hotkey, month calendar, slider, progress bar, group box. |
| 02 — Binding | `02_binding.cpp` | `Observable<T>` models driving the UI, and the UI writing back into the model. |
| 03 — Views | `03_views.cpp` | Composite views: ListView, TreeView, TabControl, RichEdit, Toolbar, ScrollView. |
| 04 — Media | `04_media.cpp` | `Image` (GDI+ raster) and `Animate` (AVI playback) — the two widgets that load an external file. |

## Building

```bat
build_samples.bat
```

The script compiles each `samples\*.cpp` into a matching `.exe` next to it,
then embeds `gui.manifest` into the executable's resource section and
verifies the result. To rebuild a single sample:

```bat
build_samples.bat 01
```

The manifest is what makes the process use the modern common controls
(ComCtl32 v6) and Per-Monitor-V2 DPI awareness. Without it the controls
render in the flat grey Win95 style, and `SysIPAddress32` / `SysLink` do
not exist at all — so the IP address and the link label would silently
fail to appear.

## Assets

`samples/assets/` holds the files the samples load:

| File | Used by | What it is |
| --- | --- | --- |
| `checker.png` | `04_media` | a 64×64 PNG: a blue circle on a checkerboard, so any distortion is obvious |
| `upload.avi` | `04_media` | a 272×60, 34-frame, 10 fps AVI |

The AVI is a `BI_RLE8` (uncompressed) stream. That matters: the Win32
`ANIMATE_CLASS` control plays **uncompressed** AVIs only, and it refuses
a file with a compressed codec *silently* — the control just stays
blank. `tools\avinfo.exe` prints what a given AVI contains:

```bat
tools\avinfo.exe samples\assets\upload.avi
```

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

### 04_media

- The PNG renders as a **square** — 64×64 DIPs, not stretched to the
  width of the window. `Image` draws the bitmap into the control's
  client rect, so a control that is wider than it is tall would squash
  it; the widget declares an explicit width to keep the aspect ratio.
- The AVI plays on its own, in a loop, without a click.
- The animation keeps its 272×60 shape — it is not scaled up to the
  width of the window.
- Resizing the window does not distort either one.
- The assets are found relative to the **executable**, so the sample
  works when launched from the repo root and from `samples\` alike.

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
