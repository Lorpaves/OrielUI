#pragma once
#include <SDL3/SDL.h>

// 触控板或触屏上两指缩放、旋转，以及触控板上轻点两下。滚动见 ScrollGesture.h。触屏的由 View/TouchInput.c 产生。
typedef enum TouchpadGestureType {
	TOUCHPAD_MAGNIFY,
	TOUCHPAD_ROTATE,
	TOUCHPAD_SMART_MAGNIFY // 两指轻点两下，只有 TOUCHPAD_PHASE_ENDED
} TouchpadGestureType;

typedef enum TouchpadPhase {
	TOUCHPAD_PHASE_BEGAN,
	TOUCHPAD_PHASE_CHANGED,
	TOUCHPAD_PHASE_ENDED,
	TOUCHPAD_PHASE_CANCELLED
} TouchpadPhase;

// 缩放和旋转可以同时进行，各自有开始和结束。
typedef struct TouchpadGesture {
	TouchpadGestureType type;
	TouchpadPhase phase;
	float x, y;   // 指针的位置，触屏为两指的中间，窗口坐标
	float change; // 与上一次相比：缩放时现在的倍数应该乘以 1 + change，旋转为多少度，顺时针为正
	float total;  // 开始以来的总和
} TouchpadGesture;

// 不是这些手势时返回 false。需要在主线程对每个事件调用。
// macOS 直接读取系统事件，SDL 没有旋转，也不提供位置。Linux 只有缩放，没有轻点，需要 Wayland。Windows 都没有。
bool touchpad_gesture_from_event(const SDL_Event *event, TouchpadGesture *gesture);
