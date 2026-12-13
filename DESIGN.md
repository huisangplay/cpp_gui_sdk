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
  `visible` / `enabled` / `acceptFiles` 一起推给两个窗口。
  可见性**不缓存**：函数读回原生 style word 来判断窗口当前是不是显示的
  （缓存会过期，而过期的可见性缓存会让窗口**永久**停在错误的状态上——
  见 [§16.41](#16411-wm_setredraw-true-会把隐藏窗口重新显示出来)）。
  `enabled` **同样不缓存**：`SBM_SETSCROLLINFO` 会清掉控件自己的
  `WS_DISABLED`，所以禁用状态也会被**永久**丢弃——
  见 [§16.43](#16413-sbm_setscrollinfo-会把控件重新启用)。
  只有 `acceptFiles` 走缓存，因为没有别处会偷偷改它。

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

### 2.20 布局优化与美观性

布局系统的性能和视觉质量直接影响用户体验。SDK 在以下几个方面进行了优化和改进：

**（一）布局常数的精心调校。**

- `kGroupBoxSideInset` = 10 DIP（从 8→10）：为容器提供更好的呼吸空间
- `kTabBodyInset*` = {10, 32, 10, 10} DIP（从 {8, 32, 8, 8}）：左右对称，视觉更平衡
- `kGroupBoxChrome` = 34 DIP（从 32→34）：为底部内边距增加到 10 DIP，保持一致性

这些调整在 96 DPI 参考标准下进行，确保在所有 DPI 缩放级别都保持一致的视觉效果。

**（二）Baseline 对齐的缩放优化。**

在 `HStack::OnArrange` 中，baseline 对齐需要频繁调用 `detail::Scale()`。为避免重复
函数调用的开销，优化将 scale 因子缓存到局部变量中。在拥有许多子控件的行中，这可
节省显著的计算量。

```cpp
const double scale = detail::Scale();  // 缓存一次
// ... 在 baseline 计算循环中重复使用 scale
```

**（三）DIP ↔ 像素转换的一致性。**

布局坐标始终在 DIP（设备独立像素）中进行，只在 `SetWindowPosDip()` 时转换为物理
像素一次。这样做的好处是：

- 布局代码保持简洁，不混入 DPI 运算
- 跨 DPI 移动窗口时只需改变 scale，不需重新计算布局
- 文本测量和控件测量使用同一个坐标系，不产生不一致

**（四）容器内容的精确布局。**

GroupBox、TabControl 等容器的正文（body）布局在两个关键点进行测量：

1. 容器的 `OnMeasure` 中（计算偏好尺寸）
2. 容器安排后的 `layoutRoot` 任务中（使用最终的容器边界）

这样确保正文总是相对于它将被放置的确切位置进行测量，避免了一帧的延迟和尺寸不匹配。

**（五）缩放感知的文本度量。**

每个窗口在自己所在显示器的 DPI 下创建字体，并使用该字体进行文本测量。测量结果缓存
在线程局部存储中，避免重复测量同一个字符串——对于布局密集的界面，这可提升显著的
性能。

---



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

被调用的可调用对象会先**复制到局部变量**再调用。这一点不是可有可无的：
直接写 `handlers[i](ev)` 会留下两条跑飞路径——

- handler 在分发中调用 `disconnect()`：`handlers.clear()` **销毁了栈上正在
  执行的那个 `std::function`**，调用随即在已销毁的对象上继续；
- handler 在分发中调用 `connect()`：`emplace_back()` 可能 **reallocate**
  vector，循环正在调用的那个 `std::function` 引用随之悬垂。

两者都是未定义行为，且在普通运行下不可见。复制之后调用的是局部的副本，
handler 无论怎么改 signal 都不会伤到正在执行的帧。开销也基本为零：handler
通常只捕获一两个指针，落在 `std::function` 的小对象缓冲里，不额外分配。

`Observable::notify` 面对同样的滥用，采取的是整表快照（每次分发一次分配）；
这里的局部副本严格更便宜。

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

**陈旧下标会被钳掉。** 条目列表（`items` / `tabs`）是 **public** 的，
调用方可以整个换掉，让模型里的下标变成**陈旧**的——指着一条已经不
存在的行。sync pass 会把陈旧下标钳成「无选中」，模型和原生控件两边
都跟着变：

```
3 项、模型选中第 1 行 → items 换成 1 项
    修复前：原生选中项 = 1（一条不存在的行！）
    修复后：原生选中项 = -1，模型 = -1
```

`ListBox` / `ListView` / `ComboBox` 三处以前都有这个缺陷。

**绑定模型不会被钳位改写。** 模型说"第 1 行"而条目还没到（或者刚被
换掉了），那是绑定承诺的**推迟**语义——模型保住自己的下标，控件显示
「无选中」，等条目回来再套用。所以钳位只动控件的字段，不动绑定的
`Observable`。

#### 写入选中项

用 `SetSelectedIndex(i)`：

- `i == -1` 表示**清除**选中；
- 越界的 `i` 一律视为「无选中」（模型不会指向不存在的行）；
- 越界的 `i` **不会**进入原生控件。

`TabControl` 的 `SetSelectedIndex(-1)` 以前是**空操作**——旧代码是
`if (i >= 0 && i < tabs.size())`，`-1` 直接被跳过，"清除选中"什么也没做。
现在它会真的清除：`selectedIndex` 变成 `-1`，所有 tab 的正文都隐藏
（没有一个是"当前页"），原生标签条停在原处不动——因为 Win32 的标签条
**没有**"没有选中项"这个状态，`TCM_SETCURSEL(-1)` 会被控件拒绝。

`TabControl` 的 sync pass 里对下标的钳位也从 `std::clamp(i, 0, n-1)`
改成了只钳**非负**下标。旧的钳位会把 `-1` 重新钳回 `0`，于是"清除
选中"会被下一次 sync 撤销。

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

轨道的分配顺序**行列完全对称**，而且这个顺序是有讲究的：

1. `Fixed` 轨道先按字面值分配；总和超出可用空间时**按比例缩放**；
2. `Percent` 轨道拿 `Fixed` 之后**剩下的**空间；
3. `Auto` / `Fill` 轨道瓜分再剩下的空间（`Fill` 按乘数加权，
   `Auto` 只吃自己的内容高度）。

这个顺序以前在**行**这一侧是错的：

| 问题 | 后果 |
|---|---|
| 行侧的 `Fixed` 判断写成了 `!= GridUnit::Fixed` | 被缩放的是 **Auto/Fill 行**，钉死的行反而纹丝不动——内容被压扁，固定轨道不固定 |
| 行侧**根本没有** `Percent` 分支 | `Percent` 行的轨道停在 0，整行不可见，而且**不报任何错**（列侧是支持的） |
| 缩放后用 `totalFixed -= 缩放后的值` 维护合计 | 合计变成了一个既不是原值也不是缩放值的数，「还剩多少空间」由此算错，`Fill` 轨道拿到了多余高度。列侧有同样的毛病 |

缩放后的合计现在用**缩放后的总和替换**（而不是减掉），行列两侧一致。
`Percent` 行则按列侧完全相同的算法实现，轨道不再被静默丢弃。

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

### 4.2.0.5 行高与同类控件的一致性

同一行里的控件要**一样高**，否则这一行看起来是参差不齐的。这条规则以前
是**三套互不相干的数字**：

| 控件 | 曾经的行高 |
|---|---|
| `Label` / `Checkbox` / `Radio` | 固定 `20.0`（`detail::kTextRowHeight`） |
| `Edit` / `ComboBox_` | `rowHeight - 2.0` |
| `Hotkey` / `DateTimePicker` / `IpAddress_` | 固定 `22.0` |

所以密度设置（Compact / Comfortable / Spacious）只对**一部分**控件生效，
其余的纹丝不动；而且同一行里 Label（20）和 Edit（22）的高度本身就不一样。

现在行高只有**两个**具名来源，都**跟随密度**：

| 来源 | 值 | 用它的控件 |
|---|---|---|
| `detail::TextRowHeightDip()` | `rowHeight - 4` | `Label` / `Checkbox` / `Radio` |
| `detail::FieldRowHeightDip()` | `rowHeight - 2` | `Edit` / `ComboBox_` / `Hotkey` / `DateTimePicker` / `IpAddress_` |

字段行比文字行**矮 2 DIP 是故意的**：原生 edit 控件画的 3D 边框会比它的
文字上下各多出一两个像素，把这点余量给它，行才显得齐，而不是输入框从
行里戳出来。

同类的控件也共用同一个尺寸规则，不再各写各的：

| 家族 | 规则 | 具名常量 |
|---|---|---|
| 列表（`ListBox_` / `ListView_` / `TreeView_`） | 高度是列表宽度的比例 | `detail::kListHeightRatio` / `kListBoxWidthRatio` |
| 条状控件（`Slider` / `Progress` / `Scrollbar_`） | 厚度 + 长度，方向决定哪个是哪个 | `detail::kBarThicknessDip` / `kBarLengthRatio` |
| 覆盖层（`Toolbar_` / `Statusbar_` / `Rebar_` / `Pager_`） | 最小宽度 | `detail::kOverlayMinWidth` |

`TreeView_` 的测量以前会被**无条件裁剪**到被提供的盒子，而 `ListView_` /
`ListBox_` 不会——同一族的三个控件对同一个 `listWidth` 有三种规则。现在
三者一致：测量值就是控件的自然尺寸，不裁剪。

### 4.2.1 同行控件的基线对齐

一行控件要对齐，靠的是**文字基线**（baseline），不是盒子边缘。

原生控件类对「自己的文字画在盒子的哪个位置」**没有共识**：

| 原生类 | 文字基线（相对自己盒顶，物理像素） |
|---|---|
| `STATIC`（`Label`） | `ascent` |
| `EDIT`（`Edit`） | `inset + ascent + 1` |
| `BUTTON`（`Button`/`Checkbox`/`Radio`） | `(boxH - band) / 2 + ascent` |
| `COMBOBOX`（`ComboBox_`） | 见下 |

- `inset` 是 sunken frame 把 client 区推下来的距离（每个 DPI 下都是**物理
  像素**，不是 DIP）。
- `band` 是被居中的那一条文字带的高度。它是**行高 + 1**，不是行高。
  实测 5 种字号 × 5 种盒高共 25 个点（`tools/probe_font_band_final.cpp`）：

  | 字号 | `tmHeight` | 实测 band |
  |---|---|---|
  | 8pt | 32 | 33 |
  | 9pt | 37 | 38 |
  | 10pt | 41 | 42 |
  | 12pt | 48 | 49 |
  | 16pt | 65 | 66 |

  用 `tmHeight` 会让基线**每次都差 1 像素**——正是基线对齐要消除的那类
  半像素错位。

**ComboBox 的两种原生模式画文字的位置不同**，所以它的基线分两种：

| 模式 | 文字在哪 | 基线 |
|---|---|---|
| `CBS_DROPDOWN`（SDK 默认） | **子 EDIT 窗口**里 | `childTop + ascent` |
| `CBS_DROPDOWNLIST` | 控件自己画在 field 区 | `childTop + fieldTop + (fieldH - itemH) / 2 + ascent` |

`childTop` / `fieldTop` / `fieldH` 来自 `GetComboBoxInfo`，
`itemH` 来自 `CB_GETITEMHEIGHT`——都从控件**读**出来，不写死。

**接口**：`Widget::TextBaselineOffset(int boxHeightPx)` 返回从盒子顶部到
自己文字基线的距离（物理像素），画不出单行文字的控件返回 `-1`。

`boxHeightPx` 是**即将分配给它的**盒高，**必须传进来**：父容器是在
arrange 子控件**之前**问基线的，那时 `bounds_` 还是**上一帧**的盒子
（第一帧更是 `{0,0,0,0}`）。凡是「基线随盒高变化」的控件（所有居中类）
都会因此按错误的盒高对齐。

**`HStack` / 换行的 `HStack` / `Grid` 的每一行**都做基线对齐：取该行所有
可见子控件基线的**最大值**作为整行的基线，基线偏上的控件往下挪。挪动的
距离会**夹住**，保证控件不会溢出容器（一个已经顶到行底的控件不能再往下）。

`HStack` 自己的 `align`（`Center` / `Right`）仍然生效——基线对齐是**叠加**
在它之上的，行保留自己的对齐方式，文字另外共享一条基线。

`Grid` 的每一行**各自**有一条基线（行高是该行最高的子控件决定的）。

实测（`tools/probe_row_align_final.cpp`）：一行里放 `Label` / `Edit` /
`Button` / `Checkbox` / `Radio`，五者的基线差 **0 像素**。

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
`ApplyVisible(containerVisible_)`——**不是** `ApplyVisible(true)`。原因是
`containerVisible_` 记着容器最后一次的意见（这个页选中了吗）；传 `true`
会把隐藏页的内容和滚动条重新显示出来。

顺序上不冲突：`ScrollView::OnSync` 先按容器记录的值应用可见性，随后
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

### 4.11 Label 的换行

Win32 的 `STATIC` 控件**不会自动换行**：它把整串文字放进**一次**
`DrawText`，放不下的部分直接裁掉。这不是"没开某个样式"——实测里同
一段长文本在宽盒子和窄盒子里画出来的**文字行数完全一样**，都是一行。
`SS_EDITCONTROL` 也一样不换行。

所以 `wrap = true` 的做法是：**SDK 自己断行**，把断好的文本（行间用
`\r\n`）推给控件。`STATIC` 把显式的 `\r\n` 当作换行——这一点也是实测
确认的（给它 `"AAA\r\nBBB"`，它画出两行文字）。

这样做的收益是：原生控件已经在做的那些事**全部照旧**——图标、边框样式、
对齐、超链接的点击行为。换成 owner-draw 就要把这些**重新实现一遍**，
而且 owner-draw 还得自己擦背景、自己处理字体、自己响应 DPI 变化。

**宽度从哪来。** 断行宽度取 `fixedWidth`，没有就取布局**递给**这个控件的
宽度（`available.w`）。递过来的宽度就是父容器的内容盒宽度——measure
pass 会先减掉父容器的 padding 再往下传（见 `VStack::OnMeasure`），所以
它正好等于这个控件最终会被摆进去的宽度。

如果不用这个宽度，标签就会按**上一次**布局给它的宽度断行，窗口一改
大小，文字还留在旧的断点上：高度和盒子对不上，要么最后一行被裁掉，要么
下面多出一段空白。

**measure 和 sync 必须用同一个宽度。** 高度是 measure pass 算出来的，
而断好的文本是 `OnSync` 推给控件的（`OnSync` 在 arrange 之后跑）。如果
两处用的宽度不同，标签声称的高度就和它自己的文字对不上了。所以 measure
pass 把用过的宽度记在 `wrapWidth_` 里，`OnSync` 按**同一个**宽度断行。

这跟 Grid 的轨道尺寸、栈的子控件尺寸是同一条规则：**一次解析，两个
pass 共读**，这样两个 pass 就不可能描述出两个不同的布局。

**断行算法。** 贪心，跟 CSS 的默认行为一致：一行能放下几个词就放几个，
放不下就在词前断。单个词比整行还宽时按字符断——调用方要的是硬上限，
丢掉这个词和让它溢出都是错的。源文本里的 `\r\n` 是**硬换行**，永远保留。

**`link` 的例外。** `SysLink` 把文本当 HTML 解析，锚文本里的 `\r\n`
会破坏标记而不是多出一行。所以带 `link` 的标签不参与换行，它始终是
一行——和 `wrap` 出现之前的行为一样。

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

// 在构造表达式里直接绑定
v->Add(Label{ Label::Options{ .text = L"ignored", .bindText = &name } });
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

**每个能显示模型的控件都带同名的成员。** `Label` / `Button` / `Edit` /
`ComboBox` 是 `bindText`，其余带值的控件是 `bindValue`。这不是巧合：调用方因此可以**对所有控件写同一份代码**，
一个通用的辅助函数也能给任何一个控件绑上模型，而不必关心手里拿的是
哪种控件。`Label` 之前**没有**这个成员，只有 `Edit` / `Button` 有——那是
API 的不一致，现在补齐了。

`Label` 是**只读镜像**：它显示模型，但永远不往回写，因为它没有用户
输入。其余都是双向的——控件把用户的操作写回模型。

完整的对照表：

| 控件 | 成员 | 模型类型 | 绑定的值 |
|---|---|---|---|
| `Label` | `bindText` | `Observable<std::wstring>` | 标题文字 |
| `Button` | `bindText` | `Observable<std::wstring>` | 标题文字 |
| `Edit` | `bindText` | `Observable<std::wstring>` | 文本 |
| `RichEdit` | `bindText` | `Observable<std::wstring>` | 文本 |
| `ComboBox` | `bindText` | `Observable<std::wstring>` | 选中项的文字 |
| `Checkbox` | `bindValue` | `Observable<bool>` | 勾选状态 |
| `Radio` | `bindValue` | `Observable<bool>` | 勾选状态 |
| `Slider` | `bindValue` | `Observable<int>` | 位置 |
| `Scrollbar` | `bindValue` | `Observable<int>` | 位置 |
| `Progress` | `bindValue` | `Observable<int>` | 数值 |
| `ListBox` | `bindValue` | `Observable<int>` | 选中项下标 |
| `ListView` | `bindValue` | `Observable<int>` | 选中行下标 |
| `TabControl` | `bindValue` | `Observable<int>` | 选中标签下标 |
| `TreeView` | `bindValue` | `Observable<std::wstring>` | 选中节点的**路径** |
| `DateTime` | `bindValue` | `Observable<std::wstring>` | 日期，`"2026-10-30"` |
| `MonthCalendar` | `bindValue` | `Observable<std::wstring>` | 日期，`"2026-10-30"` |
| `Hotkey` | `bindValue` | `Observable<std::wstring>` | 组合键，`"Ctrl+Shift+S"` |
| `IpAddress` | `bindValue` | `Observable<std::wstring>` | 地址，`"192.168.0.1"` |

**不是纯文本的值，绑定成文本。** 四个控件的值的天然类型是 Windows 类型
（`SYSTEMTIME`、四个字节、修饰符字 + 虚拟键码）。它们绑定的是
`Observable<std::wstring>`，而**文本格式由 SDK 统一规定**，这样同一个
通用辅助函数才处理得了它们——各控件各定一套格式的话，通用代码就无从
下手了：

| 控件 | 文本格式 | 空串表示 |
|---|---|---|
| `DateTime`（日期） | `"2026-10-30"` | 无日期 |
| `DateTime`（日期时间） | `"2026-10-30 15:04"` | 无日期 |
| `MonthCalendar` | `"2026-10-30"`；多选区间为 `"2026-10-30 .. 2026-11-05"` | 无选择 |
| `Hotkey` | `"Ctrl+Shift+S"` | 无热键 |
| `IpAddress` | `"192.168.0.1"` | — |

热键的修饰符**顺序固定**（Ctrl、Alt、Shift、Win），所以同一个组合永远
产生同一个字符串。

**文本解析是严格的：整串必须被消费掉。** IP 地址的解析以前用
`swscanf(L"%u.%u.%u.%u")`，而 `swscanf` 在**四个转换都成功**时就返回
4，不管后面还剩什么。于是 `"1.2.3.4x"` 和 `"1.2.3.4.5"` 都会被接受，
地址被悄悄截断。现在改成手工扫描：四段、每段一到三位数字、每段不超过
255、**后面不许再有任何东西**。

**`TreeView` 绑的是路径，不是下标。** 节点的下标（DFS 序）会随着兄弟
节点的增删而变，**路径**不会——路径是节点标签用 `/` 串起来的结果，
例如 `"Documents/report.docx"`。所以 `TreeView` 绑路径，这样一棵绑定的
树在结构变化后依然指向同一个节点。

**等对象的选中项。** `ListBox` / `ListView` / `TabControl` 绑的是**下标**，
而下标只有在对象存在之后才有意义。如果模型说"第 2 行"而此时列表还是
空的，这个选中项是**推迟**的——等对象到达时立刻套用，而不是丢掉。

**模型的值压过字面量。** 控件一旦被绑定，内容就归模型管，`Options` 里
的字面量 `text` 不再生效。绑定由构造函数建立，所以控件从存在的第一刻
起显示的就是模型的**当前值**，不存在"先显示字面量再跳到模型"的窗口。

**程序改动也回写模型。** 绑定的模型**拥有**这个值，所以谁改的值都要
通知模型——用户在控件里操作，**和**代码里调用 setter：

```cpp
slider->SetValue(42);     // 模型里的 Observable<int> 也变成 42
checkbox->SetChecked(true);
listBox->SetSelectedIndex(2);
```

这条规则以前只有 `Progress` 遵守，`Slider` / `Checkbox` / `Radio` /
`Scrollbar` / `DateTime` / `Hotkey` / `IpAddress` / `ListBox` /
`ListView` / `TabControl` / `TreeView` / `MonthCalendar` 的 setter 都是
**只写控件不回写模型**——于是代码里改一下控件，模型立刻变成陈旧值，
两边对不上。现在所有带值的控件都遵守同一条规则。

回写用的是 `set_if_different` 而不是 `set`：**值没有真的动**时不通知
任何观察者。（`Slider` 尤其重要——松手时 Win32 会同时发
`SB_THUMBPOSITION` 和 `SB_ENDSCROLL` 两条通知，用 `set` 的话一次拖拽
会让模型收到两次通知。）

**通用改值入口：`Widget::SetValue`。** 上面的 setter 名字是**精确**的
（`SetText` / `SetChecked` / `SetSelectedIndex` / `SetValue(int)`），它们
原样保留。但只拿着一个 `Widget*` 的调用方（通用辅助函数、控件表、表驱动
的表单）改不了值——除非它先知道手里是哪个控件。

所以每个带值的控件都响应**同一组**重载（§17.5）：

```cpp
widget->SetValue(L"Ada Lovelace");   // 文本
widget->SetValue(42);                // 数字或下标
widget->SetValue(true);              // 开关
```

**没有**这种值的控件**忽略**这次调用——是空操作，不是错误。

`Label` 是**只读镜像**，不参与这条规则：它显示模型，但永远不往回写，
因为它没有用户输入。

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

#### 12.1.1 改集合会**移动**选中项，所以模型也得跟着动

`items` 变短或变长时，选中项的**下标**会跟着挪。SDK 给
`ListBox_` / `ListView_` / `ComboBox_` 都提供了改集合的方法，而它们
都要重算 `selectedIndex`：

| 操作 | 下标怎么变 |
|---|---|
| `InsertItem(i, s)` | `i` 及其之后的条目整体后移，选中项若在 `i` 之后则 `+1` |
| `RemoveItem(i)` | `i` 之后的条目整体前移，选中项若在 `i` 之后则 `-1`；选中项**本身**被删时，位置不动，指向滑上来的邻居 |
| `Clear()` | 没有条目了，选中项变成 `-1` |

这些方法原来只改了 `selectedIndex` **字段**，没动**绑定模型**——于是
模型停在旧下标，下一次 sync 把旧下标推回控件，调用方刚做的改动被撤销：

```text
lb.SetSelectedIndex(2);        // model = 2
lb.InsertItem(0, L"new");      // 选中项滑到 3
  lb.selectedIndex == 3   但   model == 2    // 落后了
```

规则和 §12 是同一条：**绑定模型拥有这个值**，所以凡是动了这个值的
地方都要回写。`ComboBox_` 绑定的是**文本**而不是下标，回写时要写
「当前选中项的文本」，清空时写空串。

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

#### 12.3.1 组的边界不能只靠原生窗口找

清同组需要知道「同组有哪些 radio」。找法有两种：

- 走**原生子窗口**：`GetWindow(parentHwnd, GW_CHILD)` 逐个查。
- 走**控件树**：父控件的 `children` 向量。

只用原生窗口是不够的：`parentHwnd` 是 `OnCreate` 才写上的，**窗口还没
创建时它还是 null**，于是清同组直接返回——组根本不互斥：

```text
Radio a(...), b(...);   // 还没创建
a.SetChecked(true);  b.SetChecked(true);
a.checked == true    b.checked == true    // 两个都选中
```

这不只影响「用户先建好再改值」。SDK 自己的构造路径就是**先建控件、
再绑定、再把模型的值应用上去**——全都发生在窗口存在之前。所以一个按
模型设置初始选中项的应用，最后整组的 radio 都是选中的。

修法是**两条路都走**：控件树负责定组（它就是应用自己搭的那份列表，
窗口不存在时也在），原生窗口只负责把清掉的状态推回控件。为此
`Widget` 多了一个 `parentWidget_` 字段，在 `Add` / `AddOne` 时记下
父控件。

#### 12.3.2 清同组要连**模型**一起清

清同组原来只改兄弟的 `checked` **字段**，没动它们的 `bindValue`：

```text
先点 B，再点 A
  a.checked == true   b.checked == false   // 屏幕：一个选中
  a.model   == true   b.model   == true    // 模型：两个都选中
```

绑定模型是**拥有**这个值的，所以清掉 radio 就要清掉它的模型——和
`Slider::SetValue` 是同一条规则（§12）。这一条同样适用于**程序改动**
的路径：`SetChecked(true)` 过去根本不调清同组，所以两个 radio 的字段
会同时为 true。

现在两条路径共用一个实现：点击走 `SetChecked(true)`，程序改动也走
`SetChecked(true)`，互斥规则只有一份。

#### 12.3.3 组的边界：模型规则和原生规则必须一致

组有两个实现：**模型侧**（`Radio::ClearSiblingsInGroup` /
`Radio::IsGroupStart` 读 `groupStart` 字段）和**原生侧**（Win32 按
`WS_GROUP` **样式位**分组）。两边对「组从哪儿开始、到哪儿结束」的理解
必须完全一样，否则屏幕和模型会各说各话。

模型侧的规则是：

> 带 `groupStart` 的 radio 开始一个新组，组一直延伸到**下一个**带
> `groupStart` 的 radio；一段完全没有 `groupStart` 的 radio 是**一个**
> 隐式组。

原生侧原本只在 `groupStart` 为真的 radio 上设 `WS_GROUP`。实测（4 个
radio，穷举 16 种 `WS_GROUP` 位组合，逐对点击测出原生分组，再和模型分组
比对）：

| `WS_GROUP` 位 | 原生分组 | 模型分组 | |
|---|---|---|---|
| `0000` | AAAA | AAAA | 一致 |
| `0100` | AAAA | ABBB | **不一致** |
| `0010` | AAAA | AABB | **不一致** |
| `0110` | ABAA | ABCC | **不一致** |
| `0001` | AAAA | AAAB | **不一致** |
| `0101` | ABBA | ABBC | **不一致** |
| `0011` | AABA | AABC | **不一致** |
| `0111` | ABCA | ABCD | **不一致** |
| `1100` | ABBB | ABBB | 一致 |
| `1010` | AABB | AABB | 一致 |
| `1110` | ABCC | ABCC | 一致 |
| `1111` | ABCD | ABCD | 一致 |

**所有不一致的组合都有一个共同点：第 0 个 radio 没有 `WS_GROUP`。**
Win32 在这种情况下不会把第一组**封口**——第 0 个 radio 落进了最后一个
带 `WS_GROUP` 的 radio 所在的组，而模型认为它自己独立成组。于是：

```text
Radio A, B(groupStart), C
  点 A，再点 B
    模型：A 和 B 不同组 → A 保持选中
    屏幕：A 和 B 同组   → A 被清掉
```

修法是**把 `WS_GROUP` 设在模型的组起始 radio 上**，而不是只设在声明了
`groupStart` 的那些 radio 上。模型侧的组起始在没有更早的 `groupStart` 时
就是这一段 radio 的**第一个**，所以补上这个位之后，16 种组合里原生分组
和模型分组**全部相等**（`0000 → AAAA`、`0100 → ABBB`、`0110 → ABCC`、
`0111 → ABCD` …）。

#### 12.3.4 `groupStart` 运行时改动，原生侧要跟得上

`groupStart` 是**公开可变的**字段（和 `ComboBox_::sort`、
`ListBox_::multiSelect` 一样），所以运行期可以改。而原生分组在
`OnCreate` 时就定死了——改了字段，两边就又不一致了：

```text
Radio A, B, C            // 一个隐式组
b->groupStart = true;    // 模型现在说 {A} 和 {B, C}
```

Win32 **认运行期改的 `WS_GROUP` 位**（实测：改完样式，分组立刻随之改变，
不需要重建控件），所以原生侧是能跟上的。`Radio::OnSync` 现在按模型的组
起始重新施加这个位（`WS_TABSTOP` 同理——组起始是整组的**唯一** tab stop，
组变了 tab stop 也要跟着动）。

注意走的是 **`RequestSync`** 而不是 `RequestLayout`：后者只做 measure +
arrange，原生控件是由**另一个 sync pass** 更新的（§12）。两个 API 都收
**根控件**，传一个已经被 move 掉的 `unique_ptr` 等于什么都没做。

### 12.4 「模型说选中」和「用户点了」是两回事

`Checkbox` 的 `OnSync` 既有推送（模型 → 控件）又有读回（控件 → 模型），
读回的那一步会把模型**归一到屏幕**。这意味着：

- 程序改了模型，sync 之后模型仍然是程序改的那个值（推送先把它写进控件，
  读回再读出同一个值）；
- 用户点了控件，`BN_CLICKED` 先把新状态写进模型，随后的 sync 读回同一个
  值，模型不变。

两种情况都不产生反馈回路，因为 `BM_SETCHECK` 不发 `BN_CLICKED`，而读回
只在状态**真的**变了时才回写绑定目标。

### 12.4.1 钳位也是一次「模型变了」，要回写

范围型控件（`Slider` / `Progress` / `Scrollbar`）在**改范围**的时候会把
位置**钳进新范围**。这一步改了 `value`，所以它和 `SetValue` 是同一类
事件：绑定模型是拥有这个值的，钳位后的新位置必须回写。

漏掉这一步的后果是模型和控件各说各话：

```text
slider 绑定 model=50，范围 0..100
slider->SetRange(0, 10)
  修复前：控件位置 = 10，model = 50     // 模型还指着越界的旧值
  修复后：控件位置 = 10，model = 10
```

而且下一次 sync 会把**陈旧**的 50 再推一次——控件会拒绝（越界），于是
模型和屏幕的偏差变成永久的。

涉及的地方：

| 控件 | 入口 |
|---|---|
| `Slider` | `SetRange()`、`OnSync()`（范围变化分支） |
| `Progress` | `SetRange()`、`OnSync()`（范围变化分支） |
| `Scrollbar` | `SetRange()`、`SetScrollInfo()` |

回写用 `set_if_different`，所以**没有真的改变位置**的范围改动是静默的
——不会白白惊动观察者。

注意 `Scrollbar` 的可达上限是 `maxValue - page`（不是 `maxValue`），
所以范围 `0..10`、页大小 1 时钳位后的位置是 **9**。

### 12.4.2 清空也是一次「模型变了」

`DateTimePicker::Clear()` 把 `value` 清成 `SYSTEMTIME{}`，但过去只给
原生控件发 `GDT_NONE`，**没动绑定模型**。绑定模型于是还拿着旧日期，
下一次 sync 又把旧日期写了回来——清空的控件自己又填回去了。

因为 `Clear()` 有两个出口（控件没有 `DTS_SHOWNONE` 时会把日期读回来，
模型要跟着读回来的值走），回写抽成了一个 `WriteBackDate()` 助手，
两个出口都调它。

### 12.4.3 增删条目／标签会挪动下标，下标挪了模型也要挪

集合控件的**下标**会因为增删而移动。移动之后绑定模型里的下标必须跟着
移动，否则模型指的是**另一个条目**：

| 控件 | 场景 | 修复前 |
|---|---|---|
| `ListBox_` / `ListView_` / `ComboBox_` | 增删行 | 已修（见 §12.1.1） |
| `TabControl_` | `RemoveTab()` | `model=2`，删掉第 0 个标签后 `selectedIndex=1`，但 `model` 还是 2 |
| `TabControl_` | `InsertTab()` | 模型是 `-1`（无选中）时，插入标签把 `selectedIndex` 挪到了新标签，模型仍是 `-1` |

`TabControl_` 的第二条还牵连到 `ApplyPendingSelection()`：它过去**直接
返回** `-1`，于是「模型说清除」永远清不掉控件。现在 `-1` 会真的把控件
清成 `-1`。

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

### 14.0 选区读取需要完整偏移与明确范围

`EM_GETSELTEXT` **没有长度参数**。它按控件**当前**的选区长度写入，外加
一个结尾 NUL。调用方给的缓冲区必须装得下——但「装得下」这件事只能由
**一次**读取来保证。

SDK 原来分**两次**读选区：

```cpp
int n = GetSelEnd() - GetSelStart();   // 两次 EM_GETSEL
s.resize(n + 1, L'\0');
SendMessageW(hwnd, EM_GETSELTEXT, 0, (LPARAM)s.data());
```

两次读取之间，选区可能变了（某个消息处理器跑了、文本被替换）。选区一变
大，`EM_GETSELTEXT` 写入的长度就超过缓冲区——**堆溢出**。

修法是一次 `EM_GETSEL` 通过指针输出读取两个完整的 32 位端点。
返回值中的打包偏移只有 16 位，不能用于长文本；转成 `short` 还会让
32768 以上的偏移变成负数。

RichEdit 使用 `EM_GETTEXTRANGE` 读取明确的 `[start, end)` 范围，避免后续
选区变化扩大写入范围。普通 EDIT 不支持 `EM_GETSELTEXT`，应使用带缓冲区
长度的 `GetWindowTextW` 读取文本，再截取选区。

> 一次选区快照本身不能保证随后无长度限制的写入安全；应使用有明确范围
> 或缓冲区容量的读取接口。

### 14.1 wParam / lParam 装反了

消息的参数位置写反，不会崩溃，也不会报错——控件只是**读了另一个值**，
然后按那个值行事。这类错误的症状永远是「设置没生效」。

SDK 里有两个现成的例子：

```cpp
// Slider 的选区端点。
// TBM_SETSELSTART / TBM_SETSELEND 的 wParam 是重绘标志，
// lParam 才是选区位置。
void SetSelStart(int s) { SendMessageW(hwnd, TBM_SETSELSTART, TRUE, (LPARAM)s); }
void SetSelEnd(int e)   { SendMessageW(hwnd, TBM_SETSELEND, TRUE, (LPARAM)e); }
```

`TBM_SETBUDDY` 的 `wParam` 是方向标志，`lParam` 是窗口句柄。
将两者对调会导致附属窗口关联失败。应通过 `TBM_GETBUDDY` 和
`TBM_GETSELSTART/END` 从真实控件读回验证，避免仅检查封装代码。

```cpp
// Slider 的提示气泡方向。
// 枚举值必须就是 commctrl.h 里的 TBTS_*：
//   TBTS_TOP=0  TBTS_LEFT=1  TBTS_BOTTOM=2  TBTS_RIGHT=3
enum class TipSide { Top = 0, Left = 1, Bottom = 2, Right = 3 };
```

枚举值以前按**另一套顺序**写的，于是**每一个**都指向了错误的方向：
`Top` 实际是 `LEFT`，`Left` 实际是 `RIGHT`。写枚举时直接照抄头文件的
常量顺序，比自己挑一套数字安全。

> 自检方法：把枚举值和头文件的常量一一对照；凡是值不等于 0 的枚举，
> 都要问一句「这个 1 是哪来的」。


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

## 16. A/B 两批新特性的设计取舍

这一章记下 A 类（模型↔控件状态同步）和 B 类（Win32 能力）里那些
**「看起来是小事、其实是坑」**的取舍。每一条都有对应的回归探针。

### 16.1 多选 ListBox：caret 和选中集是两个问题

多选列表框里有两个位置：

| 模型 | 含义 |
|---|---|
| `bindValue` → `Observable<int>` | **caret**（高亮落在哪一行） |
| `bindSelection` → `Observable<std::vector<int>>` | **选中集**（哪些行被勾上） |

用一个 `int` 是表达不了多选的——所以要两个模型，而且它们**互不干涉**：
改 caret 不应该动选中集，反之亦然。

坑在原生消息上：`LB_SETCURSEL` 在 `LBS_EXTENDEDSEL` 控件上**直接返回
`LB_ERR`**（该消息在多选模式下被忽略）。所以 caret 必须用
`LB_SETCARETINDEX` 来移动，而且要带 `MAKELPARAM(0, 1)` 让控件把 caret
滚进可视区。

于是 `detail::SetListBoxCaret(HWND, int)` 按 `LBS_EXTENDEDSEL` 样式位
（而不是按 SDK 自己的 `multiSelect` 字段——样式位才是权威，见 §12.6）
分流：多选走 `LB_SETCARETINDEX`，单选走 `LB_SETCURSEL`。

### 16.2 `viaTab`：标志位要活到焦点真的换了为止

`FocusEvent::viaTab` 表示「这次焦点转移是按 Tab 造成的」。问题在于
**焦点转移是延迟的**：`WM_KEYDOWN(VK_TAB)` 到达时，焦点还没变；真正
的 `WM_SETFOCUS` 要等控件处理完 Tab 导航之后才来。

所以这个标志位不能在 `WM_KEYDOWN` 的处理函数里清掉——那样它永远等不到
被消费。正确做法是：**在 `WM_KEYDOWN(VK_TAB)` 时置位，在随后那次
`WM_SETFOCUS`（`focused == true`）时消费**。blur 事件不受影响，它
照样照常发。

### 16.3 菜单的单选点：未选中也要留位置

`radio = true` 的菜单项必须**无条件**带上 `MFT_RADIOCHECK`，
不管它现在是不是 `checked`。

因为单选组的视觉形态是「圆点 + 空白占位」：未选中的那一项也要画出
那个圆点位置，否则一组单选项里选中项和未选项的缩进对不上，整个组看起来
是坏的。

### 16.4 TabControl 的关闭按钮：Windows 保留了它，但没有实现

这是 B 类里最反直觉的一条。

`TCS_EX_CLOSEBUTTON` **存在**，但 Windows **接受这个位、存下来、然后
什么都不画**。实测：带上 Explorer 主题的 tab 条，设了这个位之后渲染出来
和没设**逐像素相同**。

而且这个位是**扩展样式**（`TCM_SETEXTENDEDSTYLE`），不是普通样式位——
普通样式里的 `0x0001` 是 `TCS_SCROLLOPPOSITE`，把 `0x0004` 塞进
`WS_*` 位里会得到一个完全不相干的效果。

所以 SDK 自己画那个 `X`：

- 画在 `NM_CUSTOMDRAW` 的 `CDDS_ITEMPREPAINT` 阶段，叠在控件自己的
  渲染之上；
- 命中测试在 `WM_LBUTTONUP` 里做，`TabCloseHitTest` 返回被点中的 tab
  下标，或者 -1。

按钮的**尺寸来自 DPI**，不来自 tab 的高度。标签条的高度由字体决定，
一个和标签一样高的按钮会吃掉标签右半边——点一下标签的文字就把标签关了。

### 16.5 空剪贴板不是「有空的文本」

`Clipboard::SetText(L"")` 的语义是**清空剪贴板**，不是「放一段空文本
上去」。注释里一直这么写，但实现却注册了一个空的 `CF_UNICODETEXT`
块，于是 `HasText()` 依然报 true。

清空就是清空：`EmptyClipboard()` 之后**不注册任何格式**，
`IsClipboardFormatAvailable(CF_UNICODETEXT)` 自然返回 false，
`HasText()` 也就如实反映了「剪贴板上没有文本」。

### 16.6 加速键表必须在键到达控件**之前**问一次

加速键的意义就在于**截住**那个键——没有加速键表，`Ctrl+S` 会在用户
正在编辑的文本框里打出一个 "s"。

消息循环因此必须**先**问加速键表。它把命令派发到窗口自己的
`WM_COMMAND` 路径，所以加速键触发的命令和处理菜单项命令走的是**同一条
路**，同一个 handler。

原生表是模型（`std::vector<Accelerator>`）派生出来的，模型一变就重建，
所以快捷键可以在运行期改。旧表要销毁，否则每次重建都泄漏一个
`HACCEL`。

### 16.7 定时器：应用级的和窗口级的

`SetTimer` 发的 `WM_TIMER` 送到它启动时所在的那个窗口，所以回调走的
是和其他事件**同一条**消息路径。

没有窗口的定时器是**应用级**的：没有窗口有焦点时它照样触发。窗口级的
定时器跟着窗口走。

定时器 id **唯一且永不复用**——一个停掉的定时器的 id 不会唤醒后来的
定时器。控件自己的定时器随控件一起停（控件销毁时
`StopWidgetTimers` 把它们收掉），否则控件的 lambda 捕获的 `this` 会变成
悬垂指针。

### 16.8 关闭按钮：按下和抬起是两件事

TabControl 的关闭按钮在 `WM_LBUTTONUP` 里做命中测试——**这太晚了**。

Win32 的 tab 控件在 `WM_LBUTTONDOWN` 就把选中态移到指针底下的那个标签，
并且**立刻**发出 `TCN_SELCHANGE`。抬起消息只是「鼠标在哪里松开」。所以等
SDK 看到抬起时，选中态早就移走了，`onSelect` 也早就发过了。

实测：第一个标签被选中时点第二个标签的 X，选中态跳到了第二个标签，
`onSelect` 触发了一次——而这一下本来只是想**关闭**一个标签。

于是按下和抬起都要拦：

* 按下落在关闭按钮上 → **吞掉**，控件看不到这次按下，选中态不动，
  也不会有 `TCN_SELCHANGE`；
* 抬起落在关闭按钮上 → 吞掉，只发 `onTabClose`。

吞掉按下还顺带避免了控件从一次「不在标签上的点击」开始拖拽选择。

### 16.9 标志位的消费不能在「有没有监听者」的判断里面

`viaTab` 标志位在 `WM_KEYDOWN(VK_TAB)` 置位，在随后那次 `WM_SETFOCUS`
时消费。原来的消费语句写在 `if (!sig->empty())` 里面——**只有真的有监听者
才会被消费**。

但获得焦点的那个控件**不一定**是监听焦点的那个。于是：按一次 Tab，焦点
落到一个没人看的控件上，标志位留着；下一次焦点变化（一次鼠标点击）就
报告 `viaTab = true`。按键盘布局和按鼠标布局不同的应用，于是毫无征兆地
走错了分支。

消费语句必须放在守卫**外面**：标志位属于「这次焦点转移」，跟有没有人
看着无关。

### 16.10 菜单的 `checked` 是模型的一部分

菜单项的 `checked` 是**模型字段**，不是控件的私有状态。所以被点中之后
模型必须跟着走。

菜单栏和上下文菜单有**两条**派发路径（`WM_COMMAND` 和 `TPM_RETURNCMD`），
曾经只有前者更新模型——于是菜单栏的勾选会跟着点击走，上下文菜单的不会。

现在这条规则住在 `detail::ApplyMenuPick` 里，两条路径都调它：

* 被点的项 `checked = true`；
* 单选项把同菜单里其他单选项 `checked = false`。

原生菜单**不重建**：Windows 自己会保持单选组的一致性，而在命令派发中间
重建菜单会把用户正看着的菜单拆掉。

### 16.11 单选列表框：多选消息在单选模式下没有意义

`LB_GETSELCOUNT` 和 `LB_GETSEL` 是**多选**消息。在单选列表框里
`LB_GETSELCOUNT` 返回 **-1**（该消息在这里没有意义——控件有一个选中项，
不是一个「数量」），于是按多选读出来的选中集是**空的**。

后果：控件明明选中了第 1 项，`GetSelectedIndices()` 却说「什么都没选」，
而绑定的 `bindSelection` 模型因此被写成空集——模型和控件直接矛盾。

所以读取方式由**模式**决定：多选用选中集，单选用那一个选中项。
`LB_SETSEL` 同理，单选模式下要改用移动 caret 的那条消息。

还有一处：`SetSelectedIndices` 的写回原本比较的是「实际选中集」和
「请求的选中集」。两者相等时**不写回**——但模型里可能是别的东西。模型
一开始是空的，应用请求 `{1}`，控件选中了第 1 项，请求和实际相等，
于是什么都没写，模型停在空。写回要跟**模型**比，不是跟请求比。

### 16.12 `CBS_SORT`：控件有一份自己的有序副本

`CBS_SORT` 意味着控件保留**自己那份排好序的列表**，于是**原生行号和模型
下标是两个不同的数**。

模型的下标必须永远表示**项**，不能表示原生行。实测：模型是
`{Zebra, Apple, Mango}`，下拉列表排成 Apple / Mango / Zebra，用户点第三行
（Zebra）：

| | 修复前 | 修复后 |
|---|---|---|
| `selectedIndex` | 2（其实是 Mango） | 0（Zebra） |
| 绑定的文本 | 空 | "Zebra" |

模型下标和原生行之间的映射按**文本**走——文本是两份列表唯一共同的东西。
`ModelIndexOfNativeRow` 和 `NativeRowOfModelIndex` 是两个方向的映射。

同样的映射也要用在变异操作上：`RemoveItem(0)` 要删的是**模型的第一项**
（Zebra），而它在排序后的列表里是**最后一行**。直接拿模型下标去
`CB_DELETESTRING` 删掉的是**另一行**（实测删掉了 Apple）。

`FindString` / `SelectString` 是原生消息的直通包装，返回的**是原生行号**，
这一点在注释里写明了。

### 16.13 有序列表不能用「按位置比对」来 diff

`ComboBox_::OnSync` 用的是**按位置比对**的 diff：原生列表和模型逐项比，
相同的前缀和后缀留下，只有中间那段删掉重插。

这个 diff 在 `CBS_SORT` 下**永远失败**——控件的那份副本是按文本排的，
和模型的插入顺序根本不同。于是每次同步都会把整个列表删掉重插一遍，
而重插用的是 `CB_INSERTSTRING`，**顺序就是模型的顺序**——调用方要的排序
就这样没了。

实测（`probe_combo_sort_sync2`）：模型 `{Zebra, Apple, Mango}` +
`sort = true`，一次 `AddItem` 加一次同步，下拉列表变成
`Zebra, Apple, Mango, Bee`——模型的顺序，不是排好序的。

两处要一起改：

* **比对**：有序控件按**集合**比——两份列表装的是同一批项就算相同，
  顺序无所谓。重复项也算差异（两个 "Apple" 不等于一个 "Apple"）。
* **推送**：有序控件的重建交给控件自己做——`CB_RESETCONTENT` 之后用
  `CB_ADDSTRING` 逐个塞回去，让控件自己决定放哪。

`CB_INSERTSTRING` 在 `CBS_SORT` 下**不排序**——它把项放在你指定的那一行，
控件不管顺序。实测：排好序的列表 `Apple, Bee, Mango` 里
`InsertItem(0, "Cherry")`，结果变成 `Cherry, Apple, Bee, Mango`——
新项跑到最前面，列表不再有序。所以有序控件的插入一律走
`CB_ADDSTRING`。

### 16.14 SDK 自己的变异操作必须更新「已推送」的快照

每个类列表控件都有一份快照（`itemsPushed_`），记着**上次推给原生控件时
模型长什么样**。同步时用它判断「模型变了吗」。

SDK 自己的变异操作（`AddItem` / `InsertItem` / `RemoveItem` / `Clear`）
**同时改了模型和原生控件**，所以快照必须跟着更新。否则下一次同步会看到
「模型变了」，然后把列表重新 diff 一遍。

对 `CBS_SORT` 的组合框，这是致命的：重新 diff = 重新排序（见 §16.13）。
对别的控件，这是一次白跑的全量比对——列表被删掉重插，选中态闪一下。

快照是**内部控制细节**，所以每组变异操作都顺手更新它：

| 控件 | 快照字段 | 变异操作 |
|---|---|---|
| `ComboBox` | `itemsPushed_` | `AddItem` / `InsertItem` / `RemoveItem` / `Clear` |
| `ListBox` | `itemsPushed_` | 同上 |
| `ListView` | `itemsPushed_` | `AddRow` / `InsertRow` / `RemoveRow` / `ClearRows` |
| `TreeView` | `rootsPushed_` | `AddNode` / `RemoveNode` / `SetNodeText` |
| `TabControl` | `tabsPushed_` | `InsertTab` / `RemoveTab` / `SetTabTitle` |

### 16.15 「选中集」也是模型，增删条目时它也要跟着挪

多选 `ListBox` 有**两个**模型：caret 下标（`bindValue`）和**选中集**
（`bindSelection`）。

变异操作只更新了 caret 模型，选中集模型**原地不动**——于是它继续按**旧
下标**命名那些已经挪了位的行。

实测（`probe_listbox_setmodel_mutators`）：模型选中 `{1, 2}`，
`RemoveItem(0)` 之后选中的行变成了 `{0, 1}`（因为后面的行都往上挪了一格），
但模型还停在 `{1, 2}`——命名的是**别的行**。下一个同步还会把这个陈旧的
集合推回控件，把选择改回错的行。

`Clear()` 更直接：列表空了，模型却还说选着两行。

规则：

* **插入**（在 `i` 处插入一行）：所有下标 `>= i` 的选中项**加一**。
* **删除**（删掉第 `i` 行）：第 `i` 行本身**不再被选中**，所有下标 `> i`
  的选中项**减一**。
* **清空**：选中集**变空**。

这是 §12.4.3（「增删条目会挪动下标，下标挪了模型也要挪」）在**集合**上的
对应版本——单选模型挪的是**一个**下标，多选模型挪的是**一组**下标。

### 16.16 「改了选中态的 API」必须同时改模型

一条贯穿全 SDK 的规则：**绑定的模型拥有控件的状态**，所以**代码里**改
状态就必须改到模型里去——和 `Slider::SetValue` 是同一条规则
（§12.4.1）。

漏掉这一条的症状是同一个：**控件和模型各说各话，然后下一次同步把模型
推回去，把调用者的改动抹掉**。

实测（`probe_listbox_selection_writes`）：

| API | 漏掉的后果 |
|---|---|
| `ListBox::ClearSelection()` | 控件取消了选中，caret 模型还指着刚被取消的那行，选中集模型还记着刚被取消勾上的那些行。下一次同步把陈旧的集合推回控件——**刚清掉的选择又被选回来了** |
| `ListBox::SelectString()` | 控件选中了某项，两个模型都没动 |
| `ListBox::SelectRange()` | 同上 |
| `ComboBox::SelectString()` | 控件选中了某项，**文本模型**没动。下一次同步把旧文本推回去，选择「弹」回原项 |

有一个例外必须说清楚：**`LB_SELITEMRANGE` 是多选消息**，在**单选**
列表框上它什么都不做。所以单选模式下 `SelectRange()` **不能**改模型——
否则模型会声称有一个控件根本没有的选中态。

### 16.17 单选时 caret 就是选中集，多选时不是

`ListBox` 的两个模型（caret 下标 / 选中集）在**多选**下是两个问题
（§16.1），在**单选**下却是**同一个问题**：单选列表框只有一个选中项，
它就是 caret 那一条。

所以 `SetSelectedIndex()` 的规则是分模式的：

* **单选**：选中集模型 = `{ caret }`（caret 为 -1 时是空集）。
* **多选**：选中集模型**不动**。

用 SDK 自己的 `multiSelect` 字段判断是不够的——**样式位才是权威**
（§12.6）：字段是先设的，样式要到下一次同步才改写，两者会短暂地不一致。
所以判断走 `detail::ListBoxIsMulti(hwnd)`，控件还不存在时才回退到字段。

漏掉的症状（实测 `probe_listbox_setmodel_setindex`）：单选列表框
`SetSelectedIndex(2)` 之后，选中集模型还是空的，而控件明明选中了第 2 行。
下一次同步拿「模型说的」和「控件的真实选中」一比，发现不一致，就把那个
空集合推回去——**调用者的选择被抹掉了**。

反过来，多选时如果也去改选中集，就会把用户用 Ctrl 勾上的其他行全部
取消——所以这条规则的两半都得写对。

### 16.18 模型的值先到、条目后到：值必须被「推迟应用」而不是丢掉

`ListBox` / `ListView` / `TabControl` 都绑定**下标**，而 `ComboBox` 绑定
**文本**。绑定承诺的是「模型的值一旦能落地，就必须落地」——所以下标指向
还不存在的行时，值被**推迟**（`ApplyPendingSelection`），不是丢掉。

`ComboBox` 原本**没有**这个机制，于是模型的值会**永久丢失**：

```cpp
Observable<std::wstring> pick{ L"Cherry" };
cb->bind(&pick);                     // 模型说 "Cherry"
cb->items = { L"Apple", L"Banana" }; // ...而 "Cherry" 还不在这儿
cb->AddItem(L"Cherry");             // 现在它在这儿了
// -> 下拉框什么都没选中，而且**再也不会**选中
```

原因很直接：绑定回调**只在模型变化时**才跑，而条目到达时变的是**条目**，
不是模型——所以没有任何东西重试过。

修法是给 `ComboBox` 补上一个文本版的 `ApplyPendingText()`，并且在**两个**
地方调用它：

* **同步时**（`OnSync`）——条目列表推完之后，模型要的文本可能这次才有着落；
* **变异时**（`AddItem` / `InsertItem`）——SDK 自己的变异操作**不触发**
  布局流程，`OnSync` 根本不会跑，所以待处理的值只能由变异操作自己应用。

第二条对 `ListBox` / `ListView` 同样成立：它们的 `ApplyPendingSelection`
只在 `OnSync` 里被调用，而 `AddItem` / `AddRow` 不触发布局流程——所以模型
的下标请求在条目到达时就丢了（实测 `probe_listbox_pending_selection`）。

配套的两条规则：

* **推迟不等于清空**。一个指向「还不存在的条目」的模型值，控件应当显示
  「没有选中」，但**模型要保留自己的值**——条目可能马上就到。把模型清空
  等于把「还没到」误当成「不要了」。
* **推迟的值不会自己触发通知**。它是模型→控件方向的落地，不是用户操作，
  所以不发 `onSelect`（§3.6）。

### 16.19 「已推送」快照只能在真的同步过之后才推进

集合类控件都存着一份「上次推给原生控件的样子」的快照
（`itemsPushed_`），同步流程靠它判断「要不要重新推」。

SDK 自己的变异操作推完自己那一条之后，会把快照推进成**整个模型向量**。
这只在**变异之前原生列表和模型是一致的**时候才对。而 `items` 是**公开
字段**，调用者可以整个替换它——而替换**不会**立刻到达原生控件，要等下一次
布局流程。于是原生列表可能是陈旧的：

```cpp
cb->items = { L"Apple", L"Banana" };  // 模型 2 条，原生 0 条
cb->AddItem(L"Cherry");              // 原生收到 "Cherry" -> 1 条
// 快照现在声称 {Apple, Banana, Cherry} == 模型
// 于是下一次同步看到「没变化」，什么都不推
// -> 原生列表永远停在 [Cherry]
```

快照**说谎了**，而且没有任何布局流程能修复它（实测
`probe_items_stale_snapshot`）。

修法是加一个「原生列表当前和模型一致吗」的检查
（`detail::NativeListMatchesModel`），**只有**变异之前确实一致时才推进
快照。检查必须在模型增长**之前**做——否则比的是一个已经含有新条目的
模型，而原生列表还没有，结果永远是否。

这条对 `ComboBox` / `ListBox` / `ListView` 三家都成立，三家各有自己的
`NativeListIsInSync()` / `NativeRowsAreInSync()`。

配套的一条：找原生行要**按文本**找，不能按下标推。原生列表陈旧时，模型
下标命名的那一行控件根本还没有；控件排序时下标和行号又是两回事。
所以 `ComboBox` 有了 `NativeRowOfText()`——问控件「哪一行显示这个标题」，
而不是自己算。

### 16.20 「推迟」对选中集模型同样成立，而且不能被「写回」清空

`ListBox` 有**两个**绑定模型：caret 下标和**选中集**。在多选列表框里
它们是两个不同的问题（§16.1），所以选中集**也需要自己的推迟机制**。

这里有两个坑，第二个更隐蔽。

**坑一：没有推迟机制。** caret 有 `ApplyPendingSelection`，选中集没有。
所以模型说「选中第 0 和第 2 行」而行还没到时，请求**彻底丢失**。

**坑二：写回把「推迟」变成了「清空」。** `SetSelectedIndices()` 结束时会把
控件的**真实**选中集写回模型（这条规则本身是对的——控件才是真相）。但
当请求的行**还不存在**时，控件的真实选中集是**空的**——不是因为没人要
选，而是因为**行还没到**。把这个空集写回去，模型的请求就被**清空**了：

```cpp
Observable<std::vector<int>> sel{ {0, 2} };
lb->bindMulti(&sel);      // 模型说第 0 和第 2 行
lb->AddItem(L"A");        // ...而行还在路上
// -> 模型被清成 {}，而且再也不会被应用
```

所以写回要加一个例外：**请求里的行全都存在**，才允许写回。不全存在就是
「还在等」，模型保留自己的值。

配套的一条：请求**不能部分应用**。只应用存在的那一半，控件就会显示一个
模型没要求的选中态，而下一次同步又把模型的完整请求推回去——两边从此
不一致。所以 `OnSync` 里的选中集推送也只在请求完全可满足时才做。

### 16.21 `LBS_EXTENDEDSEL` 是创建时样式位，改不动

多选列表框的 `LBS_EXTENDEDSEL` 决定控件**能不能表达一个选中集**：

* `LB_GETSELCOUNT` 在单选控件上返回 **-1**（消息在那里没有意义）；
* `LB_SETSEL` 在单选控件上被**忽略**。

所以如果这个位没设上，绑定选中集就**完全无从谈起**。

而这个位**改不动**：`SetWindowLongW(GWL_STYLE)` 会把样式**字**改掉，控件
的**行为**却不变——列表框在创建时读这个位，之后就按那时的行为走。实测：
改写之后样式字读回来带着这个位，但 `LB_GETSELCOUNT` 仍然答 -1。

所以模式切换只能**重建控件**（`detail::RecreateWidget`），和
`MCS_MULTISELECT`（月历）、`PGS_HORZ`（分页）、
`DTS_UPDOWN`（日期时间）用的是同一条路。重建之后要把**选中集**一起
恢复——重建出来的控件一开始什么都没选。

这条同时解释了为什么 `ListBox_::OnSync` 原来那行
`ApplyStyleBits(hwnd, LBS_EXTENDEDSEL, ...)` 是**假修复**：它让样式字
对了，控件的行为却没变。

### 16.22 `CBS_SORT` 同样是创建时样式位

组合框的 `CBS_SORT` 决定控件**自己**维护一份排好序的列表。实测：样式改写
之后样式字读回来带着这个位，但往一个装着 "Zebra" 的列表里加 "Apple"，
"Apple" 还是落在**最后**——下拉列表根本没排序。

这比「只写字段」更糟，因为 SDK 的其余部分**相信**控件在排序：
`NativeIsSorted()` 读的是样式**字**，所以同步流程把列表当**集合**比较，
然后按**模型**的顺序推送——每次布局流程都把调用者要求的排序撤销掉。

所以 `CBS_SORT` 也只能靠**重建控件**来改（`detail::RecreateWidget`），
和 `MCS_MULTISELECT` / `PGS_HORZ` / `DTS_UPDOWN` 同一条路。

### 16.23 哪些样式位能改，哪些不能——要**实测**，不能推断

「样式改写会不会改变控件行为」是**逐控件**的问题，没有统一的答案。

本 SDK 实测过的结论：

| 位 | 控件 | 运行时改写 |
|---|---|---|
| `LBS_EXTENDEDSEL` | `ListBox` | **无效**——选中集机制整个失效（§16.21） |
| `CBS_SORT` | `ComboBox` | **无效**——下拉列表不排序（§16.22） |
| `CBS_DROPDOWN` / `CBS_DROPDOWNLIST` / `CBS_SIMPLE` | `ComboBox` | **有效**——控件真的换了类型 |
| `TVS_CHECKBOXES` / `TVS_EDITLABELS` | `TreeView` | **有效**——节点真的长出了勾选框 |
| `PBS_VERTICAL` | `Progress` | **有效** |
| `SBS_VERT` | `Scrollbar` | **有效** |
| `MCS_MULTISELECT` | `MonthCalendar` | **无效**——控件自己会改回样式 |
| `PGS_HORZ` | `Pager` | **无效**——同上 |
| `DTS_UPDOWN` / `DTS_SHOWNONE` / `DTS_RIGHTALIGN` | `DateTimePicker` | **无效**——同上 |

规律是：**common controls（`Sys*` 家族）会自己重新声明样式**，`SetWindowLongW`
被静默撤销；而**经典控件**大多照办——但 `LBS_EXTENDEDSEL` 和 `CBS_SORT`
是例外，它们在创建时读这个位并**按那时的行为走**。

所以每加一个样式位字段，都要**实测**一次，而不是照着上一条推。测法就是本
文件里那几个探针的做法：改样式字，再看**行为**（读回控件自己的答案），
而不是只看样式字。

### 16.24 「0」是合法取值时，守卫条件就不能拿它当「未指定」

`Edit::maxChars` 的语义是「字符上限」，`0` 表示**没有上限**。

原来的推送写成了：

```cpp
if (maxChars > 0) { SendMessageW(hwnd, EM_LIMITTEXT, maxChars, 0); }
```

理由（写进注释里的）是：「Win32 把 0 读成『上限零个字符』，推下去会把输入
框锁死，所以跳过 0。」

这个前提是**错的**，必须实测：`EM_LIMITTEXT` 的 `wParam == 0` 并不是
「上限 0」，而是「上限设为最大值」——单行编辑框是 `0x7FFFFFFE`，多行是
`0xFFFFFFFF`。实测（`probe_edit_limit`）：

```text
默认上限 = 2147483646（已经是最大值）
LIMITTEXT(0) 之后 = 2147483646，文本照常能输入
```

所以旧代码有两个后果：

- 模型说「无限制」，控件却留着 `EM_GETLIMITTEXT` 报告的默认值；
- 更要命的是**解除限制这条路根本不存在**：先设 `maxChars = 5` 再设回
  `maxChars = 0`，第二次推送被守卫跳过，控件永远卡在 5 个字符。

正确做法是把 0 也推下去，并缓存「已经推过的值」让同步保持幂等
（`EM_GETLIMITTEXT` 读不出「未设置」——它报的是控件的默认值 30000，
而且单行/多行的「无限制」哨兵值还不一样，所以读回来比是不行的）。

**通用教训**：当一个字段的**某个取值本身有明确含义**（0 = 无限制、
-1 = 无选择、空串 = 清除）时，用 `if (field)` / `if (field > 0)` 把它当
「未指定」过滤掉，就等于**让那个取值无法表达**。这类字段的守卫条件
必须写成「和上次推的值比」，而不是「值是否非零」。

同一个坑在 SDK 里还有几处同构的写法，都已按同一条规则改过：
`selectedIndex = -1`（无选中）、`placeholder = ""`（清除提示）、
`marquee = false`（关掉动画）。

### 16.25 「正在被调用的那个对象」不能被调用者销毁

`Signal::emit` 原来是这样调的：

```cpp
if (handlers[i]) handlers[i](ev);
```

handler 可以在分发过程中改 signal 自己的 handler 列表，于是有两条路
跑飞：

- `disconnect()` → `handlers.clear()` **销毁了栈上正在执行的那个
  `std::function`**，`operator()` 随即在已销毁的对象上继续；
- `connect()` → `emplace_back()` 可能 **reallocate** vector，循环正在
  调用的那个 `std::function` 引用随之悬垂。

两者都是未定义行为，而且**在普通运行下完全看不出来**——症状是随机的、
偶尔的崩溃，不是在某个特定操作上。

修法是把可调用对象**复制到局部**再调用（`auto fn = handlers[i]; fn(ev);`）。
开销基本为零：handler 通常只捕获一两个指针，落在 `std::function` 的
小对象缓冲里，不额外分配。

`Observable::notify` 面对同样的滥用，采取的是**整表快照**（每次分发一次
分配）。局部副本严格更便宜。

**通用教训**：回调分发要区分「谁在持有」和「谁在被调用」。凡是「调用者
可能修改容器」的场景，被调用的那个对象都必须在调用期间**独立于容器**
存在——否则容器的一次 reallocate 就足以让正在执行的帧踩空。

### 16.26 普通窗口**没有**内建 Tab 遍历

SDK 的消息循环里原来写着：

> Tab navigation between widgets is handled by Win32's built-in focus
> management: focus follows Tab traversal through child hwnds automatically,
> and we set WS_TABSTOP on the controls that should receive it
> (Edit, ComboBox, Button, etc.).

这句话的**两半都不成立**，而且是实测出来的。

**第一半不成立：标准控件类不自带 `WS_TABSTOP`。** 直接用原生 Win32 建控件、
只给最小样式，读回样式字：

| 控件 | `WS_TABSTOP` |
|---|---|
| `BUTTON` (`BS_PUSHBUTTON`) | **无** |
| `EDIT` | **无** |
| `COMBOBOX` (`CBS_DROPDOWN`) | **无** |
| `LISTBOX` | **无** |
| `SCROLLBAR` | **无** |

所以 SDK 的每个控件都缺这个位——**一个都不是 Tab 停靠点**。

**第二半不成立：普通顶层窗口没有 Tab 遍历。** 内建的焦点遍历属于**对话框
管理器**，而 SDK 的窗口是 `WS_OVERLAPPEDWINDOW`（注释里还专门说明了为什么
不调用 `IsDialogMessageW`）。实测：给获得焦点的按钮发 `WM_KEYDOWN/VK_TAB`，
焦点**纹丝不动**。

两半加起来的后果是：**Tab 键完全无效**。键盘用户无法在表单里移动到下一个
输入框——这是一个纯粹的可用性缺陷，而且没有任何编译期或运行期的报错。

**修法分两步**，都是把「内建行为不存在」这件事补上：

1. **控件带 `WS_TABSTOP`**。可聚焦的控件都要有：`Button`、`Checkbox`、
   `Edit`、`ComboBox`、`ListBox`、`ListView`、`TreeView`、`TabControl`、
   `Scrollbar`、`Slider`、`Hotkey`、`DateTimePicker`、`MonthCalendar`、
   `RichEdit`。`Label` 是静态控件，不给。
2. **SDK 自己驱动遍历**。控件的子类在 `WM_KEYDOWN/VK_TAB` 时调用
   `GetNextDlgTabItem()` 找到下一个停靠点并 `SetFocus()`，然后**吞掉**这个
   消息（否则 `Edit` 会插入一个制表符，`ComboBox` 会移动选中项）。
   `Shift+Tab` 用同一个函数反向遍历。

**单选组是特例**：一个单选组是**一个** Tab 停靠点（方向键在组内移动，
Tab 跨过整组）。实测：

| 配置 | Tab 顺序 |
|---|---|
| 只有组首带 `WS_TABSTOP` | radio → tail（**正确**） |
| 每个 radio 都带 | radio radio radio → tail（**破坏组语义**） |
| 都不带 | tail（**整组键盘不可达**） |

所以 `WS_TABSTOP` 只加在**组首**那个 radio 上。判定规则必须和
`Radio::ClearSiblingsInGroup` 用的是**同一条**（向前找最近的
`groupStart`），否则停靠点和互斥范围会打架——这就是
`Radio::IsGroupStart()` 存在的原因。

### 16.27 遍历要能**钻进容器**，靠的是 `WS_EX_CONTROLPARENT`

`GetNextDlgTabItem()` 只在**直接子窗口**之间走——除非那个子窗口带
`WS_EX_CONTROLPARENT`。实测（顶层窗口带 `WS_EX_CONTROLPARENT`）：

| 容器 | `WS_EX_CONTROLPARENT` | 遍历结果 |
|---|---|---|
| `BUTTON`（GroupBox） | 有 | 进入容器 ✅ |
| `STATIC`（ScrollView 视口） | 有 | 进入容器 ✅ |
| `SysTabControl32` | 有 | 进入容器 ✅ |
| 任意 | 无 | **跳过整组** ❌ |

而 SDK 的容器**全是真实 HWND**：GroupBox 是 `BUTTON`，ScrollView 的视口是
`STATIC`，TabControl 是 `SysTabControl32`，还有 Rebar、Pager、IpAddress 的
宿主窗口。控件在这些容器里是**孙窗口**。

所以 `WS_EX_CONTROLPARENT` 要加在**每一个容器**上，外加**顶层窗口**本身
（顶层窗口是遍历的根，没有它就只看得见直接子窗口）。

这个位还有一层含义值得记下来：它声明「**这个窗口管理自己子窗口的 Tab
顺序**」。SDK 里每个容器都确实在管理——它们各自决定子控件怎么排布。

**注意隐藏和禁用**：实测 `GetNextDlgTabItem()` **自动跳过**隐藏和禁用的
控件。所以「当前未选中的标签页上的控件」和「被禁用的按钮」都不需要
SDK 额外过滤——这正是 Tab 行为应有的样子。

**回归探针**覆盖三件事（`tools/probe_tab_order.cpp` 和
`tools/probe_tab_order_containers.cpp`）：

- 可聚焦控件带 `WS_TABSTOP`，静态控件（`Label`）不带；
- Tab / Shift+Tab 真的移动焦点，且**钻进容器**（GroupBox、ScrollView、
  TabControl 的页面）再走出来；
- 一个单选组只占**一个**停靠点。

### 16.28 命令 id 必须放得进 16 位——放不进就**拒绝**，不要截断

`Application::Accelerator::cmd` 是 `UINT`（32 位），而**原生**加速键表是
`ACCEL` 结构数组，`ACCEL::cmd` 是 `WORD`（16 位）。原来的代码是：

```cpp
a.cmd = (WORD)accelerators[i].cmd;
```

高位就这么**静悄悄地没了**。实测：模型说 `0x10001`，原生表里躺的是
`0x0001`。

**截断比「不匹配」更糟**——它会落到 id 空间的**别处**去。`0x10001`
变成 `1`，于是 `Ctrl+D` 派发的是**别人**的命令（id 1 属于谁就触发谁）。
而 `WM_COMMAND` 的 wParam 本来就只带 LOWORD，所以即便不截断，16 位以上
的 id 也**根本无法表达**。

这正是菜单栏 id 方案要小心避开同一个坑的原因（`MenuBar::IdLimit`
= `0xFF00`，第 61 个菜单的第一项就会撞上 65536）。

修法是**拒绝**，不是截断：

```cpp
if (accelerators[i].cmd > 0xFFFF) {
    DbgLog(L"  Accelerator: command id %u does not fit in 16 bits — "
           L"the accelerator was skipped", (unsigned)accelerators[i].cmd);
    continue;
}
```

这样那个快捷键**什么都不做**——一个看得见、也无害的失败，胜过一次
静悄悄的错误派发。

**通用教训**：模型字段的宽度和承载它的原生结构的宽度如果不一致，
**截断是最坏的处理方式**。要么在**入口处拒绝**（明确报错），要么把
模型字段也收窄到原生能表达的宽度——但绝不能让它悄悄变成另一个值。
一个数被改小之后，通常不会「匹配失败」，而是「匹配到别人」。

### 16.29 头文件里的常量**可能是错的**——样式位要**实测**

MinGW 的 `<commctrl.h>` 里：

```c
#define DTS_TIMEFORMAT 0x9
```

真实的 Win32 值是 **`0x0008`**。`0x9` 是「时间格式 **且** 带上下微调
按钮」（`DTS_UPDOWN` 是 `0x1`）。

实测（`SysDateTimePick32`）：

| 创建样式 | 控件子窗口 | 显示 |
|---|---|---|
| `0x08`（真正的 `DTS_TIMEFORMAT`） | 无 | `13:45:30` |
| `0x09`（MinGW 的 `DTS_TIMEFORMAT`） | **有一个 `msctls_updown32`** | `13:45:30` |

所以「只显示时间」的选择器会**长出没有人要的上下微调按钮**。

修法是把这些样式位**在 SDK 里自己写一遍**，不依赖头文件：

```cpp
inline constexpr DWORD kDTS_TIMEFORMAT = 0x0008;
```

**通用教训**：Windows 头文件里的常量不是圣旨。**样式位**尤其要实测
——它们的值互相重叠、互相组合，抄错一位就会得到一个**看起来能用**
但行为完全不对的控件。凡是「这个位是什么意思」影响行为的，都要用
一个**最小实验**去核对：建一个控件，读回它的样式字，看它长什么样。

### 16.30 「日期 + 时间」在 Win32 里**没有**对应的样式位

Win32 的日期时间选择器只有四种形态：短日期、长日期、世纪日期、时间。
`DTS_SHORTDATEFORMAT` 是 **`0x0`**，所以：

```cpp
style |= DTS_SHORTDATEFORMAT | DTS_TIMEFORMAT;   // 等价于只有 DTS_TIMEFORMAT
```

而「时间格式」的含义是**把日期藏起来**。

实测：原来的 `Kind::DateTime` 选择器显示的是 `13:45:00`——**日期不见了**。

Win32 没有「同时显示两者」的样式位，唯一的办法是**自定义格式串**：

```cpp
inline constexpr const wchar_t* kDateTimeFormat = L"yyyy-MM-dd HH:mm";
```

实测：`DTS_TIMEFORMAT` + `DTM_SETFORMATW(L"yyyy-MM-dd HH:mm")` 显示
`2024-06-15 13:45`——两者都在。

**通用教训**：当控件的能力是**离散的**（几个预设形态），而你需要的是
**连续**的组合时，**预设之外的东西必须自己拼**。找到一个「预设 + 自定义
格式」能覆盖的路径，比指望某个预设刚好够用要可靠。

### 16.31 创建时样式位**全部**都要重建，不能只重建「行为位」

`DateTimePicker::OnSync` 原来只对 `DTS_UPDOWN` / `DTS_SHOWNONE` /
`DTS_RIGHTALIGN` 强制重建，理由是「格式位可以用 `DTM_SETFORMAT` 改」。

但 `DTM_SETFORMAT` 只接受**自定义格式串**——它没法在「短日期」和
「长日期」之间切换，也没法把日期选择器变成时间选择器。

于是 `longFormat` 和 `kind_` 这两个**公开字段**看着是活的，改了**什么
都不发生**。实测：`longFormat = false` 之后样式字仍然是 `0x04`
（`DTS_LONGDATEFORMAT`）。

修法是把**全部**由 SDK 管理的样式位一起比较：

```cpp
inline constexpr DWORD kDTS_MANAGED = kDTS_UPDOWN | kDTS_SHOWNONE |
                                      kDTS_LONGDATEFORMAT | kDTS_TIMEFORMAT |
                                      kDTS_RIGHTALIGN;
```

**通用教训**：「这条消息能改这个属性吗」和「这个属性是创建时的吗」是
**两个**问题。一个属性可以是创建时的，**同时**又有一条消息能改它——
那得**逐个属性**回答，不能按「行为位 / 外观位」粗分类。

### 16.32 「没有值」的标记不能和「合法取值」撞车

SDK 用「`wYear == 0`」表示「没有日期」。这对日期选择器是对的——一个
没有日期的 `SYSTEMTIME` 确实不是日期。

但**时间**没有日期。一个「09:30」的 `SYSTEMTIME` 天然 `wYear == 0`，
于是：

* `SetValue({hour=9, minute=30})` 被当成「没有值」，推 `GDT_NONE`，
  **时间永远到不了控件**；
* 绑定模型拿到的是空字符串——用户的时间**凭空消失**。

Win32 这边也是同一件事：`DTM_SETSYSTEMTIME` 收到一个**没有日期**的
`SYSTEMTIME` 会**直接失败**（返回 0），控件保持旧值。

修法有两条，缺一不可：

1. **标记与取值分开**。时间值的「有值」标记是 `wYear != 0`
   （用一个保留年份），「没有值」是**整个 `SYSTEMTIME` 全零**——
   不能用「时钟读数为零」当标记，否则**午夜不可达**。
2. **写控件时补上日期**。Win32 不接受没有日期的值，所以写之前把日期
   部分临时填成**今天**，写完再从模型里去掉。

```cpp
if (kind_ == Kind::Time) {
    if (detail::IsZeroSystemTime(v)) { /* 没有值 */ }
    SYSTEMTIME withDate = v;
    const SYSTEMTIME today = detail::TodaySystemTime();
    withDate.wYear = today.wYear;  // Win32 不接受没有日期的值
    withDate.wMonth = today.wMonth;
    withDate.wDay = today.wDay;
    DateTime_SetSystemtime(hwnd, GDT_VALID, &withDate);
}
```

**通用教训**：一个「空值标记」必须在**整个值域**里是**可达的**。用
`0` / 空字符串 / 全零结构体当标记之前，先确认这个标记**不撞上任何
合法取值**——午夜 `00:00:00`、空列表的第 0 项、数字 `0` 都是这类
陷阱。

### 16.33 写回模型前，**先**更新控件

`MonthCalendar_::SetSelectionText()` 原来是：

```cpp
value = from;
valueEnd = to;
if (bindValue) bindValue->set_if_different(GetSelectionText());  // 读的是旧值
if (!hwnd) return;
::SendMessageW(hwnd, MCM_SETCURSEL, 0, (LPARAM)&value);         // 控件才更新
```

两个问题叠在一起：

1. **写回的是旧值**。`GetSelectionText()` 从**控件**里读选择——控件
   这时还是**改之前**的选择。
2. **重入把值冲掉了**。写回的旧值和模型里的新值**不一样**，于是模型
   触发监听器，监听器回调 `SetSelectionText()`，把 `value` 覆盖成旧
   日期；控件随后也被写成旧日期。

实测：`SetSelectionText("2024-06-15")` 之后，**模型和控件都停在今天**。

修法两条：

* **先更新控件，再写回模型**；
* 写回的文本**从模型构造**，不从控件读回来：

```cpp
if (hwnd) ::SendMessageW(hwnd, MCM_SETCURSEL, 0, (LPARAM)&value);
if (bindValue) bindValue->set_if_different(SelectionTextFromModel());
```

**通用教训**：**写回**模型时用的值，必须是**刚刚设置的那个值**——
不是「从某个来源读回来的当前值」。而「读回来」这个动作放在写入
**之前**，就是典型的时序错误：读回来的必然是**旧**的。

更一般的说法：**先改变世界，再报告变化**。反过来做，报告的就是变化
**之前**的状态。

### 16.34 范围、选中范围这类**约束**要放在模型里

`DateTimePicker::SetRange()` 原来把 `DTM_SETRANGE` 发给控件就完了，
**范围不在模型里**。后果有两个：

* `OnSync()` 没有办法重新推送它，也没法发现它丢了；
* **重建控件**（改任何创建时样式位都会重建）会把范围**整个丢掉**——
  新控件默认没有任何范围。

实测：设了 `2024-01-01 .. 2024-12-31`，然后翻转 `showUpDown`，
`DTM_GETRANGE` 回答「没有范围」。

`MonthCalendar_` 本来就是对的（模型里有 `rangeMin` / `rangeMax`，
`OnSync` 负责推送），日期时间选择器按同样的形状改齐。

**通用教训**：**控件会被重建**。凡是「只存在于原生控件里」的状态，
在重建时都会**静默丢失**。凡是**控件状态**（范围、选中集、多选模式、
排序方式）就该放在**模型**里，由 `OnSync` 负责推送——这样重建之后
`OnCreate` 重新推一遍，状态就回来了。

### 16.35 一个返回值里可能**塞了不止一个**信息

`MCM_GETFIRSTDAYOFWEEK` 的返回值是：

```
  31 30                    15 14 13 12 11 10  9  8  7  6  5  4  3  2  1  0
+-------+-----------------+---------------------------------------------+
|  1    |       0         |                  day of week                 |
+=======+=================+=============================================+
   "已设置"标记                星期几
```

低 16 位是**星期几**，高 16 位是「这个值**是不是被显式设置过**」的标记。

原来的代码把**整个返回值**直接交出去：

```cpp
int GetFirstDayOfWeek() const {
    return hwnd ? (int)::SendMessageW(hwnd, MCM_GETFIRSTDAYOFWEEK, 0, 0) : 0;
}
```

实测：`SetFirstDayOfWeek(1)` 之后 getter 回答 **65537**，不是 1。

修法是**只取低 16 位**：

```cpp
return (int)(::SendMessageW(hwnd, MCM_GETFIRSTDAYOFWEEK, 0, 0) & 0xFFFF);
```

**通用教训**：拿到一个消息返回值之后，先查清楚它的**每个位**是什么
意思。凡是**位域**（几个标志挤在一个整数里），**整体**转发给上层
几乎一定是错的——上层只会把它当一个数用。

`MCM_GETFIRSTDAYOFWEEK` 的实测：

| 设置 | 返回 |
|---|---|
| 未设置 | `0` |
| `SET(0)` | `65536` |
| `SET(1)` | `65537` |
| `SET(6)` | `65542` |

### 16.36 「今天」和「一周的第一天」也是**模型状态**

`MonthCalendar_::SetToday()` 和 `SetFirstDayOfWeek()` 原来把消息发给
控件就完了——**值不在模型里**。于是：

* 重建控件（翻转 `multiSelect` 就会重建）把两个值**整个丢掉**；
* 重建后的日历回到**系统默认的星期几**和**真正的今天**。

实测：设了「今天 = 2001-02-03」，翻转 `multiSelect` 之后
`MCM_GETTODAY` 回答 `2026-10-31`。

修法和范围一样：进模型，`OnCreate` 和 `OnSync` 负责推送。

`SetBoldDates()` 也是同一类问题——`MCM_SETDAYSTATE` 的内容只在控件
里，重建就没了。

**通用教训**：见 §16.34。「控件状态」清单不只有**选中集**和**范围**——
**一周的第一天**、**今天**、**加粗的日期**、**滚动位置**、**排序方式**
都是。列一份「这个控件有哪些状态」的清单，逐个确认它在**模型**里。

### 16.37 Radio 的分组：模型规则必须和原生规则**逐位相等**

Radio 组有两个实现——**模型侧**（`groupStart` 字段）和**原生侧**
（Win32 的 `WS_GROUP` 样式位）。两边对「组从哪开始、到哪结束」的理解
必须完全一样，否则屏幕和模型各说各话。

原生规则实测（4 个 radio，穷举 16 种 `WS_GROUP` 组合，逐对点击测出原生
分组，再和模型分组比对）：

| `WS_GROUP` 位 | 原生分组 | 模型分组 | |
|---|---|---|---|
| `0000` | AAAA | AAAA | 一致 |
| `0100` | AAAA | ABBB | **不一致** |
| `0010` | AAAA | AABB | **不一致** |
| `0110` | ABAA | ABCC | **不一致** |
| `0001` | AAAA | AAAB | **不一致** |
| `0101` | ABBA | ABBC | **不一致** |
| `0011` | AABA | AABC | **不一致** |
| `0111` | ABCA | ABCD | **不一致** |
| `1100` | ABBB | ABBB | 一致 |
| `1010` | AABB | AABB | 一致 |
| `1110` | ABCC | ABCC | 一致 |
| `1111` | ABCD | ABCD | 一致 |

规律很干净：**所有不一致的组合，第 0 个 radio 都没有 `WS_GROUP`。**
Win32 在这种情况下不封口第一组，第 0 个 radio 落进最后一个带 `WS_GROUP`
的 radio 所在的那一组——而模型认为它独立成组。

```text
Radio A, B(groupStart), C
  点 A，再点 B
    模型：A、B 不同组 → A 保持选中
    屏幕：A、B 同组   → A 被清掉
```

修法：`WS_GROUP` 设在**模型的组起始** radio 上（详见 §12.3.3），16 种
组合下原生分组与模型分组全部相等。

**测量时的坑。** 判定「原生分组」不能靠「点了 B 之后 A 还在不在」——
那测的是**点击**的行为，而 Win32 的自动互斥**只在用户点击时发生**。
正确做法是「点 i，再点 j，看 j 是否把 i 清掉了」，且两个点击之间**不能**
重置状态（重置成全不选中会把要观察的现象抹掉）。第一版探针就是在这里
写错了，测出来的矩阵自相矛盾。

### 16.38 样式位在**运行期**也能改

Win32 **认运行期改的 `WS_GROUP` 位**：改完样式，分组立刻随之改变，
不需要重建控件（实测）。所以 `groupStart` 这个**公开可变**字段在运行期
被改动后，原生侧是能跟上的——`Radio::OnSync` 现在按模型的组起始重新
施加这个位（`WS_TABSTOP` 同理：组起始是整组的唯一 tab stop）。

走的是 **`RequestSync`** 而不是 `RequestLayout`：后者只做 measure +
arrange，原生控件由**另一个 sync pass** 更新（§12）。两个 API 都收**根
控件**——传一个已经被 `move` 掉的 `unique_ptr` 等于什么都没做，而且
**不报错**。

**通用教训**：§13.2 讲的是样式位「写一次就再也不动」是 bug；这一条是
它的**另一半**——可变的字段要在每次 sync 时**重新推导**出对应的样式位，
而不是只在 `OnCreate` 里算一次。判据是「这个字段的值会不会变」，
不是「这个位在不在 `OnCreate` 里设过」。

### 16.39 样式位分两类：**行为位**与**外观位**

`detail::ApplyStyleBits` 原来**一律**带 `SWP_FRAMECHANGED`。这个标志并
不便宜——实测（同一台机器，20000 次样式翻转，无主题控件）：

| 控件 | 带 `SWP_FRAMECHANGED` | 不带 |
|---|---|---|
| `BUTTON`   | 398 µs/次 | 33 µs/次 |
| `STATIC`   | 395 µs/次 | 29 µs/次 |
| `EDIT`     | 395 µs/次 | 28 µs/次 |
| `LISTVIEW` | 405 µs/次 | 27 µs/次 |
| `TREEVIEW` | 913 µs/次 | 401 µs/次 |

也就是**贵 10~14 倍**。而它带来的只有一次 `WM_NCCALCSIZE`——**并不会触发
重绘**（实测：三种改样式的方式——裸 `SetWindowLong`、`SetWindowPos`、
`SetWindowPos + SWP_FRAMECHANGED`——都不产生 `WM_PAINT`；`SWP_FRAMECHANGED`
只多一次 `WM_NCCALCSIZE`）。

关键在于**样式位分两类**：

* **行为位**（BEHAVIOUR）——改变控件的**响应**，不改变它**画成什么样**：
  `ES_NUMBER`（拒收非数字）、`ES_UPPERCASE` / `ES_LOWERCASE`（强制大小写）、
  `ES_WANTRETURN`（回车是换行还是触发默认按钮）、`BS_AUTO3STATE`（第三态）、
  `WS_GROUP`（哪些 radio 互斥）、`WS_TABSTOP`（是否在 tab 序里）、
  `ACS_AUTOPLAY`（打开片段时是否自动播放）。
  **实测：这些位只靠样式字就生效**，不需要重算非客户区。

* **外观位**（APPEARANCE）——改变控件**怎么画**：`SS_RIGHT` / `SS_CENTER`
  （标题对齐）、`TVS_CHECKBOXES` / `LVS_EX_CHECKBOXES`（画出复选框）、
  `BS_LEFTTEXT`（标题挪到框左边）、`SBS_VERT` / `PBS_VERTICAL` /
  `TBS_VERT`（朝向）、`LVS_EDITLABELS`（可重命名）、`TBSTYLE_LIST`。
  这些需要非客户区重算，控件才会按新样式画。

于是 `ApplyStyleBits` 拆成两个：

```cpp
detail::ApplyStyleBits(hwnd, ES_NUMBER, want ? ES_NUMBER : 0);               // 行为位
detail::ApplyStyleBitsFrame(hwnd, BS_LEFTTEXT, leftText ? BS_LEFTTEXT : 0);  // 外观位
```

* `ApplyStyleBits` —— 行为位：**不**带 `SWP_FRAMECHANGED`。
* `ApplyStyleBitsFrame` —— 外观位：带 `SWP_FRAMECHANGED`。

**为什么值得做**：贵 10~14 倍的标志，就不该花在行为位上；而这条路径
（sync pass）在每次布局时都会走。

SDK 层的实测（同一个 `Edit`，运行期翻转该位后 `RequestSync`）：

| 位 | 类别 | 每次变更 |
|---|---|---|
| `ES_NUMBER` | 行为位 | **19.68 µs** |
| `ES_PASSWORD` | 外观位 | **340.20 µs** |

差 **17 倍**。改动之前两者都是 340 µs——行为位白付了 17 倍的钱。

**注意**：拆分是**按位**判定的，不是按控件判定的。同一个控件上两类位都有
（`Edit` 的 `ES_NUMBER` 是行为位、`ES_PASSWORD` 是外观位），所以同一个
`OnSync` 里可以同时调用两个版本。

**另一个坑**：`ApplyStyleBits` 的「样式没变就提前返回」守卫**依然保留**。
没有它，每次 sync 都会真的改一次样式并重算一次非客户区——那才是每帧都
触发。




### 16.40 sync pass 必须**幂等**：没变的东西不许碰

一个 layout pass 的成本，不在「真的要改」的控件上，而在**根本没变的**控件
上——因为后者占绝大多数。

实测（SDK 内部，同一台机器）：

| 动作 | 每次 |
|---|---|
| `InvalidateRect(TRUE)` + `UpdateWindow`（一对） | **125~208 µs** |
| 空操作的 `SetWindowPos`（位置尺寸都没变） | **6.7 µs** |
| 读一次标题并比较 | **0.01~1.5 µs** |

也就是说，**一次幂等的 sync pass，60~95% 的时间花在了「重画一遍没变的
控件」上**。

#### 16.40.1 重画要**条件化**

`Button` / `Label` / `Checkbox` / `Radio` 的 `OnSync` 原本**无条件**地以

```cpp
::InvalidateRect(hwnd, nullptr, TRUE);   // erase = TRUE
::UpdateWindow(hwnd);                    // 同步重画
```

收尾。这一对之所以昂贵，是因为 `UpdateWindow` 是**同步**的：它当场把控件
画一遍。

改法是把「画出来的东西变了没有」记成一个 `bool painted`，收尾时改成

```cpp
detail::RepaintIfChanged(hwnd, painted);
```

`painted` 为真的条件是**画出来的东西**变了：标题变了、勾选态变了、外观
样式位翻了、或者**尺寸**变了。

**为什么尺寸变了也要重画**：resize 会让更新区变成**残缺的**——旧客户区
和新客户区是两个不同的矩形，它们的并集可能盖不住整个客户区，落在外面的
像素**永远不会被画到**。这就是那个「中间有个洞」的 bug 的成因。`UpdateWindow`
**单独用不能**修好它，只有 `InvalidateRect(hwnd, nullptr, TRUE)` 能——整个
客户区和任何东西求并，得到的还是整个客户区。

实测（像素级）：一个标题变了、随后又被 resize 的 `STATIC`，**没有**整块
invalidate 时，9000 个客户区像素里有 9000 个落在更新区**之外**；有整块
invalidate 时是 0 个。

#### 16.40.2 位置要**缓存**

`SetWindowPos` 到窗口**已经在**的位置不是免费的（~6.7 µs），而它过去是对
**每个**控件在**每次** sync pass 上都发一次的。

于是 `Widget` 记住上次真正推下去的**像素**矩形：

```cpp
detail::RectPx posApplied_{ -1, -1, -1, -1 };
bool posAppliedValid_ = false;   // 首次 sync 一定会推
bool sizeChanged_ = false;       // 这一次 sync 改的是尺寸吗
```

缓存放在**像素**空间——`SetWindowPos` 工作的那个空间——所以比较不会和实际
推下去的东西对不上。DIP→px 的换算只在 `ToPx` 里做一次，用的是 SDK 唯一
那条舍入规则。

**缓存什么时候必须失效**：窗口被**重建**的时候。重建出来的窗口是一个
**新**的 HWND，它对自己的位置一无所知（落在 (0,0)，尺寸未知）。所以
`detail::RecreateWidget` 会把 `posAppliedValid_` 清成 `false`，`Pager` 清理
被它连带销毁的子控件时也一样。

`sizeChanged_` 描述的是**这一次** pass，不是「历史上改过」——所以在矩形
没变的那条分支上必须**清掉**。忘了清，每个控件就会永远觉得自己该重画，
而那正是这一整轮优化要消掉的开销。

#### 16.40.3 其它几处也要缓存

| 位置 | 原来 | 现在 |
|---|---|---|
| `EnableWindow` | 每次 sync 都发 | `enabledApplied_` 缓存 |
| `Widget::ApplyVisible` | 每次 tab pass 都发 `SetWindowPos` | **读回原生 style word** 比对 |
| `ScrollView_::ApplyVisible` | 每次 sync 都对 viewport + bar 各发一遍 | **读回原生 style word** 比对（`acceptFiles` 仍用缓存） |
| `Edit` 的 `EM_SETCUEBANNER` | 空字段每次 sync 都发 | `cueBannerApplied_` / `cueBannerSuppressed_` 缓存 |

#### 16.40.3.1 可见性**不能**缓存「输入」，必须读回原生状态

`Widget::ApplyVisible` 曾经缓存**两个输入**（`show` 和 `visible`），只在
两者都没变时跳过 `SetWindowPos`。这个设计是**错的**——见
[§16.41](#16411-wm_setredraw-true-会把隐藏窗口重新显示出来)。

理由：缓存记的是「**SDK 认为**窗口是什么状态」，而原生窗口的可见性可以
被 SDK 之外的代码改掉。任何一处改动都会让缓存说谎，而缓存说谎的代价是
**窗口永远回不到正确状态**——因为缓存说「没变」，于是那次本该纠正它的
`SetWindowPos` 永远不会被发出。

正确的做法是**读回原生状态**：一次 `GetWindowLongW(hwnd, GWL_STYLE)`，
看 `WS_VISIBLE` 位。它

* 不会过期——问的就是窗口本身；
* 没有任何副作用——不发消息、不改状态；
* 比缓存更便宜——一次 `GetWindowLongW` 比一串分支判断还快。

于是：

```cpp
const bool wantVisible = (show && visible);
const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
if (((style & WS_VISIBLE) != 0) == wantVisible) return;   // 已经是对的，什么都不做
::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
               (wantVisible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
```

`visible` 那一半仍然要参与判断：控件**自己**被应用隐藏了
（`visible = false`），即使容器说「显示」，它也必须保持隐藏。

`ScrollView_::ApplyVisible` 同理——它的 `viewport` 和 `bar` 都没有
`hwnd`，所以同样只能读回 style word。`AppliedState` 缓存保留，但**只
缓存 `acceptFiles`**（这个没有别人会偷偷改），可见性**和** `enabled`
都不再进缓存——`enabled` 的理由见
[§16.43](#16413-sbm_setscrollinfo-会把控件重新启用)。

#### 16.40.4 读标题**不要分配内存**

`CaptionNeedsUpdate` 在 sync 热路径上对**每个**控件调用一次，而它原本
是 `WindowCaption(hwnd) != want`——`WindowCaption` 返回 `std::wstring`，
**每次比较都堆分配一次**。

改成分三步，最便宜的先做：

1. 先比**长度**。长度不同就是不同，根本不用读。
2. 短标题读进**栈上**的缓冲区再 `memcmp`。这覆盖了绝大多数真实标题。
3. 超过栈缓冲区的走原来的堆路径——正确性**不依赖**缓冲区大小。

同样地，`Button::OnSync` 里的 `const std::wstring want = bindText ? bindText->get() : text;`
也去掉了拷贝：三元表达式的两个分支一个是 `const std::wstring&`、一个是
`std::wstring`，结果类型被**提升**成了值，于是每次 sync 都拷一份整个
字符串。

#### 16.40.5 换行的结果也要**缓存**

`Label` 的 `wrap` 模式要在 sync pass 里把文本**断开**——一次分词加每个词
一次文本测量。对一棵**没变**的树，这笔开销每次 frame 都付一遍，而结果**根本
不可能变**。

缓存的键是**文本 + 宽度 + DPI 比例**：宽度会随窗口 resize 变，文本会随
模型变。

#### 16.40.6 实测

16 个控件的一次幂等 layout+sync：

| 控件 | 改动前 | 改动后 | 倍数 |
|---|---|---|---|
| `Radio`   | 214.3 µs | 3.2 µs | **67×** |
| `Checkbox`| 156.4 µs | 3.0 µs | **52×** |
| `Button`  | 220.5 µs | 2.0 µs | **110×** |
| `Label`   |  90.8 µs | 1.7 µs | **53×** |

整套测量的探针是 `probe_sync_bench`（可复现）：

```
=== raw native costs ===

  a no-op SetWindowPos                  6.144 us
  InvalidateRect(TRUE)+UpdateWindow    81.485 us

=== an idempotent layout+sync pass (21 widgets) ===

  the whole pass                      57.754 us
  per widget                           2.750 us
  the layout pass alone                 3.289 us
  the sync pass alone                  51.516 us
```

**注意**：上面那张「改动前」的表里的数字，是**单个控件**的 sync 成本；
`probe_sync_bench` 里的 2.75 µs 是**一整棵树**的平均值（21 个控件），
两者不可直接比较——一个是「这个控件的 sync 有多贵」，另一个是「整棵树
一次 pass 摊到每个控件有多贵」。

回归探针：`probe_sync_repaint_idempotent`（外侧重画计数）、
`probe_sync_cache`（位置缓存 + 标题比较的正确性）、
`probe_sync_bench`（基准测量）。

#### 16.41 `WM_SETREDRAW TRUE` 会把隐藏窗口重新显示出来

这一节记录一个**实测出来的 Win32 行为**，以及它引发的连锁 bug。

**实测结果**（原始 Win32，不经过 SDK）：

```
hidden                             wsvis=0 isVisible=0
after WM_SETREDRAW TRUE            wsvis=1 isVisible=1   <-- 复活了！
hidden again                       wsvis=0 isVisible=0
after RedrawWindow                 wsvis=0 isVisible=0
hidden again 2                     wsvis=0 isVisible=0
after DeferWindowPos               wsvis=0 isVisible=0
hidden again 3                     wsvis=0 isVisible=0
after ShowWindow SW_SHOW           wsvis=1 isVisible=1
```

也就是说，把隐藏窗口的 `WS_VISIBLE` 位弄回来的办法只有两个：显式的
`SW_SHOW`，和 **`WM_SETREDRAW TRUE`**。后者完全不像——它听起来只是
「重新打开绘制」。

**它怎么变成 bug 的**：`ScrollView_::OnSync` 用

```cpp
::SendMessageW(viewport, WM_SETREDRAW, FALSE, 0);   // 关上绘制阀门
...                                                  // 移动子控件
::SendMessageW(viewport, WM_SETREDRAW, TRUE, 0);    // 打开阀门
```

来把整棵子树的重绘攒成一次。而一个**没有选中**的页签里的
`ScrollView`，它的 `viewport` 正是被隐藏的。打开绘制阀门 = **把它显示
出来**。于是隐藏页的内容浮到了选中页上面。

**缓存让情况更糟**。当时 `Widget::ApplyVisible` 缓存的是**输入**
（`show` / `visible`）。`WM_SETREDRAW` 没有改这两个输入，所以缓存说
「没变」，**跳过了那次本该纠正它的 `SetWindowPos`**。窗口就此一直可见
——而且是**永久**的，因为缓存永远认为状态是对的。

**修复**分两半：

1. **根因**：`ScrollView_::OnSync` 只在 viewport **真的可见**时才去开
   它的绘制阀门。隐藏的 viewport 本来就没有东西要重画，跳过整段红舞
   既正确又更便宜。
2. **兜底**：`Widget::ApplyVisible` 和 `ScrollView_::ApplyVisible` 改成
   **读回原生 style word**（见 [§16.40.3.1](#164031-可见性不能缓存输入必须读回原生状态)）。
   这样即使有别处把窗口显示了出来，下一次 pass 也会把它纠正回去——而
   不是像缓存那样**永久相信一个已经错了的状态**。

回归探针：`probe_setredraw_visibility`（覆盖「隐藏页不被复活」「切过去
能显示」「切回来能隐藏」三个方向，以及原始 Win32 行为本身的对照）。
`probe_scrollview_hidden_tab` 覆盖同一条路径的自同步版本（`scrollTo`）。

#### 16.42 「签名」比较不要再分配内存

`MenuBar_` / `Toolbar_` / `Rebar_` / `TabControl_` 都要判断「模型变了吗」。
它们的做法是**建一份签名**再和上次存的比：

```cpp
const std::vector<ButtonSignature> sig = Signature();   // 每个按钮一次堆分配
if (sig != buttonsPushed_) { ... }
```

问题在于这个函数**每次 sync 都跑**，而签名里全是 `wstring`——所以一棵
没变的工具栏，每帧要分配「按钮个数」个字符串，再加上向量本身的分配，
然后**全部扔掉**。

**改成并排比较**：模型和上次存的签名一起遍历，逐项比对。模型没变时
成本是每项一次字符串比较，**零分配**。

```cpp
bool MatchesSignature(const std::vector<ButtonSignature>& sig) const {
    if (sig.size() != buttons.size()) return false;
    for (size_t i = 0; i < buttons.size(); ++i) {
        if (sig[i].text != buttons[i].text) return false;
        ...
    }
    return true;
}
```

签名**本身**只在**真的变了**的时候才重建——因为重建它的那条路径本来
就需要它。

同样的处理落在：

| 位置 | 原来 |
|---|---|
| `MenuBar_::OnSync` | 每次 sync 建一份 `vector<vector<wstring>>` |
| `Toolbar_::OnSync` | 每次 sync 建一份 `vector<ButtonSignature>` |
| `Rebar_::SyncBands` | 每次 sync 建一份 `vector<BandSignature>` |
| `TabControl_::OnSync` | 每次 sync 建一份 `vector<wstring>`（标题） |

`DateTimePicker::effectiveFormat()` 也是同一类：它返回 `std::wstring`
**值**，每次 sync 都为格式串分配一次。改成返回**成员引用**，默认格式在
`kind_` 变化时才重新解析——`kind_` 是**公开字段**，所以解析结果必须跟着
它走，但「有没有变」是一次整数比较。

`ComboBox_::ApplyPendingText()` 里的 `const std::wstring want =
bindText->get();` 同理：`get()` 返回的是**常量引用**，拷贝它是一次纯粹
的堆分配。

#### 16.43 `SBM_SETSCROLLINFO` 会把控件**重新启用**

这一节记录第二个实测出来的 Win32 行为——它和
[§16.41](#16411-wm_setredraw-true-会把隐藏窗口重新显示出来) 是**同一个
形状**的 bug：SDK 自己发出的某个消息，把 SDK 刚刚推上去的状态**抹掉**了。

**现象**：`ScrollView` 的滚动条在被 `enabled = false` 禁用之后，一次
sync pass 就自己变回可用；`probe_widget_state` 的
`ScrollView scrollbar honours enabled=false` 挂了。

**定位**：逐步二分。style word 的差值就是答案：

| 操作 | style word | `IsWindowEnabled` |
|---|---|---|
| 刚创建 | `0x50000001` | 1 |
| `EnableWindow(bar, FALSE)` | `0x58000001` | 0 |
| `SBM_SETSCROLLINFO` | **`0x50000001`** | **1** |

`0x08000000` 就是 `WS_DISABLED`。也就是说 **`SBM_SETSCROLLINFO` 会清掉
`WS_DISABLED`**——滚动条控件在收到范围更新时，把自己重新设成可用状态。

**为什么缓存救不了**：`ScrollView_::ApplyVisible` 之前用 `AppliedState`
缓存 `enabled`，只在「模型变了」时才发 `EnableWindow`。控件自己抹掉
`WS_DISABLED` 之后，模型没变、缓存没变，于是 `EnableWindow(FALSE)` **再也
不会重发**——禁用状态被**永久**丢弃。

这和 §16.41 是同一个教训：**缓存记的是「SDK 认为窗口是什么状态」，
而原生窗口的状态可以被 SDK 之外的代码改掉**。§16.41 里动手改的是
`WM_SETREDRAW`，这里动手改的是控件自己。

**修法**：和 §16.41 一样，**读回原生 style word** 来判断 `enabled`，
不再信任缓存：

```cpp
const LONG style = ::GetWindowLongW(h, GWL_STYLE);
const bool isEnabled  = (style & WS_DISABLED) == 0;
const bool needEnabled = (isEnabled != enabled);
```

代价是每窗口一次 `GetWindowLongW`（比 `EnableWindow` + 样式传播便宜
得多），换来的是**状态永远不会丢**。

同样的修法落在**所有**会发消息的控件上：

| 位置 | 说明 |
|---|---|
| `Widget::SyncPosAndEnable` | 共享路径，改成读回 `WS_DISABLED` |
| `ScrollView_::ApplyVisible` | viewport + bar 各自读回 |
| `Scrollbar_::OnSync` | `SetScrollInfo` 在 `SyncPosAndEnable` **之后**发，所以要在**之后**补一次禁用 |

`Scrollbar_` 那一条值得单独说：它的 `OnSync` 先调共享路径（推
`enabled`），**再**发 `SBM_SETSCROLLINFO`（把禁用抹掉）。所以共享路径
推对了也没用——必须在范围推送**之后**再推一次。

**顺带删掉** `Widget::enabledApplied_` 这个缓存：它的存在理由（避免
每次都发 `EnableWindow`）现在由「读回 style word」这个更便宜的手段
覆盖了，缓存反而是**错误的**信息来源。

覆盖这条路径的探针：`probe_widget_state`。

### 16.44 注释是**给人**看的，不是给编译器看的

`gui.hpp` 里大量的文字记录的是**为什么**：某个 Win32 行为是怎么实测出来的、
某个替代方案为什么被否掉、某个缓存为什么是错的。这些文字对**读代码的人**
极有价值，但对**只编译这个头文件的机器**毫无价值。

所以仓库里保留带注释的 `gui.hpp`，同时提供一个剥离版 `gui_min.hpp`：
**声明完全相同、行为完全相同**，只是没有注释、没有空行。

| | 行数 | 字节 |
|---|---|---|
| `gui.hpp` | 28 182 | 1 385 857 |
| `gui_min.hpp` | 12 518 | 503 623 |

**剥离器必须做词法分析，不能做模式匹配**。这是整个设计的关键：

| 陷阱 | 例子 | 模式匹配的结果 | 词法分析的结果 |
|---|---|---|---|
| 字符串里的 `//` | `L"http://x"` | 后面全被吃掉 | 正确保留 |
| 除法里的 `/` | `a / b` | 可能误判为注释开头 | 正确识别 |
| raw string 里的 `/*` | `R"(a /* b)"` | 提前结束块注释 | 正确识别 |
| 转义引号 | `L"a\"b"` | 字符串提前结束 | 正确识别 |

所以 `tools/strip_comments.cpp` 是一个**小型词法分析器**：它逐字符扫描，
跟踪「当前在字符串里 / 在字符字面量里 / 在 raw string 里 / 在块注释里」四种
状态，只在**真正是注释**的地方下刀。

**扫描器必须在整个文件上跑，不能逐行处理**。这一条是被测试逼出来的：
逐行扫描的版本处理不了**跨行 raw string**：

```cpp
const char* r = R"(one
two // three)xyz";
```

第一行找不到终止符 `)xyz"`，逐行扫描的版本会把**后面整个文件**当成
raw string 的内容悄悄丢掉。改成全文扫描、只在**报告行位置**时才分行，
这个问题就不存在了。

`tools/probe_strip_comments.cpp` 用 18 个用例把这些陷阱全部钉住——每个
用例给一段源码和它**应该**被剥离成的样子。这比「肉眼看输出对不对」可靠
得多：剥离器最危险的失败模式是**静默地吃掉代码**，而那种错误在编译期
常常不报错。

**预处理器指令原样保留**。这不是风格选择，是**硬性要求**：

- 预处理器**不懂** `//`。一行 `#define X 1  // 说明` 里的 `// 说明` 对预处理器
  来说是**代码的一部分**（虽然实际上无害，但 `#if 0` 里的 `//` 会让整行变成
  非法的预处理指令）。
- `#if` / `#else` / `#endif` 的**嵌套必须存活**。把指令注释掉会让整个文件
  的条件编译塌掉。

所以剥离器对以 `#` 开头的行**逐字复制**（含缩进——缩进是让 `#if` 块可读的
唯一线索）。

**验证方式不是「看起来对」，而是「跑一遍」**。`run_probes_min.bat` 用**同样
的 201 个探针**、同样的检查项，只是把 include 路径上的 `gui.hpp` 换成剥离版。
探针源码一个字都不用改——它们全都 `#include "gui.hpp"`，换的是**编译器看到
的是哪一个文件**。

这一步是有意义的，因为它覆盖的是**行为**而不是文本：一个剥离器如果吃掉了
字符串字面量里的 `//`，或者弄乱了 `#if` 的嵌套，产出的文件可能**仍然编译**
但**行为已经变了**——而回归探针正是抓这种问题的。

补充一个更严格的检查：`g++ -E -P` 对两个头文件做预处理，输出的行数
（163 004）**完全相同**，逐行 diff 只有空白差异和 `__FILE__` 路径差异。
这说明剥离前后的**代码语义**是逐字节等价的。

工具：

| 工具 | 作用 |
|---|---|
| `tools/strip_comments.cpp` | 剥离器本体 |
| `tools/probe_strip_comments.cpp` | 18 个边缘用例：字符串里的 `//`、跨行 raw string、`#if` 嵌套…… |
| `build_min_header.bat` | 生成 `gui_min.hpp`，并**当场验证它能编译** |
| `run_probes_min.bat` | 用剥离版跑全量回归 |
| `probe_list.txt` | 探针清单，两个 runner 共用，避免跑偏 |

## 17. 长任务：后台线程 + 模型通道 + `postToUi`

这一章讲「点一个按钮跑一个十几分钟的方法，并把过程写进文本框」这件事。

SDK 提供**两层**通用能力：

| 层 | API | 解决什么 |
|---|---|---|
| 第一层 | `Observable::set` **线程安全** | 后台线程可以直接改**绑定模型**——值立刻生效，推送控件自动搬到 UI 线程 |
| 第二层 | `Widget::SetValue(...)` **统一入口** | 一个名字设置任何控件的值：文本 / 数字 / 开关 |

再加一条**低层**的桥：`Application::postToUi(fn)`，用于那些**不是值**的
事情（启用按钮、关闭窗口、弹菜单）。

### 17.1 为什么后台任务**必须**离开 UI 线程

Win32 的 UI 线程同时是**消息泵**。只要它在跑一段长代码，消息队列就不再
被消费，后果是：

- 窗口不再重绘（屏幕上的内容停住）；
- 鼠标点击、拖动、最小化、关闭**全部无响应**；
- Windows 判定「未响应」，弹出灰色的「不是 responding」遮罩。

一个十几分钟的方法跑在 UI 线程上，症状就是**整个窗口死了十几分钟**。
这是 Win32 的硬约束，不是风格问题。

### 17.2 但后台线程**不能**碰控件

于是有了第二个约束：**工作线程不能碰 HWND**。

- HWND 属于创建它的那条线程；跨线程调用控件的消息不是线程安全的。
- 更实际的问题是：**控件背后的模型也不能碰**。SDK 的同步流程
  （§12）在 UI 线程上读模型、写控件；后台线程同时改模型，就是在
  一份数据上并发读写——数据竞争，而且症状随机。

所以后台线程**只能**做纯计算，然后把「要报告的东西」**排队**给 UI 线程。

### 17.3 第一层：模型是线程安全的通道

先说清楚**原来**的问题，因为它是这一层存在的全部理由。

绑定控件的 watcher 闭包会去**动控件**：调用 `Progress::SetValue`、
`Label::SetText`，而这些最终是 `SendMessageW(hwnd, ...)`。控件的 HWND
属于 UI 线程，**跨线程的 `SendMessage` 是被 Windows 封送（marshal）的**：

> 投递方**阻塞**，直到接收线程把消息处理掉。

于是两个线程必须**同时**在跑。如果 UI 线程此刻正在**等**工作线程
（「启动任务然后等它完成」就是这个样子），那就是：

> 工作线程在等 UI 线程，UI 线程在等工作线程。

**死锁。** 这不是理论问题——`probe_worker_model_write` 在修复前**必然**
挂死。

#### 修法：把「写值」和「推控件」拆开

```
工作线程                          UI 线程
   │                                │
   │ model.set(42)                  │
   │   ├─ 写值（加锁）  ← 立刻        │
   │   └─ 推控件 ──────── 排队 ────► │ apply(v)
   │                                │
   └─ 立刻返回，值已经可读            └─ 动 HWND（这里才是该动的地方）
```

- **值**在调用者线程上**立刻**写入（加锁），所以后台线程马上就能读回
  自己刚写的值。`std::wstring` 也不会被撕裂。
- **推控件**被**搬到 UI 线程**，所以永远不会有跨线程的 `SendMessage`，
  也就没有死锁。

#### 实现要点

**（一）`Application` 要记住自己的 UI 线程。**

```cpp
std::atomic<DWORD> uiThreadId_{ 0 };   // 第一个窗口创建时记录
bool IsUiThread() const {
    const DWORD id = uiThreadId_.load(std::memory_order_acquire);
    if (id == 0) return false;         // 还没有窗口 → 谁都不是 UI 线程
    return ::GetCurrentThreadId() == id;
}
```

用 `compare_exchange_strong`，所以**第一个**窗口决定 UI 线程——后面在别的
线程上创建的窗口不会把队列搬到另一个线程上去（整个 `Application` 只有
一条唤醒队列）。

**（二）`Widget::watch` 把 watcher 包一层。**

```cpp
template<class T, class F>
std::function<void(const T&)> MakeThreadSafeApply(F&& apply) {
    auto self = selfPtr();               // 控件在**调用时**解析，不是绑定时
    return [self, apply = std::forward<F>(apply)](const T& v) {
        Widget* w = *self;
        if (!w) return;
        Application* app = w->owner_;
        if (!app) { apply(v); return; }              // 没 owner → 没有 HWND
        if (detail::IsUiThreadOf(app)) { apply(v); return; }   // UI 线程 → 就地
        detail::RunOnUiOf(app, [self, apply, v] {     // 别的线程 → 排队
            Widget* ww = *self;
            if (!ww) return;
            apply(v);
        });
    };
}
```

三个细节：

- **值是**拷贝**进去的**。排队出去的闭包活得比这次调用久，它不能持有
  指向 `Observable` 的引用——那时 `Observable` 可能已经没了。
- **控件是**调用时**解析的**（`*self`），不是绑定时。控件可能在绑定之后
  被 **move** 过，那时 `this` 指向的是被移走的那个对象。见 `Widget::selfPtr`。
- **UI 线程上就地执行，不排队**。排队的话，UI 线程上的调用者要等到下一次
  消息泵才能看到自己的改动——「设了值再读回来」这种写法就废了，同步
  流程也会和模型打架。

**（三）`Observable` 的值要加锁。**

```cpp
mutable std::mutex valueMutex_;
T get() const { std::lock_guard<std::mutex> lk(valueMutex_); return value_; }
```

`get()` 现在返回**副本**而不是引用：跨线程时，一个指向模型的引用在模型
被另一个线程改写的瞬间就**悬空**了。SDK 内部所有读点本来也都是拷贝，
所以代价只有一次拷贝。

锁**不会**跨通知持有——watcher 可以写回模型（绑定控件的写回路径），
非递归互斥量被同线程拿两次就是死锁。所以：加锁写值 → **放锁** → 用**快照**
通知。

**（四）watcher 表也要加锁——而且锁在表里面。**

值的锁只保护**值**。watcher **表**（`slots` / `alive` / `orphaned`）曾经
**完全没有保护**，而那是一个**真实的数据竞争**，不是理论上的。

表的**写入方**是 UI 线程（`connect()` 绑定控件、`disconnect()` 控件销毁、
`~Binding` 注销、`~Observable` 标记 orphaned），表的**读取方**是
`notify()`——而 `notify()` 跑在**调用 `set()` 的那个线程**上。第一层做完
之后，那可以是**工作线程**。

实测：工作线程 `set()`、UI 线程 `connect()` 同时进行，**访问冲突**
（vector 在被拷贝的同时被扩容）。

所以表有自己的锁，而**这把锁住在表里面**，不住在 `Observable` 里：

```cpp
struct WatcherMap {
    mutable std::mutex mutex;                 // ← 表自己的锁
    std::vector<std::function<void(const T&)>> slots;
    std::vector<bool> alive;
    bool orphaned = false;
};
```

**为什么不住在 `Observable` 里。** 这是被设计**逼**出来的：`Binding` 只
持有表的 `weak_ptr`，它的析构函数直接写 `alive[id]` / `slots[id]`——
既没有 `Observable` 的引用，也不保证 `Observable` 还活着。`Observable`
里的锁**保护不了**那次写入。

取值路径的顺序也要注意：`notify()` 在**锁外**调用 watcher（watcher 可能
`connect()` / `disconnect()` / 销毁 `Observable`，持锁调用就是死锁），
只在**取快照**和**每次调用前读 `alive`** 时短暂持锁。

**（五）`Observable<T>` 的 `T` 必须可拷贝。**

跨线程推送靠的是把值**拷贝**进排队闭包——闭包活得比这次调用久，它不能
持有指向 `Observable` 的引用。

可拷贝的 `T` 是这条路径的前提，所以要求**写在类上**，而不是让它在模板
深处炸成一堆替换错误：

```cpp
static_assert(std::is_copy_constructible_v<T>,
              "Observable<T> requires a copy-constructible T: ...");
```

SDK 自己绑定的每一种类型（`std::wstring` / `int` / `bool` /
`std::vector<int>`）都是可拷贝的。

### 17.4 `postToUi`：不是值的那部分

```cpp
bool Application::postToUi(std::function<void()> fn);
bool Widget::postToUi(std::function<void()> fn);
```

**任何线程**都可以调用，包括 UI 线程自己。回调在 **UI 线程**上执行，
按**投递顺序**，一次一个。

`Widget::postToUi` 是同一个功能的简写——当回调是关于**这个控件**（或它
拥有的东西）时，用它就不用另外捕获 `Application` 了。控件还没有 owner
（还没被显示）时，它没有 `Application` 可投递，于是调用是**空操作**，
返回 false。

实现由三部分组成：

| 部分 | 角色 |
|---|---|
| `uiQueue_` + `uiQueueMutex_` | 线程安全的回调队列（`std::deque<std::function<void()>>`） |
| `Application::kUiWakeMsg`（`WM_APP + 0x52`） | 把 UI 线程叫醒的那条私有消息 |
| `uiWakeHwnd_` / `uiWakeInFlight_` | 唤醒目标与「已有一条唤醒在途」的标记 |

有五条设计决定值得单独说。

**（一）唤醒用 `PostMessage`，不是 `SendMessage`。**

`SendMessage` 会**阻塞**投递方，直到 UI 线程处理完。如果 UI 线程此刻
正在等这个工作线程（关窗时的 `join`，或者一个模态对话框），那就是
**死锁**。`PostMessage` 不阻塞，所以不存在这一层耦合。

**（二）唤醒消息的条数是有界的（`uiWakeInFlight_`）。**

工作线程写一千行日志，如果每次投递都 post 一条消息，UI 线程就要处理
一千条消息，其中**九百九十九条是「队列空了」**。所以任意时刻**最多一条**
唤醒消息在途：

- 投递时在**锁内**判断「已经有一条在途吗」；有就**不 post**——
  **已经有一条唤醒在路上**，它会把队列里的东西一起取走；
- 唤醒的处理函数跑**一个**回调，然后如果队列还满着，**重新武装**一次唤醒。

于是消息的条数和队列的长度**无关**，只和「UI 线程处理得多快」有关。

**（二之一）这个判断必须和「队列空不空」在**同一把锁**里做。**

这是一个真实的竞态，值得写下来：

* 竞态的**形状**：投递方在「处理函数发现队列空」和「处理函数清掉
  `uiWakeInFlight_`」之间的**缝隙**里推了一个回调。此时标志还是
  「在途」，投递方认为「已经有一条唤醒在路上」，于是**不 post**。
  结果：队列里躺着那个回调，而**再也不会有人来取**。
* 症状：日志**静静地停住**了——没有崩溃，没有报错，只是后半段没了。
* **修法**：两个事实放在**同一把锁**下，检查和推送因此**不可能**交错。

**（三）唤醒目标必须跟着**活着的窗口**走。**

`uiWakeHwnd_` 是唤醒消息的收件人。它必须是一个**活着的**、**属于这个
Application** 的窗口：

* 窗口被销毁时，Windows 可能把那个句柄**回收**给别人的窗口。往一个
  回收后的句柄投递，唤醒消息就**送到了别人的窗口**上。
* 所以 `WM_DESTROY` 里要把目标**清掉**——或者交给**另一个还活着的窗口**
  （多窗口应用关掉第一个窗口后还能继续工作）。
* 交给新目标之后，还要**重新唤醒**一次：刚才那条唤醒是投给正在销毁的
  窗口的，它随着窗口一起**丢了**，队列里剩下的回调就再也没人来取。

### 17.5 第二层：统一的改值入口 `Widget::SetValue`

每个**有值的**控件都用自己的名字改值：`SetText`（文本）、`SetChecked`
（开关）、`SetSelectedIndex`（下标）、`SetValue`（数字）。这些名字是
**精确**的，而且它们**原样保留**。

但如果调用方手里只有一个 `Widget*`（一个通用helper、一张控件表、一个
表驱动的表单），它就**改不了**——除非它先知道手里是哪个控件。

第二层给出**一个**名字：

```cpp
virtual void SetValue(const std::wstring& s);   // 文本
virtual void SetValue(const wchar_t* s);          // 见下面那条注记
virtual void SetValue(const char* s);             // 见下面那条注记
virtual void SetValue(int v);                     // 数字 / 下标
virtual void SetValue(bool v);                    // 开关
```

| 重载 | 会响应的控件 |
|---|---|
| `const std::wstring&` | `Button`、`Label`、`Edit`、`RichEdit`、`ComboBox`、`Hotkey`、`DateTime`、`MonthCalendar`、`IpAddress` |
| `int` | `Slider`、`Progress`、`Scrollbar`、`ListBox`、`ListView`、`TabControl`、`ComboBox` |
| `bool` | `Checkbox`、`Radio` |

**没有**这种值的控件**忽略**这次调用——是**空操作**，不是错误。这是
刻意的：一个遍历控件列表的通用helper不应该先 `switch` 一遍类型。

**（一）为什么还要一个 `const wchar_t*` 重载。**

`widget->SetValue(L"Ada")` 必须选到**文本**重载，而没有这个重载的话
它**选不到**：

* `const wchar_t*` → `bool` 是**标准转换**（布尔转换），它比
  `const wchar_t*` → `std::wstring` 这个**用户自定义转换****更匹配**；
* 于是 `SetValue(L"Ada")` 会去设那个**开关**。

窄字符串字面量必须被**精确匹配**，所以补一个 `const wchar_t*` 重载来接住
它，再转发给 `std::wstring` 那一个——只有一份实现。

**（二）为什么还要一个 `const char*` 重载。**

窄字面量有**同一个陷阱**，而且更糟：`const char*` **不能**转成
`const wchar_t*`，所以上面那个宽的重载**接不住**它；但
`const char*` → `bool` 仍然是**标准转换**。

实测（修复前）：

```cpp
checkbox->SetValue("narrow");     // 标题没变，【复选框被勾上了】
```

一个窄字面量在宽字符串 API 里几乎总是**笔误**，但**默默去设一个布尔
开关**不是对笔误的合理回应。所以窄的那个重载有两个职责：

1. **精确接住**窄字面量；
2. 让这个笔误**变得可见**——它按**文本**处理（逐字节转成宽字符），
   也就是调用方**本来**的意思。

逐字节而不是逐字符：窄字面量本来就装不下非 ASCII 字符，它的 UTF-8 字节
会变成好几个 `L'?'`——但这仍然好过去设错**字段**。

**（三）派生类要 `using Widget::SetValue;`。**

派生类一旦自己声明了 `SetValue` 重载，就会**遮蔽**基类的那些。加一行
`using Widget::SetValue;` 把基类的重载**带回作用域**，这样
`Button*` 和 `Widget*` 上能找到的重载是**同一套**。

### 17.5.1 读值：`Widget::GetValue*`

`SetValue` 只是**通用契约的一半**。手里只有 `Widget*` 的调用方还得能
**问**控件它拿着什么——否则「设进去再读回来」仍然需要知道具体类型，
通用写法就只剩**单向**。

```cpp
virtual std::wstring GetValueText() const;   // 文本
virtual int          GetValueInt()  const;   // 数字 / 下标
virtual bool         GetValueBool() const;   // 开关
```

**为什么是三个函数而不是一个。** C++ 没有和类型，取返回值只能是
`std::variant`——那要求调用方 `std::get<>`，并且要为「这个控件没有这种
值」准备一个 `std::bad_variant_access`。三个具名函数把「值种不对」变成
一个**普通的空值/零/false**，这和 `SetValue` 的约定是一样的：**没有这种
值的控件给一个中性值**。

**名字和 setter 不一样**，因为返回值类型不同——`GetValue()` 不能靠返回
类型区分三个重载。

没有这种值的控件答**空串 / 0 / false**。这是 `SetValue` 的镜像：那边是
**空操作**，这边是**中性值**。

各控件的读值和它的写值**一一对应**：

| 控件 | `GetValueText()` | `GetValueInt()` | `GetValueBool()` |
|---|---|---|---|
| `Button` / `Edit` / `RichEdit` / `Label` | 标题 / 文本 | — | — |
| `Checkbox` / `Radio` | 标题 | — | 勾选状态 |
| `ComboBox` | **选中项的标题** | 选中下标 | — |
| `ListBox` / `ListView` / `TabControl` | — | 选中下标 | — |
| `TreeView` | **选中节点的路径** | — | — |
| `Slider` / `Progress` / `Scrollbar` | — | 数值 | — |
| `Hotkey` | 组合键文本 | — | — |
| `DateTime` / `MonthCalendar` | 日期文本 | — | — |
| `IpAddress` | 地址文本 | — | — |

`ComboBox` 和 `TreeView` 的文本值是**标题 / 路径**而不是下标——这正是它
**绑定**的模型携带的东西，也是它的**文本**重载所设的东西。


### 17.6 完整形态

```cpp
Application app;

// 通道：模型
Observable<int>          progressValue{ 0 };
Observable<std::wstring> logText{ L"" };
Observable<std::wstring> statusText{ L"idle" };

// 一个只读的多行文本框当日志窗
auto* log = new Edit(Edit::Options{ .text = L"", .multiline = true });
log->common.readOnly = true;
log->bind(&logText);                 // ← 绑定，模型就是通道

auto* bar = new Progress(Progress::Options{ .minValue = 0, .maxValue = 100 });
bar->bind(&progressValue);

Button* start = new Button(Button::Options{ .text = L"开始" });

start->onClick.connect([&](ClickEvent&) {
    // 后台线程：只做计算，不碰任何控件
    std::thread worker([&] {
        for (int i = 1; i <= 1000; ++i) {
            const std::wstring line = DoOneStep(i);   // 纯计算

            // 报告：写模型。安全——值立刻生效，推控件自动搬到 UI 线程。
            logText.set(logText.get() + line + L"\r\n");
            progressValue.set(i);

            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    });
    worker.detach();
});
```

要点：

- `DoOneStep` 是**纯计算**——不读控件；
- 报告一律**写模型**——后台线程改绑定模型是安全的；
- **不是值**的事情（启用按钮之类）才用 `postToUi`；
- **不要**在 `postToUi` 的回调里捕获 `this`（那个按钮/窗口可能已经
  没了）——捕获**具体的控件指针**，并且确保它在回调执行前还活着；
- **控件的 setter 只能在 UI 线程上调用**。`SetValue`、`SetText`、
  `SetChecked` 都碰 HWND。

### 17.7 边界：`Application` 没了之后会怎样

`postToUi` 的回调是**异步**的。所以「投递之后 `Application` 被销毁」
是可能的。

SDK 的处理是：**队列里的回调被丢弃，不执行**（`~Application` 里清空队列）。
理由是执行它们等于**对着一个正在被销毁的 `Application` 跑代码**——
回调里会碰到刚刚被销毁的控件。

但这只是**不做坏事**，不是**保证安全**。真正要安全，调用方必须自己兜住
那条边界：

- 回调捕获的控件指针，**必须**在回调执行前仍然有效；
- 工作线程必须能被**取消**（标志位 / `std::stop_token`），否则
  `Application` 没了之后它还在往队列里投递。

**通用教训**：跨线程的异步回调，**生命周期是调用方的责任**。SDK 能保证的
只是「不会自己踩到自己的尾巴」。

### 17.8 回归探针

`tools/probe_worker_model_write.cpp` 覆盖**第一层**：

- 工作线程写绑定模型时，UI 线程正在 `join()` → **不死锁**；
- 工作线程写绑定模型时，UI 线程在正常泵消息 → 正常；
- 工作线程**连写** 500 次 → **一条都不少**；
- 工作线程**立刻**读回自己刚写的值 → 读得到。

`tools/probe_set_value_api.cpp` 覆盖**第二层**：

- 文本 / 数字 / 开关三种重载都**真的**到达了原生控件；
- 组合框的值是**标题**而不是下标；
- 没有那种值的控件**忽略**那次调用；
- 精确的 setter（`SetText` 等）**照旧**工作，而且和通用写法**一致**；
- 通用写法**照样写回**绑定模型；
- **窄字面量**按**文本**处理，不会落到开关重载上。

`tools/probe_set_value_generic.cpp` 覆盖**通用契约的完整性**：

- 每个带值的控件，通用写法**写回**绑定模型的方式和精确 setter **一致**
  （`Label` 除外——它是**只读镜像**，§5.2）；
- 通用**读**入口（`GetValueText` / `GetValueInt` / `GetValueBool`）和写
  入口**一一对应**；
- 没有那种值的控件**给中性值**（空串 / 0 / false），而不是报错。

`tools/probe_observable_threadsafe.cpp` 覆盖**第一层的并发**：

- 工作线程 `set()` 与 UI 线程 `connect()` **同时**进行 → **不崩**
  （修复前是访问冲突）；
- 工作线程 `set()` 与 `disconnect()` 同时进行 → 不崩；
- 工作线程 `set()` 与 `~Observable` 同时进行 → 不崩；
- 跨线程读值**永远**读到一个**完整**的值。

`tools/probe_post_to_ui.cpp` 覆盖桥本身：

- 工作线程投递的回调在 **UI 线程**上执行；
- UI 线程自己投递的回调**不重入**（不在 `postToUi` 里面就地执行）；
- 回调**按投递顺序**执行；
- 一次投递很多条回调，**一条都不少**；
- 工作线程写模型的同时，UI 线程还在正常泵消息；
- UI 线程上写模型，**不用泵**控件就已经变了；
- `Application` 销毁之后，队列里的回调**没有执行**。
