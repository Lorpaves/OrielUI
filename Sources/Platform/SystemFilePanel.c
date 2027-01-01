#include "SystemFilePanel.h"

typedef struct Request {
	const SystemFilePanel *panel;
	SDL_DialogFileFilter *filters;
	char *location;
} Request;

static void SDLCALL finish(void *userdata, const char *const *paths, int filter) {
	(void)filter;
	Request *request = userdata;
	int count = paths ? 0 : -1;
	while (paths && paths[count]) count++;
	const SystemFilePanel *panel = request->panel;
	SDL_free(request->filters);
	SDL_free(request->location);
	SDL_free(request);
	panel->completion(panel->context, paths, count);
}

// 保存时包括文件名。
static char *create_location(const SystemFilePanel *panel) {
	char *location = NULL;
	if (panel->directory && panel->saves && panel->file_name) SDL_asprintf(&location, "%s/%s", panel->directory, panel->file_name);
	else if (panel->directory) SDL_asprintf(&location, "%s/", panel->directory); // 末尾没有斜线时当作文件
	else if (panel->saves && panel->file_name) location = SDL_strdup(panel->file_name);
	return location;
}

void system_file_panel_show(SDL_Window *parent, const SystemFilePanel *panel) {
	const char *driver = SDL_GetCurrentVideoDriver();
	Request *request = SDL_calloc(1, sizeof *request);
	if (!request || !driver || SDL_strcmp(driver, "dummy") == 0 || SDL_strcmp(driver, "offscreen") == 0) {
		if (request) SDL_SetError("No file dialogs");
		SDL_free(request);
		panel->completion(panel->context, NULL, -1);
		return;
	}
	request->panel = panel;
	request->location = create_location(panel);
	request->filters = panel->type_count ? SDL_calloc((size_t)panel->type_count, sizeof *request->filters) : NULL;
	for (int i = 0; request->filters && i < panel->type_count; i++) request->filters[i] = (SDL_DialogFileFilter){panel->types[i].name, panel->types[i].extensions};
	const bool folders = !panel->saves && panel->chooses_directories && !panel->chooses_files;
	const SDL_PropertiesID properties = SDL_CreateProperties();
	SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, parent);
	SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, request->filters);
	SDL_SetNumberProperty(properties, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, request->filters ? panel->type_count : 0);
	SDL_SetBooleanProperty(properties, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, panel->allows_multiple);
	if (request->location) SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_LOCATION_STRING, request->location);
	if (panel->title) SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_TITLE_STRING, panel->title);
	if (panel->prompt) SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_ACCEPT_STRING, panel->prompt);
	SDL_ShowFileDialogWithProperties(panel->saves ? SDL_FILEDIALOG_SAVEFILE : folders ? SDL_FILEDIALOG_OPENFOLDER : SDL_FILEDIALOG_OPENFILE, finish, request, properties);
	SDL_DestroyProperties(properties);
}

void system_file_panel_close(const void *context) {
	(void)context;
}
