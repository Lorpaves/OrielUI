// 没有这项设置的平台，Tab 总是可以切换到按钮。
#include "SystemFocus.h"

FocusPreferences focus_get_preferences(void) {
	return (FocusPreferences){
		.keyboard_navigation = true, .ring_color = {0, 103, 244, 127},
		.caret_color = {0, 122, 255, 255}, .selection_color = {179, 215, 255, 255}
	};
}
