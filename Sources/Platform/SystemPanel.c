#include "SystemPanel.h"

void system_panel_order_front(SDL_Window *window) {
	SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, "0");
	SDL_RaiseWindow(window);
	SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED);
}

void system_panel_attach(SDL_Window *window) {
	(void)window;
}

void system_panel_set_needs_key_handler(SDL_Window *window, SystemPanelNeedsKeyHandler handler) {
	(void)window;
	(void)handler;
}

bool system_panel_application_is_active(void) {
	return SDL_GetKeyboardFocus() != NULL;
}
