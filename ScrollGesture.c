// 没有手势信息的平台，只处理普通滚轮。
#include "ScrollGesture.h"

void scroll_gesture_init(void) {
}

bool scroll_gesture_from_event(const SDL_Event *event, ScrollGesture *gesture) {
	if (event->type != SDL_EVENT_MOUSE_WHEEL) return false;
	*gesture = (ScrollGesture){
		.phase = SCROLL_PHASE_WHEEL,
		.x = event->wheel.mouse_x, .y = event->wheel.mouse_y,
		.dx = event->wheel.x * 40, .dy = -event->wheel.y * 40,
		.time = (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND
	};
	return true;
}

ScrollPreferences scroll_get_preferences(void) {
	return (ScrollPreferences){0};
}
