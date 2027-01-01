#include "SystemAlert.h"

bool system_alert_show(SDL_Window *parent, const SystemAlert *alert) {
	(void)parent;
	(void)alert;
	return false;
}

void system_alert_close(const void *context) {
	(void)context;
}
