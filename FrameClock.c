// 没有屏幕节拍的平台，由垂直同步控制速度。
#include "FrameClock.h"

FrameClock *frame_clock_create(void) {
	return NULL;
}

void frame_clock_destroy(FrameClock *clock) {
	(void)clock;
}

Uint64 frame_clock_wait(FrameClock *clock, SDL_Window *window) {
	(void)clock;
	(void)window;
	return SDL_GetTicksNS();
}
