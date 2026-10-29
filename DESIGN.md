# 设计文档

> 本文描述 `gui_sdk` **当前**的设计。它是一份"现在是什么样"的说明书，
> 不是变更日志——历史演进过程不属于文档的一部分。

---

## 1. 一句话定位

**header-only 的现代 C++20 Win32 GUI SDK：用声明式的方式描述控件树，SDK 负责创建原生 HWND、做 measure/arrange 布局、路由消息、保持模型与界面同步。**

两个部分，同一个头文件：

| 位置 | 内容 |
|---|---|
| `gui.hpp` 前半 | 公开 API：类型、控件、事件、容器。 |
| `gui.hpp` 后半 | 全部 Win32 实现。 |

无第三方依赖，只依赖 Windows SDK。构建脚本使用 **C++20**
（`-std=c++20`）。

---

## 2. 架构

### 2.1 三层

```
Widget（UI 描述：属性 + 状态 + 子控件）
   ↓  measure / arrange
布局引擎（由 Application 驱动）
   ↓  create / sync
HWND（真实 Win32 控件）
```

- **Widget** 是纯 UI 描述：只有 public 数据成员和虚方法，**不直接调用 Win32 API**。
  它描述 text、checked、items、padding、spacing、子控件、事件处理器、绑定。
- **Application** 是宿主：`Run()` 跑消息循环，统一遍历控件树创建 HWND、
  写入属性、布置位置。它持有 `Widget* → HWND` 与 `HWND → Widget*` 两张表。
- **路由**：每个 HWND 的 `GWLP_USERDATA` 里存着对应的 `Widget*`，WndProc 通过
  `findByHwnd()` 取回。

### 2.2 Retained mode

- Widget 是 **move-only**（拷贝被 delete）。
- 创建后长期存在。属性变化 → `OnSync()` 在下一次同步时写进 HWND。
- 状态镜像：Widget 自己持有 `text` / `checked` / `value` 等字段。setter 写字段，
  同步时写 HWND；消息回来时 SDK 写回字段。

### 2.3 消息路由

```cpp
// 顶层窗口过程
LRESULT AppWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Widget* widget = app->findByHwnd(h);          // 统一入口
    if (widget && widget->OnWin32Message(h, m, w, l) != -1) return handled;
    return DefWindowProcW(h, m, w, l);
}
```

- 控件自己把 `WM_COMMAND` / `WM_NOTIFY` 翻译成高层事件
  （`ClickEvent` / `ChangeEvent` / `SelectEvent` / `ScrollEvent`）。
- 每个事件都带 `Widget* sender`，所以回调通常**不需要捕获 lambda**。
- **容器转发**：`GroupBox`、`TabControl`、`ScrollView` 的 viewport 等容器用
  `SetWindowSubclass` 装了 forwarder，把 `WM_COMMAND` 和 `WM_NOTIFY` 一起
  转发给顶层窗口。否则控件产生的通知会停在容器上，永远到不了分发点。
  转发时 `NMHDR::hwndFrom` 仍是原始控件 HWND，所以最终仍能找到正确的 Widget。
- **控件级转发**：另外两个消息是**发给子控件本身**、而 stock 窗口过程会
  直接吞掉的，所以每个控件都装了 `detail::InstallWidgetEventForwarder`：

  | 消息 | stock 控件的行为 | 后果 |
  |---|---|---|
  | `WM_DROPFILES` | 完全没有处理 | `acceptFiles` + `onDropFiles` 配好了，拖放却毫无反应 |
  | `WM_CONTEXTMENU` | `LISTBOX`/`STATIC` 会转发给父窗口，但 `EDIT`/`RichEdit` 自己处理（弹拼写菜单） | `onContextMenu` 在列表框上有效，在文本框上**静默失效** |

  forwarder 在**消息到达时**才判断要不要转发（查 `GWLP_USERDATA` 拿回
  Widget，看 `acceptFiles` / `onContextMenu` 有没有处理器），而不是安装时
  决定——因为处理器可以在窗口创建之后才 `connect`，也可以再 `disconnect`。

  转发用私有的 `detail::kWidgetEventMsg`（`WM_APP + 0x51`），`wParam` 装
  事件负载（`DROPFILES` 句柄 / 屏幕坐标），`lParam` 装接收控件的 HWND。
  原始消息号走带外通道 `detail::g_forwardedMsg`——消息只有两个参数，
  而 HWND 在 Win64 下是完整的 64 位值，没有位可以挤。

  转发用 `SendMessage` 而不是 `PostMessage`：`DROPFILES` 句柄必须恰好
  `DragFinish` 一次，`PostMessage` 遇到窗口先销毁就会把句柄漏掉。

### 2.4 DPI

- 全局 `detail::g_dpiScale`，来自窗口所在显示器的实际 DPI。
- **所有布局数值都是 DIP**（96 DPI 单位）。
- **DIP → 像素只发生一次**，在 `OnSync` 里：`SyncPosAndEnable()` 调
  `SetWindowPosDip()`，把 `bounds_` 乘以 `g_dpiScale`。
- 布局代码里因此**没有任何 DPI 运算**。跨不同缩放的显示器移动窗口，是换
  一个 scale，而不是重写一遍布局。
- 字体创建是唯一直接用物理像素的地方（`CreateFontW` 需要真实 dpi）。
  每个窗口按**自己所在显示器**的 DPI 创建字体。
- 文本测量统一走 `detail::MeasureTextPx` / `MeasureTextDip`，用 SDK 自己的
  字体测量并做记忆化——不用 `DEFAULT_GUI_FONT`，因为那是 SYSTEM 字体，
  按系统 DPI 缩放而非按 per-monitor DPI 缩放。
- 进程默认开启 **Per-Monitor V2** DPI 感知（`ApplicationOptions::perMonitorDpi`
  可关闭）；创建顶层窗口前还会再设一次线程级 DPI 上下文，以覆盖启动器
  已经提交了进程级 DPI 感知的情况。
- `detail::GetProcFn` 解析的 DLL **按需加载**，不是只查已经加载的模块。
  `GetModuleHandleW` 只能找到**已经在内存里**的 DLL：链接时如果没有任何
  符号引用，`--as-needed` 会把那个 import 依赖丢掉，DLL 就根本没被加载。
  受影响的是两个：

  | DLL | 函数 | 之前的后果 |
  |---|---|---|
  | `uxtheme.dll` | `SetWindowTheme` | 指针恒为 null，SDK 的"现代视觉样式"代码**从未执行过**；`ApplicationOptions::visualStyles` 完全无效 |
  | `shcore.dll` | `GetDpiForMonitor` | 指针恒为 null，DPI 退化成 `GetDeviceCaps(LOGPIXELSX)`——那是**系统** DPI 而不是**显示器** DPI，正是本节开头警告的"文字被裁掉"的根因 |

  加载用 `LOAD_LIBRARY_SEARCH_SYSTEM32`（找不到再退回默认搜索顺序），
  避免从可执行文件所在目录捡到伪造的 DLL。模块引用**故意保留**：返回的
  函数指针可能活得比这次调用久，卸载 DLL 会让它悬空。

### 2.5 视觉样式

- `ApplicationOptions::visualStyles`（默认 `true`）是**真正生效**的开关。
  `detail::VisualStylesEnabled()` 是唯一的判定入口，每个控件问它，而不是
  各自决定。

- `true`：`detail::UseModernVisualStyle()` 调 `SetWindowTheme(h, L"Explorer")`，
  让 ListView / TreeView / TabControl / Toolbar / Rebar 用上 Explorer 主题。

- `false`：调 `SetWindowTheme(h, L"")` 把控件**退出**主题。仅仅"不调用"
  是不够的——链接了 comctl32 v6（通过 manifest）的进程里，控件是否带主题
  由 OS 决定，SDK 不主动设置就等于保留了默认主题。

- `ComboBox` 是**例外**：它**不**调 `UseModernVisualStyle`。在
  `CBS_DROPDOWN[LIST]` 上调用 `SetWindowTheme` 会让下拉框不再绘制当前项
  文本（`CB_GETCURSEL` 仍然正确，但 `GetWindowTextW` 返回空），用户看到的是
  一个空白框。Explorer 风格的 combo 本来就不受支持，comctl32 v6 用的是
  系统原生样式——不调用正好就是这个效果。

### 2.6 拖放目标

- `acceptFiles` 是**可运行时改**的公开字段，所以 `DragAcceptFiles` 必须能
  两个方向都走。

- `Widget::SyncAcceptFiles()` 是唯一的权威：带 `acceptFilesApplied_` 缓存，
  只在状态**真的变了**时才发消息，语义和 `visibleApplied_` 一样。它挂在
  `SyncPosAndEnable()` 里，所以每个控件每次同步都会更新。

- 之前只调用过 `DragAcceptFiles(hwnd, TRUE)`（创建时和运行时添加控件时），
  从来没有 `FALSE`。所以运行时把 `acceptFiles` 置 false 之后，控件**仍然**
  在 shell 那边注册着：鼠标移上去还是"可以放这里"的光标，Explorer 还是会
  把 `WM_DROPFILES` 送过来，只是 SDK 因为读到 flag 是 false 而丢弃——一个
  看起来像死掉但还在接手的拖放目标。

- `WM_DROPFILES` 的 `HDROP` **每条出口都要 `DragFinish` 一次**。转发的路径
  里，`DragFinish` 在所有判断之前执行：早退分支（控件没注册、处理器已
  disconnect）原来直接 `return`，句柄就漏了。

### 2.7 每个控件的同步只有一条路

`Widget::SyncPosAndEnable()` 是**唯一**把控件自身状态推到原生窗口的地方，
它做四件事：位置（`SetWindowPosDip`）、`enabled`（`EnableWindow`）、
`visible`（`SyncOwnVisibility`）、`acceptFiles`（`SyncAcceptFiles`）。

- **不要手写其中的一部分。** 曾经有三个控件各自手搓，每个都漏了不同的
  一项，而且因为漏得静默，很久都没被发现：

  | 控件 | 手写的东西 | 漏掉的 |
  |---|---|---|
  | `IpAddress_` | `SetWindowPosDip` + `SyncOwnVisibility` | `enabled`、`acceptFiles` |
  | `ScrollView_` | 自己摆 `viewport` / `bar` | `enabled`、`acceptFiles` |
  | `ComboBox_` | `SetWindowPosDip` + `EnableWindow` + `SyncOwnVisibility` | `acceptFiles` |

  后果是 `ip->enabled = false` 之后四个八位组照样能打字，`sv->enabled =
  false` 之后滚动区照样能点。

- `ScrollView` 是**唯一的结构性例外**：它没有自己的 `hwnd`，`viewport` 和
  `bar` 是挂在它**父窗口**下的兄弟窗口，所以通用遍历和
  `SyncPosAndEnable()` 都够不到它们。它走 `ApplyVisible()`，由那个函数把
  `visible` / `enabled` / `acceptFiles` 一起推给两个窗口。这里**故意不用
  缓存**：它只在 `OnSync` 和容器的显示/隐藏时跑，无条件重发更简单，也不
  会和 TabControl 的显示隐藏争夺状态。

### 2.8 每窗口状态不能跨窗口传播

`Application::hwnds` 是**整个 Application** 的映射（每个窗口的每个控件都在
里面）。任何"每窗口"的东西拿它当遍历范围都是错的。

- `WM_DPICHANGED` 原来把 `owningWin->windowFont` 发给 `app->hwnds` 里的
  **全部** HWND。两个窗口在不同 DPI 的显示器上时，拖动**一个**窗口会让
  **另一个**窗口的控件也被换字体——而且换之前那个 `windowFont` 已经被
  `DeleteObject` 了，于是另一个窗口的控件握着一个**悬空的 HFONT**。

- 现在统一走 `Application::applyFontToWindow(Win&)`，范围是那棵树的
  `WalkDeep`。所有要应用 `Win::windowFont` 的地方都必须走它。

- 布局用的 `detail::g_dpiScale` 是**线程级**的，但它表示的是**当前正在处理的那个
  窗口**的缩放，不是进程常量。`detail::DpiScaleScope` 在进入某个窗口的
  布局 / 同步 / 消息处理时把该窗口的 scale 装进去，离开时恢复原值。

  ```cpp
  // layoutRoot / syncAll / AppWndProc 三处入口都这样做
  detail::DpiScaleScope dpiScope(Application::ScaleOf(w));   // w.dpi / 96.0
  ```

  为什么需要它：`g_dpiScale` 以前只由 `Window::show` 和 `WM_DPICHANGED`
  写，所以它描述的是"最后改过 DPI 的那个窗口"。之后**任何**窗口的布局都
  用那一个值——笔记本 + 外接屏（两个不同 DPI）时，稀疏屏上的窗口会按稠密
  屏的倍数布局，控件物理尺寸就错了，而且 DIP↔px 的往返会自相矛盾。

  用作用域装/卸是最小改动：布局引擎和所有 `OnSync` / `OnArrange` /
  `OnWin32Message` 里那几百处 `detail::Scale()` 调用一个字都不用改，只是
  读到的值永远属于当前正在处理的窗口。

  嵌套是安全的：每个作用域恢复它进来时看到的值。`WM_DPICHANGED` 需要在
  自己的处理函数里重新布局，正好依赖这一点。

- `WM_DPICHANGED` 里**不要**再写 `detail::g_dpiScale`。`owningWin->dpi` 是
  每窗口的权威值，外层作用域已经装好了**变化前**的 scale（`oldScale` 正好
  用它换算建议矩形），而 `layoutRoot` / `syncAll` 会各自按**新**的
  `owningWin->dpi` 重新装一次。手写全局赋值会被作用域的析构还原掉，等于
  没写，还容易让人误以为它是有效路径。

### 2.9 `cursor` 的解析

`WM_SETCURSOR` 要找到**指针底下最深的那层**控件，而不是顶层窗口的直接
子窗口。

- `ChildWindowFromPointEx` 是**浅层**的：只返回直接子窗口，不往下钻。用它
  从顶层窗口找，永远只能拿到第一层容器（GroupBox / ScrollView / Pager），
  嵌在里面的控件的 `cursor` **完全不可达**。实测：从顶层命中返回 GroupBox
  （`cursor = 0`），而指针底下的 Label 在下面两层、`cursor = IDC_ARROW`。

- 现在用 `WindowFromPoint`（会递归到真正的叶子）再**向上**走父链，取最近的
  一个 `cursor != 0` 的控件。向上继承是控件库该有的行为：容器设了 cursor
  就覆盖它的整个 body。

- 遍历**从接收者自己开始**。`WM_SETCURSOR` 是送给"光标所在的那个窗口"的，
  BUTTON / EDIT 这类控件自己处理 HTCLIENT，消息根本不会到顶层窗口。只从
  `hWnd` 的**下面**开始找会把这个控件本身跳过去。

### 2.10 控件属于哪个窗口：`topHwnd_`

`Application::relayout(Widget*)` 要先回答"这个控件属于哪个窗口"，才能跑那
个窗口的布局。

- 以前是遍历**每个**窗口的树用 `WalkDeep` 找地址匹配：O(窗口数 × 控件数)。
  而 `relayout` 在**每次内容变化**时都会跑（`SetText`、勾选框状态、items
  编辑），所以这个代价是常驻的。

