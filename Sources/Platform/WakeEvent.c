#include "WakeEvent.h"

Uint32 wake_event_get_type(void) {
	static SDL_AtomicU32 type;
	Uint32 registered = SDL_GetAtomicU32(&type);
	if (registered) return registered;
	registered = SDL_RegisterEvents(1);
	return SDL_CompareAndSwapAtomicU32(&type, 0, registered) ? registered : SDL_GetAtomicU32(&type); // 可能同时在另一个线程中登记
}

void wake_event_push(void) {
	SDL_PushEvent(&(SDL_Event){.type = wake_event_get_type()});
}
