// Linux 和 Windows 没有通用的屏幕节拍接口。提交画面时通常会等待垂直同步，速度由它控制，
// 没有绘制，或者系统不等待垂直同步时，按屏幕的刷新率休眠，避免空转占满 CPU。
#include "FrameClock.h"

struct FrameClock {
	Uint64 last; // 上一次返回的时间
};

FrameClock *frame_clock_create(void) {
	return SDL_calloc(1, sizeof(FrameClock));
}

void frame_clock_destroy(FrameClock *clock) {
	SDL_free(clock);
}

Uint64 frame_clock_wait(FrameClock *clock, SDL_Window *window) {
	Uint64 now = SDL_GetTicksNS();
	if (!clock) return now;
	const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
	float rate = mode && mode->refresh_rate > 0 ? mode->refresh_rate : 60;
	// 比刷新间隔略短：已经等待过垂直同步时不会再休眠，两者不会互相错过。
	Uint64 interval = (Uint64)(0.9 * SDL_NS_PER_SECOND / rate);
	if (now < clock->last + interval) {
		SDL_DelayNS(clock->last + interval - now);
		now = SDL_GetTicksNS();
	}
	clock->last = now;
	return now;
}
