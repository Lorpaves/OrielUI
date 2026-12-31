#pragma once
#include <SDL3/SDL.h>

typedef struct FocusPreferences {
	bool keyboard_navigation; // 系统的“键盘导航”已打开，可以用 Tab 切换到按钮
	// 以下颜色跟随系统的强调色。
	SDL_Color ring_color;      // 焦点框
	SDL_Color caret_color;     // 光标
	SDL_Color selection_color; // 选中的文字的背景
	SDL_Color accent_color;
	SDL_Color selected_content_color; // 选中的行和菜单项的背景，上面的文字为白色
} FocusPreferences;

// 每次都读取系统当前的设置，修改后立即生效。dark 为是否使用深色外观的颜色。
FocusPreferences focus_get_preferences(bool dark);

// 正在输入密码时打开，其他应用读不到按键，与 NSSecureTextField 相同。只有 macOS 有，可以重复调用。
// 对整个系统有效，不再输入，或者应用不再激活时必须关闭。
void focus_set_secure_input(bool secure);
