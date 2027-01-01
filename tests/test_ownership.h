#pragma once
#include "OrielUI.h"
#include "Foundation/StringPool.h"
#include "test_grid_view.h"
#include "test_menu.h"
#include "test_tool_tip.h"
#include "test_view_state.h"

// 交给控件的上下文、渐变、文字等由谁持有，什么时候释放。

// MARK: ---上下文---
static struct { int calls, destroyed; void *seen; } owned;

static void SDLCALL destroy_owned(void *context) {
	*(int *)context = -1; // 之后再使用就能发现
	owned.destroyed++;
}

static void SDLCALL note_item(MenuItem *item) {
	owned.calls++;
	owned.seen = menu_item_get_context(item);
}

static void SDLCALL replace_item_context(MenuItem *item) {
	int *context = menu_item_get_context(item);
	menu_item_set_context(item, NULL, NULL);
	assert(*context == 1 && !owned.destroyed && !menu_item_get_context(item)); // 等到返回之后才释放
	owned.calls++;
}

static void SDLCALL destroy_item_menu(MenuItem *item) {
	const int *context = menu_item_get_context(item);
	menu_destroy(item->menu);
	assert(*context == 1);
	owned.calls++;
}

static void SDLCALL note_update(Menu *menu) {
	owned.seen = menu_get_context(menu);
}

static void test_menu_context(void) {
	SDL_zero(owned);
	int first = 1, second = 1, whole = 1;
	Menu *menu = menu_create();
	MenuItem *item = menu_add_item(menu, "a", note_item, SDLK_A);
	menu->needs_update = note_update;
	menu_set_context(menu, &whole, destroy_owned);
	menu_item_set_context(item, &first, destroy_owned);
	menu_perform_action(item, NULL);
	assert(owned.calls == 1 && owned.seen == &first && !owned.destroyed);
	const KeyPress press = {.key = SDLK_B, .modifiers = SDL_KMOD_CTRL};
	menu_perform_key_equivalent(menu, NULL, &press);
	assert(owned.seen == &whole);

	// 替换、在回调中清除、移除这一项。
	menu_item_set_context(item, &second, destroy_owned);
	assert(owned.destroyed == 1 && first == -1 && second == 1);
	owned.destroyed = 0;
	item->action = replace_item_context;
	menu_perform_action(item, NULL);
	assert(owned.calls == 2 && owned.destroyed == 1 && second == -1);
	first = 1;
	menu_item_set_context(item, &first, destroy_owned);
	menu_remove_all_items(menu);
	assert(owned.destroyed == 2 && whole == 1);

	// 在回调中销毁整个菜单。
	first = 1;
	item = menu_add_item(menu, "b", destroy_item_menu, 0);
	menu_item_set_context(item, &first, destroy_owned);
	menu_perform_action(item, NULL);
	assert(owned.calls == 3 && owned.destroyed == 4 && first == -1 && whole == -1);
	printf("PASS: %s\n", __func__);
}

// 由视图和调用者共同持有，最后一个归还时才销毁。
static void test_menu_ownership(void) {
	SDL_zero(owned);
	int context = 1;
	View *views[2] = {view_create(), view_create()};
	Menu *menu = menu_create();
	menu_set_context(menu, &context, destroy_owned);
	view_set_menu(views[0], menu);
	view_set_menu(views[1], menu);
	menu_destroy(menu);
	assert(views[0]->menu == menu && !owned.destroyed);
	view_set_menu(views[0], menu); // 换成同一个
	view_set_menu(views[0], NULL);
	assert(!views[0]->menu && !owned.destroyed);
	view_release(views[1]);
	assert(owned.destroyed == 1);
	view_release(views[0]);

	// 按钮销毁之后，仍然持有它的菜单也是安全的。
	PopUpButton *button = pop_up_button_create(false);
	MenuItem *item = pop_up_button_add_item(button, "a");
	menu = menu_retain(button->menu);
	view_release(pop_up_button_as_view(button));
	menu_perform_action(item, NULL);
	menu_destroy(menu);
	printf("PASS: %s\n", __func__);
}

static void SDLCALL note_gesture(GestureRecognizer *gesture) {
	owned.calls++;
	owned.seen = gesture_get_context(gesture);
}

static void SDLCALL remove_own_gesture(GestureRecognizer *gesture) {
	const int *context = gesture_get_context(gesture);
	view_remove_gesture(gesture->view, gesture);
	assert(*context == 1);
	owned.calls++;
}

