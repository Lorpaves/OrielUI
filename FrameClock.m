// macOS 的屏幕节拍。CADisplayLink 在独立线程上运行，不受主线程繁忙影响。
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "FrameClock.h"

struct FrameClock {
	SDL_Mutex *mutex;
	SDL_Condition *condition;
	Uint64 ticks; // 已发生的刷新次数
	Uint64 time;  // 最近一次刷新的时间
	CGDirectDisplayID display;
	void *source; // FrameClockSource，由 ARC 之外的计数持有
};

@interface FrameClockSource : NSObject {
	FrameClock *_clock;
	NSScreen *_screen;
	SDL_AtomicInt _stopped;
	dispatch_semaphore_t _finished;
}
@end

@implementation FrameClockSource
- (instancetype)initWithClock:(FrameClock *)clock screen:(NSScreen *)screen {
	self = [super init];
	_clock = clock;
	_screen = screen;
	_finished = dispatch_semaphore_create(0);
	NSThread *thread = [[NSThread alloc] initWithTarget:self selector:@selector(run) object:nil];
	thread.qualityOfService = NSQualityOfServiceUserInteractive;
	[thread start];
	return self;
}

- (void)run {
	@autoreleasepool {
		CADisplayLink *link = [_screen displayLinkWithTarget:self selector:@selector(tick:)];
		float fastest = (float)SDL_max(60, _screen.maximumFramesPerSecond);
		link.preferredFrameRateRange = CAFrameRateRangeMake(60, fastest, fastest);
		[link addToRunLoop:NSRunLoop.currentRunLoop forMode:NSDefaultRunLoopMode];
		while (!SDL_GetAtomicInt(&_stopped)) {
			@autoreleasepool {
				[NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
			}
		}
		[link invalidate];
	}
	dispatch_semaphore_signal(_finished);
}

- (void)tick:(CADisplayLink *)link {
	// 换算到 SDL 的时间轴。
	double age = CACurrentMediaTime() - link.timestamp;
	Uint64 now = SDL_GetTicksNS(), offset = (Uint64)(SDL_max(age, 0.0) * SDL_NS_PER_SECOND);
	SDL_LockMutex(_clock->mutex);
	_clock->time = now > offset ? now - offset : now;
	_clock->ticks++;
	SDL_SignalCondition(_clock->condition);
	SDL_UnlockMutex(_clock->mutex);
}

- (void)stop {
	SDL_SetAtomicInt(&_stopped, 1);
	dispatch_semaphore_wait(_finished, DISPATCH_TIME_FOREVER);
}
@end

FrameClock *frame_clock_create(void) {
	FrameClock *clock = SDL_calloc(1, sizeof *clock);
	if (!clock) return NULL;
	clock->mutex = SDL_CreateMutex();
	clock->condition = SDL_CreateCondition();
	if (!clock->mutex || !clock->condition) {
		frame_clock_destroy(clock);
		return NULL;
	}
	return clock;
}

static void stop_source(FrameClock *clock) {
	if (!clock->source) return;
	FrameClockSource *source = CFBridgingRelease(clock->source);
	clock->source = NULL;
	[source stop];
}

void frame_clock_destroy(FrameClock *clock) {
	if (!clock) return;
	stop_source(clock);
	SDL_DestroyCondition(clock->condition);
	SDL_DestroyMutex(clock->mutex);
	SDL_free(clock);
}

Uint64 frame_clock_wait(FrameClock *clock, SDL_Window *window) {
	if (!clock) return SDL_GetTicksNS();
	@autoreleasepool {
		NSWindow *native = (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window),
			SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
		NSScreen *screen = native.screen ?: NSScreen.mainScreen;
		if (!screen) return SDL_GetTicksNS();
		// 窗口移到另一块屏幕后，改用那块屏幕的节拍。
		CGDirectDisplayID display = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
		if (!clock->source || display != clock->display) {
			stop_source(clock);
			clock->display = display;
			clock->source = (void *)CFBridgingRetain([[FrameClockSource alloc] initWithClock:clock screen:screen]);
		}
	}
	SDL_LockMutex(clock->mutex);
	// 已经错过的刷新不补，否则一次刷新内会提交两帧，多出的一帧会一直留在队列里，延迟不再恢复。
	// 屏幕休眠时没有节拍，超时后继续。
	Uint64 seen = clock->ticks;
	while (clock->ticks == seen && SDL_WaitConditionTimeout(clock->condition, clock->mutex, 100)) {}
	Uint64 time = clock->ticks != seen ? clock->time : SDL_GetTicksNS();
	SDL_UnlockMutex(clock->mutex);
	return time;
}
