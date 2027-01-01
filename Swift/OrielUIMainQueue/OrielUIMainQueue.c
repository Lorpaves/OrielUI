#include "OrielUIMainQueue.h"

#ifdef __APPLE__
_Bool orielui_main_queue_start(void) {
	return 1;
}
#else
#include "View/Application.h"

// libdispatch 为 CFRunLoop 准备的接口：主队列有新的任务时得到信号，再由主线程执行全部任务。
extern void _dispatch_main_queue_callback_4CF(void *message);
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
extern HANDLE _dispatch_get_main_queue_port_4CF(void);

static bool wait_for_work(HANDLE port) {
	return WaitForSingleObject(port, INFINITE) == WAIT_OBJECT_0 && ResetEvent(port);
}
#else
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <unistd.h>
extern int _dispatch_get_main_queue_port_4CF(void);

static bool wait_for_work(int port) {
	struct pollfd descriptor = {.fd = port, .events = POLLIN};
	int result;
	while ((result = poll(&descriptor, 1, -1)) < 0 && errno == EINTR) {}
	uint64_t count;
	if (result > 0) (void)!read(port, &count, sizeof count); // 清除信号
	return result > 0;
}
#endif

static SDL_Semaphore *drained;

static void SDLCALL drain(void *context) {
	(void)context;
	_dispatch_main_queue_callback_4CF(NULL);
}

// 执行之后，以及应用退出时都会调用。
static void SDLCALL note_drained(void *context) {
	(void)context;
	SDL_SignalSemaphore(drained);
}

static int SDLCALL watch(void *context) {
	(void)context;
	while (wait_for_work(_dispatch_get_main_queue_port_4CF())) {
		application_perform_on_main_thread(drain, NULL, note_drained);
		SDL_WaitSemaphore(drained); // 执行完再等下一次，不会重复排队
	}
	return 0;
}

_Bool orielui_main_queue_start(void) {
	if (drained) return true;
	drained = SDL_CreateSemaphore(0);
	SDL_Thread *thread = drained ? SDL_CreateThread(watch, "orielui.main-queue", NULL) : NULL;
	if (thread) SDL_DetachThread(thread); // 一直运行到程序结束
	return thread != NULL;
}
#endif
