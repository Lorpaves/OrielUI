#pragma once
#include "Foundation/AccessibilityRole.h"
#include <SDL3/SDL.h>

// 控件是什么、现在的数值，供 VoiceOver、Orca 和“讲述人”等读屏软件使用，与 NSAccessibility 相同。
// 由视图树自动生成，控件和文字不需要设置。只有图标的按钮用 view_set_accessibility_label 说明用途，没有时使用它的提示。

typedef struct AccessibilityElement {
	AccessibilityRole role;
	const char *label; // 名称，可能为 NULL，由视图持有
	const char *text;  // 输入框的内容，其他控件为 NULL
	double value;      // 复选框、单选按钮和开关为 0 或 1，半选为 2
	double min_value, max_value; // 滑块、进度条和步进器的范围
	bool enabled;
	bool read_only;    // 输入框的内容可以选择，不能修改
	bool selected;     // 行、标签、分段和日期是否选中
} AccessibilityElement;

typedef enum AccessibilityAction {
	ACCESSIBILITY_ACTION_PRESS, // 没有处理时等于点击正中间
	ACCESSIBILITY_ACTION_INCREMENT,
	ACCESSIBILITY_ACTION_DECREMENT,
	ACCESSIBILITY_ACTION_SHOW_MENU
} AccessibilityAction;

// 输入框中选中的部分，位置以字节为单位，相对于 AccessibilityElement 的 text。
typedef struct View View;
typedef struct AccessibilityText {
	void (SDLCALL *get_selection)(const View *view, size_t *start, size_t *end);
	void (SDLCALL *set_selection)(View *view, size_t start, size_t end);
	SDL_FRect (SDLCALL *get_range_rect)(View *view, size_t start, size_t end); // 与 view 的 x、y 使用同一坐标，几行时为第一行的部分
} AccessibilityText;

// 代替控件自己的名称，与 setAccessibilityLabel: 相同，会复制一份。NULL 为恢复。普通的视图设置之后也会被读出来，成为一组。
bool view_set_accessibility_label(View *view, const char *label);
const char *view_get_accessibility_label(const View *view); // 没有设置时为 NULL
