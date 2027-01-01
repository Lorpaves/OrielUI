#pragma once
#include "Foundation/AccessibilityRole.h"
#include <SDL3/SDL.h>

// 把窗口中的内容交给读屏软件。macOS 为 NSAccessibility，Windows 为 UI Automation，Linux 为 AT-SPI。
// 元素用 node 表示，由 View/AccessibilityTree.c 提供内容，系统需要时才读取。全部在主线程调用。

typedef struct SystemAccessibilityNode {
	AccessibilityRole role;
	const char *label, *text, *help; // 没有时为 NULL，下次调用之前有效
	double value, min_value, max_value;
	bool enabled, selected, focused, focusable;
	bool read_only;
	bool has_text;      // 可以读取 text 和选中的部分
	size_t selection_start, selection_end; // 字节
	SDL_FRect frame;    // 在窗口中的位置，逻辑单位
} SystemAccessibilityNode;

typedef enum SystemAccessibilityAction { SYSTEM_ACCESSIBILITY_PRESS, SYSTEM_ACCESSIBILITY_INCREMENT, SYSTEM_ACCESSIBILITY_DECREMENT, SYSTEM_ACCESSIBILITY_SHOW_MENU } SystemAccessibilityAction;

typedef struct SystemAccessibilitySource {
	// node 为 NULL 时为窗口的最外层。返回个数，只写入前 capacity 个。
	int (*get_children)(SDL_Window *window, const void *node, const void **children, int capacity);
	const void *(*get_parent)(const void *node); // 最外层的返回 NULL
	SDL_Window *(*get_window)(const void *node);
	void (*describe)(const void *node, SystemAccessibilityNode *description);
	const void *(*hit_test)(SDL_Window *window, SDL_FPoint location); // 没有时为 NULL
	const void *(*get_focused)(SDL_Window *window);
	SDL_FRect (*get_range_rect)(const void *node, size_t start, size_t end); // 在窗口中的位置
	// 以下可能执行应用的代码，只放进队列，回到主循环再执行。
	void (*perform)(const void *node, SystemAccessibilityAction action);
	void (*set_focused)(const void *node);
	void (*set_text)(const void *node, const char *text);
	void (*set_selection)(const void *node, size_t start, size_t end);
} SystemAccessibilitySource;

typedef enum SystemAccessibilityChange {
	SYSTEM_ACCESSIBILITY_FOCUS, // node 开始接收键盘
	SYSTEM_ACCESSIBILITY_VALUE,
	SYSTEM_ACCESSIBILITY_SELECTION,
	SYSTEM_ACCESSIBILITY_LAYOUT // 增删或移动了元素，node 为 NULL
} SystemAccessibilityChange;

void system_accessibility_attach(SDL_Window *window, const SystemAccessibilitySource *source); // 每个窗口调用一次
bool system_accessibility_is_active(void); // 有没有读屏软件在使用，没有时不需要通知
void system_accessibility_notify(SDL_Window *window, const void *node, SystemAccessibilityChange change);
void system_accessibility_forget(const void *node); // node 即将销毁
