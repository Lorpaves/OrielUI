#include "SystemToolbar.h"

bool system_toolbar_attach(SDL_Window *window, SystemToolbarBlankHandler handler) {
	(void)window;
	(void)handler;
	return false;
}

void system_toolbar_detach(SDL_Window *window) {
	(void)window;
}

float system_toolbar_get_leading_inset(SDL_Window *window) {
	(void)window;
	return 0;
}
