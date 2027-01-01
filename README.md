# OrielUI

用 C 编写的界面库，基于 SDL3，支持 macOS、Linux 和 Windows。用法与 UIKit、AppKit 相近。

```bash
cmake -S . -B build && cmake --build build --parallel
./build/app          # 运行全部测试
./build/app --shape  # 运行演示，另有 effect glass render scroll table input text animate windows
./build/app --review # 逐项验收，每页一个效果。可以指定从哪一页开始：press merge lens color tint material inner blend image dark menu pointer grid mask filter transform corner wide snapshot desktop drag reorder gesture zoom shortcut menubar command keyup mouse fling state tooltip cursor monitor menukey touch window
./build/app --controls # 逐个验收组件，左边选择组件。可以指定从哪一个开始：checkbox radio switch slider progress button popup segmented stepper search combobox secure token level browser split tab disclosure box dialog toolbar popover date calendar color table outline text richtext texttable find article
```

最小的应用，完整的例子见 `Examples/window_demo.c`：

```c
#include "OrielUI.h"

static void SDLCALL clicked(Button *button, void *context) {
	(void)context;
	button_set_title(button, "已点击");
}

static void SDLCALL launch(void *context) {
	(void)context;
	Window *window = window_create("你好", 300, 200, WINDOW_STYLE_TITLED | WINDOW_STYLE_RESIZABLE);
	Button *button = button_create("按钮");
	if (!window || !button) {
		view_release(button_as_view(button));
		application_terminate(NULL);
		return;
	}
	button_set_action(button, clicked, NULL, NULL);
	View *content = window_get_content_view(window);
	view_set_padding(content, (EdgeInset){.top = 16, .left = 16});
	view_add_subview(content, button_as_view(button));
	view_release(button_as_view(button)); // 归还创建时的引用，content 仍持有按钮
	window_make_key_and_order_front(window);
}

int main(void) {
	static const ApplicationDelegate delegate = {.did_finish_launching = launch};
	return application_run(&delegate);
}
```

## 在其他项目中使用

Swift 用 `Package.swift`，需要先安装 SDL3、SDL3_ttf 和 SDL3_image（macOS 为 `brew install sdl3 sdl3_ttf sdl3_image`）。完整的例子见 `Examples/SwiftDemo`，用 `swift run SwiftDemo` 运行：

```swift
dependencies: [.package(path: "../c_view")], // 或者仓库的地址。下面的 package 为文件夹或仓库的名称
targets: [.executableTarget(name: "应用", dependencies: [.product(name: "OrielUI", package: "c_view"), .product(name: "OrielUIMainActor", package: "c_view")])]
```

`import OrielUI` 之后就是 `OrielUI.h` 中的全部接口。同时引入 AppKit 时，重名的写成 `OrielUI.Size`、`OrielUI.Button`。

C 和 C++ 先安装，再在 CMake 中使用：

```bash
cmake --install build --prefix 安装的路径
```

```cmake
find_package(OrielUI REQUIRED) # 用 CMAKE_PREFIX_PATH 指定安装的路径
target_link_libraries(应用 OrielUI::OrielUI)
```

## 视图和控件的所有权

