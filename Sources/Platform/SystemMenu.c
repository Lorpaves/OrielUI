#include "SystemMenu.h"

// X11 和 Wayland 都没有菜单。
bool system_menu_show(const SystemMenuSource *source) {
	(void)source;
	return false;
}

bool system_menu_pop_up(const SystemMenuSource *source, SDL_Window *window, const void *menu, SDL_FPoint point, bool is_context, bool dark) {
	(void)source;
	(void)window;
	(void)menu;
	(void)point;
	(void)is_context;
	(void)dark;
	return false;
}

void system_menu_cancel(void) {
}

void system_application_perform(SystemApplicationAction action) {
	(void)action;
}

bool system_application_get_name(char *name, size_t size) {
	(void)name;
	(void)size;
	return false;
}