static void SDLCALL destroy_own_view(GestureRecognizer *gesture) {
	const int *context = gesture_get_context(gesture);
	view_destroy(gesture->view);
	assert(*context == 1);
	owned.calls++;
}

static void test_gesture_context(void) {
	View root;
	init_box(&root, 100, 100);
	void (SDLCALL *const actions[])(GestureRecognizer *) = {note_gesture, remove_own_gesture, destroy_own_view};
	for (int i = 0; i < 3; i++) {
		SDL_zero(owned);
		int context = 1;
		View *box = view_create();
		init_box(box, 50, 50);
		view_manage_allocation(box);
		view_add_subview(&root, box);
		view_release(box);
		view_layout(&root);
		gesture_set_context(view_add_tap_gesture(box, actions[i]), &context, destroy_owned);
		click_at(&root, 10, 10);
		assert(owned.calls == 1 && owned.destroyed == (i > 0) && (i > 0 || owned.seen == &context));
		if (root.first_child) view_destroy(root.first_child);
		assert(owned.destroyed == 1 && context == -1);
	}
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static EventMonitor *owned_monitor;

static bool SDLCALL remove_owned_monitor(const MonitoredEvent *event, void *context) {
	(void)event;
	event_remove_monitor(owned_monitor);
	assert(*(int *)context == 1);
	owned.calls++;
	return true;
}

// 释放时又移除另一个。
static void SDLCALL remove_other_monitor(void *context) {
	event_remove_monitor(context);
	owned.destroyed++;
}

static void test_monitor_context(void) {
	SDL_zero(owned);
	int context = 1;
	View root;
	init_box(&root, 100, 100);
	owned_monitor = event_add_local_monitor(EVENT_MASK_LEFT_MOUSE_DOWN, remove_owned_monitor, &context, destroy_owned);
	click_at(&root, 10, 10);
	click_at(&root, 10, 10);
	assert(owned.calls == 1 && owned.destroyed == 1 && context == -1);
	context = 1;
	assert(!event_add_local_monitor(EVENT_MASK_ANY, NULL, &context, destroy_owned) && owned.destroyed == 2);
	context = 1;
	EventMonitor *last = event_add_local_monitor(EVENT_MASK_ANY, remove_owned_monitor, &context, destroy_owned);
	event_remove_monitor(event_add_local_monitor(EVENT_MASK_ANY, remove_owned_monitor, last, remove_other_monitor));
	assert(owned.destroyed == 4 && context == -1);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void SDLCALL note_complete(void *context) {
	assert(*(int *)context == 1);
	owned.calls++;
}

static void test_animation_context(void) {
	AnimationStage stage;
	stage_init(&stage);
	SDL_zero(owned);
	int finished = 1, cancelled = 1, replaced = 1, outside = 1;
	animation_on_complete(note_complete, &outside, destroy_owned);
	assert(owned.destroyed == 1 && !owned.calls);
	stage_draw(&stage, 0);
	animation_begin(&stage.root, ANIMATION_LINEAR(1));
	animation_on_complete(note_complete, &replaced, destroy_owned);
	animation_on_complete(note_complete, &finished, destroy_owned);
	assert(replaced == -1 && owned.destroyed == 2);
	view_set_opacity(&stage.box, 0.5f);
	animation_end();
	stage_draw(&stage, 1);
	assert(!owned.calls && finished == 1);
	stage_draw(&stage, 2.1);
	assert(owned.calls == 1 && owned.destroyed == 3 && finished == -1);

	// 没有播完时不调用 on_complete，但是仍然释放。
	animation_begin(&stage.root, ANIMATION_LINEAR(1));
	animation_on_complete(note_complete, &cancelled, destroy_owned);
	view_set_opacity(&stage.box, 1);
	animation_end();
	stage_draw(&stage, 3);
	view_destroy(&stage.box);
	stage_draw(&stage, 3.1);
	assert(owned.calls == 1 && owned.destroyed == 4 && cancelled == -1);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// MARK: ---复制和持有---
static void test_owned_values(void) {
	View *view = view_create();
	Gradient gradient = {.end = {1, 0}, .stop_count = 2, .stops = {{{255, 0, 0, 255}, 0}, {{0, 0, 255, 255}, 1}}};
	view_set_background(view, background_gradient(&gradient));
	view_set_mask_gradient(view, &gradient);
	const Gradient *copy = view->background.gradient;
	gradient.stop_count = 0; // 之后改变或释放原来的不受影响
	assert(copy != &gradient && copy->stop_count == 2 && view->mask_gradient->stop_count == 2 && copy != view->mask_gradient);
	gradient.stop_count = 2;
	gradient.type = GRADIENT_RADIAL;
	view_set_background(view, background_gradient(&gradient));
	assert(view->background.gradient == copy && copy->type == GRADIENT_RADIAL); // 覆盖原来的副本
	view_set_background(view, view->background);
	assert(view->background.type == BACKGROUND_GRADIENT && view->background.gradient->stop_count == 2);
	const GlassEffect glass = {.style = GLASS_STYLE_CLEAR, .tint_amount = 0.5f};
	view_set_background(view, background_glass(&glass));
	assert(view->background.glass != &glass && view->background.glass->tint_amount == 0.5f);
	Material material = *material_get(MATERIAL_MENU, true);
	view_set_background(view, background_material(&material));
	assert(view->background.material != &material && view->background.material->blur == material.blur);
	view_set_background(view, background_material(material_get_dynamic(MATERIAL_MENU))); // 靠地址识别，不能复制
	assert(view->background.material == material_get_dynamic(MATERIAL_MENU) && !view_get_associated_object(view, &view->background));
	view_set_background(view, background_gradient(NULL));
	assert(view->background.type == BACKGROUND_COLOR && !view->background.color.a);
	view_set_mask_gradient(view, NULL);
	assert(!view->mask_gradient);

	Filter filters[] = {filter_blur(4), filter_saturation(0.5f)};
	view_set_content_filters(view, filters, 2);
	filters[1].amount = 9;
	assert(view->content_filters.count == 2 && view->content_filters.items[1].amount == 0.5f);
	view_set_content_filters(view, view->content_filters.items + 1, 1); // 来自原来的副本
	assert(view->content_filters.count == 1 && view->content_filters.items[0].type == FILTER_TYPE_SATURATION);
	view_set_content_filters(view, NULL, 0);
	assert(!view->content_filters.count && !view->content_filters.items);

	char text[] = "提示";
	assert(view_set_tool_tip(view, text));
	text[0] = '\0';
	assert(SDL_strcmp(view->tool_tip, "提示") == 0 && view_set_tool_tip(view, view->tool_tip + 3) && SDL_strcmp(view->tool_tip, "示") == 0);
	assert(view_set_tool_tip(view, NULL) && !view->tool_tip);

	// 路径和富文本多持有一份引用。
	Path *path = path_create();
	path_add_rect(path, (SDL_FRect){0, 0, 10, 10}, 0);
	view_set_clip_path(view, path, (SDL_FRect){0}, false);
	Shape *shape = shape_create(path);
	shape_set_fill_gradient(shape, &gradient);
	path_destroy(path);
	assert(path_get_bounds(view->clip_path).w == 10 && path_get_bounds(shape->path).h == 10 && shape->fill_gradient->type == GRADIENT_RADIAL);
	view_set_clip_path(view, NULL, (SDL_FRect){0}, false);
	assert(!view->clip_path && path_get_bounds(shape->path).w == 10);
	shape_set_path(shape, NULL);
	assert(!shape->path);
	view_release(shape_as_view(shape));

	AttributedText *rich = attributed_text_create("富文本"), *other = attributed_text_create("另一段");
	AttributedLabel *label = attributed_label_create(rich);
	attributed_text_destroy(rich);
	assert(SDL_strcmp(attributed_text_get_string(label->text), "富文本") == 0);
	attributed_label_set_text(label, other);
	attributed_text_destroy(other);
	assert(SDL_strcmp(attributed_text_get_string(label->text), "另一段") == 0);
	view_release(attributed_label_as_view(label));

	SDL_Surface *surface = SDL_CreateSurface(8, 4, SDL_PIXELFORMAT_RGBA32);
	Image *image = image_create(NULL);
	image_set_surface(image, surface);
	image_set_surface(image, surface);
	SDL_DestroySurface(surface);
	assert(image->surface->w == 8 && image->surface->refcount == 1);
	view_release(image_as_view(image));
	view_release(view);
	printf("PASS: %s\n", __func__);
}

// 自己的控件用同样的方法持有对象，销毁视图时释放一次。
static void test_associated_objects(void) {
	SDL_zero(owned);
	static const char key_a, key_b;
	int a = 1, b = 1;
	View *view = view_create();
	assert(view_set_associated_object(view, &key_a, &a, destroy_owned) && view_set_associated_object(view, &key_b, &b, destroy_owned));
	assert(view_get_associated_object(view, &key_a) == &a && view_get_associated_object(view, &key_b) == &b && !view_get_associated_object(view, view));
	assert(view_set_associated_object(view, &key_a, NULL, NULL) && a == -1 && b == 1 && !view_get_associated_object(view, &key_a));
	view_retain(view);
	view_release(view);
	assert(b == 1);
	view_release(view);
	assert(b == -1 && owned.destroyed == 2);
	printf("PASS: %s\n", __func__);
}

// MARK: ---复用标识和布局---
static int made_cells;

static int SDLCALL count_many(TableView *table) {
	(void)table;
	return 10000;
}

static View *SDLCALL make_named_row(TableView *table, int row) {
	char *name = NULL; // 每次都是新的内存，用完立即释放，与 Swift 的字符串相同
	SDL_asprintf(&name, "row-%d", row % 2);
	View *view = table_view_dequeue(table, name);
	SDL_memset(name, 'x', SDL_strlen(name));
	SDL_free(name);
	if (view) return view;
	made_cells++;
	return view_create();
}

static void test_copied_identifiers(void) {
	TableView table;
	Renderer r = {0};
	table_view_init(&table);
	table.scroll.shows_bars = false;
	table.base.sizing_rule_horizontal = table.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	table.base.width = table.base.height = 100;
	table.row_height = 20;
	table.row_count = count_many;
	table.cell_for_row = make_named_row;
	view_layout(&table.base);
	made_cells = 0;
	for (int i = 0; i < 50; i++) {
		scroll_view_scroll_to(&table.scroll, 0, (float)i * 100);
		bool ok = view_prepare_draw(&table.base, &r);
		assert(ok);
	}
	assert(made_cells <= 10 && table.identifiers.count == 2);

	// 拖放的设置也会复制。
	TableDragging dragging = {.within_application = DRAG_OPERATION_MOVE};
	table_view_set_dragging(&table, &dragging);
	dragging.within_application = DRAG_OPERATION_NONE;
	assert(table.dragging != &dragging && table.dragging->within_application == DRAG_OPERATION_MOVE);
	table_view_set_dragging(&table, NULL);
	assert(!table.dragging);
	view_destroy(&table.base);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static int SDLCALL count_nine(GridView *grid, int section) {
	(void)grid, (void)section;
	return 9;
}

static View *SDLCALL make_item(GridView *grid, GridPath path) {
	(void)grid, (void)path;
	return view_create();
}

static void set_columns(GridView *grid, int columns) {
	GridItem item = {.width = grid_fractional_width(1), .height = grid_fractional_height(1)};
	GridGroup row = {.width = grid_fractional_width(1), .height = grid_absolute(20), .axis = AXIS_HORIZONTAL, .subitems = {&item}, .count = columns};
	const GridSection section = {.group = &row};
	grid_view_set_layout(grid, &section);
	SDL_zero(item); // 描述都在栈上，返回之后不再有效
	SDL_zero(row);
}

static void test_copied_layout(void) {
	GridView grid;
	Renderer r = {0};
	grid_view_init(&grid);
	grid.base.sizing_rule_horizontal = grid.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	grid.base.width = grid.base.height = 90;
	grid.scroll.shows_bars = false;
	grid.item_count = count_nine;
	grid.cell_for_item = make_item;
	set_columns(&grid, 3);
	view_layout(&grid.base);
	bool ok = view_prepare_draw(&grid.base, &r);
	assert(ok && grid.scroll.y.content == 60 && grid_view_get_item_frame(&grid, grid_path(0, 4)).x == 30);
	// 显示之后换成另一种布局，增删项时使用新的。
	set_columns(&grid, 2);
	set_columns(&grid, 1);
	ok = view_prepare_draw(&grid.base, &r);
	assert(ok && grid.scroll.y.content == 180 && grid_view_get_item_frame(&grid, grid_path(0, 4)).y == 80);
	grid_view_reload(&grid);
	view_layout(&grid.base);
	assert(grid.scroll.y.content == 180);
	grid_view_set_layout(&grid, NULL);
	ok = view_prepare_draw(&grid.base, &r);
	assert(ok && !grid.layout);
	view_destroy(&grid.base);
	renderer_deinit(&r);
	assert(!grid_section_copy(NULL));
	printf("PASS: %s\n", __func__);
}

// MARK: ---主线程---
static struct { int order[8], count, destroyed; SDL_ThreadID thread; } performed;

static void SDLCALL note_perform(void *context) {
	performed.order[performed.count++] = *(int *)context;
	performed.thread = SDL_GetCurrentThreadID();
}

static void SDLCALL destroy_perform(void *context) {
	performed.destroyed++;
	SDL_free(context);
}

static bool request_perform(int value) {
	int *context = SDL_malloc(sizeof *context);
	assert(context);
	*context = value;
	return application_perform_on_main_thread(note_perform, context, destroy_perform);
}

static void SDLCALL perform_again(void *context) {
	(void)context;
	request_perform(9);
}

static int SDLCALL perform_from_thread(void *data) {
	(void)data;
	SDL_Delay(30);
	for (int i = 0; i < 3; i++) request_perform(i);
	return 0;
}

static void test_perform_on_main_thread(void) {
	bool ok = SDL_InitSubSystem(SDL_INIT_EVENTS);
	assert(ok);
	SDL_zero(performed);
	Uint64 next = VIEW_UPDATE_NEVER;
	SDL_FlushEvent(renderer_get_wake_event());
	renderer_wake(); // 没有在等待时不发送事件
	assert(!SDL_HasEvent(renderer_get_wake_event()));

	// 主循环睡着时，由其他线程唤醒。
	SDL_Thread *thread = SDL_CreateThread(perform_from_thread, "perform", NULL);
	assert(thread);
	Uint64 start = SDL_GetTicks();
	while (performed.count < 3 && SDL_GetTicks() - start < 5000) {
		renderer_wait_event(5000);
		application_update_windows(SDL_GetTicksNS(), &next);
	}
	SDL_WaitThread(thread, NULL);
	assert(SDL_GetTicks() - start < 3000 && performed.count == 3 && performed.destroyed == 3 && performed.thread == SDL_GetCurrentThreadID());
	for (int i = 0; i < 3; i++) assert(performed.order[i] == i);

	// 其中新添加的等到下一次，调用时不会立即执行。
	ok = application_perform_on_main_thread(perform_again, NULL, NULL);
	assert(ok && performed.count == 3);
	application_update_windows(SDL_GetTicksNS(), &next);
	assert(performed.count == 3);
	application_update_windows(SDL_GetTicksNS(), &next);
	assert(performed.count == 4 && performed.order[3] == 9);
	int *context = SDL_malloc(sizeof *context);
	assert(!application_perform_on_main_thread(NULL, context, destroy_perform) && performed.destroyed == 5);
	const SDL_Event event = {.type = renderer_get_wake_event()};
	assert(application_send_event(&event)); // 不需要再处理
	SDL_FlushEvent(renderer_get_wake_event());
	SDL_QuitSubSystem(SDL_INIT_EVENTS);
	printf("PASS: %s\n", __func__);
}

// MARK: ---设置函数---
// 改变之后自动标记布局或重新绘制。
static void test_setters_mark_changes(void) {
	View root;
	init_box(&root, 300, 300);
	Slider *slider = slider_create();
	Label *label = label_create("a");
	SegmentedControl *segments = segmented_control_create(SEGMENT_SWITCH_TRACKING_SELECT_ONE);
	segmented_control_add_segment(segments, "a", NULL);
	View *views[] = {slider_as_view(slider), label_as_view(label), segmented_control_as_view(segments)};
	for (int i = 0; i < 3; i++) {
		view_add_subview(&root, views[i]);
		view_release(views[i]);
	}
	view_layout(&root);
	view_take_needs_display(&root);
	slider_set_enabled(slider, false);
	assert(!slider->enabled && view_take_needs_display(&root) && !view_layout_if_needed(&root));
	slider_set_tick_mark_count(slider, 5);
	assert(slider->tick_mark_count == 5 && view_layout_if_needed(&root));
	label_set_text_color(label, color_system(SYSTEM_COLOR_LINK));
	const SDL_Color link = COLOR_LINK;
	assert(SDL_memcmp(&label->text_color, &link, sizeof link) == 0 && view_take_needs_display(&root));
	label_set_max_lines(label, 2);
	assert(view_layout_if_needed(&root));
	segmented_control_set_enabled(segments, false);
	assert(!segments->enabled && view_take_needs_display(&root));
	view_set_sizing_rules(views[1], SIZING_RULE_FIXED, SIZING_RULE_FIXED);
	view_set_size(views[1], 40, 30);
	assert(view_layout_if_needed(&root) && views[1]->width == 40 && views[1]->height == 30);
	view_set_transform(views[1], transform_identity());
	assert(view_take_needs_display(&root));

	// 与宏相同。
	const Animation curve = ANIMATION_EASE_IN_OUT(2), from_function = animation_ease_in_out(2);
	assert(SDL_memcmp(&curve, &from_function, sizeof curve) == 0 && animation_bouncy().bounce == 0.3f && animation_none().type == ANIMATION_TYPE_NONE);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
