#pragma once
#include "Graphics/Renderer.h"
#include "View.h"

// 窗口，用法与 NSWindow 相同，可以同时打开任意多个：
//
//	static void SDLCALL open_settings(MenuItem *item) {
//		Window *window = window_create("设置", 400, 300, WINDOW_STYLE_TITLED);
//		view_add_subview(window->content_view, &form->base);
//		window_make_key_and_order_front(window);
//	}
//
// 事件、布局、更新和绘制由 application_run 处理，见 Application.h。
// 改变视图之后与单个窗口时相同：影响大小时调用 view_set_needs_layout，其他时候调用 view_set_needs_display。
// 所有窗口共用显卡和着色器，字形和图片各自一份。
typedef struct Window Window;

// 与 NSWindowStyleMask 相同，可以组合。
typedef Uint32 WindowStyle;
enum {
	WINDOW_STYLE_BORDERLESS = 0,
	WINDOW_STYLE_TITLED = 1,     // 有标题栏，包括关闭和最小化的按钮
	WINDOW_STYLE_RESIZABLE = 8,
	// 工具面板，与 NSPanel 相同：浮在应用的其他窗口上面，切换到别的应用时暂时隐藏，不能最小化，也不出现在任务栏中。
	WINDOW_STYLE_UTILITY = 16
};

// 都可以省略。里面可以打开、关闭窗口，包括关闭自己。
typedef struct WindowDelegate {
	bool (SDLCALL *should_close)(Window *window); // 点击关闭按钮，或者选择“关闭”时，返回 false 则不关闭，如先询问是否保存
	void (SDLCALL *will_close)(Window *window);   // 即将关闭，内容还没有销毁
	void (SDLCALL *did_resize)(Window *window);   // content_view 已经是新的大小，还没有重新布局
	void (SDLCALL *did_move)(Window *window);
	void (SDLCALL *did_become_key)(Window *window); // 开始接收键盘
	void (SDLCALL *did_resign_key)(Window *window);
	void (SDLCALL *did_miniaturize)(Window *window);
	void (SDLCALL *did_deminiaturize)(Window *window);
	// 在交给视图之前处理 SDL 的事件，与重写 sendEvent: 相同。返回 true 时不再处理。
	bool (SDLCALL *handle_event)(Window *window, const SDL_Event *event);
} WindowDelegate;

struct Window {
	SDL_Window *handle; // 需要 SDL 的其他功能时使用，如 SDL_SetWindowIcon
	Renderer *renderer;
	View *content_view; // 总是与窗口一样大。背景默认为系统窗口的颜色，换成自己的用 window_set_content_view
	WindowDelegate delegate; // 按值保存，未设置的方法为 NULL
	void *context;
	void (SDLCALL *destroy_context)(void *);
	bool released_when_closed; // 关闭之后销毁，默认开启，与 isReleasedWhenClosed 相同。关闭后只是隐藏，可以再次显示

	// 以下由 Window.c 管理。
	bool closing;      // 正在调用 will_close
	bool closed;       // 已经关闭，回到主循环之后销毁
	bool needs_redraw; // 内容没有变化，但是需要再画一次，如窗口重新出现
	bool failed;       // 上一次没有画出来，稍后再试
	bool is_panel;     // WINDOW_STYLE_UTILITY
	bool waits;        // 应用没有激活，暂时隐藏，回来时再显示
	GestureRecognizer *blank_click; // content_view 上的手势，见 window_set_ends_editing_on_click
	Window *parent;    // 依附于哪个窗口，只有 window_create_popup 创建的才有
	struct WindowSheet *sheet; // 作为表单显示时才有，见 window_begin_sheet
	Window *attached_sheet;    // 附在上面的表单
	int expected_sheets;       // 即将显示几个提示框或者文件窗口，这时已经不响应点击，连续点两次也只打开一个
	struct Window *next;
};

// 大小为内容的，逻辑单位，不包括标题栏。创建后还没有显示。第一个窗口居中，之后的与系统相同，依次错开一些。
// 需要先 SDL_Init(SDL_INIT_VIDEO)，在 application_run 中已经完成。失败时返回 NULL。
Window *window_create(const char *title, float width, float height, WindowStyle style);
// 复制整份代理，允许传入局部变量；delegate 为 NULL 时清除。每次设置转交一份 context。
// 替换、清除或窗口真正销毁时调用 destroy_context，不在临时隐藏窗口时释放。
void window_set_delegate(Window *window, const WindowDelegate *delegate, void *context, void (SDLCALL *destroy_context)(void *));
static inline void *window_get_context(const Window *window) { return window ? window->context : NULL; }
// 关闭窗口，与 close 相同，不询问 should_close。调用 will_close，之后不能再使用 window，除非关闭了 released_when_closed。
void window_close(Window *window);
// 关闭并立即销毁全部窗口，包括关闭了 released_when_closed 的。用于自己写的主循环退出时，application_run 已经调用。
void window_close_all(void);

