#pragma once
#include "Controls/Alert.h"
#include "Controls/FilePanel.h"
#include "test_substitutions.h"

static Button *dialog_sample; // 用来判断一个视图是不是按钮
static int behind_clicks;

static void SDLCALL click_behind(Button *button, void *context) {
	(void)button;
	(void)context;
	behind_clicks++;
}

static struct { int completions, destroyed, button; bool shown; Window *reopens; } dialog_calls;

static void SDLCALL note_dialog_destroyed(void *context) {
	(void)context;
	dialog_calls.destroyed++;
}

static void SDLCALL note_alert(Alert *alert, int button, void *context) {
	assert(context == &dialog_calls && !dialog_calls.destroyed);
	dialog_calls.completions++;
	dialog_calls.button = button;
	dialog_calls.shown = alert_is_shown(alert);
}

static void SDLCALL note_sheet(Window *sheet, int response, void *context) {
	(void)context;
	assert(!window_get_sheet_parent(sheet) && !sheet->closed); // 内容还在，可以读取
	dialog_calls.completions++;
	dialog_calls.button = response;
	if (!dialog_calls.reopens) return;
	Window *window = dialog_calls.reopens, *next = window_create(NULL, 80, 40, WINDOW_STYLE_TITLED);
	dialog_calls.reopens = NULL;
	assert(window_begin_sheet(window, next, note_sheet, NULL, NULL)); // 一个接着一个
}

static void SDLCALL note_files(FilePanel *panel, const char *const *paths, int count, void *context) {
	(void)paths;
	(void)context;
	dialog_calls.completions++;
	dialog_calls.button = count;
	dialog_calls.shown = file_panel_is_shown(panel);
}

static void update_application(void) {
	SDL_Event event;
	while (SDL_PollEvent(&event)) application_send_event(&event);
	Uint64 next = VIEW_UPDATE_NEVER;
	application_update_windows(SDL_GetTicksNS(), &next);
}

static Button *find_titled_button(View *view, const char *title) {
	for (View *child = view->first_child; child; child = child->next_sibling) {
		Button *found = find_titled_button(child, title);
		if (found) return found;
	}
	return view_get_class(view) == view_get_class(&dialog_sample->base) && SDL_strcmp(button_get_title(TO_VIEW(view, Button)), title) == 0 ? TO_VIEW(view, Button) : NULL;
}

