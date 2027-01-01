#pragma once
#include "View/View.h"

typedef struct Popover Popover;

// 弹出框在锚点的哪一边。
typedef enum PopoverEdge {
	POPOVER_EDGE_BOTTOM,
	POPOVER_EDGE_TOP,
	POPOVER_EDGE_LEFT,
	POPOVER_EDGE_RIGHT
} PopoverEdge;

// 与 NSPopover.Behavior 相同。
typedef enum PopoverBehavior {
	POPOVER_BEHAVIOR_APPLICATION_DEFINED, // 只由应用关闭
	POPOVER_BEHAVIOR_TRANSIENT,           // 点弹出框以外的地方、按 Esc，或者切换到其他应用时关闭
	POPOVER_BEHAVIOR_SEMITRANSIENT        // 点锚点所在的窗口，或者按 Esc 时关闭，点其他窗口时不关闭
} PopoverBehavior;

// 弹出框，用法与 NSPopover 相同，箭头指着锚点，里面可以放任意的视图，包括输入框。
//
//	static void SDLCALL show_info(Button *button, void *context) { popover_toggle(context, &button->base, NULL, POPOVER_EDGE_BOTTOM); }
//
//	Popover *info = popover_create();
//	popover_set_content_view(info, form);
//	info->behavior = POPOVER_BEHAVIOR_TRANSIENT;
//	button_set_action(button, show_info, info, release_info); // release_info 中调用 popover_release
//
// 大小跟随内容，内容改变后自动调整。那一边放不下时换到另一边，锚点移动时跟着移动，锚点隐藏或销毁时关闭。
// 显示后第一个输入框开始接收键盘，按键和文字都发送给弹出框，关闭后回到原来的窗口。
// macOS 上总是可以超出窗口。Windows 和 Linux 上窗口里面放得下时画在里面，放不下时使用单独的小窗口，这时没有箭头。
struct Popover {
	View *content;            // 只读，用 popover_set_content_view 更换
	PopoverBehavior behavior; // 默认为 POPOVER_BEHAVIOR_APPLICATION_DEFINED，与 NSPopover 相同
	bool animates;            // 打开时从箭头的尖端放大，关闭时缩回去，随时可以打断，默认开启
	bool hides_arrow;         // 不显示箭头，紧贴着锚点，如输入框下面的日历。在显示之前修改，默认关闭
	// 显示后接收键盘，默认开启。关闭后按键仍然发送给原来的第一响应者，如输入框弹出的月历。在显示之前修改。
	bool becomes_key;
	bool shown;               // 只读
	// 用户点外面或者按 Esc 时调用，返回 false 时不关闭，与 popoverShouldClose: 相同。
	bool (SDLCALL *should_close)(Popover *popover);
	void (SDLCALL *did_close)(Popover *popover); // 关闭之后调用，不论是谁关闭的。里面可以再次显示，也可以释放自己

	// 以下由 Popover 管理。
	Size content_size;
	View *anchor;
	SDL_FRect anchor_rect;
	PopoverEdge edge;
	struct PopoverPanel *panel;   // 没有显示时为 NULL
	struct PopoverPanel *leaving; // 正在缩回去的，这时再次显示会接着它放大
	struct CallbackContext *context;
	int references;
};

Popover *popover_create(void); // 返回一份引用。显示时自己会多持有一份，所以显示之后可以立即 popover_release
Popover *popover_retain(Popover *popover);
void popover_release(Popover *popover);

void popover_set_content_view(Popover *popover, View *content); // 持有新内容并释放旧内容
void popover_set_content_size(Popover *popover, float width, float height); // 0 表示跟随内容，与默认相同
// rect 为锚点的范围，与 anchor 的 x、y 使用同一坐标，为 NULL 时是整个 anchor。已经显示时移到新的位置。
// 失败时返回 false，如 anchor 不在窗口中，或者没有内容。
bool popover_show(Popover *popover, View *anchor, const SDL_FRect *rect, PopoverEdge preferred_edge);
void popover_close(Popover *popover); // 不询问 should_close
// 没有显示时显示，已经显示时关闭，用作按钮的动作。点锚点时弹出框不会自己关闭，所以不会关闭之后又立即打开。
void popover_toggle(Popover *popover, View *anchor, const SDL_FRect *rect, PopoverEdge preferred_edge);
static inline bool popover_is_shown(const Popover *popover) { return popover && popover->shown; }

// 供回调找回外部的对象，与 view_set_context 相同。
void popover_set_context(Popover *popover, void *context, void (SDLCALL *destroy_context)(void *context));
void *popover_get_context(const Popover *popover);
