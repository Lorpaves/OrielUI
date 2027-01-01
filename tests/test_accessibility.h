#pragma once
#include "Platform/SystemAccessibility.h"
#include "View/ViewInternal.h"
#include "test_toolbar.h"

static int accessibility_clicks;

static void SDLCALL note_accessibility_click(Button *button, void *context) {
	(void)button;
	(void)context;
	accessibility_clicks++;
}

// 读屏软件看到的内容，写成“角色:名称”，子元素放在括号中。
static void write_accessibility(SDL_Window *window, const void *node, char *out, size_t size) {
	const SystemAccessibilitySource *source = accessibility_get_source();
	const void *children[32];
	const int count = source->get_children(window, node, children, SDL_arraysize(children));
	for (int i = 0; i < count; i++) {
		SystemAccessibilityNode description;
		assert(source->get_parent(children[i]) == node && source->get_window(children[i]) == window);
		source->describe(children[i], &description);
		SDL_snprintf(out + SDL_strlen(out), size - SDL_strlen(out), "%s%d:%s", i ? " " : "", description.role, description.label ? description.label : "-");
		const void *inner[1];
		if (!source->get_children(window, children[i], inner, 1)) continue;
		SDL_strlcat(out, "(", size);
		write_accessibility(window, children[i], out, size);
		SDL_strlcat(out, ")", size);
	}
}

static void run_accessibility_requests(void) {
	Uint64 next = VIEW_UPDATE_NEVER;
	application_update_windows(SDL_GetTicksNS(), &next); // 操作放在队列中
}

static void test_accessibility(void) {
	if (!begin_dummy_video()) {
		printf("SKIP: %s，没有可用的窗口\n", __func__);
		return;
	}
	const SystemAccessibilitySource *source = accessibility_get_source();
	SDL_Window *window = SDL_CreateWindow("accessibility", 400, 300, SDL_WINDOW_HIDDEN);
	View root;
	init_box(&root, 400, 300);
	root.axis = AXIS_VERTICAL;
	view_attach_window(&root, window);
	View *stack = view_create(); // 只用来排列，会跳过
	Label *label = label_create("音量");
	Slider *slider = slider_create();
	slider->max_value = 10;
	slider_set_value(slider, 4);
	Button *button = button_create("保存"), *icon = button_create(NULL);
	button_set_action(button, note_accessibility_click, NULL, NULL);
	view_set_tool_tip(button_as_view(icon), "共享");
	SegmentedControl *segments = segmented_control_create(SEGMENT_SWITCH_TRACKING_SELECT_ONE);
	segmented_control_add_segment(segments, "列表", NULL);
	segmented_control_add_segment(segments, "网格", NULL);
	segmented_control_set_selected(segments, 0, true);
	TextField *field = text_field_create("你好 abc");
	View *const views[] = {label_as_view(label), slider_as_view(slider), button_as_view(button), button_as_view(icon), segmented_control_as_view(segments), text_field_as_view(field)};
	for (size_t i = 0; i < SDL_arraysize(views); i++) {
		view_add_subview(i < 2 ? stack : &root, views[i]);
		view_release(views[i]);
	}
	view_insert_subview_left(&root, stack, root.first_child);
	view_release(stack);
	view_layout(&root);

	char text[512] = "", expected[512];
	write_accessibility(window, NULL, text, sizeof text);
	SDL_snprintf(expected, sizeof expected, "%d:音量 %d:- %d:保存 %d:共享 %d:列表(%d:列表 %d:网格) %d:-", ACCESSIBILITY_ROLE_STATIC_TEXT, ACCESSIBILITY_ROLE_SLIDER, ACCESSIBILITY_ROLE_BUTTON, ACCESSIBILITY_ROLE_BUTTON,
		ACCESSIBILITY_ROLE_RADIO_GROUP, ACCESSIBILITY_ROLE_RADIO_BUTTON, ACCESSIBILITY_ROLE_RADIO_BUTTON, ACCESSIBILITY_ROLE_TEXT_FIELD);
	if (SDL_strcmp(text, expected) != 0) fprintf(stderr, "  得到 %s\n  应为 %s\n", text, expected);
	assert(SDL_strcmp(text, expected) == 0);

	// 名称可以代替，隐藏的不列出。
	view_set_accessibility_label(button_as_view(button), "保存文稿");
	view_set_accessibility_label(stack, "声音");
	view_set_hidden(button_as_view(icon), true);
	*text = 0;
	write_accessibility(window, NULL, text, sizeof text);
	SDL_snprintf(expected, sizeof expected, "%d:声音(%d:音量 %d:-) %d:保存文稿 ", ACCESSIBILITY_ROLE_GROUP, ACCESSIBILITY_ROLE_STATIC_TEXT, ACCESSIBILITY_ROLE_SLIDER, ACCESSIBILITY_ROLE_BUTTON);
	assert(SDL_strncmp(text, expected, SDL_strlen(expected)) == 0);
	view_set_accessibility_label(stack, NULL);
	assert(!view_get_accessibility_label(stack));

	// 位置，以及指针下面是哪一个。按钮里面的文字算作按钮。
	SystemAccessibilityNode node;
	source->describe(views[2], &node);
	assert(node.frame.x == views[2]->x && node.frame.y == views[2]->y && node.frame.w == views[2]->width);
	assert(source->hit_test(window, (SDL_FPoint){views[2]->x + views[2]->width / 2, views[2]->y + views[2]->height / 2}) == views[2]);
	assert(source->hit_test(window, (SDL_FPoint){399, 299}) == NULL);

	// 操作都回到主循环再执行。
	accessibility_clicks = 0;
	source->perform(views[2], SYSTEM_ACCESSIBILITY_PRESS);
	assert(accessibility_clicks == 0);
	run_accessibility_requests();
	assert(accessibility_clicks == 1);
	source->perform(views[1], SYSTEM_ACCESSIBILITY_INCREMENT);
	run_accessibility_requests();
	assert(slider->value > 4);
	const void *parts[2];
	assert(source->get_children(window, views[4], parts, 2) == 2);
	source->perform(parts[1], SYSTEM_ACCESSIBILITY_PRESS);
	run_accessibility_requests();
	assert(segmented_control_is_selected(segments, 1));

	// 输入框：位置以字节为单位。
	source->set_focused(views[5]);
	source->set_selection(views[5], 3, 6);
	run_accessibility_requests();
	source->describe(views[5], &node);
	assert(node.has_text && node.focused && node.selection_start == 3 && node.selection_end == 6 && source->get_focused(window) == views[5]);
	assert(source->get_range_rect(views[5], 3, 6).w > 0);
	source->set_text(views[5], "新的");
	run_accessibility_requests();
	assert(SDL_strcmp(field->text, "新的") == 0);

	// 等待的途中销毁了也没有关系。
	source->perform(views[2], SYSTEM_ACCESSIBILITY_PRESS);
	view_destroy(button_as_view(button));
	run_accessibility_requests();
	assert(accessibility_clicks == 1);
	view_destroy(&root);
	SDL_DestroyWindow(window);
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}
