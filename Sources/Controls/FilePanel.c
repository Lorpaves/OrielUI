#include "FilePanel.h"
#include "Platform/SystemFilePanel.h"
#include "View/Application.h"
#include "View/ViewInternal.h"
#include <stdlib.h>

typedef struct FilePanelRequest {
	FilePanel *panel;
	SDL_Window *parent; // 没有时为 NULL
	bool closing, presented;
	SystemFilePanel info;
	char **paths;
	int count;
	char *error;
	void (SDLCALL *completion)(FilePanel *panel, const char *const *paths, int count, void *context);
	void *context;
	void (SDLCALL *destroy_context)(void *context);
} FilePanelRequest;

// MARK: ---属性---
FilePanel *file_panel_create(FilePanelType type) {
	FilePanel *panel = calloc(1, sizeof *panel);
	if (panel) *panel = (FilePanel){.type = type, .can_choose_files = true, .can_create_directories = true, .references = 1};
	return panel;
}

FilePanel *file_panel_retain(FilePanel *panel) {
	if (panel) panel->references++;
	return panel;
}

void file_panel_release(FilePanel *panel) {
	if (!panel || --panel->references) return;
	char *const strings[] = {panel->title, panel->message, panel->prompt, panel->directory, panel->file_name};
	for (size_t i = 0; i < SDL_arraysize(strings); i++) SDL_free(strings[i]);
	for (int i = 0; i < panel->type_count; i++) {
		SDL_free((void *)panel->types[i].name);
		SDL_free((void *)panel->types[i].extensions);
	}
	SDL_free(panel->types);
	free(panel);
}

static void set_string(const FilePanel *panel, char **slot, const char *text) {
	if (panel->request) return; // 系统正在使用
	char *copied = text ? SDL_strdup(text) : NULL;
	SDL_free(*slot);
	*slot = copied;
}

void file_panel_set_title(FilePanel *panel, const char *title) {
	set_string(panel, &panel->title, title);
}

void file_panel_set_message(FilePanel *panel, const char *message) {
	set_string(panel, &panel->message, message);
}

void file_panel_set_prompt(FilePanel *panel, const char *prompt) {
	set_string(panel, &panel->prompt, prompt);
}

void file_panel_set_directory(FilePanel *panel, const char *directory) {
	set_string(panel, &panel->directory, directory);
}

void file_panel_set_file_name(FilePanel *panel, const char *file_name) {
	set_string(panel, &panel->file_name, file_name);
}

bool file_panel_add_type(FilePanel *panel, const char *name, const char *extensions) {
	if (panel->request || !name || !extensions) return false;
	SystemFileType *types = SDL_realloc(panel->types, (size_t)(panel->type_count + 1) * sizeof *types);
	if (!types) return false;
	panel->types = types;
	const SystemFileType type = {SDL_strdup(name), SDL_strdup(extensions)};
	if (type.name && type.extensions) {
		types[panel->type_count++] = type;
		return true;
	}
	SDL_free((void *)type.name);
	SDL_free((void *)type.extensions);
	return false;
}

// MARK: ---显示---
static void SDLCALL deliver(void *context) {
	FilePanelRequest *request = context;
	FilePanel *panel = request->panel;
	panel->request = NULL; // 里面可以再次显示
	if (request->error) SDL_SetError("%s", request->error);
	if (request->completion) request->completion(panel, (const char *const *)request->paths, request->closing ? SDL_min(request->count, 0) : request->count, request->context);
}

static void SDLCALL destroy_request(void *context) {
	FilePanelRequest *request = context;
	if (request->panel->request == request) request->panel->request = NULL; // 没有执行 deliver，应用正在退出
	if (request->destroy_context) request->destroy_context(request->context);
	for (int i = 0; i < request->count; i++) SDL_free(request->paths[i]);
	SDL_free(request->paths);
	SDL_free(request->error);
	file_panel_release(request->panel);
	free(request);
}

// 可能在其他线程。
static void finish(void *context, const char *const *paths, int count) {
	FilePanelRequest *request = context;
	if (count < 0) request->error = SDL_strdup(SDL_GetError());
	request->paths = count > 0 ? SDL_calloc((size_t)count, sizeof *request->paths) : NULL;
	request->count = request->paths || count <= 0 ? count : -1;
	for (int i = 0; i < request->count; i++) request->paths[i] = SDL_strdup(paths[i]);
	application_perform_on_main_thread(deliver, request, destroy_request);
}

static Window *find_window(SDL_Window *handle) {
	Window *window = window_get_first();
	while (window && window->handle != handle) window = window_get_next(window);
	if (window) window->expected_sheets--;
	while (window && window_get_attached_sheet(window)) window = window_get_attached_sheet(window);
	return window;
}

static void SDLCALL present(void *context) {
	FilePanelRequest *request = context;
	Window *window = request->parent ? find_window(request->parent) : NULL;
	if (request->closing || (request->parent && !window)) {
		finish(request, NULL, 0);
		return;
	}
	const FilePanel *panel = request->panel;
	request->presented = true;
	request->info = (SystemFilePanel){
		.saves = panel->type == FILE_PANEL_SAVE, .chooses_directories = panel->can_choose_directories, .chooses_files = panel->can_choose_files, .allows_multiple = panel->allows_multiple_selection,
		.shows_hidden_files = panel->shows_hidden_files, .creates_directories = panel->can_create_directories, .title = panel->title, .prompt = panel->prompt, .message = panel->message,
		.directory = panel->directory, .file_name = panel->file_name, .types = panel->types, .type_count = panel->type_count,
		.tick = view_refresh_windows, .completion = finish, .context = request
	};
	system_file_panel_show(window ? window->handle : NULL, &request->info);
}

bool file_panel_show(FilePanel *panel, Window *window, void (SDLCALL *completion)(FilePanel *panel, const char *const *paths, int count, void *context), void *context, void (SDLCALL *destroy_context)(void *context)) {
	FilePanelRequest *request = panel && !panel->request ? calloc(1, sizeof *request) : NULL;
	if (!request) return false;
	request->panel = file_panel_retain(panel);
	request->parent = window ? window->handle : NULL;
	request->completion = completion;
	request->context = context;
	request->destroy_context = destroy_context;
	panel->request = request;
	if (application_perform_on_main_thread(present, request, NULL)) {
		if (window) window->expected_sheets++;
		return true;
	}
	request->destroy_context = NULL;
	destroy_request(request);
	return false;
}

void file_panel_close(FilePanel *panel) {
	FilePanelRequest *request = panel ? panel->request : NULL;
	if (!request || request->closing) return;
	request->closing = true;
	if (request->presented) system_file_panel_close(request);
}