- `view_create`、`button_create` 等返回一份强引用。`*_as_view` 只是类型转换，不增加引用。`view_add_subview`、插入和 `window_set_content_view` 会独立持有视图，**不再接管调用者的引用**。不再需要自己的引用时调用 `view_release`。这些操作都在 UI 线程执行。
- `view_remove_from_superview` 释放父视图的引用，有退出动画时等到动画结束。换父视图直接调用 `view_add_subview` 即可。通过 `window_get_content_view` 或遍历拿到的是借用指针，要在窗口关闭或视图移除后继续使用，先调用 `view_retain`，之后用 `view_release` 配对。
- 栈上和嵌入其他控件的 `*_init` 对象不参与引用计数，不能单独持有。它们的存储必须覆盖在树中和播放动画的时间，结束时用 `view_destroy` 清理。列表和网格的复用回调按各自头文件的约定转交行或单元格。
- `label_set_text`、`button_set_title`、`text_field_set_placeholder` 和菜单、组合框、分段标题接口都会复制 UTF-8 文字。读取的字符串由控件持有，修改后应重新获取。影响布局或绘制的属性优先使用 `view_set_*` 和 `slider_set_*` 等设置函数，不需要再手动标记。
- 设置函数会复制渐变、滤镜、材质、玻璃、提示、拖放设置和网格的布局，路径、富文本、菜单和图片则多持有一份引用（`path_retain` 和 `path_destroy` 等成对使用），返回之后调用者可以立即释放自己的。直接修改结构体中的字段时仍然是借用，适合 `static` 的数据。
- 用 `button_set_action` 注册动作及其上下文；`button_set_radio_group` 单独指定同一父视图中的互斥组，未设置时不分组。`window_set_delegate` 复制代理方法表。传了上下文释放函数时，每次设置都交给控件一份所有权，替换、清除或销毁时归还。避免上下文再强持有控件自身。菜单、菜单项和手势用 `menu_set_context`、`menu_item_set_context` 和 `gesture_set_context`，`event_add_local_monitor` 和 `animation_on_complete` 直接传入，规则相同，回调途中替换或销毁时等到它返回才释放。
- 视图和窗口只能在主线程使用。其他线程用 `application_perform_on_main_thread` 回到主线程。主循环休眠时改变视图会自动唤醒它，如 macOS 上 GCD 的主队列和 Swift 的 `MainActor` 中的代码。Linux 和 Windows 的主循环不执行这两种任务，Swift 中在 `application_run` 之前调用 `OrielUIMainActor` 的 `MainActorExecutor.install()`，C 中自己转交给上面的函数。

## 读屏软件

窗口中的控件和文字自动交给系统，不需要设置：macOS 为 VoiceOver，Windows 为“讲述人”和 NVDA，Linux 为 Orca。只有图标的按钮用 `view_set_accessibility_label` 说明用途，没有时使用它的提示；图片没有名称时会跳过。自己写的控件实现 `ViewClass` 的 `get_accessibility`。Windows 上只提供输入框的全部内容，还不能按字和行阅读。

## macOS 上的语言

输入框的右键菜单等由系统提供的文字，按应用声明支持的语言显示，没有声明时为英文。在 `Info.plist` 的 `CFBundleLocalizations` 中列出，没有打包成 `.app` 的程序可以在链接时放进去，见 `Examples/Info.plist` 和 `CMakeLists.txt`。

程序放在 iCloud 云盘里运行时，翻译和共享的弹出框是空的：内容由系统的扩展显示，而系统不允许扩展服务读取云盘里的程序。编译到别的文件夹就可以，如 `cmake -S . -B ~/Library/Caches/orielui && cmake --build ~/Library/Caches/orielui --parallel`。

## 目录

```
Sources/          库本身，编译为 orielui
  OrielUI.h         包含全部公开的接口，使用时只需要这一个
  Controls/       按钮、文字、图片、列表等控件  ≈ UIKit、AppKit 中的控件
  View/           应用、窗口、视图、布局、事件、动画  ≈ NSApplication、NSWindow、NSView
  Graphics/       GPU 绘制、矢量图形、图片解码  ≈ Core Graphics、Metal、Image I/O
  Text/           字体、富文本、排版            ≈ Core Text、TextKit
  Platform/       各个系统不同的部分
  Foundation/     基础工具                      ≈ Foundation
Examples/         演示程序
tests/            测试
```

只能使用排在自己下面的，不能反过来：

```
Controls → View → Graphics → Text → Platform → Foundation
```

下面的需要上面的信息时，由上面的提供函数：

- `View` 不知道有哪些控件。每种控件写一份 `ViewClass`（怎样排列、绘制）和一份 `ViewResponder`（怎样响应事件），由同一种控件共用，相当于 `NSView` 的子类重写的方法。
- `TextLayout` 不知道附件中的视图是什么，大小由 `AttributedLabel` 传入的函数提供。

## 每个文件的用途

### Controls

除了表中写明的组合，控件之间互不引用。