- 现在 `Widget::topHwnd_` 在 `registerHWND` 时用 `GetAncestor(h, GA_ROOT)`
  记下顶层句柄，查找退化成 O(窗口数) 的句柄比较。实测（2 窗口 × 300 控件，
  目标在第二个窗口）：**0.001 µs/call vs 15.5 µs/call，约 13000 倍**。

- **fallback 保留**：`topHwnd_` 为空时（控件在 Application 之外创建，或句柄
  早于这个字段存在）回退到原来的树搜索，并在找到后把字段补上。正确性不换
  性能。

- `topHwnd_` 的生命周期和 `owner_` 一致：`unregisterHWND` 和
  `~Application` 都会清空它。HWND 会被 Windows 回收再分配给无关窗口，留着
  它会让 `relayout` 匹配到别人的 `Win`。

### 2.11 滚轮命中：先按窗口矩形收窄

`Application::scrollViewAtPoint()` 决定滚轮落到哪个 ScrollView。它按**窗口**
遍历，每个窗口全树 `WalkDeep`。多窗口程序里，绝大多数窗口都不可能包含答案。

- 收窄用的必须是一个**超集**判断，不能是精确判断，否则会漏掉正确答案：

  - 有 `focus` 句柄时，`GetAncestor(focus, GA_ROOT)` 精确指出所属窗口（一条
    父链查询，~224 ns）。
  - 有屏幕坐标时，用 `GetWindowRect` 过滤：viewport 一定在窗口矩形内，所以
    「矩形含点」是真实答案的超集。两个顶层窗口重叠时两个都扫，「最深者胜」
    仍然和旧的全局扫描结果一致。

- **`WindowFromPoint` 被否掉了**：它做实打实的 z-order 命中测试，实测
  **~6.4 µs**，比它想省下的全树遍历（1–8 µs）还贵，小窗口上是负优化。

- 收窄后仍保留全量 fallback：点不在任何窗口内、或 `focus` 不属于本
  Application 时，退回原来的全局扫描。正确性永远不依赖收窄的准确性。

- 实测（点落在最后一个窗口的 viewport 内）：8 窗口 3.6x、16 窗口 7.4x，各控件
  规模下一致。2 窗口时约 1x（收窄本身也有固定开销，窗口太少时不划算但也无害）。

- 探针 `probe_scrollview_lookup` 把每个用例都和一份独立实现的**全量扫描**结果
  对照，确保收窄只改性能、不改答案。

### 2.12 注册用的句柄不总是 `hwnd`

`Widget::registeredHwnd_` 记录**注册时实际用的那个 HWND**，它不一定等于
`hwnd`。

- ScrollView 没有自己的窗口：`viewport` 和 `bar` 都挂在它的父窗口下。为了能
  收到 `WM_VSCROLL`，它调用 `registerHWND(this, bar)` 把**滚动条**登记成
  自己的路由入口。这时 `sv.hwnd` 是 `nullptr`。

- 所以 `~Widget` 里不能写 `if (owner_ && hwnd) unregisterHWND(hwnd)`：对
  ScrollView 来说 `hwnd` 为空，这条判断会让它**永远不注销**，`hwnds` 和
  `widgetOf` 里就永久留着一个指向已释放对象的 `Widget*`。

- 后果不是立刻崩，而是延迟的、非确定性的堆损坏：`~Application` 扫这两个表
  时写穿悬空指针，NT 堆检查器报
  `Free Heap block ... modified after it was freed`。这类 bug 极难定位，所以
  探针 `probe_widget_unregister` 专门钉住它。

- 修法：`~Widget` 改用 `registeredHwnd_`，`unregisterHWND` / `~Application`
  一并清空。

**顺带修掉的一个既有 UAF**：`~Application` 里那段「把每个 widget 从
Application 上摘下来」的循环必须在 `DestroyWindow` **之前**跑。反过来（先销毁
窗口再扫表）会写已释放的 widget —— `hwnds` 的条目数并不等于「还活着的 widget
数」，容器即使没有自己的窗口也会登记。探针覆盖了两种析构顺序，包括
`Application` 先于 `Window` 销毁（合法但不直观的写法）。

### 2.13 DIP → 像素：取整的是**两条边**，不是 `x` 和 `w`

`detail::ToPx` 把 DIP 矩形转成像素矩形时，先算左右两条边的像素位置，再相减
得到宽度：

```cpp
const int x0 = DipToPx(r.x);
const int x1 = DipToPx(r.x + std::max(1.0, r.w));
RectPx p{ x0, y0, x1 - x0, y1 - y0 };
```

**不能**写成 `lround(x*s)` 配 `lround(w*s)`。布局引擎在 double 里把兄弟控件
摆得严丝合缝（上一个的 `x+w` 正好等于下一个的 `x`），但

```
lround(x*s) + lround(w*s)  ≠  lround((x+w)*s)
```

两者会差 1px。差在**多**的一侧就是两个控件重叠 1px，差在**少**的一侧就是中间
露出一条父窗口背景的缝。实测 225% 缩放、zero-spacing 的 HStack：

```
child[3]  x=30 w=14  →  lround(30*2.25)=68, lround(14*2.25)=32, 右边缘落在 100
child[4]  x=44       →  lround(44*2.25)=99
```

child[4] 从 99 开始，而 child[3] 一直画到 100 —— 重叠。按边取整则是 68..99
和 99..113，无缝。125% / 150% / 175% / 225% 这些常见笔记本设置都会碰到，任何
带小数 DIP 坐标的布局都会受影响。

所以整个 SDK **只有这一处**做 DIP→px 转换：`SetWindowPosDip`、`CreateWindowDip`
、ScrollView 的批量 `DeferWindowPos`、IpAddress 的宿主窗口，全部走 `ToPx`。
手写第二份转换的后果就是位置和尺寸各自漂移。

（`ToPx` 仍会把宽高夹到至少 1px：极小缩放下两条边可能舍进同一个像素，而
Win32 把 0 尺寸当作「没有大小」。）

### 2.14 owner-draw 控件 ID 必须回绕，不能一直加

`Image` 是 `SS_OWNERDRAW` 的 STATIC，Win32 把 `WM_DRAWITEM` 发给**父窗口**并把
控件 ID 放在 `wParam` 里。`CreateWindowDip` 传的是 `hMenu = nullptr`，拿到的是
ID 0 —— 0 什么都标识不了，于是每个 Image 都渲染成空白。所以有了
`detail::NextControlId()` 这个从 `0x8000` 起的分发器。

但计数器**必须回绕**：`WM_COMMAND` / `WM_DRAWITEM` 的 ID 走的是 `wParam` 的
`LOWORD`，超过 `0xFFFF` 的值在派发器看到之前就被截断了，两个不同的 Image 会
看起来是同一个 ID，只有一个能画出来。而一个裸的自增计数器在约 32000 个 Image
后就跨过 `0xFFFF`：实测 40000 次分配里有 12233 个 ID 落在 16 位之外。

```cpp
inline int NextControlId() {
    if (g_nextControlId < 0x8000 || g_nextControlId >= 0xFFFF)
        g_nextControlId = 0x8000;
    return ++g_nextControlId;
}
```

回绕造成复用是安全的：Win32 只要求 ID 在**兄弟之间**唯一，而在同一个窗口里
凑满 32k 个活着的 owner-draw 控件才会绕回来一次。

### 2.15 `Window` 析构必须把它的 `Win` 记录一起带走

`Application::Win::root` 是个**裸指针**，指向 `Window::content` 那棵树 —— 树归
`Window` 所有，`Win` 只是指着它。而 `Window` 从不在 `app.windows` 里登记自己，
`~Window` 原来是编译器生成的：既不拆原生窗口，也不动记录。

于是在内部作用域里创建的对话框（最常见的写法）销毁后：

```cpp
{ Window dlg; dlg.show(app, main.hwnd()); }   // dlg 出作用域，content 被释放
app.layoutRoot(...);                           // 遍历 app.windows → 解引用悬空 root
```

`windows` 里那条记录的 `root` 已经悬空，而 `layoutRoot` 会遍历**所有**记录。实测
表现是**间歇性**访问冲突：只有在下一次 relayout 恰好发生在对话框销毁之后才崩，
所以它看起来像随机故障，而不是一处明确的悬空指针。

修法：`Win::owner` 反向指向创建它的 `Window`，`~Window` 调 `detach()` 找到那条
记录、销毁原生窗口、置空 `root`、从 `windows` 里 `erase`。`~Application` 则把每个
`Win::owner->app_` 清空，这样 `Window` 比 `Application` 活得久时 `detach()` 什么
都不做，不会去解引用已释放的 `Application`。

`detach()` 里销毁窗口会走 `WM_DESTROY`，而那里面有一条「最后一个窗口没了就
`PostQuitMessage`」的规则。可这是普通 C++ 作用域退出，不是应用要退出 —— 多余的
`WM_QUIT` 会留在线程队列里，毒害下一个 `Application::Run()` 或嵌套模态循环。
所以 `Application::detaching` 是个深度计数，`detach()` 期间抑制这条 `PostQuitMessage`
（和 `shuttingDown` 抑制 `~Application` 的那条是同一个道理，只是换了个触发路径）。

### 2.16 Rebar 需要 comctl32 v6，v5 下没有任何办法让它工作

`Rebar` 用原生 `REBARCLASSNAME` 控件。这条路在 comctl32 **v6** 下正常，在 v5.x
下**根本走不通**，而且失败是静默的：

- `RB_INSERTBAND` 在 v5 下拒绝**每一条** band（返回 -1，`RB_GETBANDCOUNT` 始终
  为 0），包括最小的 `RBBIM_SIZE`-only 形式。
- rebar 的高度由它自己的 band 决定。没有 band 就是 0 高。
- 更麻烦的是 `SetWindowPos` **改不动**它的尺寸：实测无论是否带 `CCS_TOP`，对
  rebar 发 `SetWindowPos(h, 0, 0, 0, 400, 120)` 之后 `GetWindowRect` 仍然是
  「父宽 × 0」。也就是说「先给个高度、再插 band」这条补救路径也不存在。

结果是 v5 下 rebar 恒为一条 0 高的空带，band 子控件被 sync 塌到 rebar 原点的
2x2。这**不是 SDK 的布局 bug**，而是构建配置问题 —— 进程没有链接 v6 manifest。
`probe_rebar_band` 因此在这种环境里显式 SKIP 而不是报失败，`probe_dip_px_roundtrip`
的 band 部分同样 SKIP。

要让 rebar 真正工作，应用必须用 v6 manifest（本仓库的 `embed_manifest` 工具就是
干这个的，`probe_manifest_inject` 覆盖了注入结果）。真要支持 v5，唯一的办法是
不用 `REBARCLASSNAME`，改用普通容器自己画 band —— 那是另一套实现，不是修 bug。

### 2.17 状态栏分区：边界在 DIP 域累加，只取整一次

`SB_SETPARTS` 收的是 n+1 个**右边界**（物理像素），而分区宽度是 DIP。边界天然是
累加的，于是有两种算法：

- A：`edge += lround(width_i * s)` —— 每个分区各自取整再相加
- B：`edge = DipToPx(sum(width_0..i))` —— 只在边界上取整一次

A 的误差会**顺着边界往后传**：每个分区的取整余数都被带进后面所有边界。到最后
一个分区，偏差是所有余数之和。

实测（分区宽 72.5 / 88.5 / 64.5 / 96.5 / 55.5 DIP）：

| DPI | A 的末边界 | B 的末边界 | 偏差 |
|-----|-----------|-----------|------|
| 100% | 380 | 378 | +2 px |
| 125% | 473 | 472 | +1 px |
| 150% | 567 | 566 | +1 px |

也就是说 **100% DPI 下也会错** —— 不只是高 DPI 的问题。末分区比声明的窄 2 像素，
文字直接顶到分隔线上。

B 就是 `detail::ToPx` 用的那套规则（取整两条边），所以状态栏现在和它周围所有
控件用同一套几何。`probe_statusbar_parts` 覆盖了这一点，并且直接用
`SB_GETPARTS` 问原生控件实际生效的边界。

### 2.18 菜单命令 ID 空间必须能装进一个 WORD

`WM_COMMAND` 的命令号在 `wParam` 的低 word 里，只有 16 位。**超过 `0xFFFF` 的 ID
会被截断**，而且截断后的值不一定无害：

- `65536` 截断成 `0` —— 点击无反应
- `70000` 截断成 `4464` —— **落在 Toolbar 的 `3000+` 区间里**，点菜单项会误触发
  工具栏按钮

`MenuBar::kindId` 原来是 `5000 + mi * 1000 + ii`，注释说「最大可达 ID 远小于
`0xFFFF`」——这只在菜单数量不多时成立。第 61 个菜单的第一项就已经到 65536。

现在 ID 空间是算出来的、能装下的：

```
IdBase   = 5000
IdStride = 512          // 每个菜单 512 项
IdLimit  = 0xFF00
MaxMenus = (IdLimit - IdBase) / IdStride
MaxItems = IdStride
```

`kindId(mi, ii)` 对越界的组合返回 `-1`，`MenuBar_::OnCreate` 遇到 `-1` 会**跳过
该条目并记日志**，而不是把一个会被截断的 ID 交给 Win32。`probe_menubar_id_range`
直接验证「永不产生越界 ID」「ID 全局唯一」「不落进 Toolbar 区间」三条性质。

### 2.19 一个控件在注册表里只能有一个句柄

`Application` 同时维护 `Widget* -> HWND` 和 `HWND -> Widget*` 两张表。消息路由读
反向表，布局遍历读正向表。**两张表必须严格互逆**，否则一边派发到另一边已经忘掉
的控件。

- `registerHWND` 重复注册同一个控件时，旧句柄必须从反向表里删掉，否则留下一个
  指向活控件但已失效句柄的条目。
- `unregisterHWND` 只能删掉**仍然指向本句柄**的正向映射；否则会连带删掉控件
  后来注册的那个仍然有效的句柄。

同一个控件注册两个句柄的场合是存在的：`ScrollView` 自己没有 HWND，注册的是它
的滚动条子窗口。`probe_control_registration` 覆盖了「销毁后不留悬挂条目」「一个
窗口的销毁不影响另一个窗口的路由」。

---

---

## 3. 公共 API 形态

### 3.1 Namespace

```cpp
namespace gui {
    struct Application { ... };
    struct Window     { ... };
    struct Widget     { ... };
    struct Button : Widget { ... };
    // ...
}
```

### 3.2 Ownership

```cpp
struct Widget {
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;
    Widget(Widget&&) noexcept;
    Widget& operator=(Widget&&) noexcept;
    virtual ~Widget();
};
```

- 控件 move-only。
- 控件树用 `std::vector<std::unique_ptr<Widget>> children` 持有。
- `Window::content` / `extras` / `overlays` 也是 `unique_ptr`。
- `Widget::Add(...)` 是 variadic template（折叠表达式），返回 `*this` 以便链式调用。

### 3.3 配置语法

每个控件有一个嵌套的 `Options` 结构体，它把通用的 `WidgetOptions` 作为
`common` 成员嵌进去，再加上该控件自己的字段：

```cpp
gui::Button b{ gui::Button::Options{
    .common  = { .fixedWidth = 120, .tooltip = L"点击登录" },
    .text    = L"登录",
    .primary = true,
} };
```

`Options` 是 aggregate，支持 C++20 designated initializer。

