#include "CallbackContext.h"

struct CallbackContext {
	void *value;
	void (SDLCALL *destroy)(void *value);
	int references;
};

void *callback_context_get_value(const CallbackContext *context) {
	return context ? context->value : NULL;
}

CallbackContext *callback_context_retain(CallbackContext *context) {
	if (context) context->references++;
	return context;
}

void callback_context_release(CallbackContext *context) {
	if (!context || --context->references) return;
	const CallbackContext released = *context;
	SDL_free(context);
	if (released.destroy) released.destroy(released.value);
}

void callback_context_replace(CallbackContext **slot, void *value, void (SDLCALL *destroy)(void *value)) {
	CallbackContext *old = *slot;
	*slot = value || destroy ? SDL_malloc(sizeof **slot) : NULL;
	if (*slot) **slot = (CallbackContext){.value = value, .destroy = destroy, .references = 1};
	else if (destroy) destroy(value);
	callback_context_release(old); // 里面可能再次替换
}
