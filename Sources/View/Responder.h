#pragma once
#include <SDL3/SDL.h>

// 事件的响应，与 UIKit 相同：
//
//	1. 按下时，用 view_hit_test 找到指针下面的视图。
//	2. 从它开始，依次询问自己和外层的视图，由第一个处理的视图响应，之后的移动和松开都只发送给它。
//	3. 按键和文字从第一响应者开始，同样依次交给外层。
//
// 普通的视图添加手势就可以响应点击，不需要写 ViewResponder：
//
//	static void SDLCALL open_card(GestureRecognizer *tap) { … tap->view … }
//	view_add_tap_gesture(card, open_card);
//
// 自定义的控件写一份 ViewResponder，相当于重写 UIView 的方法：
//
//	static const ViewResponder responder = {.touch_began = touch_began, .touch_ended = touch_ended};
//	knob->base.responder = &responder;
//
// 在已有控件的基础上修改时，复制它的 ViewResponder 再替换其中几项，需要时调用原来的，相当于 super。
// 以下方法和手势的回调里都可以增删视图，也可以销毁 view 自己。画面有变化时调用 view_set_needs_display。
typedef struct View View;
typedef struct Menu Menu;
typedef struct MenuItem MenuItem;
typedef struct ScrollGesture ScrollGesture;
typedef struct TouchpadGesture TouchpadGesture;
typedef struct DraggingDestination DraggingDestination;

// MARK: ---触摸---
typedef enum TouchType {
	TOUCH_MOUSE,
	TOUCH_DIRECT // 屏幕上的手指，与 NSTouchTypeDirect 相同
} TouchType;

// 从按下到松开的过程，与 UITouch 相同，包括鼠标和触屏。同时只有一个，按住一个键时不响应其他键。鼠标没有按下时的移动见 hover。
//
// 手指和鼠标左键使用同样的方法，不同的是：
//	1. 移动 10 之后，能滚动的内容开始滚动，view 改为收到 touch_cancelled，见 can_cancel_tracking。
//	2. 按住 0.725 秒不动，或者两指轻点，等于点右键。
//	3. 没有悬停，也不改变指针的形状和悬停提示。
typedef struct Touch {
	TouchType type;
	View *view;             // 响应它的视图
	SDL_FPoint location;    // 窗口中的位置，用 touch_get_location 换算到视图中
	SDL_FPoint previous_location;
	int tap_count;          // 在同一位置连续按下的次数，双击时为 2。手指移动超过 45 之后为 0，松开时不算点击，与 clickCount 相同
	Uint8 button;           // 按下的键，如 SDL_BUTTON_LEFT。其他键见 right_touch_began 和 other_touch_began
	SDL_Keymod modifiers;
	Uint64 timestamp;       // 纳秒
} Touch;

// 与 locationInView: 相同，换算过滚动、旋转和缩放，与 view 的 x、y 使用同一坐标。
SDL_FPoint touch_get_location(const Touch *touch, const View *view);

// 按下的键，与 UIKey 相同。
typedef struct KeyPress {
	SDL_Keycode key;         // 不受修饰键影响，如按住 Shift 按 A 仍为 SDLK_A。中文输入法的“，”等标点也为键盘上的 SDLK_COMMA
	SDL_Keycode shifted_key; // 按住 Shift 时这个键输入的字符，如 SDLK_EQUALS 为 SDLK_PLUS
	SDL_Scancode scancode;   // 键盘上的位置，与 UIKey 的 keyCode 相同
	SDL_Keymod modifiers;
	bool repeats; // 按住不放时重复发送
	Uint64 timestamp;
} KeyPress;