**具体控件本身不是 aggregate**：`Widget` 声明了虚函数，而按照标准规则，
**带虚函数（含继承来的）的类不是 aggregate**，因此具体控件也**不是** aggregate：
C++20 的 designated initializer 在控件类型上**不能编译**。
`Button{ .text = L"x" }` 是非法的，必须写成 `Button{ Button::Options{ .text = L"x" } }`。

**`Options` 的两条硬约束**（违反会静默出错）：

1. **`Options` 必须保持可拷贝的 aggregate。** 因此**不能**把"拥有子控件"的
   字段放进 `Options`——`unique_ptr` 会让 `Options` 不可拷贝，designated
   initializer 直接编译不过。`GroupBox_::body`、`ScrollView_::body`、
   `Pager_::content`、`TabControl_::tabs`、`Rebar_::bands`、`RichEdit_::runs`
   都遵循这条：子控件在构造之后赋值。

2. **`Options` 不能遮蔽基类字段。** `Widget` 已经声明了 `fixedWidth` /
   `fixedHeight`（`int`）。派生控件如果重新声明同名成员（哪怕类型不同），
   就**遮蔽**了基类字段：`Options::common.fixedWidth` 写进的是基类，
   而派生类的 `OnMeasure` 读的是被遮蔽的那份——尺寸被静默丢弃。
   一律使用继承来的字段。

   （`Edit` 曾经自己声明了 `double fixedWidth/fixedHeight`，正是这个 bug：
   `Edit::Options{ .common = { .fixedWidth = 200 } }` 测出来宽度仍是默认值。）

也可以默认构造 + 逐字段赋值，两者等价：

```cpp
auto* btn = new Button();
btn->text    = L"登录";
btn->primary = true;
btn->tooltip = L"点击登录";
btn->onClick.connect([](const ClickEvent& e){ /* e.sender 是来源控件 */ });
```

没有基类、没有虚函数、也没有用户声明构造函数的**纯数据结构**
（`ListViewColumn`、`ListViewRow`、`StatusbarPart` 等）仍然是 aggregate，
可以自由使用 designated initializer：

```cpp
ListViewColumn col{ .text = L"名称", .width = 180 };
```

> `Window` 同样不是 aggregate：它有用户声明的构造函数
> （`Window() = default;`），拷贝构造还被 delete，所以
> `Window{ .title = L"x" }` 无法编译；用默认构造 + 字段赋值。

### 3.4 事件签名

```cpp
struct ClickEvent  { Widget* sender = nullptr; Point screenPos{}; uint8_t modifiers = 0; };
struct ChangeEvent { Widget* sender = nullptr; };
struct SelectEvent { Widget* sender = nullptr; int index = -1; int subIndex = -1; };
struct ScrollEvent { Widget* sender = nullptr; int value = 0; int code = 0; };
```

`Signal<T>` 是一对多观察者：

```cpp
template<class T> struct Signal {
    std::vector<std::function<void(const T&)>> handlers;
    template<class F> void connect(F&& f);
    void emit(const T& ev) const;
    void disconnect();
};
```

`emit()` 按下标遍历实时 vector，而不是取堆快照。仍然是重入安全的：分发前
锁存 handler 数量（分发期间新连接的 handler 不会收到本次事件），每步重新
检查边界（某个 handler 在分发中 `disconnect()` 导致 vector 缩短时，循环
结束而不是读到已释放的内存）。`disconnect()` 是全有或全无，所以不存在
"存活 handler 整体前移"的情况。

信号命名按控件区分，注意 `ListView` 例外：

| 信号 | 事件 | 触发控件 |
|---|---|---|
| `onClick` | `ClickEvent` | `Button`、`MenuItem`、`ToolbarButton` |
| `onChange` | `ChangeEvent` | `Edit`、`RichEdit`、`Hotkey`、`Slider`、`Checkbox`、`Radio`、`DateTimePicker`、`IpAddress` |
| `onSelect` | `SelectEvent` | `ComboBox`、`ListBox`、`TreeView`、`TabControl`、`MonthCalendar` |
| `onItemSelect` | `SelectEvent` | `ListView`（**注意**：不是 `onSelect`） |
| `onLabelEdit` | `SelectEvent` | `ListView`（`LVN_ENDLABELEDIT`，编辑完成时触发） |
| `onDoubleClick` | `SelectEvent` | `ListView`（`NM_DBLCLK`） |
| `onLabelEditEnd` | `SelectEvent` | `TreeView`（`TVN_ENDLABELEDIT`） |
| `onDragBegin` | `SelectEvent` | `TreeView`（`TVN_BEGINDRAG`） |
| `onDropdown` | `SelectEvent` | `Toolbar`（`TBN_DROPDOWN`，仅 `dropdown` 按钮） |
| `onLinkClick` | `ChangeEvent` | `RichEdit`（`EN_LINK`，超链接被点击） |
| `onReady` | `ChangeEvent` | `RichEdit`（HWND 就绪后触发一次，用于回填缓冲内容） |
| `onContextMenu` | `ClickEvent` | 任意控件的右键 |
| `onScroll` | `ScrollEvent` | `Scrollbar` |

### 3.5 类型安全的向下转型

```cpp
template<class T> T&  as();    // 已知类型：static_cast，零开销
template<class T> T*  dyn();   // 类型不确定：dynamic_cast，不匹配返回 nullptr
```

`as<T>()` 假定类型正确（SDK 保证虚调用走正确的派生指针）；`dyn<T>()` 用于
"从 HWND 查回来的、类型不确定的 `Widget*`"。

### 3.6 选择（selection）的契约

`ComboBox`、`ListBox`、`ListView`、`TreeView`、`TabControl` 都同时持有两样东西：

- **模型**：`selectedIndex` 字段 + 条目列表（`items` / `tabs` / …）
- **原生控件**：自己也有一个当前选中项

两者必须始终一致。SDK 的统一规则是：

| 谁改的 | 模型 | 原生控件 | 是否发信号 |
|---|---|---|---|
| **用户**（点击 / 键盘） | 更新 | 更新 | **发** |
| **程序**（`SetSelectedIndex`） | 更新 | 更新 | **不发** |
| **SDK 自己**（增删行、排序） | 更新 | 更新 | **不发** |

「程序改动不发信号」是一条硬约束：程序改一次选中项，处理器就被调用一次，
那不是用户操作。

#### 读回选中项

用 `GetSelectedIndex()`，不要直接读 `selectedIndex` 字段。字段是 public 的，
调用方可以直接赋值，而那次赋值既不会同步到原生控件、也不会触发任何通知，
所以字段的值不一定等于屏幕上看到的。`GetSelectedIndex()` 优先读原生控件
（没有控件时才退回字段）。

`ComboBox`、`ListBox`、`ListView`、`TabControl` 都提供这个方法。

#### 写入选中项

用 `SetSelectedIndex(i)`：

- `i == -1` 表示**清除**选中；
- 越界的 `i` 一律视为「无选中」（模型不会指向不存在的行）；
- 越界的 `i` **不会**进入原生控件。

#### ListView 的通知突发

原生 ListView 的选中变化是**一串**通知，不是一条。用户点一下另一行，控件会
依次发：

```
LVN_ITEMCHANGED iItem=0 old=0x0001 new=0x0000   // 旧行失去焦点
LVN_ITEMCHANGED iItem=0 old=0x0002 new=0x0000   // 旧行被取消选中
LVN_ITEMCHANGED iItem=2 old=0x0000 new=0x0003   // 新行被选中
NM_CLICK           iItem=2
```

中间那条到达时，控件正处于「暂时没有选中项」的中间态。所以**不能**对每条
通知都读一次 `ListView_GetNextItem(LVNI_SELECTED)` 再发一次事件——那会让
应用看到「选中了第 -1 行」，紧接着才是「第 2 行」，一次点击报两次。

SDK 只认**真正发生变化的那一条**：新状态里带 `LVIS_SELECTED`、且它就是
当前选中项、且和模型里的旧值不同。点中已经选中的行不产生任何通知，SDK
也就什么都不发。

#### 状态位归谁管

`LVIS_CUT` / `LVIS_DROPHILITED` 是**应用自己的**标记。SDK 选中一行时只动
`LVIS_SELECTED` 和 `LVIS_FOCUSED`，不会碰这两个位——否则应用标记为
「剪切」的行一被选中，标记就消失了。

#### TreeView 的同一套规则

`TreeView` 遵守同一份契约，机制也一样：

| 调用 | 原生动作 | 是否发 `onSelect` |
|---|---|---|
| 用户点击 / 键盘 | — | **发** |
| `Select(h)` | `TVM_SELECTITEM` | **不发** |
| `RemoveNode(h)` | `TreeView_DeleteItem` | **不发** |

这三个动作都会让控件发 `TVN_SELCHANGED`。`TVM_SELECTITEM` 是**同步**
发通知的，所以 `Select()` 早先是「程序改选中 → 应用收到一次点击事件」，
直接违反上表。`RemoveNode` 删掉当前选中节点时，控件自己把 caret 挪到
邻居上，也是一次通知。两者都用 `suppressSelectNotify` 屏蔽掉回声。

#### 屏蔽标志要**保存并恢复**，不是清零

```cpp
const bool wasSuppressed = suppressSelectNotify;
suppressSelectNotify = true;
::SendMessageW(hwnd, TVM_SELECTITEM, TVGN_CARET, (LPARAM)h);
suppressSelectNotify = wasSuppressed;     // ← 不是 = false
```

清零在**嵌套**时是错的。最常见的嵌套形状是「用户点了某个节点，handler
顺手把选中挪到别处」（比如点到分组标题就跳到第一个子项）：内层 `Select()`
返回时把标志清成 `false`，外层那次调用的回声于是被当成用户操作报出去。

`ListView_` 从头就是这么写的（`SetSelectedIndex` / `SortRows` 都是
save/restore），`TreeView_` 原来清成 `false`，两边不一致；现在统一。

---

## 4. 布局

### 4.1 Measure / Arrange

两个虚方法，没有独立的 LayoutNode 类：

```cpp
virtual Size OnMeasure(Size available);   // 返回期望尺寸
virtual void  OnArrange(Rect final);      // 写入 bounds_
```

`OnArrange` 把最终矩形存进 `bounds_`，`OnSync` 再把它写进 HWND。

`layoutRoot()` 的流程：

1. `GetClientRect` 拿到**物理像素**，除以 `g_dpiScale` 换回 DIP。
2. 为 overlay 预留空间：菜单条 20 DIP、Toolbar/Rebar 从顶部、Statusbar
   从底部。这些预留同样在 DIP 空间里算。

   **overlay 必须 arrange，不能只 measure。** 原生 statusbar 会在
   `WM_SIZE` 里把自己贴到底部，所以窗口位置看着是对的——但它的
   `bounds_` 一直是 `(0,0,0,0)`，而部件的右边界数组（`SB_SETPARTS`）
   正是从 `bounds_.w` 算出来的。宽度为 0 时，所有「自动宽度」的部件都
   落到 `rest = 0 - edge`，被夹到 1 像素。三个部件、第一个声明宽度的
   情形下，中间那块直接塌成一条线。
3. 遍历控件树 measure → arrange。
4. 收集容器 body 的 arrange 任务（`GroupBox` / `TabControl` / `Pager`），
   在最后统一执行——容器 body 的坐标是**容器本地**的。

**每个子控件每个 pass 只测一次。** arrange pass 需要子控件的尺寸，但它
**不再测一遍**——它复用 measure pass 缓存下来的那一份。两个 pass 给子
控件的可用尺寸是不同的（measure 给"前面控件占掉之后剩下的"，arrange 给
"整个盒子"），测两遍就会得到两个答案，而两个 pass 描述的将是两个不同
的布局。详见 §4.8.1。

### 4.2 容器

| 容器 | 行为 |
|---|---|
| `VStack` | 垂直堆叠 |
| `HStack` | 水平堆叠，支持 `wrap` / `wrapSpacing` 换行 |
| `Grid` | 由 `GridLength` 轨道描述的行列表 |
| `GroupBox` | 带标题的框 + 内部 body |
| `ScrollView` | 可滚动视口 + body |

`Grid` 的轨道单位：

| 单位 | 含义 |
|---|---|
| `Auto` | 取内容的自然尺寸 |
| `Fixed` | 固定 DIP 数 |
| `Fill` | 按乘数瓜分剩余空间 |
| `Percent` | 占整个盒子的百分比 |

measure 和 arrange **共用同一个 sizer**（`detail::GridSizer::Resolve`），
并且在分配前先扣掉 `spacingX`/`spacingY` 的间隙预算、最后按比例 clamp。
两个 pass 不可能得出互相矛盾的结论。

`Grid` 的 measure 和 arrange **还共用同一次单元格解析**
（`detail::ResolveGridCells`）：调用方给的 `(col, row, colSpan, rowSpan)`
先被解析成「这个控件实际占了哪几个格子」，两个 pass 再拿同一份答案。
这一步是必须的，因为格子的归属规则有优先级：

1. 请求的格子超出网格范围 → 控件不参与这个网格（被跳过）；
2. 请求的格子已被占用 → 控件移到**第一个空闲格子**（按行优先从左上扫）；
3. span 撞上已占用的格子 → span 被**截断**成实际能拿到的格子；
4. 网格已满（找不到任何空闲格子）→ 控件保留它请求的格子，
   与占位者**重叠**。

第 4 条是关键：控件**绝不会被静默丢弃**。被丢弃的控件永远不会被
arrange，于是保留 2×2 的默认矩形——不可见、点不到，而和它重叠的控件
还会长大盖住它。重叠至少是**看得见**的错误，调用方能发现；不可见
的错误只会让人以为 UI 坏了。

第 2 条和第 4 条如果各算各的，measure 和 arrange 就会描述**两个不同的
网格**：measure 按请求的格子给行分配高度，arrange 却把控件放到了另一个
格子——控件就落进一个高度为 0 的行里。共用一份解析结果消灭了这种分歧。

`Grid` 的 measure 和 arrange **还共用同一份子控件测量结果**
（`detail::ChildSizeCache`，见 §4.8.1）。两个 pass 都只测一次子控件，
然后用**同一批数字**给轨道（track）分配尺寸。

这一点特别重要，因为以前两个 pass 用的是**两个不同的数**：

| pass | 种子来源 | 后果 |
|---|---|---|
| measure | 子控件的**首选**尺寸 | 轨道按内容高度分配 |
| arrange | 子控件的**最小**尺寸（`minH_`） | 轨道按 0 分配 |

`minH_` 对一个 `VStack` 来说是**故意**为 0 的（这样它才能被压缩），所以
**格子里的 VStack 被分配到了 0 高度**——控件直接消失。

而且 arrange pass 以前还会**再测一遍**子控件：measure pass 用的是网格
**被提供**的盒子，arrange pass 用的是网格**实际拿到**的盒子。网格嵌在
栈里时这两个数不同（栈给子控件的是"前面控件占掉之后剩下的高度"），于是
一个"按给定高度的比例返回高度"的控件会得到两个答案。

现在两个 pass 读的是同一份缓存，轨道尺寸和控件位置因此永远一致。

容器 chrome 的度量值（GroupBox inset、TabControl body rect 等）是
`detail::` 里的**单一常量**，measure / arrange / `layoutRoot` 三处读同一个值，
不会各自漂移。

