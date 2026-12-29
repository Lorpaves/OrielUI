#pragma once
#include <SDL3/SDL.h>

// 屏幕刷新的节拍。每次刷新后才读取输入和绘制，画面就能在下一次刷新时显示，
// 否则提交得过早，画面会在队列里多等几帧，看起来跟不上手指。
typedef struct FrameClock FrameClock;

FrameClock *frame_clock_create(void);
void frame_clock_destroy(FrameClock *clock);

// 等到 window 所在屏幕的下一次刷新，返回刷新的时间，与 SDL_GetTicksNS 同一时间轴。
// 间隔非常均匀，适合作为动画的时间。需要在主线程调用。
Uint64 frame_clock_wait(FrameClock *clock, SDL_Window *window);
