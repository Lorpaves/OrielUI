#include "SecureTextField.h"
#include "Platform/SystemFocus.h"
#include <stdlib.h>

// MARK: ---安全输入---
// 正在输入密码的一个，同时最多一个。
static const View *active;

static bool is_editing(const View *view) {
	SDL_Window *window = view_get_window(view);
	return view->is_first_responder && TO_VIEW(view, TextField)->enabled && window && SDL_GetKeyboardFocus() == window;
}

static void update_secure_input(View *view, bool editing) {
	if (editing) active = view;
	else if (active == view) active = NULL;
	focus_set_secure_input(active != NULL);
}

static void SDLCALL window_changed(View *view) {
	update_secure_input(view, is_editing(view));
}

static void SDLCALL window_resigned(View *view) {
	update_secure_input(view, false);
}

static void SDLCALL first_responder_changed(View *view) {
	text_field_responder.first_responder_changed(view);
	window_changed(view);
}

// MARK: ---LifeCycle---
static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	text_field_class.get_accessibility(view, element);
	element->role = ACCESSIBILITY_ROLE_SECURE_TEXT_FIELD;
}

void secure_text_field_deinit(SecureTextField *secure) {
	if (!secure) return;
	update_secure_input(&secure->base, false);
	text_field_deinit(&secure->field);
}

static void SDLCALL deinit_view(View *view) {
	secure_text_field_deinit((SecureTextField *)view);
}

static const ViewClass *get_class(void) {
	static ViewClass view_class;
	if (view_class.superclass) return &view_class;
	view_class = view_class_inherit(&text_field_class);
	view_class.did_move_to_window = view_class.window_did_become_key = window_changed;
	view_class.window_did_resign_key = window_resigned;
	view_class.get_accessibility = get_accessibility;
	view_class.deinit = deinit_view;
	return &view_class;
}

static const ViewResponder *get_responder(void) {
	static ViewResponder responder;
	if (responder.first_responder_changed) return &responder;
	responder = text_field_responder;
	responder.first_responder_changed = first_responder_changed;
	return &responder;
}

bool secure_text_field_init(SecureTextField *secure) {
	static const TextFieldBehavior behavior = {.hides_text = true};
	if (!text_field_init(&secure->field, NULL)) return false;
	secure->base.view_class = get_class();
	secure->base.responder = get_responder();
	secure->field.behavior = &behavior;
	return true;
}

SecureTextField *secure_text_field_create(void) {
	SecureTextField *secure = calloc(1, sizeof *secure);
	if (!secure) return NULL;
	if (!secure_text_field_init(secure)) {
		text_field_deinit(&secure->field);
		free(secure);
		return NULL;
	}
	view_manage_allocation(&secure->base);
	return secure;
}