### 4.3 容器 body 的 sync 归属

`syncAll()` 每帧跑两个 pass：

| pass | 用的遍历 | 作用 |
|---|---|---|
| `OnSync` | `WalkDeepSync` | `SetWindowPos` + 状态消息 |
| `OnAfterSync` | `WalkDeep` | tab body 可见性等「必须最后赢」的事 |

两者唯一的差别：**`WalkDeepSync` 不进 `ScrollView::body`**。

原因是归属权。普通容器（GroupBox / TabControl / Pager / Rebar）的 body 由
遍历负责，所以它们的 `OnSync` **不许**再自己走一遍 body——否则每个 body
控件每帧被 sync 两次。ScrollView 是例外：它的 `OnSync` 把整个 body 的
sync 包在一个 `BeginDeferWindowPos`/`EndDeferWindowPos` 批次里，为的是让
子控件**原子地**一起移动（逐个移动会被 Win32 的增量重绘抓到中间状态，
表现为滚动条残影和整窗闪烁）。所以 ScrollView 的 body 归它自己管，遍历
到它就停。

`OnAfterSync` 用的是完整 `WalkDeep`：可见性必须**每个控件都收到一次**，
包括 ScrollView 的 body。

### 4.4 运行时替换 body 必须补一次 layout

`GroupBox_::body`、`TabControl_::tabs[i].body`、`ScrollView_::body`、
`Pager_::content` 都是**公开字段**，可以在运行时整体换掉。替换要发生两件事：

1. 旧 body 的原生窗口要销毁（否则变成孤儿窗口，还留在屏幕上）；
2. 新 body 的原生窗口要**创建**，并且要**排版**。

第 1 件事由 `detail::RefreshBodyWindows()` 负责，它比对「当前 body」和
「上次记录的 body」，不同就销毁旧窗口、创建新窗口。

第 2 件事有个坑：**替换是在 sync pass 里发现的，而 layout pass 跑在
sync pass 之前**。所以新 body 的窗口建出来了，可它自己**从来没被
measure / arrange 过**——子控件停留在构造时的 bounds，也就是 `(0,0)`、
没有尺寸。

实测（GroupBox 运行时换 body，然后重新排版）：

```
新 label 的窗口：2x2，在容器的原点
```

窗口在、文本也对，但内容被压成角落里一个 2x2 的小点。

修法是让 `syncAll()` 自己在发现「有 body 被替换」时**补跑一次 layout**：

- `RefreshBodyWindows()` 发现替换时，把容器所在的**窗口**打上
  `bodyNeedsLayout` 标志（打在窗口上而不是容器上，是因为 layout 是按窗口
  做的，而且容器可能在下一趟之前就被销毁了）；
- `syncAll()` 跑完一轮后检查这个标志：有就清掉标志、补一次
  `layoutRoot()`，然后再 sync 一轮，把刚量好的 body 摆到位置上。

`syncDepth_` 防止这个循环**嵌套增殖**：sync pass 本身可能触发另一次
sync（TabControl 重建 strip 时会从 `OnSync` 里调 `relayout`），内层那次
负责干活，外层这次不能再循环，否则两者相乘。轮数也有上限（4 轮），
挡住「每次 sync 都换 body」这种病态模型。

同样的道理，`GroupBox_::OnCreate()` 现在也会记录 body 的窗口
（`bodyWindows_`）——其他三个容器一直都记，只有 GroupBox 漏了，导致它
第一次 `OnSync` 时把「没换过」误判成「换过了」。

还有第三件事：**新建的窗口得补上窗口自己的字体**。新建的原生窗口是
张白纸（没有字体、没有消息转发子类、没有 tooltip），而 `createAll`
只跑一次——运行期建出来的 body 拿不到那些设置。详见 §12.8。

### 4.5 `visible` 的唯一出口

`visible` 是 `Widget` 上的公开字段，语义是「下一次 sync pass 生效」。
把标志推给原生窗口只有两条路，二者都汇到 `SyncOwnVisibility()`：

| 情况 | 调用 |
|---|---|
| 控件在自己的 `bounds_` 上、有单个 hwnd | `SyncPosAndEnable()`（内部已调用） |
| 控件自己摆放别的窗口（复合控件 host、无自有 hwnd） | `SyncOwnVisibility()` |

**跳过这两者就等于丢掉 `visible`。** `ComboBox_` 和 `IpAddress_` 曾经
手写 `SetWindowPosDip` + `EnableWindow` 而不走 `SyncPosAndEnable`，结果
`visible = false` 时布局引擎不给它空间，原生窗口却还留在屏幕上盖住邻居。

`ScrollView_` 更特殊：它没有自有 hwnd，只有 `viewport` 和 `bar`。它重写
`ApplyVisible(bool)`（容器驱动的那条路），并在自己的 `OnSync` 末尾调用
`ApplyVisible(true)`，因为否则只有「在 TabControl 里」这一种情况会应用
可见性——不在 TabControl 里的 ScrollView 完全忽略 `visible = false`。

顺序上不冲突：`ScrollView::OnSync` 先按自己的 `visible` 显示，随后
TabControl 在 `OnAfterSync` 里按「哪个页被选中」再覆盖一次，后者赢。

---

### 4.6 尺寸约定

- `fixedWidth` / `fixedHeight` 定义在 **基类 `Widget`** 上，所以每个控件
  （包括容器）都能用。只有一个真源。
- 布局引擎要区分两件事：控件只是"测量出了某个高度"（可以被压缩，它没承诺
  过尺寸），还是作者写了 `fixedHeight = 120`（明确的请求，应当尽量满足）。
  这个区分只有把字段放在基类时才问得出来。
- `physicalSize = true` 时，`fixedWidth/fixedHeight` 按**物理像素**解释，
  不参与 DIP 缩放。布局引擎内部用 DIP 工作，转换只在 `SetWindowPosDip`
  里发生一次，所以要精确落在 N 个物理像素上，控件必须把尺寸表达成
  `N / dpiScale` 个 DIP。
- 为此 `Widget` 提供 `fixedWidthDip()` / `fixedHeightDip()` 两个访问器：
  物理像素会在这里一次性换算成 DIP。所有测量路径（`OnMeasure`、
  `OnArrange`）都必须经由这两个访问器读取尺寸，直接读裸字段会把两种
  单位混在一起，导致控件被缩放两次或一次都没缩放。

### 4.7 伸缩

`setFlexGrow(ratio)` / `setFlexGrowY(ratio)` 按**比例**分配剩余空间，
所以 `1 : 3` 会让一个控件拿到约三倍。

布局计算是：

```
extra = freeSpace * (child->growX_ / totalGrow);
```

比例直接写进 `growX_`/`growY_`（都是 `double`），算术自然流通。

**只有显式声明了 `flexGrow` 的子控件才拿得到剩余空间。** 自动平均分配会
 悄悄覆盖 `fixedWidth`——同一行里的两个滚动条都被撑满，然后盖住下面
的内容。

#### 调用方的伸缩提示**不能**被控件自己的测量覆盖

每个控件的 `OnMeasure` 都会发布一个**自己的默认伸缩比**（`Button` 的
`expandWidth`、`VStack` 的"占满宽度"）。这个默认值和**调用方的请求**是
两回事，必须分开存：

| 字段 | 含义 | 谁写 |
|---|---|---|
| `callerGrowX_` | 调用方要的（`setFlexGrow`） | 只有调用方 |
| `defaultGrowX_` | 控件自己想要的 | `OnMeasure` |
| `growX_` | **生效值** = 两者取大 | 布局引擎读这个 |

以前每个 `OnMeasure` 开头都写 `growX_ = 0; growY_ = 0;`——那是控件
**自己的默认值**（"我不想拉伸"），但它**无条件执行**，于是把调用方的
`setFlexGrow(2)` 一起抹掉了。等到父容器的 arrange pass 读 `growX_`
时，调用方的请求早就没了：控件拿不到任何剩余空间，而这次请求**无声
无息地消失**，没有任何报错。

实测：

```cpp
Label l; l.setFlexGrow(2.0);
// 布局之后：
l.growX_ == 0     // 请求被抹掉了
```

现在生效值是"调用方的请求"和"控件的默认"里**较大**的那个，所以：

- 调用方说了 `setFlexGrow(2)` → 控件至少要 2 份；
- 控件自己默认要 1 份（`expandWidth`）→ 仍然照旧生效；
- 调用方没说话 → 用控件自己的默认值。

### 4.8 溢出收缩

容器的高度不够时，VStack 会分三轮收缩子控件：

1. 可伸缩的（没有 `fixedHeight`）——可以压到 0。
2. `fixedHeight` 的——按比例压缩；满足明确请求优先于不越界。
3. 间隙预算本身——最后的兜底，保证子控件不会越过下边界。

之所以要区分前两轮：几乎所有控件的 `OnMeasure` 都会设 `minH_ = prefH_`，
所以"收缩到声明的最小值"其实是一个空池，什么也压不下去。

### 4.8.1 子控件只测一次：两个 pass 读同一份测量结果

`VStack` / `HStack` / `Grid` 的子控件**每个布局 pass 只测一次**。

容器有两个阶段：measure 问每个子控件"你想要多大"，arrange 给每个子控件
最终矩形。arrange 需要子控件的尺寸（用来算收缩预算或轨道尺寸），最直接
的做法是**再测一遍**。但两个 pass 给的是**不同的可用尺寸**：

```
VStack measure:  { availW, availH - totalFixedH }   <- 前面控件占掉之后剩下的
VStack arrange:  { innerW, remaining }               <- 整个盒子
```

所以一个**相对于给定盒子定尺寸**的控件（按比例返回高度的、换行的）
会得到**两个不同的答案**——而 arrange 的答案生效，因为它才是决定位置的
那个。measure 的答案却是容器算自己首选尺寸时用的，于是两个 pass 描述
的是**两个不同的布局**：

```
VStack 里两个"返回给定高度一半"的控件：

  child 0: measure 拿到 365.0，arrange 拿到 365.0
  child 1: measure 拿到 182.5，arrange 拿到 365.0   <- 两个答案不同
```

修复方式：**一份解，两个 pass 共读**。

- `detail::ChildSizeCache` 缓存 measure pass 算出的子控件尺寸；
  arrange pass 直接复用，不再测第二次。
- 缓存同时记录**子控件指针**，所以子控件列表变了（运行时新增 / 替换）
  时缓存自动作废——不会用一份过期的尺寸去回答一个新的子控件。
- `HStack` 的换行模式更进一步：**换行位置**（哪几个控件在哪一行）
  也由 measure pass 算好并缓存。arrange pass 如果自己重算，用的是
  **arrange 后的宽度**——另一个数——于是可能在和 measure pass 不同的
  地方断行，容器自己的首选高度（各行高度之和）描述的就不是它正在
  显示的布局。
- `Grid` 除了不重测，还必须让两个 pass 用**同一批数字**给轨道分配尺寸。
  以前 measure pass 用子控件的**首选**尺寸，arrange pass 用子控件的
  **最小**尺寸（`minH_`）——对 `VStack` 来说那个最小值是**故意**为 0 的
  （好让栈能被压缩），于是**格子里的 VStack 被分配到了 0 高度**。
  详见 §4.2。

> 规律：**凡是"两个 pass 必须给出同一个答案"的地方，就只算一次，
> 缓存下来给两个 pass 共读。** `Grid` 的单元格解析
> （`detail::ResolveGridCells`）、`Grid` 的轨道尺寸
> （`detail::GridSizer::Resolve`）、以及这里的子控件尺寸，都是同一条
> 规律的三个实例。

### 4.8.2 内边距属于容器，不属于内容盒

所有带内边距的容器，**子控件住在"盒子减去内边距"的内容盒里**。
measure pass 必须拿**内容盒**去量子控件，arrange pass 必须把子控件
**放进内容盒**——两个 pass 用的是**同一个盒子**。

以前 measure pass 拿的是**整个盒子**（内边距算在里面），arrange pass
放的是**内容盒**，于是"相对于给定盒子定尺寸"的控件得到两个不同的答案：

```
VStack（左右各 12 DIP 内边距，盒子 200 宽）：
  measure 给了子控件 200.0  ->  子控件量出 200.0
  arrange 把子控件放进 176.0 ->  同一个子控件其实只占 176.0
```

这条契约覆盖 `VStack`、`HStack`（含换行模式）、`Grid`、`GroupBox`，
以及所有带 body 的容器：

| 容器 | 内容盒 |
|---|---|
| `VStack` / `HStack` | `w - paddingLeft - paddingRight` |
| `Grid` | 同上 |
| `GroupBox` | `w - 2 * kGroupBoxSideInset`，`h - kGroupBoxChrome` |
| `TabControl` | `w - kTabBodyInsetL - kTabBodyInsetR`，`h - kTabBodyInsetT - kTabBodyInsetB` |
| `Pager` | Pager 自己的盒子（内容铺满） |
| `ScrollView` | 视口减去滚动条 gutter |

`GroupBox` 和 `TabControl` 的内容盒有**专门的 helper**
（`detail::GroupBoxBodyBox()` / `detail::TabBodyBox()`）——measure 和
arrange 读的是同一个函数，两边不可能各自漂移。

两处配套的修正：

- **容器的首选尺寸要把内边距算回去。** 内容盒是 `w - padding`，
  所以容器的首选宽度是"内容宽度 **+** 内边距"。少算内边距，父容器就会
  把容器量小，里面的内容被挤掉。
- **`HStack` 换行模式按内容盒断行。** 断行位置是内容宽度的函数，
  而内容盒才是子控件真正住的地方。一个 200 DIP 宽、左右各 10 DIP
  内边距的换行 `HStack`，内容盒只有 180 DIP；按 200 断行会把第四个
  50 DIP 的子控件排到 x=160..210——**越过右内边距 20 DIP**。
  而且容器自己的首选高度（各行高度之和）描述的是**一行**，
  arrange 实际需要**两行**。

> 规律：**容器负责内边距。measure 量内容盒，arrange 放内容盒，
> 首选尺寸把内边距加回去。** 三者说的是同一个几何。

#### 内边距只能减一次：`fixedWidth` 是**总**尺寸

`fixedWidth` / `fixedHeight` 是容器的**总**尺寸（**含**内边距）。
所以固定尺寸的容器，其内容盒是 `fixedWidth - paddingLeft - paddingRight`
——内边距**只能减一次**。

以前 `VStack` / `HStack` 的 measure pass 是这么写的：

```cpp
if (fixedWidthDip() > 0) availW = fixedWidthDip() - paddingLeft - paddingRight;
...
availW -= paddingLeft + paddingRight;      // 又减了一次
```

结果子控件被量到的盒子比 arrange pass 真正放进去的盒子**窄了 2 倍内边距**：

```
VStack（左右各 10 DIP 内边距，fixedWidth = 200）：
  measure 给了子控件 160.0  ->  内容盒其实是 180.0
```

垂直方向同理（`fixedHeight` 的分支减了 `paddingTop + paddingBottom`，
而子控件的高度预算又减了一次）。

#### 固定尺寸的容器必须用**固定尺寸**去量子控件

固定尺寸的容器最终会被 arrange 进那个固定盒子，所以它的子控件必须
对着**那个盒子的内容盒**去量。拿"父容器给的尺寸"去量是错的：

