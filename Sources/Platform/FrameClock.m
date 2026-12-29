// macOS 的屏幕节拍。CADisplayLink 在独立线程上运行，不受主线程繁忙影响。
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "FrameClock.h"

struct FrameClock {
	SDL_Mutex *mutex;
	SDL_Condition *condition;
	Uint64 ticks;   // 已发生的刷新次数
	Uint64 time;    // 最近一次刷新的时间
	int idle_ticks; // 上次等待之后经过的刷新次数，画面静止一段时间后暂停节拍
	bool paused;
	CGDirectDisplayID display;
	void *source; // FrameClockSource，由 ARC 之外的计数持有
};

enum { MAX_IDLE_TICKS = 10 };

@interface FrameClockSource : NSObject {
	FrameClock *_clock;
	NSScreen *_screen;
	NSThread *_thread;
	CADisplayLink *_link;
	bool _stopped;
	dispatch_semaphore_t _finished;
}
@end

@implementation FrameClockSource
- (instancetype)initWithClock:(FrameClock *)clock screen:(NSScreen *)screen {
	self = [super init];
	_clock = clock;
	_screen = screen;
	_finished = dispatch_semaphore_create(0);
	_thread = [[NSThread alloc] initWithTarget:self selector:@selector(run) object:nil];
	_thread.qualityOfService = NSQualityOfServiceUserInteractive;
	[_thread start];
	return self;
}

- (void)run {
	@autoreleasepool {
		_link = [_screen displayLinkWithTarget:self selector:@selector(tick:)];
		float fastest = (float)SDL_max(60, _screen.maximumFramesPerSecond);
		_link.preferredFrameRateRange = CAFrameRateRangeMake(60, fastest, fastest);
		NSRunLoop *loop = NSRunLoop.currentRunLoop;
		[_link addToRunLoop:loop forMode:NSDefaultRunLoopMode];
		[loop addPort:[NSPort port] forMode:NSDefaultRunLoopMode]; // 节拍暂停时线程继续休眠，不会退出
		while (!_stopped) {
			@autoreleasepool {
				[loop runMode:NSDefaultRunLoopMode beforeDate:NSDate.distantFuture];
			}
		}
		[_link invalidate];
		_link = nil;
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
	if (++_clock->idle_ticks > MAX_IDLE_TICKS) _clock->paused = link.paused = YES;
	SDL_SignalCondition(_clock->condition);
	SDL_UnlockMutex(_clock->mutex);
}

- (void)unpause {
	_link.paused = NO;
}

- (void)markStopped {
	_stopped = true;
}

- (void)resume {
	[self performSelector:@selector(unpause) onThread:_thread withObject:nil waitUntilDone:NO];
}

- (void)stop {
	[self performSelector:@selector(markStopped) onThread:_thread withObject:nil waitUntilDone:NO];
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
			clock->paused = false;
			clock->source = (void *)CFBridgingRetain([[FrameClockSource alloc] initWithClock:clock screen:screen]);
		}
	}
	SDL_LockMutex(clock->mutex);
	// 已经错过的刷新不补，否则一次刷新内会提交两帧，多出的一帧会一直留在队列里，延迟不再恢复。
	// 屏幕休眠时没有节拍，超时后继续。
	Uint64 seen = clock->ticks;
	clock->idle_ticks = 0;
	if (clock->paused) {
		clock->paused = false;
		[(__bridge FrameClockSource *)clock->source resume];
	}
	while (clock->ticks == seen && SDL_WaitConditionTimeout(clock->condition, clock->mutex, 100)) {}
	Uint64 time = clock->ticks != seen ? clock->time : SDL_GetTicksNS();
	SDL_UnlockMutex(clock->mutex);
	return time;
}