// MARK: ---命令---
// 发送给正在使用的控件，与 NSResponder 的 copy:、selectAll: 等动作相同。菜单项设置 command，工具栏的按钮调用 view_send_command。
typedef enum Command {
	COMMAND_NONE,
	COMMAND_UNDO,
	COMMAND_REDO,
	COMMAND_CUT,
	COMMAND_COPY,
	COMMAND_PASTE,
	COMMAND_DELETE,
	COMMAND_SELECT_ALL,
	COMMAND_BOLD, // 粗体、斜体和下划线，再次使用时去掉，只有允许修改样式的 TextView 响应
	COMMAND_ITALIC,
	COMMAND_UNDERLINE,
	COMMAND_PASTE_AND_MATCH_STYLE, // 只粘贴文字，使用光标处的样式，与 pasteAsPlainText: 相同
	// 查找，名称与 UIResponderStandardEditActions 相同，有 FindBar 的 TextView 响应。
	COMMAND_FIND,
	COMMAND_FIND_AND_REPLACE,
	COMMAND_FIND_NEXT,
	COMMAND_FIND_PREVIOUS,
	COMMAND_USE_SELECTION_FOR_FIND, // 查找选中的文字
	COMMAND_JUMP_TO_SELECTION,      // 滚动到选中的文字
	// 对选中的文字使用系统的功能，所有输入框响应，密码框除外。放进应用的菜单时，标题会自动加上选中的文字。
	COMMAND_LOOK_UP,    // 查询，只有 macOS 有，翻译和共享也是
	COMMAND_TRANSLATE,
	COMMAND_SEARCH_WEB, // 在浏览器中搜索
	COMMAND_SHARE,      // 没有选中时为全部文字
	COMMAND_CUSTOM = 1000 // 应用自己的命令从这里开始编号
} Command;

typedef enum CommandState {
	COMMAND_UNHANDLED, // 不响应这个命令，继续询问外层的视图
	COMMAND_DISABLED,  // 响应，但是现在不可用，如没有选中内容时的拷贝。不再询问外层，菜单项变灰
	COMMAND_ENABLED
} CommandState;

