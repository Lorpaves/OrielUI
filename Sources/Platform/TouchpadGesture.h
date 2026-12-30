#pragma once
#include <SDL3/SDL.h>

// 触控板上两指缩放和旋转。滚动见 ScrollGesture.h。
typedef enum TouchpadPhase {
	TOUCHPAD_PHASE_BEGAN,
	TOUCHPAD_PHASE_CHANGED,
	TOUCHPAD_PHASE_ENDED,
	TOUCHPAD_PHASE_CANCELLED
} TouchpadPhase;

// 缩放和旋转可以同时进行，各自有开始和结束。
typedef struct TouchpadGesture {
	bool rotates;
	TouchpadPhase phase;
	float x, y;   // 指针的位置，窗口坐标
	float change; // 与上一次相比：缩放为倍数增加多少，旋转为多少度，顺时针为正
} TouchpadGesture;

// 不是这两种手势时返回 false。需要在主线程对每个事件调用。
// macOS 直接读取系统事件，SDL 没有旋转，也不提供位置。Linux 只有缩放，需要 Wayland。Windows 都没有。
bool touchpad_gesture_from_event(const SDL_Event *event, TouchpadGesture *gesture);
