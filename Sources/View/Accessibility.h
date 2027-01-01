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
	ACCESSIBILITY_ROLE_GROUP,
	ACCESSIBILITY_ROLE_STEPPER,
	ACCESSIBILITY_ROLE_TEXT_FIELD, // 输入框，label 为提示，text 为内容
	ACCESSIBILITY_ROLE_TEXT_AREA,  // 多行输入框，text 为全部内容
	ACCESSIBILITY_ROLE_SEARCH_FIELD,
	ACCESSIBILITY_ROLE_SECURE_TEXT_FIELD, // 不提供内容
	ACCESSIBILITY_ROLE_COMBO_BOX,
	ACCESSIBILITY_ROLE_TAB_GROUP,          // 标签页，label 和 value 为选中的一页
	ACCESSIBILITY_ROLE_DISCLOSURE_TRIANGLE, // 折叠的箭头，展开时 value 为 1
	ACCESSIBILITY_ROLE_SPLIT_GROUP,
	ACCESSIBILITY_ROLE_DATE_FIELD, // 日期选择，text 为显示的内容
	ACCESSIBILITY_ROLE_CALENDAR,   // 月历，label 为显示的月份，value 为选中的日期从 1970 年开始的天数
	ACCESSIBILITY_ROLE_COLOR_WELL,
	ACCESSIBILITY_ROLE_TABLE,
	ACCESSIBILITY_ROLE_OUTLINE     // 树形列表
} AccessibilityRole;

typedef struct AccessibilityElement {
	AccessibilityRole role;
	const char *label; // 名称，可能为 NULL，由视图持有
	const char *text;  // 输入框的内容，其他控件为 NULL
	double value;      // 复选框、单选按钮和开关为 0 或 1，半选为 2
	double min_value, max_value; // 滑块、进度条和步进器的范围
	bool enabled;
} AccessibilityElement;
