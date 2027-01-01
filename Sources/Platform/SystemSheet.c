#include "SystemSheet.h"

bool system_sheet_begin(SDL_Window *parent, SDL_Window *sheet) {
	(void)parent;
	(void)sheet;
	return false;
}

bool system_sheet_end(SDL_Window *sheet) {
	(void)sheet;
	return false;
}

bool system_sheet_is_attached(SDL_Window *parent) {
	(void)parent;
	return false;
}

void system_sheet_cancel(SDL_Window *parent) {
	(void)parent;
}
