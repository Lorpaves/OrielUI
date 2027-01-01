#include "SystemApplication.h"
#ifdef SDL_PLATFORM_WINDOWS
#include <windows.h>
#endif

void system_application_set_reopen_handler(void (*handler)(void)) {
	(void)handler;
}

void system_application_beep(void) {
#ifdef SDL_PLATFORM_WINDOWS
	MessageBeep(MB_OK);
#endif
}