| 文件 | 用途 |
| --- | --- |
| `Label` | 一种样式的文字 |
| `AttributedLabel` | 富文本，可以有链接、图片和视图 |
| `Button` | 按钮、复选框和单选按钮，用法与 `NSButton` 相同，其中有一个 `Label`，可以有图标 |
| `PopUpButton` | 下拉选择和执行操作的菜单按钮，用法与 `NSPopUpButton` 相同，菜单为 `Menu` |
| `SegmentedControl` | 分段选择，用法与 `NSSegmentedControl` 相同，每一段可以是文字或图标 |
| `Stepper` | 步进器，用法与 `NSStepper` 相同，只有上下两个箭头，按住时连续改变 |
| `ButtonMark` | 复选框的方框和单选按钮的圆圈，由 `Button` 使用 |
| `Switch` | 开关，用法与 `NSSwitch` 相同，按住时滑块变成液态玻璃 |
| `Slider` | 滑块，用法与 `NSSlider` 相同，可以有刻度，也可以竖着 |
| `ProgressIndicator` | 进度条、圆环和转圈，用法与 `NSProgressIndicator` 相同 |
| `Control` | 几种控件共用的大小、状态和底色 |
| `ControlDraw` | 按钮类控件共用的尺寸，箭头等小图标，以及开关和滑块共用的白色滑钮，按住时变成液态玻璃 |
| `Menu` | 右键菜单和弹出菜单。macOS 和 Windows 上显示为系统的菜单，Linux 上自己画，放不下时用其中的 `ScrollView` 滚动 |
| `MenuSource` | 把 `Menu` 交给系统显示，由 `Menu` 和 `MainMenu` 使用 |
| `MainMenu` | 主菜单，快捷键随时有效，显示在菜单栏中：macOS 在屏幕顶部，Windows 在窗口顶部。标准的应用菜单、“编辑”和“窗口”菜单，以及退出、最小化等动作 |
| `GlassEffectView` | 液态玻璃，以及把几块融合在一起的容器。玻璃样式的按钮为 `Button` |
| `TextField` | 单行输入框，其中有一个 `Label` |
| `TextView` | 多行输入框，用法与 `UITextView` 和 `NSTextView` 相同，在 `ScrollView` 的基础上实现。支持富文本、列表、表格、图片和视图附件、断字、两端对齐、几处同时编辑、拖动选中的文字，从右向左的文字自动靠右，可以与其他应用互相粘贴 RTF 和 HTML。表格可以拖动列宽，也可以放在另一个表格的格子里。很长时只排版看得见的部分，其余的在另一条线程测量。内容为 `TextContentStorage`，由 `TextLayoutManager` 排版 |
| `TextSpelling` | 多行输入框的拼写和语法检查：什么时候检查，以及右键菜单中的建议。由 `TextView` 使用 |
| `TextSubstitution` | 输入时自动替换：智能引号、破折号、文本替换、链接和纠正拼写。由 `TextView` 使用，默认关闭 |
| `FindBar` | 查找和替换，用法与 `NSTextFinder` 相同，可以插入匹配符，如任何数字。放在 `TextView` 的上面，其中有 `SearchField`、`TextField`、`SegmentedControl` 和 `Button` |
| `TokenField` | 标签输入框，用法与 `NSTokenField` 相同，在 `TextView` 的基础上实现 |
| `LevelIndicator` | 电量、剩余空间和星级，用法与 `NSLevelIndicator` 相同 |
| `PathControl` | 路径栏，用法与 `NSPathControl` 相同 |
| `BrowserView` | 多栏浏览，用法与 `NSBrowser` 相同，每一栏为一个 `ColumnTableView` |
| `SecureTextField` | 密码框，用法与 `NSSecureTextField` 相同，在 `TextField` 的基础上实现 |
| `SearchField` | 搜索框，用法与 `NSSearchField` 相同，停止输入后自动搜索，可以有最近的搜索，在 `TextField` 的基础上实现，菜单为 `Menu` |
| `ComboBox` | 组合框，用法与 `NSComboBox` 相同，可以输入，也可以从列表中选择，在 `TextField` 的基础上实现，列表为 `TableView`，可以超出窗口 |
| `SplitView` | 分栏，用法与 `NSSplitView` 相同，拖动分隔线调整大小，侧边栏可以收起 |
| `TabView` | 标签页，用法与 `NSTabView` 相同，标签的文字为 `Label`，选中的下面是液态玻璃 |
| `Disclosure` | 折叠，点箭头展开或收起下面的内容，标题为 `Label` |
| `Box` | 分组框和分隔线，用法与 `NSBox` 相同，标题为 `Label` |
| `Alert` | 提示框，用法与 `NSAlert` 相同，macOS 和 Windows 使用系统的，Linux 上自己画。里面需要自己的控件时，用 `window_begin_sheet` 把窗口作为表单显示 |
| `Toolbar` | 窗口的工具栏，用法与 `NSToolbar` 相同，macOS 上与标题栏合为一体，放不下的收进菜单。其中有 `Button`、`SearchField` 和其他控件 |
| `FilePanel` | 打开和保存文件，用法与 `NSOpenPanel` 和 `NSSavePanel` 相同，三个平台都使用系统的窗口 |
| `Popover` | 弹出框，用法与 `NSPopover` 相同，箭头指着锚点，里面可以有输入框，可以超出窗口 |
| `DatePicker` | 日期和时间的输入，用法与 `NSDatePicker` 相同，其中有 `Stepper`，可以用 `Popover` 弹出 `CalendarView` |
| `CalendarView` | 月历，可以选择一天或者一段日期，与 `NSDatePicker` 的月历样式相同，日期为 `Label` |
| `ClockView` | 时钟，拖动三根针选择时间，与 `NSDatePicker` 的时钟样式相同，可以放在 `CalendarView` 旁边，数字为 `Label` |
| `ColorWell` | 颜色井，用法与 `NSColorWell` 相同，用 `Popover` 弹出 `ColorGrid`，或者打开 `ColorPanel`。颜色可以拖出和拖入 |
| `ColorPanel` | 选择颜色的窗口，可以改变大小，整个应用共用一个，与 `NSColorPanel` 相同，上面为 `ColorPicker`，下面为当前的颜色、吸管和 `ColorFavoritesView` |
| `ColorPicker` | 色轮、滑块、`ColorPaletteView`、`ColorImageView` 和 `ColorPencilView` 五页，用 `SegmentedControl` 切换，数值为 `TextField` |
| `ColorPaletteView` | 按名称选择颜色，可以搜索，可以加上自己的，其中有 `PopUpButton`、`SearchField` 和 `TableView` |
| `ColorImageView` | 从光谱或者图片上取颜色，图片可以拖进来，用 `PopUpButton` 切换 |
| `ColorPencilView` | 一盒铅笔，指针下面的升高并显示名称 |
| `ColorFavoritesView` | 收藏的颜色，把颜色拖进格子里 |
| `ColorDrag` | 拖放颜色，由以上几种控件共用 |
| `ColorNames` | 铅笔和标准颜色的数值，以及中文和英文的名称 |
| `ColorGrid` | 排成网格的颜色 |
| `Image` | 图片、动图、图片着色 |
| `Shape` | 显示 `Graphics/Path` 的矢量图形 |
| `ScrollView` | 滚动，可以用双指放大内容，内容可以在边缘淡出。滚动条跟随系统设置，只在滚动时显示，或者始终显示并占用一列。有焦点时可以用键盘滚动 |
| `TableView` | 重复使用行的列表，可以拖动排序，在 `ScrollView` 的基础上实现 |
| `ColumnTableView` | 多列表格，用法与 `NSTableView` 相同，有标题，可以排序、改变列的宽度和顺序，行为 `TableView` |
| `OutlineView` | 树形列表，用法与 `NSOutlineView` 相同，在 `ColumnTableView` 的基础上实现 |
| `Reorder` | 拖动排序时，显示的位置与数据的位置之间的换算，由 `TableView` 和 `GridView` 共用。只有计算 |
| `GridView` | 重复使用项的网格，用法与 `UICollectionView` 相同，在 `ScrollView` 的基础上实现 |
| `GridLayout` | `GridView` 的布局，由项、组和分区组合而成，与 `UICollectionViewCompositionalLayout` 相同 |