| 容器 | 以前（错） | 现在（对） |
|---|---|---|
| `Grid` | 用 offered 尺寸量子控件 | 用 `fixedWidth` 量子控件 |
| `GroupBox` | 用 offered 尺寸量 body | 用 `fixedWidth` 量 body |
| `TabControl` | 用 offered 尺寸量页面 body | 用 `fixedWidth` 量页面 body |
| `ScrollView` | 用 offered 尺寸算视口和测量预算 | 用 `fixedWidth` 算视口和测量预算 |

实测（固定 300 宽，父容器给 500 宽）：

```
GroupBox  body 被量到 472.0  ->  实际 body 盒只有 284.0
TabControl body 被量到 484.0  ->  实际 body 盒只有 284.0
ScrollView body 被量到 484.0  ->  实际视口只有 284.0
```

同样地，`TabControl` 的固定尺寸**不能**被父容器给的尺寸裁掉——
`fixedWidth` 的语义是"就这个大小"，不是"最多这么大"。

#### 换行模式的 `HStack` 也要按**内容高度**量子控件

换行分支以前用整个高度去量子控件，不换行分支用内容高度——同一个函数
里两条路径给出不同答案。两条路径现在统一用内容高度
（`availH - paddingTop - paddingBottom`）。

#### 容器的 body 要在**最终盒子**里再量一次

上面这些规则都建立在"容器知道自己会被 arrange 进哪个盒子"的前提上。
这个前提在**横轴**上不成立。

容器的 `OnMeasure` 跑在它被 arrange **之前**，所以它知道的盒子是父容器
**提供**的盒子——而提供��盒子不一定是它最终**拿到**的盒子：

```
VStack 会把子控件**拉满**自己的内容宽度，
但它量子控件时给的是"提供的宽度"。

GroupBox 在一个 300 宽的 VStack 里：
  measure  拿到 body 盒 284.0 x 348.0   <- 用的是父容器提供的宽度
  arrange  拿到 body 盒 284.0 x 174.0   <- 用的是它实际拿到的高度
```

两个 pass 因此描述了两个不同的布局，而"相对于给定盒子定尺寸"的
body（按比例返回高度的、换行的）会得到**两个不同的答案**。

修复方式：**body 的最终测量发生在 arrange 之后**，而且用的是它将要被
放进去的那个矩形：

| 容器 | 在哪里再量一次 |
|---|---|
| `GroupBox` | `GroupBox_::OnArrange`（它自己安排 body） |
| `TabControl` / `Pager` | `Application::layoutRoot` 的 body 任务 pass |

这不是"重复测量"——两次测量的**输入不同**：第一次对着临时盒子
（用来算出容器自己该多大），第二次对着最终盒子（就是屏幕上那个）。
最终的那次赢，因为它才是布局用的那个。

> 规律：**子控件按它**最终所在**的盒子来量。** 只有当容器在被 arrange
> 之前就知道自己最终会被放进哪个盒子时（固定尺寸、单轴拉伸），它才能
> 在 measure pass 里一次量对。

#### 每个盒子只量一次

两次测量的**盒子一样**时（容器的尺寸本来就已知，比如顶层的 `Pager`），
第二次测量是多余的——那就是 §4.8.1 禁止的重复测量。

所以 body 记录**它上次被量的盒子**，盒子相同就跳过。

这个记录**只在一次 layout pass 内有效**：body 必须**每一趟**都重新量，
因为它的**内容**可能变了（一个 Label 的文字、一个 ListView 的行数），
而**盒子没变**。所以记录里带一个 layout pass 的代号，每趟 pass 代号加一。

`detail::MeasureBodyInBox()` 是这条规则的**唯一实现**，所以 `GroupBox`
和 `layoutRoot` 的 body 任务 pass 不可能对它有分歧。

#### body 的矩形在**任务运行时**才算，不在收集时

body 任务的矩形以前是在**收集**任务的时候算的，用的是容器当时的
`bounds_`。但收集 pass 跑在容器的 `OnArrange` **之前**（`GroupBox`
自己安排 body），所以那个矩形来自**上一帧**的 bounds——差一帧。

首次布局时 bounds 还是 `(0,0,0,0)`，body 被放进一个零尺寸的矩形里，
于是**第一帧不可见**，要等下一帧才出现。

现在矩形在任务**运行时**从容器**最终**的 bounds 算出来，所以它永远和
容器实际被 arrange 进去的盒子一致。

### 4.9 ScrollView

- `body` 是被滚动的内容，`viewport` 是一个普通的 `STATIC` 窗口，负责承载
  和裁剪 body 子控件。它**不是**滚动条。
- `bar` 才是真正的滚动条（`SCROLLBAR` 类），贴在视口**尾端**的 gutter 上，
  由 `OnSync` 根据测量出的内容尺寸驱动。它是 `viewport` 的**兄弟**而非
  子控件，所以永远不会抢走指向 body 的点击。
- **gutter 永远预留**，在滚动轴的尾端。`horizontal` 选的是**滚动轴**
  （左右 vs 上下），不是滚动条在哪一侧。视口占"控件减去 gutter"，
  滚动条正好占 gutter，两者**永不重叠**——否则滚动条会盖住内容末尾
  16 DIP，而且因为 Z 序命中测试，箭头实际上点不到。
- 滚动条的 range / page / position 必须**一起**用 `SBM_SETSCROLLINFO`
  发出。`SetScrollRange` + `SetScrollPos` 表达不了 `nPage`，而 `nPage == 0`
  时 Win32 画出的滑块和轨道一样长且没有任何行程。
- 滚轮与键盘（PageUp/PageDown/Home/End）路由到光标下**最内层**的
  `ScrollView`（`Application::scrollViewAtPoint`）。
- 滚动偏移在**所有**可能改变它的路径上都做 clamp（`scrollTo()`），
  而不只是 `OnArrange`——后者只在布局变化时才跑。

#### 滚轮方向：两条轴的正负号**不一样**

Win32 的滚轮 delta 正负号很容易弄反，这里写死契约：

| 消息 | delta > 0 的含义 | 浏览器行为 |
|---|---|---|
| `WM_MOUSEWHEEL` | 滚轮**远离**用户（向上滚） | 往文档**顶部**走，offset **减小** |
| `WM_MOUSEHWHEEL` | 滚轮向**右**倾 | 往**右**走，offset **增大** |

所以竖直轴要**取反**，水平轴**不取反**——两条轴不是镜像关系。原来
直接把 `notches` 加进 `scrollBy`，结果是「向下滚，内容往上跳」，用户
读作「滚轮反了」。

#### 水平 ScrollView 必须按**内容宽度**量 body

竖直和水平两条轴都是「滚动轴」，量 body 时都必须**不受视口约束**：

`contentW_` 是用 `body->OnMeasure()` 的返回值算出来的，而 `OnArrange` 的
shrink pass 又**按 `contentW_`** 决定要不要压缩子控件。如果按视口宽度去
量 body，bug 会串成一条链：

1. body 是一个 `HStack`，它在视口宽度内排布 → 溢出 → shrink pass 把
   每个按钮**等比压扁**，一行 12 个按钮变成挤成一团的窄条；
2. `HStack` 报回的宽度就是视口宽度 → `contentW_ == pageW` →
   `maxScrollX() == 0` → 根本**没有东西可滚**。

现在 `measureW` 在 `horizontal` 时给 `parentWidth * 8`（和竖直轴的
`parentBudget * 8` 同一套思路），`OnArrange` 也用 `contentW_` 而不是
`pageW_` 去重排 body。

#### `HStack::OnMeasure` 必须返回 `prefW_` 而不是 `minW_`

`minW_` 是**故意**设为 0 的——溢出时允许被压。但 measure 的返回值是父
容器（以及上层任何 `ScrollView`）记下的「自然尺寸」，返回 0 等于宣称
「我这个 HStack 宽度是 0」。

上一条 bug 的直接诱因就是这里：`HStack` 量出宽度 0 → `contentW_ = 0` →
比视口还小 → 判定「没东西可滚」。`VStack` 返回的是 `{ minW_, prefH_ }`
且 `minW_ = prefW_`，所以竖直方向没暴露；水平方向一测就现形。

### 4.10 滚动条的配色

Win32 的 `SCROLLBAR` 类控件（不走 comctl32 主题化）**用 `WM_CTLCOLORSCROLLBAR`
返回的刷子画轨道**，而滑块和两端的箭头按钮用系统按钮面色（`COLOR_BTNFACE`）。

所以如果对 `WM_CTLCOLORSCROLLBAR` 和其他 `WM_CTLCOLOR*` 一样返回**窗口背景刷**，
结果就是**轨道 = 窗口色、只有滑块是灰的**——滑块的可移动范围和内容背景糊在
一起，看不出那是一条轨道。

因此 `WM_CTLCOLORSCROLLBAR` 单独返回一个**轨道刷**：

| 位置 | 颜色来源 |
|---|---|
| 轨道（滑块可移动的范围） | `ApplicationOptions::scrollTrackColor`（默认 `D4D4D4`） |
| 滑块、箭头按钮 | 系统 `COLOR_BTNFACE`（`F0F0F0`），SDK 不干预 |

轨道色默认比滑块略深，滑块才是那块"凸起"的把手。

这个刷子和窗口背景刷是**两个独立**的刷子（`scrollTrackBrush` /
`backgroundBrush`）：浅灰轨道配白窗口是常见组合，而且滚动条的轨道正是
唯一一个**故意不等于**窗口底色的表面。

---

## 5. 数据与状态

### 5.1 Observable

```cpp
template<class T>
class Observable {
public:
    const T& get() const;
    T& ref();

    void set(const T& v);                 // 赋值并总是通知
    void set_if_different(const T& v);    // 值真的变了才通知
    void silent_set(const T& v);          // 赋值，不通知

    template<class F> int connect(F&& w);
    void disconnect(int id);
};
```

内部用一个 `shared_ptr<WatcherMap>` 持有 watcher 表，结构是平行的两个
vector（slots + alive 标志）：

- `notify()` 只需复制**一个** vector，而不是整个哈希表重新分桶。
- `disconnect(id)` 是 O(1)：把 slot 标记为空，后续 notify 直接跳过，
  不必搬动其他元素。
- `connect()` 返回的 id **就是 slot 下标**。

### 5.2 绑定

```cpp
// 单向：Observable → 控件
label->watch(&name, [label](const std::wstring& s){
    label->SetText(s);
});

// 双向：控件 → Observable → 控件
edit->bindText = &name;
```

`Widget::watch()` 捕获的是 Observable 内部 `WatcherMap` 的
**`std::weak_ptr`**，而不是 `Observable*` 本身。因此：

- Observable 先于 widget 销毁 → weak_ptr 失效，`~Binding` 的 unbind
  变成无害的空操作，而不是 use-after-free。
- Observable 与 Widget 之间**没有生命周期顺序要求**：栈上 Observable +
  先死的 widget 可以，堆上先 delete 的 Observable 也可以，Observable 在
  `~Widget` 拆 `binds_` 期间销毁也可以。

`Binding` 的移动赋值用 `std::swap`，不用 `o.unbind()`——后者会注销掉
**被移入的那个** binding，而 `o.unbind` 此时已经被移空（或在自移动场景下
就是自己的可调用对象）。

### 5.3 反馈回路的切断

- `set_if_different()` 在值未变时不通知。
- `ComboBox` 绑定回写时直接用 `CB_SETCURSEL` 而不是 `SetSelectedIndex`，
  前者**不触发** `CBN_SELCHANGE`，因此不会形成
  `apply → CB_SETCURSEL → CBN_SELCHANGE → apply` 的死循环。
- `Edit` 回写模型**先于**发 `onChange`，这样用户回调里读到的模型已经是
  最新值。

---

## 6. 控件

### 6.1 通用基类字段

```cpp
struct Widget {
    Rect bounds_{};
    double minW_ = 0, minH_ = 0;
    double prefW_ = 0, prefH_ = 0;

    // 伸缩提示：生效值 = 调用方的请求和控件自己的默认里较大的那个。
    // 分开存是为了让控件的 OnMeasure 覆盖不到调用方的请求——见 4.7。
    double growX_ = 0, growY_ = 0;         // 生效值（布局引擎读这个）
    double defaultGrowX_ = 0, defaultGrowY_ = 0;  // 控件自己的默认
    double callerGrowX_ = 0, callerGrowY_ = 0;    // 调用方的请求

    int  fixedWidth = 0, fixedHeight = 0;

    // 单位换算的唯一入口（见 4.3）
    double fixedWidthDip() const;
    double fixedHeightDip() const;

    bool visible = true, enabled = true;
    bool physicalSize = false;
    std::wstring tooltip;
    bool acceptFiles = false;         // WM_DROPFILES 拖放目标

    Signal<std::vector<std::wstring>> onDropFiles;
    Signal<ClickEvent> onContextMenu;

    std::vector<std::unique_ptr<Widget>> children;
    std::vector<Binding> binds_;

    HWND hwnd = nullptr;
    HWND parentHwnd = nullptr;

    // 虚方法
    virtual const wchar_t* kind() const = 0;
    virtual Size OnMeasure(Size available);
    virtual void  OnArrange(Rect final);
    virtual void  OnCreate(HWND parent, HINSTANCE hInst);
    virtual void  OnSync();
    virtual void  OnAfterSync();
    virtual LRESULT OnWin32Message(HWND h, UINT m, WPARAM w, LPARAM l);
};
```

`visible` 另有一个 `visibleApplied_` 缓存：只有状态**真的变了**才发
`ShowWindow`。否则每次同步都会重复发 `SW_SHOW`，与 `TabControl` 自己的
显示/隐藏流程打架，导致隐藏的页签内容在每次布局时闪烁。

### 6.2 运行期添加控件

`Application::createAll` 只在顶层窗口收到 `WM_CREATE` 时跑一次。
此后加入容器的控件**从来没有拿到过 HWND**：它照样参与测量和排版
（确实占用了布局空间），但没有原生窗口可以绘制，也没有窗口可以投递
点击消息，于是它彻底隐形。

`Widget::Add()` 现在会当场创建原生窗口并触发一次布局。关键在于
**新窗口挂在哪个父窗口下**：规则是"子控件跟容器走"——

| 容器类型 | 子控件的父窗口 |
|---|---|
| 自带窗口的容器（`GroupBox` / `TabControl` / `ScrollView` / `Rebar` / `Pager`） | 容器**自己**的窗口 |
| 纯布局容器（`VStack` / `HStack` / `Grid`） | 容器**自己所在**的窗口 |

因此加到 `GroupBox` body 里的控件会正确地落在 GroupBox **内部**，
和一开始就在那里的控件完全一致。容器在创建时会记录
`hostHwnd_`（子控件该去的地方）和 `parentHwnd_`（自己所在的地方），
`detail::ChildParentHwnd()` 是唯一裁决这两者的地方。

批量添加（`Add(a, b, c)`）只触发**一次**布局，而不是三次——否则往
一个可见树上加 N 个控件要对整个窗口跑 N 遍 measure/arrange/sync。

### 6.3 多窗口、owner 与模态对话框

一个 `Application` 可以持有**多个**顶层窗口。每次 `show()` 都会
`CreateWindowExW` 出一个新的 `WS_OVERLAPPEDWINDOW`，父窗口传 `nullptr`。