// MARK: ---方法---
// 都可以省略。返回 bool 的方法返回 false 时，交给外层的视图。
typedef struct ViewResponder {
	// 返回 true 时由 view 响应，之后一定会收到 touch_ended 或 touch_cancelled 中的一个。
	bool (SDLCALL *touch_began)(View *view, Touch *touch);
	void (SDLCALL *touch_moved)(View *view, Touch *touch); // 移到视图以外时也会收到
	void (SDLCALL *touch_ended)(View *view, Touch *touch);
	void (SDLCALL *touch_cancelled)(View *view, Touch *touch); // 被手势或触屏的滚动接管，或者 view 从窗口中移除
	// 手指在 view 上移动时，外层能否改为滚动，与 NSControl 的 _canCancelTrackingOnAxis: 相同。没有设置时总是可以，与按钮相同。
	// 需要拖动的控件返回 false，如横向的滑块：return vertical;  touch 的 timestamp 为现在的时间。
	bool (SDLCALL *can_cancel_tracking)(View *view, const Touch *touch, bool vertical);

	// 鼠标的右键，以及中键和侧键（SDL_BUTTON_X1 为后退，SDL_BUTTON_X2 为前进），与 rightMouseDown: 和 otherMouseDown: 相同。
	// 返回 true 时由 view 响应，之后同样收到 touch_moved、touch_ended 或 touch_cancelled，用 touch 的 button 区分。
	// 右键由最里面的响应：有 right_touch_began 或右键手势的视图，或者有 menu 的视图，后者弹出菜单。
	bool (SDLCALL *right_touch_began)(View *view, Touch *touch);
	bool (SDLCALL *other_touch_began)(View *view, Touch *touch);

	// 窗口没有激活时，第一次点击是否也发送给 view，与 acceptsFirstMouse: 相同。没有设置时只激活窗口，不会误点。
	// 返回 false 时询问外层的视图，直到响应点击的视图为止。按钮、输入框和列表总是响应，与 AppKit 相同。
	// 只用于 macOS，Linux 和 Windows 按系统的习惯总是响应。
	bool (SDLCALL *accepts_first_mouse)(View *view, SDL_FPoint location);

	// 鼠标没有按下时，在 view 或它的子视图上移动。离开时再调用一次，inside 为 false。location 与 view 的 x、y 使用同一坐标。
	void (SDLCALL *hover)(View *view, SDL_FPoint location, bool inside);
	SDL_SystemCursor (SDLCALL *cursor_for_location)(View *view, SDL_FPoint location); // 指针的形状，没有设置时使用 view 的 cursor

	// 滚轮、触控板和触屏上的手指，与 scrollWheel: 相同，从指针下面的视图开始，有滚动的内容时返回 true。gesture 见 Platform/ScrollGesture.h。
	// 触控板的手势由第一个响应移动的视图一直响应到惯性结束。之后开始新的手势时，先发送 SCROLL_PHASE_CANCELLED，
	// 返回 true 时仍由它响应，返回 false 时重新从指针下面的视图开始。
	bool (SDLCALL *scroll_wheel)(View *view, const ScrollGesture *gesture);

	// 触控板或触屏上两指缩放，以及触控板上轻点两下，与 magnifyWithEvent: 和 smartMagnifyWithEvent: 相同。gesture 见 Platform/TouchpadGesture.h。
	// 从指针下面的视图开始，有缩放手势的视图优先。返回 true 时由它响应，缩放时一直响应到结束，之后的返回值没有作用。
	bool (SDLCALL *magnify)(View *view, const TouchpadGesture *gesture);

	// 按键，与 keyDown: 和 keyUp: 相同，从第一响应者开始。松开时发送给当时的第一响应者，不一定是响应按下的视图，
	// 所以按住时才有作用的控件，失去第一响应者时也需要停止，见 first_responder_changed。切换到其他应用时，还按着的键先收到松开。
	bool (SDLCALL *press_began)(View *view, const KeyPress *press);
	bool (SDLCALL *press_ended)(View *view, const KeyPress *press);
	// 按下或松开 Shift、Control、Option、Command 和大写锁定，与 flagsChanged: 相同，从第一响应者开始。这些键没有 press_began 和 press_ended。
	// press 的 modifiers 为变化之后的状态，scancode 为变化的键。其他时候用 SDL_GetModState 读取。
	bool (SDLCALL *modifiers_changed)(View *view, const KeyPress *press);
	// 快捷键，与 NSView 的 performKeyEquivalent: 相同，不需要是第一响应者。依次询问窗口中的每个视图，最后是主菜单（见 Menu.h）。
	// 按住 Command 或 Control 时，在 press_began 之前询问；其他按键在没有视图处理时才询问，所以输入文字不会触发快捷键。
	bool (SDLCALL *perform_key_equivalent)(View *view, const KeyPress *press);

	// 命令，从第一响应者开始依次询问外层，由第一个不返回 COMMAND_UNHANDLED 的视图响应，与 validateMenuItem: 相同。
	// item 为对应的菜单项，可以修改它的标题和对勾，不是由菜单发送时为 NULL。
	CommandState (SDLCALL *validate_command)(View *view, Command command, MenuItem *item);
	void (SDLCALL *perform_command)(View *view, Command command); // validate_command 返回 COMMAND_ENABLED 之后调用

	// 输入文字，只发送给第一响应者，与 UIKeyInput 和 UITextInput 相同。
	void (SDLCALL *insert_text)(View *view, const char *text);
	// 输入法组字中的内容，每次都是全部内容，为空表示取消。start 和 length 为正在选字的范围，以字符为单位，没有时为 -1。
	void (SDLCALL *set_marked_text)(View *view, const char *text, int start, int length);

	bool (SDLCALL *can_become_first_responder)(const View *view); // 如关闭时不能。先满足 focus_rule 才会调用
	void (SDLCALL *first_responder_changed)(View *view);          // is_first_responder 改变之后调用

	// 与 hitTest:withEvent: 相同：返回 point 处响应事件的视图，可以是自己或子视图，返回 NULL 时由下面的视图响应。
	// 没有设置时为 view_default_hit_test。占满窗口的空容器也会挡住下面的视图，用来放置弹窗时，可以让空白处不响应：
	//
	//	View *hit = view_default_hit_test(view, point);
	//	return hit == view ? NULL : hit;
	View *(SDLCALL *hit_test)(View *view, SDL_FPoint point);
	// 与 menuForEvent: 相同，在 location 处点右键时弹出的菜单，代替 view 的 menu。返回 NULL 时使用外层的。
	Menu *(SDLCALL *menu_for_location)(View *view, SDL_FPoint location);
	// 按下打开右键菜单的键：macOS 为系统设置中的快捷键，默认为 Control-Return，其他系统为菜单键和 Shift+F10。
	// 从第一响应者开始，与 contextMenuKeyDown: 相同。返回 true 时已经处理，否则调用 view_show_context_menu_for_selection。
	bool (SDLCALL *context_menu_key_down)(View *view, const KeyPress *press);
	// 选中的内容占据的范围，用键盘打开的菜单显示在它旁边，与 selectionAnchorRect 相同。rect 与 view 的 x、y 使用同一坐标。
	// 没有选中内容时返回 false，由外层的视图弹出。没有设置时，菜单显示在 view 的正中。
	bool (SDLCALL *selection_anchor_rect)(View *view, SDL_FRect *rect);
	// 与 view:stringForToolTip:point:userData: 相同，显示提示之前调用，代替 view 的 tool_tip。返回 NULL 时不显示。
	const char *(SDLCALL *string_for_tool_tip)(View *view, SDL_FPoint location);

	// 接收拖放，见 Dragging.h。没有设置时由外层的视图接收。
	const DraggingDestination *dragging_destination;
	// 拖放停在边缘附近时自动滚动。location 为窗口中的位置，不在边缘或者不能再滚动时返回 false。
	// held 为已经滚动了多少秒，越久越快，可以清零重新计时；steps 为滚动几次，可以是小数。held 为 NULL 时只查询，不滚动。
	bool (SDLCALL *autoscroll)(View *view, SDL_FPoint location, double *held, double steps);
} ViewResponder;

