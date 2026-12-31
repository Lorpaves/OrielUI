#pragma once
#include <SDL3/SDL.h>

typedef enum ScrollPhase {
	SCROLL_PHASE_WHEEL, // 普通鼠标滚轮，没有手势
	SCROLL_PHASE_BEGAN, // 手指放到触控板上
	SCROLL_PHASE_CHANGED,
	SCROLL_PHASE_ENDED, // 手指离开
	SCROLL_PHASE_MOMENTUM, // 离开后的惯性滚动
	SCROLL_PHASE_MOMENTUM_ENDED,
	SCROLL_PHASE_CANCELLED // 开始了新的手势，发送给响应上一次手势的视图，不会再有剩余的惯性
} ScrollPhase;

typedef struct ScrollGesture {
	ScrollPhase phase;
	float x, y;   // 指针位置，窗口坐标
	float dx, dy; // 滚动的距离，正值表示查看右侧、下方的内容
	double time;  // 秒，与 SDL_GetTicks 同一时间轴
	bool direct;  // 由屏幕上的手指产生，见 View/TouchInput.c。内容始终在手指下面，拉过头时阻力较小
} ScrollGesture;

typedef struct ScrollPreferences {
	bool bars_always_visible; // 系统设置为始终显示滚动条
	bool click_jumps;         // 点按滚动条的空白处时跳到该位置，否则翻一页
} ScrollPreferences;

// 打开系统的惯性滚动，SDL 默认会关闭它。由 scroll_view_init 调用，需要在 SDL_Init 之后、处理事件之前。
void scroll_gesture_init(void);

// 把 SDL 事件转换为滚动手势，不是滚动事件时返回 false。需要在主线程对每个事件调用。
// SDL 的滚轮事件不区分手指是否离开，也会丢弃离开的通知，macOS 上改为直接读取系统事件。
bool scroll_gesture_from_event(const SDL_Event *event, ScrollGesture *gesture);
ScrollPreferences scroll_get_preferences(void);