```cpp
Window main;  main.content  = std::move(root1);  main.show(app);
Window popup; popup.content = std::move(root2);  popup.show(app, main.hwnd());
```

#### owner 关系

`show(app, owner)` 的第二个参数直接作为 `CreateWindowExW` 的
`hWndParent` 传入。对非 `WS_CHILD` 窗口，Win32 把这个值解释为
**owner**（归属窗）而不是 parent（父窗口）：

- 被归属窗永远浮在 owner 之上，不会被 owner 盖住
- owner 最小化时它一起最小化
- 不占任务栏按钮
- owner 销毁时操作系统连带销毁它

它**不是**子窗口——子窗口会被父窗口的客户区裁剪，永远无法浮到父窗口
外面。`probe_multiwindow` 显式断言 `(GWL_STYLE & WS_CHILD) == 0` 和
`GetWindow(h, GW_OWNER) == hOwner`，两者一起才把这件事钉住。

#### 模态

`showModal(app, owner)` 不只是禁用 owner，它跑一个**嵌套消息循环**，
调用方在对话框关闭前不返回：

```cpp
int r = dlg.showModal(app, main.hwnd());   // 阻塞
dlg.close(42);                             // 从回调里退出，r == 42
```

关键实现约束：

- owner 用 `EnableWindow(owner, FALSE)` 禁用。**不能用
  `EnableWindow` 的返回值判断它原先是否启用**——MSDN 说返回非零表示
  之前是启用的，实测正好相反（启用状态下 `EnableWindow(h, FALSE)`
  返回 0）。因此必须先 `IsWindowEnabled` 取值，否则 dialog 关闭后
  owner 会一直灰着。
- 循环的终止条件有两个，缺一不可：`state->closing`（`close()` 被调用，
  立刻停）和 `IsWindow(self)`（窗口真的没了，覆盖 X 按钮、Esc、
  Alt+F4 这些不经过 `close()` 的路径，以及 owner 被销毁时连带销毁
  归属窗的路径）。只用标志位会在用户点 X 时死循环，只用 `IsWindow`
  则会在 `close()` 之后多显示一帧。
- 循环内吃到 `WM_QUIT` 说明主窗口在对话框背后被关掉了。此时要停止
  pump 并**重新 PostQuitMessage**，否则外层 `Application::Run()`
  会对着一个已死的应用继续跑。
- 模态窗口用 `WS_POPUP | WS_CAPTION | WS_SYSMENU` +
  `WS_EX_DLGMODALFRAME`，不是 `WS_OVERLAPPEDWINDOW`：对话框不该有
  最小化按钮和任务栏按钮。它仍然是普通的 `GuiSdkWindow`（没有对话框
  模板、不走 `IsDialogMessageW`）。

#### 什么时候整个应用退出

`WM_DESTROY` 只在**最后一个**顶层窗口消失时 `PostQuitMessage`。
原来的规则是"任何顶层窗口销毁就退出"，这会让多窗口只能看不能用——
点一下弹窗的 X，主窗口还活着，但消息循环已经收到 `WM_QUIT` 了。

计数时必须**排除正在销毁的 hWnd 自己**：此刻 `IsWindow(hWnd)` 已经是
FALSE，但它的 `Win` 条目还在 `app.windows` 里，算进去会让唯一一个
窗口误以为还有别人活着，应用于是永远不退出。

#### 析构时不能发 WM_QUIT

`~Application` 销毁窗口同样会走到 `WM_DESTROY`。它 post 的 `WM_QUIT`
属于**线程**的消息队列，不属于这个 `Application`，所以会活过析构并
毒害同一线程上下一个 `Application`：它的消息循环立刻返回，模态循环
还没显示就退出。`Application::shuttingDown` 标志就是为这个设的，
析构期间不 post。

> 这个问题是 `probe_multiwindow` 抓出来的：同一线程连续构造多个
> `Application` 时，第二个开始所有检查全部失败。

#### 生命周期：Window 可以比 Application 活得久

`Window` 的可变运行时状态放在一个 `shared_ptr<WindowState>` 里，
`Window` 对象和 `Application::Win` 各自持有一份。

这不是过度设计，是两个真实的悬垂指针逼出来的：

1. **WndProc 找不到 `Window` 对象。** `WM_CLOSE` 需要告诉
   "某个 `Window`" 它正在关闭（模态循环在等这个信号），但
   `Application` 只知道自己的 `Win` 条目。`Window` 挂在
   `shared_ptr` 上，两边拿到的是同一个状态对象，谁先死都不影响对方。
2. **`Window` 可能比 `Application` 活得久。** SDK 要求
   `Application` 声明在 `Window` 前面，但反过来写是合法的 C++，
   而且很容易写错。原来的 `Window` 持有一个指向
   `Application::Win` 的裸指针，`Application` 一死它就悬垂。

同样地，**控件树也不能比 `Application` 活得久**。`Widget::~Widget`
要回调 `Application` 去注销自己的 HWND，而控件树是 `Window` 拥有的
（也就是调用方拥有的）。`~Application` 因此必须把每个控件的
`owner_` 清空，否则控件树析构时会对一个**已释放**的 `Application`
调用 `unregisterHWND`，然后去访问它里面已经析构的哈希表。

> 这两个问题都被 `probe_multiwindow` 的 "outliving the application"
> 一节钉住了：先 `Application` 后 `Window` 的写法以前必崩。

### 6.4 控件清单

| 类别 | 控件 |
|---|---|
| 布局 | `VStack` `HStack` `Grid` `GroupBox` `ScrollView` |
| 基础 | `Button` `Edit` `Label` `Image` `Checkbox` `Radio` |
| 输入 | `ComboBox` `ListBox` `Hotkey` `DateTime` `IpAddress` `MonthCalendar` |
| 列表 | `ListView` `TreeView` `TabControl` |
| 滑块 | `Slider` `Progress` `Scrollbar` |
| 框架 | `Toolbar` `Statusbar` `Rebar` `Pager` `Animate` `MenuBar` |
| 编辑器 | `RichEdit` |

### 6.5 StockIcon

```cpp
enum class StockIcon { None, Info, Warning, Error, App, Question,
                       Search, Print, Undo, Redo, Cut, Copy, Paste, Delete };
Label{ Label::Options{ .icon = StockIcon::Info } }
```

底层是 `LoadIconW(nullptr, IDI_*)`，不需要外部资源文件。

### 6.6 Image 的两种数据源

```cpp
Image{ Image::Options{ .filePath = L"C:\\pic.png" } };   // 磁盘文件
Image{ Image::Options{ .resourceName = L"IDB_LOGO" } };  // 编译进 exe 的资源
```

两条路最终都进 `gdiImage`，但解码方式不同：

| 来源 | 走的路径 |
|---|---|
| `filePath` | `Gdiplus::Image::FromFile`，支持 PNG/JPEG/BMP/GIF/TIFF，**带 alpha** |
| `resourceName` | `detail::LoadBitmapResource` → `CreateDIBitmap` → `Gdiplus::Bitmap::FromHBITMAP`，**不带 alpha** |

`filePath` 优先：两者都设时用文件。

资源这条路有个必须注意的格式细节：**RT_BITMAP 资源不是 .bmp 文件**。
资源里存的是裸的 `BITMAPINFOHEADER`（+ 调色板）紧跟像素位，也就是 .bmp
文件在 14 字节 `BITMAPFILEHEADER` **之后**的部分。GDI+ 打不开这种无文件
头的形态，所以 SDK 自己按文件格式的定义把两半拼回去（补文件头、按
`biSize + 调色板` 算出 `bfOffBits`），再交给 `CreateDIBitmap`。

调色板大小不能写死：`biClrUsed` 非 0 时用它，否则 `biBitCount <= 8` 时
是 `2^biBitCount`，再否则为 0。头大小同理——旧资源可能是
`BITMAPCOREHEADER` 或 v4/v5 头。

`resourceName` 既可以写名字，也可以写**数字 ID 的十进制字符串**。
`FindResourceW` 靠**指针类型**区分名字和 ID，所以数字形式必须由 SDK
自己转成 `MAKEINTRESOURCEW`，否则会被当成字面量名字 `"1"` 去找。

`SetImageResource(name)` 会**立刻**加载。这一点重要：`OnCreate` 只跑
一次，如果 setter 只记下名字而不读资源，那它在活控件上就是个纯空操作
——记了名字、清掉了画面、资源永远不读。`SetImageResource(L"")` 则是
清空。

### 6.7 Win32 字符串与回调的生命周期约定

Win32 控件对「谁来持有这份数据」的处理并不统一。SDK 按下面三类处理，
所有控件都遵守同一套规则：

| 类型 | Win32 行为 | SDK 做法 |
|---|---|---|
| 消息参数里的字符串（`SetWindowText`、`CB_ADDSTRING`、`ListView_SetItemText`、`TCM_INSERTITEM` …） | 控件**复制**字符串 | 直接传 `c_str()`，调用后即可释放 |
| 工具栏按钮文字（`TBBUTTON::iString`） | 控件**保存指针**，不复制 | 用 `TB_ADDSTRING` 把文字交给工具栏自己的字符串池，按钮只存**索引** |
| 子类化（`SetWindowSubclass`） | 同一 `(窗口, subclassId)` 只保留一份 | 直接调用即可，重复安装是幂等的 |

工具栏这一条尤其关键：早期实现把按钮文字收进一个局部
`std::vector<std::wstring>`，再把 `c_str()` 塞进 `iString`。vector 扩容会
重新分配内存（早于它的按钮指针全部悬空），局部 vector 析构又让剩下的
指针全部悬空——结果是除了最后一个按钮，其余按钮都没有文字。现在统一
走 `TB_ADDSTRING`。

另外，工具栏按钮的命令 ID（`idCommand`）在插入时确定，之后**无法修改**
（`TB_SETBUTTONINFO` + `TBIF_COMMAND` 会被 comctl32 忽略）。而 SDK 的
`WM_COMMAND` 派发是靠 `idCommand - 3000` 反查按钮下标的，所以插入或删除
按钮后必须重建原生按钮，才能保证 ID 与模型一致。

---

## 7. 错误与断言

- SDK 内部 invariant 用 `assert` 检测。
- Release 构建（`-DNDEBUG`）下 assert 零开销，trace 日志也被整体编译掉。

---

## 8. 文件结构

```
gui_sdk/
├── DESIGN.md            # 本文件
├── README.md            # 使用说明
├── gui.hpp              # 公开 API + 全部实现（单文件，用户 include 这个）
├── gui.manifest         # ComCtl32 v6 + PerMonitorV2 DPI
├── gui.rc               # 把 manifest 编成 RT_MANIFEST 资源
├── embed_manifest.bat   # 把 manifest 注入已构建的 exe
└── tools/               # manifest 注入器 / 校验器
```

---

## 9. 编译

```powershell
g++ -std=c++20 -O2 -municode -mwindows app.cpp -o app.exe `
    -lcomctl32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lshlwapi `
    -luxtheme -lgdiplus -lole32 -luuid
```

- 编译器：MinGW-w64 GCC（MSVC 也可用，MSVC 走 `#pragma comment(lib, ...)`）。
- C++ 标准：构建脚本使用 **C++20**（`-std=c++20`）。
- `-municode -mwindows` 意味着入口点是 `wWinMain`。
- `UNICODE` / `_UNICODE` 由 `gui.hpp` 自己在 `<windows.h>` 之前定义——
  否则 `TOOLTIPS_CLASS` 之类宏展开成 `char*`，传给 `CreateWindowExW`
  直接编译失败。头文件不能要求使用者记得加 `-DUNICODE`。

### ComCtl32 v6

`SysIPAddress32`（IpAddress）、`SysLink`（Label 链接）、`SysPager`（Pager）
只在 **v6** 里存在。`InitCommonControlsEx` 的 `dwICC` 只决定注册**哪些**类，
不决定 comctl32 的**版本**——没有 manifest 声明 v6 依赖时，loader 会把
`comctl32.dll` 绑到 v5.81，这三个控件**静默消失**（不是崩溃）。

所以 exe 必须携带 `gui.manifest`。这是**构建期**的事：`windres -i gui.rc -o
gui_res.o` 之后把 `gui_res.o` 一起链接；或者对已经构建好的 exe 用
`embed_manifest.bat`。

---

## 10. 验证策略

- SDK 在 `-Wall -Wextra -Wshadow -Wsign-compare` 下是**零警告**的，
  回归会直接在构建时暴露。
- 头文件可以只用 `-fsyntax-only` 快速验证：

```powershell
g++ -std=c++20 -Wall -Wextra -fsyntax-only -I. your_app.cpp
```

- 改动涉及布局或控件生命周期时，用真实窗口跑一遍比读代码可靠：把控件树
  打印出来（`detail::TraceEnabled()`）比对 measure/arrange 的矩形，比
  注释更能说明问题。
- `run_probes.bat` 跑全部回归探针。探针分两类：

  * 纯逻辑探针（无窗口）：绑定/信号/排序/树操作等，直接调 SDK 的模型层。
  * 真窗口探针（`Application` + `window.show()`）：布局、原生控件交互、
    通知回声。**这类不能靠读代码验证**——原生控件的行为（statusbar
    自己贴底、listview 的通知突发、`TVM_SELECTITEM` 同步发通知）只能
    实测出来。

  * 边界值探针：针对「定长缓冲」类缺陷（§15）。这类缺陷只在超过阈值时
    出现，所以探针必须贴着阈值测（511 / 512 / 513），而不是只测一个
    「足够长」的值。`probe_treeview_long_label` 就是按这个形状写的。

  需要二进制输入的探针（`probe_image_resource`）额外链接 `windres`
  编出来的 `.res`，由脚本单独处理。

- **工具本身也要有回归**。`tools/embed_manifest.exe` 属于构建链，它写坏
  一版 PE 会让所有样例和探针一起失效，所以它有专门的探针
  `probe_manifest_inject`：链接一份具名 + 一份数字 ID 的 `RT_BITMAP`，
  再用 `FindResourceW`（而不是自己重写的解析器）确认注入 manifest 之后
  两份资源都还在、字节没变。脚本里连注两次，同时验证**幂等性**——注一次
  长一节是这条链最容易出现的退化。

## 11. 应用清单（manifest）注入

ComCtl32 v6 的类（`ReBarWindow32`、`SysIPAddress32`、`SysLink`、
`SysPager`）只存在于 v6 分支，而进程绑定哪一版 `comctl32.dll` 完全由
**嵌入 exe 清单**里的 `dependentAssembly` 决定。没有清单 = 静默退回
v5.81：控件变 Win95 灰、上述类根本不注册（`CreateWindowEx` 返回
NULL，且 `GetLastError` 往往还是 0）。

清单可以链接期注入（`windres gui.rc` 后一起链接），也可以后置注入
（`embed_manifest.bat`）。后置注入因为 GNU `objcopy` 无法重写 PE 资源
目录，由 `tools/embed_manifest.cpp` 自己做：解析 PE → 收集原有资源树
→ 替换 `RT_MANIFEST`/id 1 → 重建整个 `.rsrc` → 追加到文件尾并改节头。

重建资源树时有几个**必须**做对、错了就静默丢资源的点：