// 正在处理的按下来自鼠标还是手指，用于 hit_test 等没有 Touch 的方法。
TouchType view_get_touch_type(void);

// 从 view 开始向外，由第一个有菜单的视图在选中的内容旁边弹出，与 showContextMenuForSelection: 相同。都没有时返回 false。
bool view_show_context_menu_for_selection(View *view);

// 用作 accepts_first_mouse，总是返回 true。
bool SDLCALL view_always_accepts_first_mouse(View *view, SDL_FPoint location);

// view 不再响应正在进行的触控板手势，也不会收到剩余的惯性，用于把它移作他用的时候。
void view_cancel_scroll(View *view);

// 画面有变化，需要重新绘制，与 setNeedsDisplay 相同。view_handle_event 和 view_update 会因此返回 true。
void view_set_needs_display(View *view);

// MARK: ---手势---
typedef enum GestureType {
	GESTURE_TAP,  // 点击。移动 5 或按住超过 0.75 秒不算，与 SwiftUI 的 onTapGesture 相同。手指为移动 45，与 NSClickGestureRecognizer 相同
	GESTURE_PAN,  // 按住拖动，手指移动 10 之后开始
	GESTURE_PRESS, // 长按，与 NSPressGestureRecognizer 相同：按住达到时间时开始，之后可以移动，松开时结束。按住期间不需要移动
	GESTURE_MAGNIFICATION, // 触控板或触屏上两指缩放，与 NSMagnificationGestureRecognizer 相同
	GESTURE_ROTATION, // 触控板或触屏上两指旋转，与 NSRotationGestureRecognizer 相同，可以与缩放同时进行
	GESTURE_HOVER // 鼠标悬停。滚动、布局或动画让视图移到指针下面时也算进入，拖动和菜单打开时不变
} GestureType;

typedef enum GestureState {
	GESTURE_BEGAN, // 悬停为进入
	GESTURE_CHANGED,
	GESTURE_ENDED, // 点击只有这一个状态，悬停为离开
	GESTURE_CANCELLED
} GestureState;

typedef struct GestureRecognizer GestureRecognizer;

// 与 UIGestureRecognizer 相同。由最里面有这种手势的视图响应，点击、拖动和长按时子视图中的按钮等控件优先。
// 长按开始之后不再算点击或拖动。它不影响外层的视图响应按下，如表格的行有长按手势时，仍然可以点击选择。
struct GestureRecognizer {
	GestureType type;
	void (SDLCALL *action)(GestureRecognizer *gesture);
	void *userdata;
	struct CallbackContext *context; // 用 gesture_set_context 设置
	bool enabled;                 // 默认开启
	bool cancels_touches_in_view; // 识别之后，view 自己的 touch_began 等改为收到 touch_cancelled，默认开启
	Uint32 button_mask;           // 点击、拖动和长按响应鼠标的哪些键，如 SDL_BUTTON_MMASK，可以组合。默认为左键 SDL_BUTTON_LMASK
	int taps_required;            // 需要连续点击几次，默认为 1
	// 同一个视图的两个点击手势，gesture 是否要等 other 失败才响应，与 gestureRecognizer:shouldRequireFailureOfGestureRecognizer: 相同。
	// 没有设置时，双击会先触发一次单击。返回 true 时单击要等到系统的双击时间过去，所以会慢一些，手指为 0.35 秒：
	//
	//	static bool SDLCALL wait_for_double(GestureRecognizer *gesture, GestureRecognizer *other) { return other->taps_required == 2; }
	//	single->should_require_failure_of = wait_for_double;
	bool (SDLCALL *should_require_failure_of)(GestureRecognizer *gesture, GestureRecognizer *other);
	float minimum_press_duration; // 长按需要多少秒。默认为 0，鼠标需要 0.25，手指需要 0.725，与 AppKit 相同
	float allowable_movement;     // 长按开始之前最多移动多远，默认 5