// 提示框用自己画的，所有平台都相同。窗口透明，不会在屏幕上闪一下。
static void test_dialogs(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	SDL_SetHint("ORIELUI_SYSTEM_ALERT", "0");
	bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	Window *window = ready ? window_create("dialogs", 400, 300, WINDOW_STYLE_TITLED) : NULL;
	if (!window) {
		printf("SKIP: %s，没有可用的窗口或显卡\n", __func__);
		if (ready) SDL_QuitSubSystem(SDL_INIT_VIDEO);
		return;
	}
	SDL_SetWindowOpacity(window->handle, 0);
	window_order_front(window);
	dialog_sample = button_create("sample");

	// 表单
	SDL_zero(dialog_calls);
	Window *sheet = window_create(NULL, 200, 100, WINDOW_STYLE_TITLED), *other = window_create(NULL, 100, 100, WINDOW_STYLE_TITLED);
	SDL_SetWindowOpacity(sheet->handle, 0);
	assert(!window_begin_sheet(window, window, note_sheet, NULL, NULL));
	assert(window_begin_sheet(window, sheet, note_sheet, &dialog_calls, note_dialog_destroyed));
	assert(window_get_attached_sheet(window) == sheet && window_get_sheet_parent(sheet) == window && window_is_visible(sheet));
	assert(!window_begin_sheet(window, other, note_sheet, NULL, NULL)); // 已经有了
	Button *behind = button_create("behind");
	button_set_action(behind, click_behind, NULL, NULL);
	view_add_subview(window->content_view, &behind->base);
	view_layout(window->content_view);
	send_window_button(window, true, behind->base.x + 5, behind->base.y + 5);
	send_window_button(window, false, behind->base.x + 5, behind->base.y + 5);
	assert(behind_clicks == 0); // 表单下面的不响应
	send_window_event(window, SDL_EVENT_WINDOW_CLOSE_REQUESTED);
	assert(!window->closed);
	dialog_calls.reopens = window;
	window_end_sheet(sheet, 7);
	assert(dialog_calls.completions == 1 && dialog_calls.button == 7 && dialog_calls.destroyed == 1 && sheet->closed);
	sheet = window_get_attached_sheet(window);
	assert(sheet);
	window_close(sheet); // 与 window_end_sheet 相同
	assert(dialog_calls.completions == 2 && dialog_calls.button == WINDOW_RESPONSE_STOP && !window_get_attached_sheet(window));
	window_end_sheet(other, 1); // 不是表单
	window_close(other);
	send_window_button(window, true, behind->base.x + 5, behind->base.y + 5);
	send_window_button(window, false, behind->base.x + 5, behind->base.y + 5);
	assert(behind_clicks == 1);
	view_release(&behind->base);
	update_application();

	// 提示框
	SDL_zero(dialog_calls);
	Alert *alert = alert_create("标题", "说明");
	assert(alert_add_button(alert, "删除", ALERT_BUTTON_DESTRUCTIVE) == 0 && alert_add_button(alert, "取消", ALERT_BUTTON_CANCEL) == 1);
	alert_set_shows_suppression(alert, "以后都这样");
	assert(alert_show(alert, window, note_alert, &dialog_calls, note_dialog_destroyed) && !alert_show(alert, window, note_alert, NULL, NULL));
	assert(alert_is_shown(alert) && !window_get_attached_sheet(window)); // 回到主循环之后才显示
	assert(window->expected_sheets == 1); // 在这之前已经不响应点击
	update_application();
	sheet = window_get_attached_sheet(window);
	assert(sheet && !dialog_calls.completions && !window->expected_sheets);
	Button *remove = find_titled_button(sheet->content_view, "删除"), *cancel = find_titled_button(sheet->content_view, "取消"), *suppress = find_titled_button(sheet->content_view, "以后都这样");
	assert(remove && cancel && suppress && cancel->base.x < remove->base.x && cancel->base.y == remove->base.y && cancel->base.width == remove->base.width);
	assert(sheet->content_view->width == 260 && is_close(cancel->base.y + cancel->base.height, sheet->content_view->height - 16, 1));
	assert(!remove->shortcut && cancel->shortcut == SDLK_ESCAPE); // 会造成损失的没有快捷键
	button_perform_click(suppress);
	button_perform_click(remove);
	assert(!dialog_calls.completions); // 回到主循环再调用
	update_application();
	assert(dialog_calls.completions == 1 && dialog_calls.button == 0 && !dialog_calls.shown && dialog_calls.destroyed == 1 && alert_is_suppressed(alert));
	// 显示之前关闭，以及显示之后关闭。
	for (int i = 0; i < 2; i++) {
		SDL_zero(dialog_calls);
		assert(alert_show(alert, window, note_alert, &dialog_calls, note_dialog_destroyed));
		if (i) update_application();
		alert_close(alert);
		update_application();
		update_application();
		assert(dialog_calls.completions == 1 && dialog_calls.button == ALERT_CLOSED && dialog_calls.destroyed == 1 && !window_get_attached_sheet(window));
	}
	// 单独的窗口，三个按钮时上下排列，“取消”在最下面。
	SDL_zero(dialog_calls);
	Alert *save = alert_create("要保存吗？", NULL);
	alert_add_button(save, "保存", ALERT_BUTTON_NORMAL);
	alert_add_button(save, "取消", ALERT_BUTTON_CANCEL);
	alert_add_button(save, "不保存", ALERT_BUTTON_NORMAL);
	assert(alert_show(save, NULL, note_alert, &dialog_calls, note_dialog_destroyed));
	alert_release(save); // 显示时自己持有
	update_application();
	sheet = window_get_first();
	assert(sheet != window);
	Button *buttons[] = {find_titled_button(sheet->content_view, "保存"), find_titled_button(sheet->content_view, "不保存"), find_titled_button(sheet->content_view, "取消")};
	assert(buttons[0] && buttons[1] && buttons[2] && buttons[0]->base.y < buttons[1]->base.y && buttons[1]->base.y < buttons[2]->base.y && buttons[0]->shortcut == SDLK_RETURN);
	button_perform_click(buttons[1]);
	update_application();
	assert(dialog_calls.completions == 1 && dialog_calls.button == 2);
	// 下面的窗口关闭时一起关闭。
	SDL_zero(dialog_calls);
	assert(alert_show(alert, window, note_alert, &dialog_calls, note_dialog_destroyed));
	update_application();
	assert(window_get_attached_sheet(window));
	window_close(window);
	update_application();
	assert(dialog_calls.completions == 1 && dialog_calls.button == ALERT_CLOSED && dialog_calls.destroyed == 1 && !window_get_first());
	alert_release(alert);
	view_release(&dialog_sample->base);
	window_take_closed();
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint("ORIELUI_SYSTEM_ALERT");
	SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
	printf("PASS: %s\n", __func__);
}

// 没有系统的文件窗口时得到 -1，只调用一次。
static void test_file_panel(void) {
	if (!begin_dummy_video()) {
		printf("SKIP: %s，没有可用的窗口\n", __func__);
		return;
	}
	SDL_zero(dialog_calls);
	FilePanel *panel = file_panel_create(FILE_PANEL_OPEN);
	assert(panel->can_choose_files && !panel->can_choose_directories && !panel->allows_multiple_selection);
	assert(file_panel_add_type(panel, "图片", "png;jpg") && !file_panel_add_type(panel, NULL, "png") && panel->type_count == 1);
	file_panel_set_prompt(panel, "导入");
	file_panel_set_directory(panel, "/tmp");
	assert(file_panel_show(panel, NULL, note_files, &dialog_calls, note_dialog_destroyed) && !file_panel_show(panel, NULL, note_files, NULL, NULL));
	file_panel_set_prompt(panel, "不会改变");
	assert(SDL_strcmp(panel->prompt, "导入") == 0 && file_panel_is_shown(panel));
	update_application();
	update_application();
	assert(dialog_calls.completions == 1 && dialog_calls.button == -1 && dialog_calls.destroyed == 1 && !dialog_calls.shown && panel->references == 1);
	// 显示之前关闭等于取消。
	SDL_zero(dialog_calls);
	assert(file_panel_show(panel, NULL, note_files, &dialog_calls, note_dialog_destroyed));
	file_panel_close(panel);
	update_application();
	update_application();
	assert(dialog_calls.completions == 1 && dialog_calls.button == 0 && dialog_calls.destroyed == 1);
	file_panel_release(panel);
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}
