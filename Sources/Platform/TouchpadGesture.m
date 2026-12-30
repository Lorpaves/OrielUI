#include "TouchpadGesture.h"
#import "SystemWindow.h"

// 与 ScrollGesture.m 相同，通过 SDL 事件队列传递，与其他输入保持先后顺序。事件里只存放下标，用完即可覆盖。
enum { QUEUE_SIZE = 256 };
static TouchpadGesture queue[QUEUE_SIZE];
static Uint32 queue_count, event_type;
static id monitor; // 与程序同生命周期

static TouchpadPhase get_phase(NSEventPhase phase) {
	if (phase == NSEventPhaseBegan) return TOUCHPAD_PHASE_BEGAN;
	if (phase == NSEventPhaseChanged) return TOUCHPAD_PHASE_CHANGED;
	return phase == NSEventPhaseEnded ? TOUCHPAD_PHASE_ENDED : TOUCHPAD_PHASE_CANCELLED;
}

static void push_gesture(NSEvent *event) {
	SDL_WindowID window = system_window_get_id(event.window);
	if (!window) return;
	static float totals[2]; // 与 NSMagnificationGestureRecognizer 和 NSRotationGestureRecognizer 相同，依次相加
	bool rotates = event.type == NSEventTypeRotate, taps = event.type == NSEventTypeSmartMagnify;
	float change = taps ? 0 : rotates ? -event.rotation : (float)event.magnification; // 系统以逆时针为正
	TouchpadPhase phase = taps ? TOUCHPAD_PHASE_ENDED : get_phase(event.phase);
	if (phase == TOUCHPAD_PHASE_BEGAN) totals[rotates] = 0;
	if (!taps) totals[rotates] += change;
	SDL_FPoint point = system_window_get_location(event);
	Uint32 index = queue_count++ % QUEUE_SIZE;
	queue[index] = (TouchpadGesture){
		.type = taps ? TOUCHPAD_SMART_MAGNIFY : rotates ? TOUCHPAD_ROTATE : TOUCHPAD_MAGNIFY, .phase = phase,
		.x = point.x, .y = point.y, .change = change, .total = taps ? 0 : totals[rotates]
	};
	SDL_PushEvent(&(SDL_Event){.user = {.type = event_type, .windowID = window, .code = (Sint32)index, .data1 = queue}});
}

bool touchpad_gesture_from_event(const SDL_Event *event, TouchpadGesture *gesture) {
	if (!monitor) {
		event_type = SDL_RegisterEvents(1);
		@autoreleasepool {
			monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskMagnify | NSEventMaskRotate | NSEventMaskSmartMagnify handler:^(NSEvent *received) {
				push_gesture(received);
				return received;
			}];
		}
	}
	// 应用可能没有注册就使用 SDL_EVENT_USER，编号相同，所以还要看是不是自己发送的。
	if (!event_type || event->type != event_type || event->user.data1 != queue) return false;
	*gesture = queue[event->user.code];
	return true;
}
