# SDK Optimizations Applied

This file documents performance, functionality, and code-quality optimizations applied to `gui.hpp`.

## Completed

### H2: WidgetKind Enum + kindId() (Commit: 9abd8dd)

**Category:** Performance (dispatch speed)  
**Impact:** Eliminates ~35 wcscmp() calls in layout hot paths  
**Changes:**
- Added `enum class WidgetKind` with 29 widget types
- Added `Widget::kindId()` virtual method (O(1) int return)
- Replaced all container-body dispatch in `WalkDeep` / `WalkDeepSync` with `switch(kindId())`
- Old code: 5× `wcscmp(w->kind(), L"TabControl")` etc., each O(string length) in hot paths
- New code: 1× `switch(w->kindId())` with case statements, O(1)

**Benefits:**
- Faster layout and sync passes, especially for windows with many containers
- Compile-time `WidgetKind::Unknown` default eliminates undefined-behavior risk
- No string-typo silent failures (e.g., `L"Tabctrl"` vs `L"TabControl"` now caught at compile time)

**Verified:** All probes pass (baseline_matrix 48/48, container_sync all checks pass)

---

### Q14: Add SetValue(double) and SetValue(float) Overloads (Commit: 7c7ec96)

**Category:** API safety  
**Impact:** Prevents silent bool conversion on floating-point values  
**Changes:**
- Added `SetValue(double)` and `SetValue(float)` overloads to base `Widget`
- Prevents `widget->SetValue(3.5)` from silently calling `SetValue(bool)` via standard conversion
- Aligns with existing `SetValue(const char*)` safety trap prevention