| 层 | 条目 `OffsetToData` 的含义 | 写错的后果 |
|---|---|---|
| 根（type 层） | `0x80000000 \| 子目录在本段内的偏移` | 资源全丢 |
| name 层 | 同上 | 资源全丢 |
| **language 层** | **`ResDataEntry` 在本段内的偏移** | 资源全丢 |
| `ResDataEntry::OffsetToData` | **镜像 RVA**（全树唯一的 RVA） | 资源全丢 |

两个曾经踩过的坑，现在都在代码里写明了：

1. **树只有三层**（type → name → language），
   language 条目**直接**指向 `ResDataEntry`。多插一层「language 目录」
   会让树变成四层，`objdump` 会报 `Corrupt .rsrc section detected!`，
   Windows 加载器则直接拒绝加载（*不是有效的 Win32 应用程序*）。
2. language 条目的偏移是**相对资源段起点**的，不是 RVA。早期版本按
   RVA 处理（还加了 `offset < secRva` 就 `continue` 的过滤），于是
   **一个叶子都收集不到**，重建出来的段里只剩新清单，exe 原有的图标、
   位图、版本信息全部消失。

具名资源（`PROBE_BMP BITMAP ...`）的 key 是**字符串**不是整数。把名字
哈希成假 ID 会让 `FindResourceW(L"PROBE_BMP", ...)` 永远找不到它——所以
`ResName` 保留 `named`/`id`/`str` 三元信息，名字原样写回。

重建后的段往哪写也不能随便：

- 每次都「追加到文件末尾」→ 重复注入会把文件撑到无穷大。
- 每次都「截断到最后一个节的 raw 末尾再写」→ MinGW 把 **COFF 符号表**
  放在节数据之后，COFF 头里的 `PointerToSymbolTable` 是绝对文件偏移，
  截在那里会让它以越界收场。此时 exe **照样能运行**（加载器不读 COFF
  符号表），但 `objdump`/`editbin` 一律报 *file format not recognized*。

所以只在「当前 `.rsrc` 的 raw 数据正好是文件尾部」（即本工具上一次的
输出形态）时原地回收，其它情况一律追加，中间夹着的符号表/调试信息
原样保留。这条已经进回归：探针跑完注入后额外用 `objdump -f` 验一遍
PE 头是否仍然完整。


## 12. 模型字段 ↔ 原生控件的单向回写

控件上的公开字段（`value`、`selectedIndex`、`visible`…）是 SDK 的**模型**。
模型要生效只有两条路：调用 setter，或者等下一次 OnSync 把它推给原生
控件。README 只对 `visible` 明说了「下次 sync 生效」，但这条对每个两
侧控件都成立（§3.6）。

于是 `OnSync` 有一个不能省的义务：**模型说什么，控件就得显示什么——两个方向都要**。
只写一个方向的 `OnSync` 会让模型的一半取值变成只写字段。

| 控件 | 曾经的写法 | 后果 |
|---|---|---|
| `DateTimePicker` | `if (value.wYear) SetSystemtime(...)` | 判断条件正是被清空的字段，`value = SYSTEMTIME{}` 永远推不下去；`Clear()` 只给控件发 `GDT_NONE` 却不改模型，下一次 sync 把旧日期写回来 |
| `MonthCalendar_` | `OnSync` 只调 `SyncPosAndEnable()`；`OnCreate` 只应用 range | `value` 从未进入控件，`Options{ .value = ... }` 是空操作，日历停在今天 |
| `Slider` / `Progress` | `OnSync` 只推位置，不推 range | `minValue` / `maxValue` 是只写字段：赋值后原生轨道还是旧范围。另外 `TBM_SETRANGE` / `PBM_SETRANGE` 是 **16 位**形式，范围超过 65535 会绕成负数——要用 `TBM_SETRANGEMIN`/`MAX` 和 `PBM_SETRANGE32` |
| `Checkbox` / `Radio` | `OnSync` 不推勾选状态 | `checked` / `checkState` 是只写字段：赋值后原生按钮不变。`Checkbox` 更糟——旧代码**先读回**再比较，那次赋值不是被忽略而是被**覆盖**掉 |
| `Image` | `OnSync` 只调 `SyncPosAndEnable()` | `filePath` / `resourceName` 是只写字段：赋值并 sync 之后画面还是空的 |
| `TabControl_` | `OnSync` 不推选中项 | `selectedIndex` 是只写字段：赋值后原生标签条不动，旧页的正文也还留在屏幕上 |
| `Animate_` | `OnCreate` 读一次 `filePath` | 换路径后控件还在放**旧**动画 |
| `Edit` | `OnSync` 只推 `text` | `placeholder` / `maxChars` / `readOnly` 是只写字段：赋值并 sync 之后提示横幅、原生长度上限、`ES_READONLY` 都不变 |
| `RichEdit_` | `OnSync` 只应用 `runs` | `text` 是只写字段：赋值后原生控件仍显示旧文本（`runs` 的应用又以文本长度为键，文本不推上去则格式也无从谈起） |
| `Slider` | `OnSync` 不推刻度频率 | `tickFreq` 是只写字段：赋值后原生轨道刻度密度不变（`TBM_GETTICFREQ` 不存在，所以要缓存已推的值来保持幂等） |
| `Progress` | `OnCreate` 只在创建时设一次 marquee | `marquee` / `marqueeMs` 是只写字段：赋值后动画不启动，样式位 `PBS_MARQUEE` 也没装上 |
| `IpAddress_` | `OnSync` 只调 `SyncPosAndEnable()` | 四个八位组从不进字段控件：模型是 `10.0.0.1`，第一个字段仍显示 `0` |
| `Statusbar_` | 分区文本只在 `OnCreate` 落一次 | `parts[i].text` 是只写字段：赋值后状态栏仍显示旧文本 |
| `GroupBox_` | 标题只在 `OnCreate` 落一次 | `title` 是只写字段：赋值后分组框标题不变 |
| `ComboBox_` / `ListBox_` / `ListView_` | `OnSync` 只推选中项，条目只在 `OnCreate` 落一次 | `items` 是只写字段：直接赋值后原生控件里一条都没有（`CB_GETCOUNT` / `LB_GETCOUNT` / `LVM_GETITEMCOUNT` 都是 0） |
| 各类控件的样式位 | `OnCreate` 把 `style` 拼好，之后再也不动 | `number` / `triState` / `primary` / `dropListOnly` / `multiSelect` / `noThumb` / `vertical` … 全是只写字段：赋值后原生控件的样式位不变（详见 §13.2） |

正确的形态是**读回再比**：

```cpp
SYSTEMTIME cur{};
SendMessageW(hwnd, MCM_GETCURSEL, 0, (LPARAM)&cur);
if (SameDay(cur, value)) return;      // 已经一致 → sync 幂等
SendMessageW(hwnd, MCM_SETCURSEL, 0, (LPARAM)&value);
```

三个要点：

1. **幂等**。无条件重推会让每次 layout 都滚回选中月、重建日期文本，
   和 `Hotkey` / `Slider` / `Progress` 里已经写明的那条代价一样。
   `Image` 的重推尤其贵——那是一次 PNG 解码。
2. **两个方向都覆盖**。清空（`SYSTEMTIME{}` / `-1`）和设置同样重要，
   守卫条件不能依赖「被清空的恰好是那个字段」。
3. **setter 要同步模型**。`Clear()` 这种只发原生消息不改字段的写法，
   在「`OnSync` 会重推模型」的前提下必然被回滚。

### 12.1 集合字段：整体重建会丢掉选中态

`items` 这类**集合**字段不能照搬标量字段的「读回再比」——它们是整张
列表，不是单个值。两条路可选：

- **整体重建**（`CB_RESETCONTENT` + 逐条 `CB_ADDSTRING`）：简单，但会
  把原生控件的当前选中项一并清掉。于是「模型说选中第 2 项」这条在重建
  之后就没有落地时机了——除非重建完再把模型的索引推回去。
- **原地比对**：读回原生控件的条目，和模型逐条比；相同的前缀和后缀
  原地不动，只把变了的那一段删掉重插。

`ComboBox_` / `ListBox_` / `ListView_` 走第二条。理由不只是省事：
重建会发出 `LVN_ITEMCHANGED`（ListView），通知处理会把「什么都没选中」
回写成模型——`RemoveRow` 早就为这一条踩过坑（它显式压掉了通知）。
原地比对把「重建」缩小成一次局部替换，选中态因此得以保留：
改一个靠前的条目、往列表尾部追加一条，都不会让光标跑掉。

这条有两个边界值得写下来：

- **空值是合法状态**。`placeholder` 清空、`selectedIndex = -1`、
  `marquee = false` 都得能推下去。守卫条件写成
  `if (!placeholder.empty())` 之类的形式，会让「关掉提示」永远无法表达。

### 12.2 集合字段：推送的触发条件是「模型变了」，不是「两边不一致」
上面那条「原地比对」有个陷阱，踩过一次。

比对的前提是**原生控件是模型的镜像**。它不是。有的 API **只改原生、
不改模型**，而且这是它们的**语义**：

| API | 改原生 | 改模型 | 语义 |
|---|---|---|---|
| `ComboBox_::Dir()` | 是 | 否 | 从磁盘填列表，`items` 保持为空 |
| `ListView_::SortItems()` | 是 | 否 | 按比较函数重排原生行，模型顺序不动 |

这两条都让「原生 ≠ 模型」成为**合法状态**。如果拿「两边不一致」
当作推送条件，那么每次 layout 都会：

- 把 `Dir()` 填进去的列表抹成空（`CB_GETCOUNT` 回到 0）；
- 把 `SortItems()` 排好的序撤销。

而且这种「不一致」每次 sync 都会被重新发现，于是**每帧重建一次**——
代价（闪烁、丢选中态）比不做还糟。

正确的触发条件是**「模型相对上次推送变了吗」**。所以每个控件留一份
快照（`itemsPushed_`），推送完就更新它：

```cpp
if (items != itemsPushed_) {     // 模型变了 → 推
    ...原地 diff...
    itemsPushed_ = items;        // 记下这次推的是什么
}
```

注意这份快照**不是**「原生控件的样子」。SDK 自己的 mutator
（`AddItem` / `InsertItem` / `RemoveItem` / `Clear`）**同时**改模型和
原生控件，所以它们之后模型和原生是一致的——快照过期了，下一次 sync
重新比对，判定为「相同」，什么也不做。效果是对的，但多了一次无用
的读回。要省掉它，可以给 mutator 也更新快照。

#### `ListView` 的行变窄：快照是唯一的证据

原生控件**不报告一行有几列**（没有 `LVM_GETSUBITEMCOUNT`）。所以
「这一行的第三列还留着旧文本」这件事，从原生侧**读不出来**——比对
只能看模型有的格子。一个从三格变两格的行，逐格比下来是「相同」的，
多出来的那一列旧内容就永远留在控件里。

证据只能来自模型侧：**这一行在上次推送时比现在宽**。快照正好有这个
信息，于是比对前先查一句：

```cpp
if (i < itemsPushed_.size() &&
    r.cells.size() < itemsPushed_[i].cells.size()) {
    same = false;      // 变窄了 → 这一行必须重建
}
```

代价是重建这一行（`DeleteItem` + 插入）会丢掉该行的其它状态——
目前 SDK 的行上除了单元格没有别的状态，所以这个代价是零。

### 12.3 互斥的控件：推模型时要把整个组一起推

`Radio` 组的互斥是**原生控件的行为**，而且只在**用户点击**时发生：

| 动作 | 同组的另一个 radio |
|---|---|
| 用户点击 | 原生自动取消选中（实测） |
| `BM_SETCHECK(BST_CHECKED)` | **不会**取消（实测）——两个按钮同时显示选中 |

所以「模型说 B 选中」要变成「屏幕上只有 B 选中」，SDK 得自己把同组的
其他 radio 的**原生状态**和**模型**一起清掉。`BM_SETCHECK` 不发
`BN_CLICKED`，因此这一步是静默的（§3.6：程序改动不发信号）。

反过来，**只有真正接管了选择权的那个 radio** 才能清同组。清除动作必须
跟着「这次真的推送了」走，否则会出现这样的死循环：

```
A 已选中；程序改选 B
  同步 A：模型和原生都是选中 → 什么也没推 → 但若此时清同组，就把 B 的模型清了
  同步 B：模型已经是 false → 什么也不推 → B 永远选不上
```

实测（修复前）：`ra->checked = true; sync;` 然后
`rb->checked = true; sync;` —— B 没有被选中。

### 12.4 「模型说选中」和「用户点了」是两回事

`Checkbox` 的 `OnSync` 既有推送（模型 → 控件）又有读回（控件 → 模型），
读回的那一步会把模型**归一到屏幕**。这意味着：

- 程序改了模型，sync 之后模型仍然是程序改的那个值（推送先把它写进控件，
  读回再读出同一个值）；
- 用户点了控件，`BN_CLICKED` 先把新状态写进模型，随后的 sync 读回同一个
  值，模型不变。

两种情况都不产生反馈回路，因为 `BM_SETCHECK` 不发 `BN_CLICKED`，而读回
只在状态**真的**变了时才回写绑定目标。

### 12.5 「同一个控件，两套消息」——多选日历是这一类的典型

`MonthCalendar` 的选区在**单选**和**多选**下要用**不同的消息**：

| | `MCM_GETCURSEL` / `MCM_SETCURSEL` | `MCM_GETSELRANGE` / `MCM_SETSELRANGE` |
|---|---|---|
| 单选 | 正常 | **返回 0（无效）** |
| 多选（`MCS_MULTISELECT`） | **恒失败 / 被静默忽略** | 正常 |

实测：

```text
多选日历：GETCURSEL 恒返回 0，SETCURSEL 写进去毫无反应；
          GETSELRANGE / SETSELRANGE 一切正常。
单选日历：GETCURSEL / SETCURSEL 正常；SETSELRANGE 返回 0。
```

用错消息的后果不是「报错了」，而是**静默地什么都不发生**：

- `OnCreate` 里发 `MCM_SETCURSEL` → 多选日历开出来是空的，
  `Options{ .value = 某天 }` 变成了空操作；
- `OnSync` 里用 `MCM_GETCURSEL` 读回再比较 → 永远读不到 →
  **提前 return** → `value` 从此再也不会推下去；
- `SetSelection()` 发 `MCM_SETCURSEL` → 多选模式下完全无效；
- `MCN_SELCHANGE` 时用 `MonthCal_GetCurSel` 回写模型 → `value` 被写成
  **全零**，用户刚点出来的选区从模型里消失了。

所以 `MonthCalendar_` 的读写必须**先看 `multiSelect`** 再选消息，
模型也要能表达一个**跨天**的区间：`value` 是起点，`valueEnd` 是终点
（单选模式下 `valueEnd` 恒等于 `value`）。

`MCM_SETSELRANGE` 的两个参数是**一对** `SYSTEMTIME`，而且两个 flag 是
**互斥**的：只发 `GDTR_MIN` 会**清掉上界**，只发 `GDTR_MAX` 会清掉下界，
两个都不发（flag 为 0）会**清掉整个区间**。所以「一端无界」必须用
「只发对应的那一个 flag」来表达，而不是发一个全零的 `SYSTEMTIME`——
后者让控件去 clamp 到 0 年，而 0 年是它表达不出来的。

### 12.6 不是所有控件的样式位都能事后改写

§13.2 说样式位可以事后改写，那句话有个前提：**控件得肯留下这个改动**。

实测三类控件，三种结果：

