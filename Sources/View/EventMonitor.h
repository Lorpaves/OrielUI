#pragma once
#include "Responder.h"

// 在事件交给视图之前先看到它，与 NSEvent 的 addLocalMonitorForEventsMatchingMask:handler: 相同。
// 适合在弹出的面板外面点击时关闭它，或者整个应用都有效的按键：
//
//	static bool SDLCALL close_outside(const MonitoredEvent *event, void *context) {
//		View *panel = context, *hit = view_hit_test(event->root, event->location);
//		while (hit && hit != panel) hit = hit->parent;
//		if (!hit) close_panel(panel);
//		return true; // 继续交给视图
//	}
//	monitor = event_add_local_monitor(EVENT_MASK_MOUSE_DOWN, close_outside, panel, NULL);
//
// 只包括自己的窗口，不包括菜单打开和正在拖放时的事件，它们由菜单和拖放处理。
// 触屏上的手指等于鼠标左键，开始滚动之后不再有移动和松开。
typedef struct EventMonitor EventMonitor;

typedef enum EventMask {
	EVENT_MASK_LEFT_MOUSE_DOWN = 1 << 0,
	EVENT_MASK_LEFT_MOUSE_UP = 1 << 1,
	EVENT_MASK_RIGHT_MOUSE_DOWN = 1 << 2,
	EVENT_MASK_RIGHT_MOUSE_UP = 1 << 3,
	EVENT_MASK_OTHER_MOUSE_DOWN = 1 << 4, // 中键和侧键
	EVENT_MASK_OTHER_MOUSE_UP = 1 << 5,
	EVENT_MASK_MOUSE_MOVED = 1 << 6,      // 没有按住任何键
	EVENT_MASK_MOUSE_DRAGGED = 1 << 7,
	EVENT_MASK_SCROLL_WHEEL = 1 << 8,
	EVENT_MASK_MAGNIFY = 1 << 9,
	EVENT_MASK_ROTATE = 1 << 10,
	EVENT_MASK_SMART_MAGNIFY = 1 << 11,
	EVENT_MASK_KEY_DOWN = 1 << 12,
	EVENT_MASK_KEY_UP = 1 << 13,
	EVENT_MASK_FLAGS_CHANGED = 1 << 14,   // 按下或松开修饰键
	EVENT_MASK_MOUSE_DOWN = EVENT_MASK_LEFT_MOUSE_DOWN | EVENT_MASK_RIGHT_MOUSE_DOWN | EVENT_MASK_OTHER_MOUSE_DOWN,
	EVENT_MASK_ANY = (1 << 15) - 1
} EventMask;

typedef struct MonitoredEvent {
	EventMask type;      // 以上单独的一种
	View *root;          // 窗口最外层的视图，用 view_get_window 得到窗口
	SDL_FPoint location; // 指针在窗口中的位置，按键时为最近的位置
	TouchType touch_type; // 按下、松开和按住移动时，是鼠标还是手指
	Uint8 button;        // 按下、松开和按住移动时为哪一个键，其他时候为 0
	int click_count;     // 按下和松开时，在同一位置连续按下的次数
	SDL_Keymod modifiers;
	Uint64 timestamp;
	// 只有对应的事件才有，其他时候为 NULL。
	const KeyPress *press;
	const ScrollGesture *scroll;
	const TouchpadGesture *touchpad;
} MonitoredEvent;

// 返回 false 时不再处理这个事件，也不交给之后添加的。按下按键时，对应的文字也不会输入。
typedef bool (SDLCALL *EventHandler)(const MonitoredEvent *event, void *context);

// mask 为 EventMask 的组合。按添加的顺序调用，一直有效，直到 event_remove_monitor。内存不足时返回 NULL。
// 转交一份 context，移除之后调用 destroy_context（可以为 NULL），正在处理事件时等到处理完。添加失败时立即调用。
EventMonitor *event_add_local_monitor(Uint32 mask, EventHandler handler, void *context, void (SDLCALL *destroy_context)(void *context));
void event_remove_monitor(EventMonitor *monitor); // 可以在 handler 中调用，包括移除自己
