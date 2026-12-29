#pragma once
#include <SDL3/SDL.h>

typedef struct FocusPreferences {
	bool keyboard_navigation; // 系统的“键盘导航”已打开，可以用 Tab 切换到按钮
	// 以下颜色跟随系统的强调色，使用浅色外观的数值，与各控件默认的颜色一致。
	SDL_Color ring_color;      // 焦点框
	SDL_Color caret_color;     // 光标
	SDL_Color selection_color; // 选中的文字的背景
} FocusPreferences;

// 每次都读取系统当前的设置，修改后立即生效。
FocusPreferences focus_get_preferences(void);
