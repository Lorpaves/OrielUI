// SDL 没有提供拖到其他应用的方法。拖进来的文件和文字使用 SDL_EVENT_DROP_FILE 等事件。
#include "SystemDrag.h"

bool system_drag_attach(SDL_Window *window, SystemDragHandler handler) {
	(void)window;
	(void)handler;
	return false;
}

bool system_drag_begin(SDL_Window *window, const DraggingItem *items, int count, SDL_FPoint location,
		DragOperation within_application, DragOperation outside_application, bool ignores_modifier_keys) {
	(void)window;
	(void)items;
	(void)count;
	(void)location;
	(void)within_application;
	(void)outside_application;
	(void)ignores_modifier_keys;
	return false;
}

SDL_Cursor *system_drag_create_cursor(DragOperation operation) {
	(void)operation;
	return NULL;
}