### View

| 文件 | 用途 |
| --- | --- |
| `Application` | 主循环、应用的状态，用法与 `NSApplication` 相同 |
| `Window` | 窗口，用法与 `NSWindow` 相同，可以同时打开任意多个，以及依附于它的小窗口，如组合框的列表 |
| `View` | 视图的属性、父子关系 |
| `ViewTransform` | 旋转、缩放、平移和透视，以及视图之间的坐标换算 |
| `ViewClass.h` | 一种视图怎样计算大小、排列子视图、绘制和更新，由同一种控件共用一份 |
| `Accessibility.h` | 控件的种类、名称和数值，供 VoiceOver 等使用，与 `NSAccessibility` 相同。现在只有控件提供，还没有交给系统 |
| `ViewLayout` | 计算大小和位置 |
| `Responder` | 响应事件的方法和手势，用法与 `UIResponder`、`UIGestureRecognizer` 相同。鼠标的各个键、第一响应者、按下和松开按键、修饰键、文字、拷贝等命令和 Tab 切换 |
| `Dragging` | 拖放，用法与 `NSDraggingSource`、`NSDraggingDestination` 相同 |
| `ViewEvent` | 把鼠标的按下、移动、松开、悬停和滚动交给对应的视图，识别手势，更新指针的形状，弹出右键菜单 |
| `TouchInput` | 屏幕上的手指：一根手指和鼠标左键相同，移动后改为滚动，离开后有惯性，两指缩放和旋转。转换成与触控板相同的手势，数值与 `NSScrollView` 和 `NSGestureRecognizer` 相同 |
| `EventMonitor` | 在交给视图之前拦截事件，与 `NSEvent` 的 `addLocalMonitorForEventsMatchingMask:handler:` 相同 |
| `Cursor` | 指针的形状，可以使用自己的图片，打字时隐藏，与 `NSCursor` 相同 |
| `ToolTip` | 视图的 `tool_tip`，指针停一会儿后显示，画在窗口的最上面 |
| `ViewState` | 视图进入窗口、隐藏、改变外观和窗口激活时告诉它们，与 `NSView` 的 `viewDidMoveToWindow` 等相同 |
| `ViewDraw` | 背景、毛玻璃、边框、阴影和内阴影、混合模式、按圆角或任意形状裁剪、按渐变淡出、滤镜，以及跳过屏幕以外的视图 |
| `ViewCapture` | 把视图存成图片，与 `NSView` 的 `cacheDisplayInRect:toBitmapImageRep:` 相同 |
| `ViewInternal.h` | 只供以上几个文件和 `Animation` 使用 |
| `AccessibilityTree` | 由视图树得到读屏软件看到的元素，以及通知它变化 |
| `Animation` | 动画，用法与 SwiftUI 的 `withAnimation` 相同。用户打开“减弱动态效果”时 `animation_prefers_reduced_motion` 返回 `true` |
| `ImageDraw` | 在视图中画一张图片，由 `Image`、`Shape` 和富文本共用 |
| `PathDraw` | 在视图中使用 `Path`，由 `Shape` 和 `clip_path` 共用 |
| `TextDraw` | 在视图中画文字，由 `Label`、`AttributedLabel` 和 `TextLayoutDraw` 共用 |
| `TextLayoutDraw` | 画出 `TextLayoutManager` 中看得见的段落、表格、渲染属性和列表的标记 |

