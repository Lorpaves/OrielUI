#include "TouchpadGesture.h"

bool touchpad_gesture_from_event(const SDL_Event *event, TouchpadGesture *gesture) {
	static float scale; // SDL 给出的是与上一次的比例
	if (event->type != SDL_EVENT_PINCH_BEGIN && event->type != SDL_EVENT_PINCH_UPDATE && event->type != SDL_EVENT_PINCH_END) return false;
	*gesture = (TouchpadGesture){.phase = TOUCHPAD_PHASE_CHANGED};
	SDL_GetMouseState(&gesture->x, &gesture->y);
	if (event->type == SDL_EVENT_PINCH_BEGIN) {
		scale = 1;
		gesture->phase = TOUCHPAD_PHASE_BEGAN;
	} else if (event->type == SDL_EVENT_PINCH_END) {
		gesture->phase = TOUCHPAD_PHASE_ENDED;
	} else if (event->pinch.scale > 0) {
		float before = scale;
		scale *= event->pinch.scale;
		gesture->change = scale - before;
	}
	return true;
}