| 控件 | `SetWindowLongW` + `SWP_FRAMECHANGED` 之后 |
|---|---|
| `SCROLLBAR`（普通窗口类） | **留下**——`SBS_VERT` 改得动 |
| `PROGRESS_CLASS` / `TRACKBAR_CLASS` | **留下**——`PBS_VERTICAL` / `TBS_VERT` 改得动 |
| `SysDateTimePick32` / `SysMonthCal32` | **不留下**——控件在 `WM_STYLECHANGED` 里把自己的 style 重新写回去 |

前两类的行为位（方向）在 `OnSync` 里改写 style 就行。后两类的
**行为位**（`DTS_UPDOWN` / `DTS_SHOWNONE` / `DTS_RIGHTALIGN` /
`MCS_MULTISELECT`）只能**重建控件**——`detail::RecreateWidget`。

实测读回：

```text
SysMonthCal32：SetWindowLongW 之后 style 立刻变回原值，
                连 SWP_FRAMECHANGED 都拦不住。
ScrollBar   ：SetWindowLongW 之后 SBS_VERT 稳稳地留着。
```

### 12.7 「不是样式位」的东西不能靠改写 style 推

`Edit::spin` 不是样式位——它是一个**子窗口**（`UPDOWN_CLASS`）。所以
`spin = true` 之后光改 style 什么也不会发生，得**真的建那个子窗口**；
`spin = false` 之后也得**真的销毁它**。

`Edit::wantReturn`（`ES_WANTRETURN`）相反：它是纯**行为**位（Enter 是
插入换行还是触发默认按钮），不影响控件几何，所以可以事后改写。

而 `ES_MULTILINE` / `WS_VSCROLL` **不行**——它们改变控件的**高度**和
滚动条，改了以后控件得重新测量、重新布局。这两个（以及 `Label::link`，
它决定的是**窗口类**）是**创建期属性**，在文档里写明（§13.2）。

### 12.8 新建的原生窗口是一张白纸

`CreateWindowExW` 造出来的窗口**只有 Win32 自己知道的那点东西**：没有字体、
没有消息转发子类、没有 tooltip、没有拖放目标。这些是 `createAll` 在窗口
建好**之后**一条条补上去的。

所以**每一条绕过 `createAll` 新建窗口的路径，都得自己补一遍**：

| 路径 | 谁建的窗口 |
|---|---|
| `createAll` | 整棵树——字体、子类、tooltip、拖放都在这里 |
| `detail::RecreateWidget` | 重建的控件（`SysDateTimePick32` / `SysMonthCal32` / `SysPager`） |
| `detail::CreateSubtree` | 运行期替换的容器 body、运行期加的 rebar band |

漏掉的后果实测有两个：

```text
重建 DateTimePicker 之前：字体 = 窗口自己的字体
重建 DateTimePicker 之后：字体 = DEFAULT_GUI_FONT（系统 8pt _stock）

运行期替换 GroupBox 的 body：新 Label 的字体 = NULL（完全没有字体）
```

第二个更隐蔽：**布局是拿窗口自己的字体去量的**，所以新 body 的框和框里
的文字对不上——框是按 SDK 字体量的，文字却是用系统字体画的。

补的办法统一走 `Application::setupRecreatedWidget`：它按 §12.8 的清单
（字体、事件转发子类、tooltip、拖放）对**整棵子树**重新应用一遍，
和 `createAll` 做的是同一件事。

子树的**根**通常自己没有窗口（body 是 `VStack` 这种布局容器，它没有
HWND），所以窗口是**顺着后代**找到的：`GetAncestor(cw.hwnd, GA_ROOT)`。




## 13. 原生控件的「寻址方式」

Win32 控件经常用**命令 id**（command id）而不是**下标**来指认一个子项。
两者数值不同，把下标当 id 传过去，调用会静默地什么也没做。

| 消息 | 寻址方式 |
|---|---|
| `TB_ENABLEBUTTON` / `TB_HIDEBUTTON` / `TB_CHECKBUTTON` / `TB_PRESSBUTTON` / `TB_ISBUTTONCHECKED` | **命令 id** |
| `TB_GETSTYLE` | 下标 |
| `ListView_SetItemState` | 行号（`-1` = 全部行） |
| `Statusbar` 的 `SB_SETTEXT` | 部件下标（simple 模式下整条都是部件 0） |

SDK 自己分配的 id 段（Toolbar 3000+、MenuBar 5000+、Statusbar 100-200）
就是为了避开 0——而 0 恰好就是「第一个下标」。所以这两者**永远不相等**，
把下标当 id 传是必然错的。

Toolbar 是自己踩过的坑：`EnableButton(index, false)` 传的是下标，
控件按 id 找按钮，3000 段里没有 0 这个 id，于是**每一次调用都是空操作**。

还有一个更隐蔽的：状态位本身。真实的 Win32 值是

```text
TBSTATE_CHECKED 0x01   TBSTATE_PRESSED 0x02   TBSTATE_ENABLED 0x04
TBSTATE_HIDDEN  0x08   TBSTATE_INDETERMINATE 0x10
```

**没有「disabled」这个位**——禁用就是「`TBSTATE_ENABLED` 被清掉」。
SDK 自己定义了一个 `TBSTATE_DISABLED = 0x04`，而 0x04 正是 `TBSTATE_ENABLED`。
于是「禁用」分支等于往一个已经置上的位上再 OR 一次，**什么也没变**：
所有按钮都被创建成可用状态。

两条合起来的效果是：`EnableButton()` 看起来生效（因为 setter 同时改了模型），
但控件本身一直是可用的；等到下一次重建（插入/删除按钮）又被重新启用。

教训有两条：

1. **凡是「按 id 寻址」的消息，调用前先确认 id 和下标是不是同一个量纲。**
   两者只要不是同一个基准函数，调用就是静默失败。
2. **不要自己造 Win32 常量。** 缺的常量（MinGW 的 `<commctrl.h>` 确实缺 `TBSTATE_CHECKED`）可以补，但补的值
   必须和 Win32 一致；造出一个「看起来对但其实是另一个常量」的值，比缺一个常量危险得多——
   缺常量会编译报错，撞常量会静默出错。

### 13.1 MinGW 的常量不只是「缺」，它还会「错」

上面两条讲的是**缺常量**。还有一种更隐蔽的形态：**MinGW 声明了这个常量，
但值是错的**。

`LVS_CHECKBOXES` 就是这样：

| | 值 |
|---|---|
| 真实 Windows | `LVS_CHECKBOXES = 0x80` |
| MinGW `<commctrl.h>` | **没有这个常量**；0x80 被标成了 `LVS_NOLABELWRAP` |

SDK 于是自己补了一个 `#define LVS_CHECKBOXES 0x4`——而 **0x4 是
`LVS_SINGLESEL`**。

后果有两条，都不报错：

1. **`checkboxes = true` 什么也没做。** 那个位在创建时已经作为
   `LVS_SINGLESEL` 置上了，所以 OR 进去没有任何变化，控件从来不会出现
   复选框。
2. **任何重写窗口 style 的代码，只要掩码里带着 0x4，就会清掉单选位**，
   把列表控件变成多选。这会改变控件报告选中变化的方式——原生选中变化
   不再发信号，§3.6 的选择契约就破了。

真正的复选框功能其实一直在**扩展 style** 里（`LVS_EX_CHECKBOXES`，
值 0x4——注意它和错的那个 `LVS_CHECKBOXES` 完全是两回事）。修法是
**删掉那个错误的常量定义**，复选框统一走扩展 style：

```cpp
// 扩展 style 有专门的开关消息，不需要重写窗口 style
const DWORD curEx = ::SendMessageW(hwnd, LVM_GETEXTENDEDLISTVIEWSTYLE, 0, 0);
if (((curEx & LVS_EX_CHECKBOXES) != 0) != checkboxes) {
    ::SendMessageW(hwnd, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
        (LPARAM)(curEx ^ LVS_EX_CHECKBOXES));
}
```

教训再加一条：

3. **补常量的值要用运行时行为验证，不要凭印象。** 这次的值是查出来的，
   查法是「把候选值分别设上去，看控件的行为变不变」：0x80 让列表变成
   多选，说明它是 `LVS_SINGLESEL`；0x80 之外的位则什么也没变。
   **一个错误的常量值不会让程序崩溃，它只会让某个功能悄悄地不工作。**

### 13.2 样式位是「创建期属性」，但可以事后改写

样式位没有对应的消息，但也不是不能改——`SetWindowLong(GWL_STYLE)`
加上 `SWP_FRAMECHANGED` 就能改。SDK 里有一批字段正是在 `OnCreate`
里被写进 style 的，赋值给它们之后原本是**只写字段**：

| 控件 | 字段 |
|---|---|
| `Edit` | `number` / `password` / `lower` / `upper` |
| `Checkbox` | `triState` / `leftText` |
| `Radio` | `leftText` |
| `Button` | `primary` |
| `ComboBox_` | `dropListOnly` / `simple` |
| `ListBox_` | `multiSelect` |
| `ListView_` | `editable` |
| `TreeView_` | `editable` |
| `Slider` | `noThumb` / `ticks` / `ticksTop` / `ticksBottom` |
| `TabControl_` | `vertical` / `buttons` / `flatButtons` / `hotTrack` |
| `Label` | `frame*` / `align` |

改写样式位有两个坑：

- **类型位要整体替换，不能 OR 进去。** `BS_AUTO3STATE` 是 0x11，
  `BS_AUTOCHECKBOX` 是 0x03——两个位**重叠**，所以 `(style & 0x11) != 0`
  这个判断在普通复选框上也是成立的（0x03 & 0x11 = 0x01 ≠ 0），
  会给出**假的通过**。正确做法是把类型字段掩出来**精确比较**。
  `CBS_DROPDOWN` 是 0x02 而 `CBS_DROPDOWNLIST` 是 0x03——后者**包含**
  前者的位，同理。
- **掩码不能越界。** `CBS_AUTOHSCROLL` 是 0x40，在类型字段（低 2 位）
  之外；掩码写成 0x0F 就会把它清掉。

`TabControl_` 是唯一的例外：`SWP_FRAMECHANGED` 会让它重跑
`WM_NCCALCSIZE`，而 Windows 随后会**自动调整控件尺寸**去贴合标签条
（实测：从请求的 (0,45) 1240x687 跳到 (6,68) 551x373）。所以那里
只改 style 位、不带 `SWP_FRAMECHANGED`，改完再把布局给的矩形重新
断言一遍。

有些字段**不能**这样改，因为它们决定的是控件的**结构**而不是外观：
`ES_MULTILINE` / `WS_VSCROLL` 改变控件的高度和滚动条，
`Label.link` 决定用哪个**窗口类**（SysLink vs STATIC）——后者只能在
重建控件时换。这类字段保持「创建期属性」，并在文档里写明。


## 14. 消息参数的形状

`lParam` 指向的结构必须和消息文档要求的**完全一致**。Toolbar 的 `TB_SETROWS`：

```text
wParam = MAKELPARAM(rowCount, fResize)
lParam = pointer to a RECT (the toolbar's new bounding rectangle), or NULL
```

SDK 原来传的是 `(LPARAM)&rows`——一个 4 字节的 `int`。控件于是按 `RECT` 读 16 字节，
**越界读了栈上相邻的内存**，同时拿到一个垃圾矩形。

这类错误不一定会立刻崩：越界读到的往往还是合法的栈值，
所以症状是「行数偶尔不对」，而不是崩溃。

凡是 `lParam` 是「指向某个结构」的消息，传之前先确认结构的大小和字段。


## 15. 「读回来再比」必须读到全

控件的当前值要读回来做比较时，**读的长度必须是真的长度**。

`GetWindowTextW(hwnd, buf, n)` 的语义是：最多复制 `n` 个字符，**包含结尾的
NUL**。所以 `n = 512` 只能读到前 511 个字符，而且返回值就是 511——
调用方如果按「读满了 = 内容更长」来判断，就必须再读一次。

SDK 里 `Button` / `Label` / `Checkbox` / `Radio` 都用同一个 512 缓冲比较
标题：

```cpp
wchar_t buf[512]{};
GetWindowTextW(hwnd, buf, 512);
if (text != buf) SetWindowTextW(hwnd, text.c_str());
```

标题超过 511 个字符时，`buf` 永远只是前 511 个字符，
`text != buf` **永远成立**——于是每一次 sync 都会重写一次标题。
而重写标题不是免费的：`SetWindowTextW` 会 invalidate 旧标题的墨迹矩形，
这正是 §4 那个「标签中间有个洞」要避开的事。所以一个长标题的按钮，
每次布局、每次缩放、每次 DPI 变化都会重画一次。

正确形态是先问长度再分配：

```cpp
inline std::wstring WindowCaption(HWND h) {
    const int len = ::GetWindowTextLengthW(h);
    if (len <= 0) return {};
    std::wstring s((size_t)len + 1, L'\0');
    const int got = ::GetWindowTextW(h, &s[0], (int)s.size());
    if (got <= 0) return {};
    s.resize((size_t)got);
    return s;
}
```

同一条规则还适用于所有「读进定长缓冲」的路径：

- `LVM_GETITEMTEXTW` 没有长度查询消息，只能**读满即视为截断、扩容重读**
  （`FindRowInColumn` 原来用 512 缓冲，超过 511 字符的单元格找不到）；
- `LB_GETTEXT` / `CB_GETLBTEXT` 同样没有长度参数，但有配套的
  `LB_GETTEXTLEN` / `CB_GETLBTEXTLEN`，先用它们定尺寸；
- `TVM_GETITEM` **连长度消息都没有**，所以唯一可用的信号就是读本身：
  读回来正好填满缓冲区，说明可能被截断，必须扩容重读。
  `TVN_ENDLABELEDIT` 的回写就走这条路（`detail::ReadTreeItemText`），
  否则重命名一个超过 511 字符的节点，模型里会留下一个被截断的字符串；
- `DragQueryFileW` 有同样的形状：先用一个空指针问长度，再用那个长度分配。
  原来用 `MAX_PATH` 缓冲，路径一长就**整条消失**（调用失败，
  `if` 体不执行，handler 收到的是一份更短的列表，且没有任何报错）。

**凡是定长缓冲，容量必须是「最坏情况」而不是「典型情况」。**
典型情况不会出错，所以这类缺陷在测试里根本看不见。

### 15.1 截断是静默的

截断不会报错——它只是让**模型里存的值和用户输入的值不一样**。这类缺陷
有两个特征，使得它只能靠「边界值探针」发现：

| 特征 | 后果 |
|---|---|
| 只在超过阈值时出现 | 用短名字测试永远看不到 |
| 读回来的值**看起来是对的** | 前缀完全匹配，肉眼扫过去看不出问题 |

所以凡是修「定长缓冲」这类缺陷，探针必须**贴着阈值**测：511 / 512 / 513，
而不是只测一个「足够长」的值。`probe_treeview_long_label` 就是这么写的——
它同时覆盖 800 字符（远超阈值）、511/512/513（阈值两侧）和 1024。

还有一个反向陷阱：**空值不等于读取失败**。用户把标签清空时，提交的
就是空字符串，那必须像别的编辑一样进模型。读回的辅助函数因此返回
`bool`（读成功没有）而不是用空串表示失败——否则「清空」这个编辑会被
当成「没读到」而丢掉。