### Graphics

| 文件 | 用途 |
| --- | --- |
| `Renderer` | GPU 资源和绘制命令，画到窗口或者纹理 |
| `RenderFrame` | 把一帧的绘制命令提交给 GPU，包括阴影、毛玻璃和液态玻璃 |
| `RenderCapture` | 不经过窗口画到纹理，再读回内存，供 `ViewCapture` 使用。与窗口共用显卡和着色器，其余各自独立 |
| `Filter` | 滤镜，把一组滤镜合成一次模糊和一个颜色矩阵。只有计算，不使用 GPU |
| `RenderFilter` | 用 GPU 处理画完的一组内容，只认识模糊和颜色矩阵，不知道有哪些滤镜 |
| `Blur` | 模糊，由阴影、毛玻璃和滤镜共用 |
| `RendererInternal.h` | 只供 `Renderer`、`RenderFrame`、`RenderFilter`、`RenderCapture` 和 `Blur` 使用 |
| `Background` | 视图的背景：纯色、渐变、毛玻璃（窗口里的内容或者后面的桌面）、液态玻璃 |
| `Gradient` | 线性、径向和角向渐变，用于视图的背景和遮罩、`Shape` 和文字 |
| `Material`、`Glass` | 毛玻璃的材质和液态玻璃的样式，数值与 macOS 一致 |
| `SystemColor` | 随浅色、深色外观变化的颜色，以及 P3 广色域的颜色，与 `NSColor` 相同 |
| `BlendMode` | 与后面的画面混合的方式 |
| `Transform` | 旋转、缩放、平移和透视，以及合成的矩阵，与 `CATransform3D` 相同。只有计算 |
| `Path` | 直线和曲线组成的图形，可以读取 SVG 的路径 |
| `ImageLoader` | 读取图片文件 |
| `ImageSlices` | 图片的九宫格和平铺 |
| `Shaders/` | 着色器。修改 `view_shader.hlsl` 后运行 `compile.sh`，macOS 使用的 `.metal` 需要一起修改 |

