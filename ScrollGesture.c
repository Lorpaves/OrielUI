// Linux 和 Windows 不提供手指放上、离开和惯性的信息，只处理滚动的距离。
// 触控板给出的是小数，移动仍然连续，惯性由系统产生。
#include "ScrollGesture.h"

#define WHEEL_STEP 40.0f // 滚轮每格移动的距离

void scroll_gesture_init(void) {
}

bool scroll_gesture_from_event(const SDL_Event *event, ScrollGesture *gesture) {
	if (event->type != SDL_EVENT_MOUSE_WHEEL) return false;
	*gesture = (ScrollGesture){
		.phase = SCROLL_PHASE_WHEEL,
		.x = event->wheel.mouse_x, .y = event->wheel.mouse_y,
		.dx = event->wheel.x * WHEEL_STEP, .dy = -event->wheel.y * WHEEL_STEP,
		.time = (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND
	};
	// 按住 Shift 横向滚动。macOS 由系统处理，这两个平台需要自己转换。
	if (SDL_GetModState() & SDL_KMOD_SHIFT && gesture->dx == 0) {
		gesture->dx = gesture->dy;
		gesture->dy = 0;
	}
	return true;
}

ScrollPreferences scroll_get_preferences(void) {
	return (ScrollPreferences){0};
}