// 显示在最前面，并开始接收键盘。第一次显示时还没有第一响应者的，自动选择第一个输入框，与 NSWindow 相同。
// 需要从其他视图开始时，显示之前调用 view_become_first_responder。
void window_make_key_and_order_front(Window *window);
void window_order_front(Window *window);      // 显示在最前面，不改变接收键盘的窗口
void window_order_out(Window *window);        // 隐藏
// 点击时只有点到输入框才接收键盘，与 NSPanel 的 becomesKeyOnlyIfNeeded 相同，默认为 false。用于工具面板，这样点里面的按钮时，
// 键盘和选中的内容仍然留在原来的窗口。只有 macOS 支持。
void window_set_becomes_key_only_if_needed(Window *window, bool only_if_needed);
bool window_is_visible(const Window *window); // 最小化或者被完全盖住时也为 true。工具面板暂时隐藏时为 false
bool window_is_key(const Window *window);

void window_set_title(Window *window, const char *title);
// 返回借用的内容视图。换掉内容或关闭窗口后仍要使用它时，先 view_retain。
static inline View *window_get_content_view(const Window *window) { return window ? window->content_view : NULL; }
void window_set_content_view(Window *window, View *view); // 持有新内容并释放旧内容。新内容须为独立的根视图
// 点击空白处时是否取消输入，即没有视图响应的地方，包括普通的文字。默认为 false，与 AppKit 相同，输入框仍然是第一响应者。
// 点击按钮等控件，或者用手指滚动时不受影响。自己写主循环时，给最外层的视图添加点击手势，在其中调用 view_end_editing。
void window_set_ends_editing_on_click(Window *window, bool ends);
void window_set_content_size(Window *window, float width, float height);
// 用户拖动边缘时能调整到的范围，0 表示不限制。
void window_set_content_min_size(Window *window, float width, float height);
void window_set_content_max_size(Window *window, float width, float height);
void window_center(Window *window); // 与 center 相同，上方留出的空白比下方小。Wayland 由系统决定位置
void window_display(Window *window); // 立即布局和绘制，不等下一次刷新

// MARK: ---表单---
// 与 NSModalResponse 相同，也可以使用自己的数值。
enum {
	WINDOW_RESPONSE_CANCEL = 0,
	WINDOW_RESPONSE_OK = 1,
	WINDOW_RESPONSE_STOP = -1000 // 表单或者它下面的窗口被关闭
};

// 把 sheet 作为表单附在 window 上，与 beginSheet:completionHandler: 相同，用于里面有自己的控件的对话框。关闭之前 window 不响应点击和按键，
// 其他窗口照常使用。只有提示和几个按钮时用 Alert，选择文件用 FilePanel。
//
//	static void SDLCALL save(Button *button, void *sheet) { window_end_sheet(sheet, WINDOW_RESPONSE_OK); }
//
//	Window *sheet = window_create(NULL, 320, 200, WINDOW_STYLE_TITLED); // 还没有显示过
//	...
//	window_begin_sheet(window, sheet, add_event, NULL, NULL);
//
// macOS 上从窗口的上方出现，没有标题栏，动画由系统播放，结束之后才返回。其他系统为居中的模态窗口。
// 结束之后调用一次 completion，再像 window_close 一样关闭 sheet，所以里面可以读取输入的内容。之后调用 destroy_context。
// 已经有表单时，用 window_get_attached_sheet 找到它，附在它的上面。失败时返回 false，不调用 completion，sheet 仍由调用者持有。
bool window_begin_sheet(Window *window, Window *sheet, void (SDLCALL *completion)(Window *sheet, int response, void *context), void *context, void (SDLCALL *destroy_context)(void *context));
void window_end_sheet(Window *sheet, int response); // 不是表单时没有作用
Window *window_get_attached_sheet(const Window *window);
Window *window_get_sheet_parent(const Window *sheet);

// SDL 的窗口对应的 Window，不是 window_create 创建的返回 NULL。由视图查找：window_find(view_get_window(view))
Window *window_find(SDL_Window *window);
// 全部窗口，从新到旧。包括隐藏的，不包括已经关闭的，也不包括 window_create_popup 创建的。
Window *window_get_first(void);
Window *window_get_next(const Window *window);

// 依附于 parent 的小窗口，没有标题栏，可以超出 parent，用于组合框的列表等弹出的内容，与 NSPopover 的窗口相同。
// becomes_key 为 false 时不接收键盘，按键仍然发送给 parent。为 true 时显示之后按键和文字都发送给它，关闭之后回到 parent，
// 用于里面有输入框的弹出框，这时 parent 中的控件看起来仍然是激活的。随 parent 一起移动、更新和销毁，用 window_order_front 显示，用 window_close 关闭。
// frame 相对于 parent 的左上角，逻辑单位。超出屏幕时由系统移进来，用 window_get_popup_origin 读取实际的位置。
// 失败时返回 NULL，如系统不支持，这时改为画在 parent 里面。
Window *window_create_popup(Window *parent, SDL_FRect frame, bool becomes_key);
SDL_FPoint window_get_popup_origin(const Window *popup);
void window_set_popup_frame(Window *popup, SDL_FRect frame);
void window_resign_popup_key(Window *popup); // 键盘立即回到 parent，之后不再接收，如正在淡出

// MARK: ---由 Application.c 调用---
// 自己写主循环时使用 application_send_event 和 application_update_windows，不需要直接调用。
void window_send_event(Window *window, const SDL_Event *event);
void window_update(Window *window, Uint64 now, Uint64 *next);
bool window_views_need_display(const Window *window); // 看得见，并且有变化还没有绘制
void window_set_application_active(bool active); // 隐藏或恢复工具面板
void window_release_closed(void); // 销毁已经关闭的窗口
bool window_take_closed(void);    // 上次调用之后是否关闭过窗口