### Text

| 文件 | 用途 |
| --- | --- |
| `Font` | 查找字体，匹配中文、英文和 emoji |
| `FontFile` | 打开字体文件，修正其中的参数 |
| `AttributedText` | 富文本的内容和样式 |
| `TextContentStorage` | 可以编辑的富文本，与 `NSTextContentStorage` 相同，可以同时由几个 `TextLayoutManager` 排版，可以折叠段落。内容不在内存中时用 `TextContentSource` 提供，如日志和数据库 |
| `TextLayoutManager` | 按段落排版很长的富文本，与 `NSTextLayoutManager`、`NSTextContainer`、`NSTextLayoutFragment` 和 `NSTextViewportLayoutController` 相同，支持环绕、列表、表格和渲染属性 |
| `TextLayoutWorker` | 在另一条线程测量段落的高度，由 `TextLayoutManager` 使用 |
| `TextTable` | 表格，与 `NSTextTable` 和 `NSTextTableBlock` 相同，支持跨行跨列、增删行列、合并和拆分，格子里可以再放表格 |
| `TextSearch` | 在文字中查找和替换，可以不区分大小写和全角半角、只找完整的词，可以有匹配符，与 `NSTextFinder` 的规则相同。只有计算 |
| `TextFormats` | 读写 HTML 和 RTF，与 `NSAttributedString` 的 `initWithHTML:` 和 `RTFFromRange:` 用途相同，不访问网络 |
| `TextSelection` | 移动光标、按词和段落选择、删除的范围，与 `NSTextSelection` 和 `NSTextSelectionNavigation` 相同 |
| `TextBoundary` | 词和句子的边界 |
| `TextLayout` | 分行、对齐、两端对齐、省略、制表符，以及光标的位置 |
| `LineBreak` | 哪里可以换行，包括中文标点的避头尾 |
| `Bidi`、`BidiTable` | 从右向左的文字 |
| `Emoji` | 识别 emoji |

### Platform

每个 `.h` 只有一份接口，各个系统分别实现。支持新的系统时，只需要修改这里。

