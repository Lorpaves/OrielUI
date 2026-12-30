#include "SystemMouse.h"

#ifdef SDL_PLATFORM_WINDOWS
#include <windows.h>
#endif

void system_mouse_attach(SDL_Window *window, SystemFirstMouseHandler handler) {
	(void)window;
	(void)handler;
	SDL_SetHintWithPriority(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1", SDL_HINT_DEFAULT);
}

Uint64 system_mouse_get_double_click_interval(void) {
#ifdef SDL_PLATFORM_WINDOWS
	return SDL_MS_TO_NS(GetDoubleClickTime());
#else
	const char *hint = SDL_GetHint(SDL_HINT_MOUSE_DOUBLE_CLICK_TIME);
	int time = hint ? SDL_atoi(hint) : 0;
	return SDL_MS_TO_NS(time > 0 ? time : 500); // 500 为 SDL 的默认值
#endif
}
