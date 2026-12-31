#include "SystemMenu.h"

// X11 和 Wayland 都没有菜单。
bool system_menu_show(const SystemMenuSource *source) {
	(void)source;
	return false;
}

bool system_menu_pop_up(const SystemMenuSource *source, SDL_Window *window, const void *menu, const SystemMenuPlacement *placement) {
	(void)source;
	(void)window;
	(void)menu;
	(void)placement;
	return false;
}

bool system_menu_can_position_item(void) {
	return true; // 自己画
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

void system_menu_attach_key(SDL_Window *window) {
	(void)window;
}

bool system_menu_is_key(const SDL_KeyboardEvent *key) {
	const SDL_Keymod others = SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI;
	if (key->type != SDL_EVENT_KEY_DOWN || key->mod & others) return false;
	return key->key == SDLK_APPLICATION || key->key == SDLK_MENU || (key->key == SDLK_F10 && key->mod & SDL_KMOD_SHIFT);
}
