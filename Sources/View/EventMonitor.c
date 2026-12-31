#include "EventMonitor.h"
#include "ViewInternal.h"

struct EventMonitor {
	Uint32 mask;
	EventHandler handler; // 移除之后为 NULL，调用结束后再释放
	void *context;
	void (SDLCALL *destroy_context)(void *context);
	EventMonitor *next;
};

static EventMonitor *monitors;
static int depth; // 正在调用，这时不能释放

static void free_removed(void) {
	for (EventMonitor **link = &monitors; *link;) {
		if ((*link)->handler) {
			link = &(*link)->next;
			continue;
		}
		const EventMonitor removed = **link;
		SDL_free(*link);
		*link = removed.next;
		if (!removed.destroy_context) continue;
		removed.destroy_context(removed.context);
		link = &monitors; // 里面可能添加和移除，重新开始
	}
}

EventMonitor *event_add_local_monitor(Uint32 mask, EventHandler handler, void *context, void (SDLCALL *destroy_context)(void *context)) {
	EventMonitor *monitor = handler ? SDL_malloc(sizeof *monitor) : NULL, **last = &monitors;
	if (!monitor) {
		if (destroy_context) destroy_context(context);
		return NULL;
	}
	*monitor = (EventMonitor){mask, handler, context, destroy_context, NULL};
	while (*last) last = &(*last)->next;
	return *last = monitor;
}

void event_remove_monitor(EventMonitor *monitor) {
	if (!monitor) return;
	monitor->handler = NULL;
	if (!depth) free_removed();
}

bool event_has_monitor(Uint32 mask) {
	const EventMonitor *monitor = monitors;
	while (monitor && !(monitor->handler && monitor->mask & mask)) monitor = monitor->next;
	return monitor != NULL;
}

bool event_send_to_monitors(const MonitoredEvent *event) {
	bool passes = true;
	depth++;
	for (EventMonitor *monitor = monitors; monitor && passes; monitor = monitor->next) {
		if (!monitor->handler || !(monitor->mask & (Uint32)event->type)) continue;
		view_set_needs_display(NULL);
		passes = monitor->handler(event, monitor->context);
	}
	if (!--depth) free_removed();
	return passes;
}
