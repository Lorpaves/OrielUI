#pragma once
#include <stdbool.h>

// 控件是什么、现在的数值，供 VoiceOver 等读屏软件使用，与 NSAccessibility 相同。现在只有控件提供，还没有交给系统。
typedef enum AccessibilityRole {
	ACCESSIBILITY_ROLE_NONE, // 读屏软件会跳过，如只用来排列的视图
	ACCESSIBILITY_ROLE_BUTTON,
	ACCESSIBILITY_ROLE_CHECK_BOX,
	ACCESSIBILITY_ROLE_RADIO_BUTTON,
	ACCESSIBILITY_ROLE_SWITCH,
	ACCESSIBILITY_ROLE_SLIDER,
	ACCESSIBILITY_ROLE_PROGRESS_INDICATOR,
	ACCESSIBILITY_ROLE_BUSY_INDICATOR, // 转圈，不知道进度
	ACCESSIBILITY_ROLE_POP_UP_BUTTON, // 下拉选择，label 为选中的一项
	ACCESSIBILITY_ROLE_MENU_BUTTON,
	ACCESSIBILITY_ROLE_RADIO_GROUP,   // 只能选一个的分段选择，label 和 value 为选中的一段
	ACCESSIBILITY_ROLE_GROUP
} AccessibilityRole;

typedef struct AccessibilityElement {
	AccessibilityRole role;
	const char *label; // 名称，可能为 NULL，由视图持有
	double value;      // 复选框、单选按钮和开关为 0 或 1，半选为 2
	double min_value, max_value; // 滑块和进度条的范围
	bool enabled;
} AccessibilityElement;
