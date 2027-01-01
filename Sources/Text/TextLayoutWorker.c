#include "TextLayoutWorker.h"
#include "Platform/WakeEvent.h"

#define IDLE_TIME 5000 // 空闲多少毫秒之后结束线程，释放它的字体

static struct {
	SDL_Mutex *mutex; // 首次使用时创建，保护以下全部
	SDL_Condition *changed;
	SDL_Thread *thread;
	SDL_ThreadID main_thread;
	TextLayoutJob *waiting, *finished; // 先进先出
	bool running, stops;
	void (*deliver)(TextLayoutJob *job); // 只在主线程使用
} worker;

static void append(TextLayoutJob **list, TextLayoutJob *job) {
	while (*list) list = &(*list)->next;
	job->next = NULL;
	*list = job;
}

void text_layout_job_destroy(TextLayoutJob *job) {
	if (!job) return;
	for (int i = 0; i < job->language_count; i++) SDL_free(job->languages[i]);
	SDL_free(job->languages);
	SDL_free(job->text);
	SDL_free(job->runs);
	SDL_free(job->items);
	SDL_free(job);
}

// MARK: ---工作线程---
static void perform(TextLayoutJob *job) {
	TTF_Font *font = font_manager_get_styled_font(job->font);
	TextLayout *layout = NULL;
	for (int i = 0; font && i < job->item_count && !SDL_GetAtomicInt(&job->cancelled); i++) {
		TextLayoutJobItem *item = &job->items[i];
		layout = text_layout_measure_runs(layout, job->text + item->start, item->length, job->runs + item->first_run, item->run_count, 0, font, NULL);
		if (layout) text_layout_wrap_with(layout, &item->options, &item->line_count, &item->height);
	}
	text_layout_destroy(layout);
}

static void SDLCALL deliver_finished(void *userdata) {
	(void)userdata;
	if (SDL_GetCurrentThreadID() != worker.main_thread || !worker.mutex) return;
	while (true) { // 里面可能会提交新的
		SDL_LockMutex(worker.mutex);
		TextLayoutJob *job = worker.finished;
		if (job) worker.finished = job->next;
		SDL_UnlockMutex(worker.mutex);
		if (!job) return;
		worker.deliver(job);
	}
}

static int SDLCALL run(void *userdata) {
	(void)userdata;
	SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
	SDL_LockMutex(worker.mutex);
	while (!worker.stops) {
		TextLayoutJob *job = worker.waiting;
		if (!job) {
			if (!SDL_WaitConditionTimeout(worker.changed, worker.mutex, IDLE_TIME) && !worker.waiting) break;
			continue;
		}
		worker.waiting = job->next;
		SDL_UnlockMutex(worker.mutex);
		perform(job);
		SDL_LockMutex(worker.mutex);
		job->finished = true;
		append(&worker.finished, job);
		SDL_BroadcastCondition(worker.changed);
		if (worker.stops) break;
		SDL_UnlockMutex(worker.mutex);
		if (SDL_WasInit(SDL_INIT_EVENTS) && SDL_RunOnMainThread(deliver_finished, NULL, false)) wake_event_push(); // 放进队列之后还需要唤醒主循环
		SDL_LockMutex(worker.mutex);
	}
	worker.running = false;
	SDL_UnlockMutex(worker.mutex);
	font_manager_deinit_thread();
	return 0;
}

// MARK: ---主线程---
bool text_layout_worker_submit(TextLayoutJob *job, void (*deliver)(TextLayoutJob *job)) {
	worker.main_thread = SDL_GetCurrentThreadID();
	worker.deliver = deliver;
	if (!worker.mutex) worker.mutex = SDL_CreateMutex();
	if (!worker.changed) worker.changed = SDL_CreateCondition();
	if (!worker.mutex || !worker.changed) return false;
	SDL_LockMutex(worker.mutex);
	const bool running = worker.running;
	SDL_UnlockMutex(worker.mutex);
	if (!running) {
		if (worker.thread) SDL_WaitThread(worker.thread, NULL); // 空闲之后已经结束
		worker.stops = false;
		worker.running = true;
		worker.thread = SDL_CreateThread(run, "TextLayout", NULL);
		if (!worker.thread) {
			worker.running = false;
			return false;
		}
	}
	SDL_LockMutex(worker.mutex);
	append(&worker.waiting, job);
	SDL_BroadcastCondition(worker.changed);
	// 正好在空闲结束的一刻提交时，由下一次提交重新开始。
	const bool accepted = worker.running;
	if (!accepted) worker.waiting = NULL;
	SDL_UnlockMutex(worker.mutex);
	return accepted;
}

void text_layout_worker_wait(const TextLayoutJob *job) {
	SDL_LockMutex(worker.mutex);
	while (!job->finished && worker.running) SDL_WaitCondition(worker.changed, worker.mutex);
	SDL_UnlockMutex(worker.mutex);
	deliver_finished(NULL);
}

void text_layout_worker_stop(void) {
	if (!worker.mutex || SDL_GetCurrentThreadID() != worker.main_thread) return;
	SDL_LockMutex(worker.mutex);
	worker.stops = true;
	for (TextLayoutJob *job = worker.waiting; job; job = job->next) SDL_SetAtomicInt(&job->cancelled, 1);
	SDL_BroadcastCondition(worker.changed);
	SDL_UnlockMutex(worker.mutex);
	SDL_WaitThread(worker.thread, NULL);
	worker.thread = NULL;
	while (worker.waiting) {
		TextLayoutJob *job = worker.waiting;
		worker.waiting = job->next;
		append(&worker.finished, job);
	}
	// 其中的字体将要释放，不再使用结果。
	for (TextLayoutJob *job = worker.finished, *next; job; job = next) {
		next = job->next;
		SDL_SetAtomicInt(&job->cancelled, 1);
		worker.deliver(job);
	}
	worker.finished = NULL;
	SDL_DestroyCondition(worker.changed);
	SDL_DestroyMutex(worker.mutex);
	worker.changed = NULL;
	worker.mutex = NULL;
}