**Example before:** `checkbox->SetValue(3.5)` → converts 3.5 to bool (true) → checkbox checked  
**Example after:** `checkbox->SetValue(3.5)` → calls `SetValue(double)` → no-op (widget doesn't use it)

**Verified:** Compiles cleanly

---

### H4: Add onDoubleClick, onMouseDown, onMouseUp Signals (Commit: e7e4a16)

**Category:** Functionality (new signals)  
**Impact:** Enables custom press-hold, drag-start detection, visual feedback  
**Changes:**
- Added `Signal<ClickEvent> onDoubleClick`, `onMouseDown`, `onMouseUp` to base `Widget`
- Dispatched from existing `WidgetEventForwarderSubclassProc` (WM_LBUTTONDBLCLK, WM_LBUTTONDOWN, WM_LBUTTONUP)
- Each signal includes sender, screenPos, and modifier state (Ctrl/Shift/Alt)
- No BREAKING CHANGES — purely additive

**Before:** Only `ListView_` had `onDoubleClick`; no way to detect individual button press/release  
**After:** All widgets support double-click and button events; custom press-hold and drag detection now possible

**Use cases:**
- Right-to-left drag on a slider for fine control
- Long-press to show a tooltip or context menu
- Custom visual feedback during mouse down (e.g., button "pressed" appearance)
- Drag-and-drop support (combine with existing `onDropFiles` or future `onDragEnter`)

**Verified:** probe_mouse_events compiles and runs; baseline_matrix 48/48 pass

---

## Recommended (High Priority)

### H8: Relayout Batching

**Location:** `Widget::requestRelayout()` / `Application::relayout()`

**Problem:** Every `SetText()` on a Label triggers a full window re-layout
- Setting text on 10 labels = 10 full-tree measure/arrange/sync passes
- Classic retained-mode "layout storm"

**Solution:**
- Route `requestRelayout()` through the existing `BeginBatch` / `EndBatch` counter
- Accumulate pending widgets and flush one relayout per batch end
- Or: schedule one relayout per message-loop turn via `PostMessageW`

**Estimated gain:** 50–100% faster text/model updates (10 label changes become 1 layout pass)

---

### H1: Eliminate O(n) Native Message Calls per Sync Pass

**Location:** `ComboBox_::OnSync`, `ListView_::OnSync`, `ListBox_::GetSelectedIndices`

**Problem:** Every `OnSync` reads native state back to detect changes via repeated `SendMessageW` calls:
- `ListView_::OnSync` does `LVM_GETITEMTEXTW` per cell per sync
- `ComboBox_::OnSync` does 3× full-list reads (`CB_GETLBTEXTLEN` + `CB_GETLBTEXT` per row)
- A 500×6 list = 3,000 message round trips per sync pass

**Solution:**
- Cache native text in a `std::vector<std::wstring> nativeTexts_` parallel to the model
- Compare model against cache instead of re-reading native
- Zero messages on unchanged lists; only 1-2 messages on changed items
- Apply the existing `itemsPushed_` pattern consistently

**Estimated gain:** 6–30 ms per sync pass on large lists (UI becomes responsive vs. janky)

---

### H3: TreeView Path Lookup Cache

**Location:** `TreeNodePath`, `TreeNodeIndexByPath`, `TreeNode::path()` binding

**Problem:** 
- `TreeNodeIndexByPath` is O(n) per level, allocates per level
- `SelectPath` / `GetSelectedPath` = two full tree walks per model change
- Filtering UI with live-updated tree model stutters

**Solution:**
- Maintain `std::unordered_map<std::wstring, int> pathToIndex_` alongside handles
- Rebuild once per tree rebuild (same walk as `RebuildTreeViewIndex`)
- Replace recursive `std::function` with plain function or explicit stack

**Estimated gain:** 50–100× faster on trees with 1000+ nodes

---

### H10: Uniform Value API Completeness

**Location:** `Hotkey`, `DateTimePicker`, `MonthCalendar_`, `IpAddress_`

**Problem:**
- `Hotkey`: no `GetValueInt()` for vkey, can't `SetValue(WORD)`
- `DateTimePicker`: no `GetValueSystemTime()`; text binding is lossy
- `MonthCalendar_`: same
- `IpAddress_`: 4 octets, no single getter/setter

**Solution:**
- Add `GetValueSystemTime()` / `SetValueSystemTime(SYSTEMTIME)` to date/calendar widgets
- Add `GetValueVkey()` / `SetValueVkey(WORD)` to Hotkey
- Add `GetValueOctets()` / `SetValueOctets(uint8_t[4])` to IpAddress
- Makes these widgets work with generic binding helpers

**Impact:** Generic model-binding code now works uniformly across all value-bearing widgets

---

### H12: WrapText Allocation Storm

**Location:** `detail::WrapText`, `WrappedLineCount`

**Problem:**
- Allocates `std::wstring` per word, then per character for long words
- `MeasureTextDip` lookup on 1-char strings allocates for hash key
- `WrappedLineCount` builds entire wrapped string just to count `\r\n`

**Solution:**
- Use `wstring_view` over source text instead of `substr()`
- Add `WrappedLineCountOnly()` that counts lines without materializing output
- Cache single-char measurement results

**Estimated gain:** 50–90% faster label measurement on long text

---

## Quick Wins (Low Risk, 5–10 min Each)

### Q1–Q3: Extract Shared Collection Logic

- `ComboBox_`: extract `SelectedCaption()` helper (duplicated 4×)
- `Radio`: extract `CollectGroupRadios()` (shared by `IsGroupStart` and `ClearSiblingsInGroup`)

### Q4: Container Dispatch Dedup

- Extract `detail::ForEachContainerBody(Widget*, F&&)` used by both `WalkDeep` and `WalkDeepSync`

### Q6: BoundText Helper

- Consistent `const std::wstring*` watcher extraction for Label/Button sync

### Q9: MenuItem Signal

- Move `onClick` out of `MenuItem` aggregation; store in a `std::shared_ptr<Signal>`  
- Copies become cheap (refcount bump instead of vector copy)

### Q10: Per-Handler Signal Disconnect

- Add `Signal::connect()` returning `int id`, plus `Signal::disconnect(int id)`
- Allows selective removal and enables H6 optimization (emit copy elimination)

---

## Priority Recommendation

1. **H2** ✅ DONE — Zero overhead, compile-time type safety
2. **Q14** ✅ DONE — Single-line safety fix
3. **H4** ✅ DONE — High user demand (double-click, mouse events)
4. **H8** — Highest UX impact per line of code (batching relayouts)
5. **H1** — Biggest performance gain on large lists
6. **Q1–Q14** — Safe mechanical improvements
7. **H3, H10, H12** — Domain-specific but high impact once working

---

## Testing Strategy

Each optimization should be verified by:
1. Compile test (`g++ -std=c++20 -c gui.hpp`)
2. Run affected probe (e.g., `probe_container_sync` for H2, `probe_list_view` for H1)
3. Run full probe suite: `run_probes.bat` (201 probes)
4. Smoke test with the crypto tool or samples



### H1: Eliminate O(n) Native Message Calls per Sync Pass

**Location:** `ComboBox_::OnSync`, `ListView_::OnSync`, `ListBox_::GetSelectedIndices`

**Problem:** Every `OnSync` reads native state back to detect changes via repeated `SendMessageW` calls:
- `ListView_::OnSync` does `LVM_GETITEMTEXTW` per cell per sync
- `ComboBox_::OnSync` does 3× full-list reads (`CB_GETLBTEXTLEN` + `CB_GETLBTEXT` per row)
- A 500×6 list = 3,000 message round trips per sync pass

**Solution:**
- Cache native text in a `std::vector<std::wstring> nativeTexts_` parallel to the model
- Compare model against cache instead of re-reading native
- Zero messages on unchanged lists; only 1-2 messages on changed items
- Apply the existing `itemsPushed_` pattern consistently

**Estimated gain:** 6–30 ms per sync pass on large lists (UI becomes responsive vs. janky)

---

### H8: Relayout Batching

**Location:** `Widget::requestRelayout()` / `Application::relayout()`

**Problem:** Every `SetText()` on a Label triggers a full window re-layout
- Setting text on 10 labels = 10 full-tree measure/arrange/sync passes
- Classic retained-mode "layout storm"

**Solution:**
- Route `requestRelayout()` through the existing `BeginBatch` / `EndBatch` counter
- Accumulate pending widgets and flush one relayout per batch end
- Or: schedule one relayout per message-loop turn via `PostMessageW`

**Estimated gain:** 50–100% faster text/model updates (10 label changes become 1 layout pass)

---

### H3: TreeView Path Lookup Cache

**Location:** `TreeNodePath`, `TreeNodeIndexByPath`, `TreeNode::path()` binding

**Problem:** 
- `TreeNodeIndexByPath` is O(n) per level, allocates per level
- `SelectPath` / `GetSelectedPath` = two full tree walks per model change
- Filtering UI with live-updated tree model stutters

**Solution:**
- Maintain `std::unordered_map<std::wstring, int> pathToIndex_` alongside handles
- Rebuild once per tree rebuild (same walk as `RebuildTreeViewIndex`)
- Replace recursive `std::function` with plain function or explicit stack

**Estimated gain:** 50–100× faster on trees with 1000+ nodes

---

### H4: Add Missing Signals (Double-Click, Mouse-Down/Up, Drag, Resize)

**Location:** `Widget` base class

**Problem:**
- No `onDoubleClick` on most widgets (only `ListView_` has it)
- No `onMouseDown` / `onMouseUp` → no custom press-hold or drag-start detection
- No `onDragEnter` / `onDragOver` → OLE drag-and-drop unsupported
- No `onResize` → widgets can't react to being resized by layout

**Solution:**
- Add `Signal<ClickEvent> onDoubleClick`, `onMouseDown`, `onMouseUp` to `Widget`
- Dispatch from existing `WidgetEventForwarderSubclassProc` (already sees `WM_LBUTTONDBLCLK`, `WM_LBUTTONDOWN/UP`)
- Add `Signal<DragEvent> onDragEnter/Leave/Over` for OLE drop support (optional)

**Impact:** Users no longer need to subclass native controls; enables drag, press-hold, custom visual feedback

---

### H10: Uniform Value API Completeness

**Location:** `Hotkey`, `DateTimePicker`, `MonthCalendar_`, `IpAddress_`

**Problem:**
- `Hotkey`: no `GetValueInt()` for vkey, can't `SetValue(WORD)`
- `DateTimePicker`: no `GetValueSystemTime()`; text binding is lossy
- `MonthCalendar_`: same
- `IpAddress_`: 4 octets, no single getter/setter

**Solution:**
- Add `GetValueSystemTime()` / `SetValueSystemTime(SYSTEMTIME)` to date/calendar widgets
- Add `GetValueVkey()` / `SetValueVkey(WORD)` to Hotkey
- Add `GetValueOctets()` / `SetValueOctets(uint8_t[4])` to IpAddress
- Makes these widgets work with generic binding helpers

**Impact:** Generic model-binding code now works uniformly across all value-bearing widgets

---

### H12: WrapText Allocation Storm

**Location:** `detail::WrapText`, `WrappedLineCount`

**Problem:**
- Allocates `std::wstring` per word, then per character for long words
- `MeasureTextDip` lookup on 1-char strings allocates for hash key
- `WrappedLineCount` builds entire wrapped string just to count `\r\n`

**Solution:**
- Use `wstring_view` over source text instead of `substr()`
- Add `WrappedLineCountOnly()` that counts lines without materializing output
- Cache single-char measurement results

**Estimated gain:** 50–90% faster label measurement on long text

---

## Quick Wins (Low Risk, 5–10 min Each)

### Q1–Q3: Extract Shared Collection Logic

- `ComboBox_`: extract `SelectedCaption()` helper (duplicated 4×)
- `Radio`: extract `CollectGroupRadios()` (shared by `IsGroupStart` and `ClearSiblingsInGroup`)

### Q4: Container Dispatch Dedup

- Extract `detail::ForEachContainerBody(Widget*, F&&)` used by both `WalkDeep` and `WalkDeepSync`

### Q6: BoundText Helper

- Consistent `const std::wstring*` watcher extraction for Label/Button sync

### Q9: MenuItem Signal

- Move `onClick` out of `MenuItem` aggregation; store in a `std::shared_ptr<Signal>`  
- Copies become cheap (refcount bump instead of vector copy)

### Q10: Per-Handler Signal Disconnect

- Add `Signal::connect()` returning `int id`, plus `Signal::disconnect(int id)`
- Allows selective removal and enables H6 optimization (emit copy elimination)

### Q14: Hotkey Model Accessors

- Add `int GetValueVkey()` / `bool SetValueVkey(WORD)` to match other widget accessors

---

## Priority Recommendation

1. **H2** ✅ DONE — Zero overhead, compile-time type safety
2. **H8** — Highest UX impact per line of code (batching relayouts)
3. **H1** — Biggest performance gain on large lists
4. **H4** — High user demand (double-click, mouse events, drag)
5. **Q1–Q14** — Safe mechanical improvements
6. **H3, H10, H12** — Domain-specific but high impact once working

---

## Testing Strategy

Each optimization should be verified by:
1. Compile test (`g++ -std=c++20 -c gui.hpp`)
2. Run affected probe (e.g., `probe_container_sync` for H2, `probe_list_view` for H1)
3. Run full probe suite: `run_probes.bat` (201 probes)
4. Smoke test with the crypto tool or samples