| 接口 | 用途 | macOS | Linux | Windows |
| --- | --- | --- | --- | --- |
| `SystemText` | 系统字体、分词、断字、旧的文字编码 | `_mac.c` | `_linux.c`、`_icu.c` | `_windows.c`、`_icu.c` |
| `SystemDate` | 日期和时间的格式，月份和星期的名称 | `_mac.c` | `_linux.c` | `_windows.c` |
| `SystemClipboard` | 剪贴板中的 HTML 和 RTF，以及应用之间共用的查找文字（只有 macOS 有） | `.m` | `.c` | `_windows.c` |
| `SystemSpelling` | 拼写检查，在另一条线程使用系统的词典，macOS 上还可以检查语法。Linux 使用 Enchant，没有安装时不检查 | `.m` | `_linux.c` | `_windows.c` |
| `SystemTextCheck` | 输入时自动替换的内容 | `.m` | `.c`，只有引号、破折号和链接 | `.c`，只有引号、破折号和链接 |
| `SystemMotion` | 系统的“减弱动态效果” | `.m` | `.c`，没有这项设置 | `.c` |
| `SystemColorSampler` | 取屏幕上任何地方的颜色，Linux 上没有 | `.m` | `.c`，没有 | `.c` |
| `Hyphenation` | 断字，读取 `hyph_*.dic` 词典，放在系统的文件夹或者程序旁边的 `hyphen` 文件夹 | 使用系统的 | `.c` | `.c` |
| `FontAccess` | 打开和关闭字体，后台排版时加锁 | `.c` | `.c` | `.c` |
| `WakeEvent` | 从其他线程唤醒主循环 | `.c` | `.c` | `.c` |
| `SystemImage` | HEIC、RAW、HDR 和 P3 等图片 | `.c` | `.c` | `.c` |
| `SystemFocus` | 键盘导航的设置，输入密码时不让其他应用读到按键 | `.m` | `.c`，读不到按键的部分没有 | `.c`，读不到按键的部分没有 |
| `SystemGlass` | 液态玻璃的色调设置 | `.m` | `.c` | `.c` |
| `SystemBackdrop` | 透出窗口后面的桌面 | `.m` | 不支持 | 不支持 |
| `SystemDrag` | 与其他应用之间的拖放 | `.m` | 只能拖进来，由 SDL 处理 | 只能拖进来，由 SDL 处理 |
| `SystemMenu` | 系统的菜单和菜单栏，用键盘打开右键菜单的键 | `.m` | 没有，由 `Controls/Menu` 自己画 | `_windows.c` |
| `SystemMouse` | 窗口没有激活时的第一次点击，双击的时间 | `.m` | `.c` | `.c` |
| `SystemPanel` | 显示窗口但不激活，工具面板，应用是否激活，点击时只有输入框接收键盘 | `.m` | `.c`，Wayland 由系统决定顺序，点击总是接收键盘 | `.c`，点击总是接收键盘 |
| `SystemTextMenu` | 系统为文字准备的整份右键菜单，包括查询、翻译、共享、字体、替换、转换和语音 | `.m` | 没有，由 `Controls/TextEditing` 列出 | 没有，由 `Controls/TextEditing` 列出 |
| `SystemToolbar` | 把内容延伸到标题栏下面，拖动空白处移动窗口 | `.m` | `.c`，没有，工具栏在标题栏下面 | `.c`，没有，工具栏在标题栏下面 |
| `SystemSearch` | 在浏览器中搜索选中的文字 | `.m`，系统设置的搜索引擎 | `.c`，必应 | `.c`，必应 |
| `SystemAccessibility` | 把窗口中的元素交给读屏软件 | `.m`，NSAccessibility | `_linux.c`，AT-SPI，运行时加载 libdbus | `_windows.c`，UI Automation |
| `SystemAlert` | 系统的提示框 | `.m` | `.c`，没有，由 `Controls/Alert` 自己画 | `_windows.c`，任务对话框 |
| `SystemFilePanel` | 系统的打开和保存文件的窗口 | `.m` | `.c`，由 SDL 打开 | `.c`，由 SDL 打开 |
| `SystemSheet` | 附在窗口上的表单 | `.m` | `.c`，没有，由 `Window` 显示为居中的模态窗口 | `.c`，与 Linux 相同 |
| `SystemPopup` | 小窗口的圆角和阴影，以及带箭头的形状 | `.m` | `.c`，只有直角 | `.c`，需要 Windows 11，没有箭头 |
| `SystemApplication` | 点击程序坞中的图标，提示音 | `.m` | 没有 | 没有 |
| `ScrollGesture` | 触控板滚动 | `.m` | `.c` | `.c` |
| `TouchpadGesture` | 触控板双指缩放、旋转和轻点两下 | `.m` | 只有缩放，需要 Wayland | 不支持 |
| `SystemWindow` | 由系统的窗口找到 SDL 的窗口，只供其他 `.m` 使用 | `.m` | 不需要 | 不需要 |
| `FrameClock` | 屏幕刷新的节拍 | `.m` | `.c` | `.c` |
| `FontOutline` | 苹方的字形 | `_mac.c` | 不需要 | 不需要 |

### Foundation

| 文件 | 用途 |
| --- | --- |
| `utils`、`math` | 字符判断、数组、比较大小、半精度浮点等小工具 |
| `FontWeight.h` | 字体的粗细，`Text` 和 `Platform` 都要使用 |
| `DateMath` | 日期的加减和比较 |
| `CallbackContext` | 交给回调的上下文，回调途中替换或销毁时，等到它返回才释放 |
| `StringPool` | 保存字符串的副本，相同的只保存一份，用于列表和网格中重复使用的名称 |

## 添加新的功能

- **控件**：放在 `Controls/`，第一个成员为 `View base`，并添加到 `OrielUI.h`。不需要修改 `View/`，怎样排列和绘制写成一份 `ViewClass`，怎样响应点击、按键和滚动写成一份 `ViewResponder`。在已有控件的基础上修改时使用 `view_class_inherit`。
- **需要系统接口**：在 `Platform/` 添加，三个系统都要有实现。
- **源文件**：添加到 `CMakeLists.txt`。
- **测试**：放在 `tests/`，在 `tests/tests.h` 中调用。
