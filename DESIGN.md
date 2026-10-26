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
3. 遍历控件树 measure → arrange。
4. 收集容器 body 的 arrange 任务（`GroupBox` / `TabControl` / `Pager`），
   在最后统一执行——容器 body 的坐标是**容器本地**的。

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

容器 chrome 的度量值（GroupBox inset、TabControl body rect 等）是
`detail::` 里的**单一常量**，measure / arrange / `layoutRoot` 三处读同一个值，
不会各自漂移。

### 4.3 尺寸约定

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

### 4.4 伸缩（flex）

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

### 4.5 溢出收缩

容器的高度不够时，VStack 会分三轮收缩子控件：

1. 可伸缩的（没有 `fixedHeight`）——可以压到 0。
2. `fixedHeight` 的——按比例压缩；满足明确请求优先于不越界。
3. 间隙预算本身——最后的兜底，保证子控件不会越过下边界。

之所以要区分前两轮：几乎所有控件的 `OnMeasure` 都会设 `minH_ = prefH_`，
所以"收缩到声明的最小值"其实是一个空池，什么也压不下去。

### 4.6 ScrollView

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

### 4.7 滚动条的配色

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
    double growX_ = 0, growY_ = 0;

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

### 6.3 控件清单

| 类别 | 控件 |
|---|---|
| 布局 | `VStack` `HStack` `Grid` `GroupBox` `ScrollView` |
| 基础 | `Button` `Edit` `Label` `Image` `Checkbox` `Radio` |
| 输入 | `ComboBox` `ListBox` `Hotkey` `DateTime` `IpAddress` `MonthCalendar` |
| 列表 | `ListView` `TreeView` `TabControl` |
| 滑块 | `Slider` `Progress` `Scrollbar` |
| 框架 | `Toolbar` `Statusbar` `Rebar` `Pager` `Animate` `MenuBar` |
| 编辑器 | `RichEdit` |

### 6.4 StockIcon

```cpp
enum class StockIcon { None, Info, Warning, Error, App, Question,
                       Search, Print, Undo, Redo, Cut, Copy, Paste, Delete };
Label{ Label::Options{ .icon = StockIcon::Info } }
```

底层是 `LoadIconW(nullptr, IDI_*)`，不需要外部资源文件。

### 6.5 Win32 字符串与回调的生命周期约定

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
