// 读取 macOS 的滚动事件，包括手指放上、离开和惯性阶段。
#include "ScrollGesture.h"
#import "SystemWindow.h"

// 手势通过 SDL 事件队列传递，与其他输入保持先后顺序。事件里只存放下标，用完即可覆盖。
enum { QUEUE_SIZE = 256 };
static ScrollGesture queue[QUEUE_SIZE];
static Uint32 queue_count, event_type;
static id monitor; // 与程序同生命周期

static ScrollPhase get_phase(NSEvent *event) {
	const NSEventPhase ended = NSEventPhaseEnded | NSEventPhaseCancelled;
	if (event.momentumPhase != NSEventPhaseNone)
		return event.momentumPhase & ended ? SCROLL_PHASE_MOMENTUM_ENDED : SCROLL_PHASE_MOMENTUM;
	if (event.phase == NSEventPhaseNone) return SCROLL_PHASE_WHEEL;
	if (event.phase & ended) return SCROLL_PHASE_ENDED;
	return event.phase & (NSEventPhaseMayBegin | NSEventPhaseBegan) ? SCROLL_PHASE_BEGAN : SCROLL_PHASE_CHANGED;
}

static void push_gesture(NSEvent *event) {
	SDL_WindowID window = system_window_get_id(event.window);
	if (!window) return;
	SDL_FPoint point = system_window_get_location(event);
	double age = NSProcessInfo.processInfo.systemUptime - event.timestamp;
	float unit = event.hasPreciseScrollingDeltas ? 1 : 10; // 普通滚轮以行为单位，NSScrollView 每行滚动 10
	Uint32 index = queue_count++ % QUEUE_SIZE;
	queue[index] = (ScrollGesture){
		.phase = get_phase(event),
		.x = point.x, .y = point.y,
		.dx = (float)-event.scrollingDeltaX * unit, .dy = (float)-event.scrollingDeltaY * unit,
		.time = (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND - SDL_clamp(age, 0.0, 1.0)
	};
	SDL_Event pushed = {.user = {.type = event_type, .windowID = window, .code = (Sint32)index, .data1 = queue}};
	SDL_PushEvent(&pushed);
}

void scroll_gesture_init(void) {
	static bool initialized;
	if (initialized) return;
	initialized = true;
	// SDL 在应用启动完成时按这个选项写入系统设置，可能早于或晚于这里，两处都要设置。
	SDL_SetHint(SDL_HINT_MAC_SCROLL_MOMENTUM, "1");
	event_type = SDL_RegisterEvents(1);
	@autoreleasepool {
		[NSUserDefaults.standardUserDefaults registerDefaults:@{@"AppleMomentumScrollSupported": @YES}];
		// 接上或断开鼠标时，系统会切换滚动条是否始终显示。发送一个空事件，让休眠中的主循环醒来更新。
		[NSNotificationCenter.defaultCenter addObserverForName:NSPreferredScrollerStyleDidChangeNotification
			object:nil queue:nil usingBlock:^(NSNotification *notification) {
				(void)notification;
				SDL_Event event = {.user = {.type = event_type, .code = -1}};
				SDL_PushEvent(&event);
			}];
	}
}

bool scroll_gesture_from_event(const SDL_Event *event, ScrollGesture *gesture) {
	scroll_gesture_init();
	if (!monitor && event_type) {
		monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskScrollWheel handler:^(NSEvent *received) {
			push_gesture(received);
			return received;
		}];
	}
	// 应用可能没有注册就使用 SDL_EVENT_USER，编号相同，所以还要看是不是自己发送的。
	if (!event_type || event->type != event_type || event->user.data1 != queue) return false;
	*gesture = queue[event->user.code];
	return true;
}

ScrollPreferences scroll_get_preferences(void) {
	@autoreleasepool {
		return (ScrollPreferences){
			.bars_always_visible = NSScroller.preferredScrollerStyle == NSScrollerStyleLegacy,
			.click_jumps = [NSUserDefaults.standardUserDefaults boolForKey:@"AppleScrollerPagingBehavior"]
		};
	}
}