	// 以下在 action 中读取。
	View *view;
	GestureState state;
	SDL_FPoint location;    // 与 view 的 x、y 使用同一坐标
	SDL_FPoint translation; // 拖动或长按开始以来移动的距离
	SDL_FPoint velocity;    // 拖动的速度，每秒移动多远，与 velocityInView: 相同。松开之前停住时接近 0
	float magnification;    // 缩放开始以来增加了多少，1 + magnification 为倍数，可能小于 0
	float rotation;         // 旋转开始以来转了多少度，顺时针为正，与 View 的 transform 相同
	int tap_count;          // 连续点击的次数，双击时先后为 1 和 2
	SDL_Keymod modifiers;

	bool waiting; // 由 ViewEvent.c 管理，已经点击，正在等其他手势失败
	GestureRecognizer *next;
};

// 添加后由 view 持有，随它一起销毁。内存不足时返回 NULL。
GestureRecognizer *view_add_tap_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture));
GestureRecognizer *view_add_pan_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture));
GestureRecognizer *view_add_press_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture));
// 触控板：Linux 需要 Wayland，没有旋转；Windows 都没有。触屏：Linux 和 Windows 都有。
GestureRecognizer *view_add_magnification_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture));
GestureRecognizer *view_add_rotation_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture));
GestureRecognizer *view_add_hover_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture));
void view_remove_gesture(View *view, GestureRecognizer *gesture);
// 供 action 找回外部的对象，不影响 userdata。替换、清除，以及移除手势或者销毁视图时调用 destroy_context，正在执行 action 时等到它返回。传 NULL 只借用。
void gesture_set_context(GestureRecognizer *gesture, void *context, void (SDLCALL *destroy_context)(void *context));
void *gesture_get_context(const GestureRecognizer *gesture);

// MARK: ---第一响应者---
// 能否用键盘切换到这个视图。
typedef enum FocusRule {
	FOCUS_NONE,
	FOCUS_SYSTEM, // 系统打开“键盘导航”时可以，适合按钮
	FOCUS_ALWAYS  // 总是可以，适合输入框
} FocusRule;

// 正在接收按键和文字的视图，同一个窗口中最多一个。没有，或者它已经隐藏、关闭时返回 NULL。
View *view_get_first_responder(View *root);
// 返回现在是否为第一响应者。位于 ScrollView 中看不见的地方时，会滚动到能看见为止。
bool view_become_first_responder(View *view);
bool view_resign_first_responder(View *view);
// 与 endEditing: 相同，view 或它的子视图为第一响应者时取消。
bool view_end_editing(View *view);
// 依次询问窗口中的每个视图的 perform_key_equivalent，与 NSWindow 的 performKeyEquivalent: 相同，不包括主菜单。
// 控件自己处理了一个键，仍然需要触发快捷键时调用，如输入框中的回车触发默认按钮。返回是否有视图处理。
bool view_perform_key_equivalent(View *root, const KeyPress *press);
// 从 view 开始向外，找到响应 command 的视图，与 targetForAction: 相同，没有时返回 NULL。state 为它现在是否可用，可以为 NULL。
View *view_find_command_target(View *view, Command command, MenuItem *item, CommandState *state);
// 从 view 所在窗口的第一响应者开始发送，与 sendAction:to:from: 的 to 为 nil 时相同。没有视图响应，或者不可用时返回 false。
//
//	static void SDLCALL copy(Button *button) { view_send_command(&button->base, COMMAND_COPY); }
bool view_send_command(View *view, Command command);
// 与按下 Tab 相同，切换到下一个 focus_rule 允许的视图，到末尾后回到开头。
bool view_focus_next(View *root, bool backward);
