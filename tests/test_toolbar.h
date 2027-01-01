#pragma once
#include "Controls/SegmentedControl.h"
#include "Controls/Toolbar.h"
#include "test_dialogs.h"

static struct { int clicks; int destroyed; } toolbar_calls;

static void SDLCALL click_toolbar(Button *button, void *context) {
	(void)button;
	(void)context;
	toolbar_calls.clicks++;
}

static void SDLCALL release_toolbar_context(void *context) {
	(void)context;
	toolbar_calls.destroyed++;
}

static View *create_toolbar_icon(void) {
	View *icon = view_create();
	icon->sizing_rule_horizontal = icon->sizing_rule_vertical = SIZING_RULE_FIXED;
	icon->width = icon->height = 16;
	return icon;
}

static void resize_toolbar(View *root, float width) {
	root->width = width;
	view_set_needs_layout(root);
	view_layout(root);
}

static ToolbarItem *add_toolbar_icon(Toolbar *toolbar, const char *label) {
	View *icon = create_toolbar_icon();
	ToolbarItem *item = toolbar_add_button(toolbar, label, icon, click_toolbar, NULL, release_toolbar_context);
	view_release(icon);
	return item;
}

static float get_toolbar_end(const ToolbarItem *item) {
	return item->view->x + item->view->width;
}

// 不在窗口中，与其他系统上相同：没有标题栏，标题不显示，但是仍然占据剩下的宽度。
static void test_toolbar(void) {
	SDL_zero(toolbar_calls);
	View root;
	init_box(&root, 760, 200);
	root.axis = AXIS_VERTICAL;
	Toolbar *toolbar = toolbar_create();
	View *base = toolbar_as_view(toolbar);
	view_add_subview(&root, base);
	view_release(base);
	ToolbarItem *back = add_toolbar_icon(toolbar, "返回");
	back->is_navigational = true;
	ToolbarItem *edit = toolbar_add_button(toolbar, "编辑", NULL, click_toolbar, NULL, release_toolbar_context);
	ToolbarItem *space = toolbar_add_space(toolbar), *share = add_toolbar_icon(toolbar, "共享"), *plus = add_toolbar_icon(toolbar, "新建");
	SearchField *search = search_field_create();
	ToolbarItem *find = toolbar_add_search_field(toolbar, "搜索", search);
	view_release(search_field_as_view(search));
	assert(toolbar_get_first_item(toolbar) == back && back->next == edit && toolbar_item_get_button(edit) && !toolbar_item_get_button(find) && !toolbar_item_get_button(space));
	view_layout(&root);
	// 尺寸与系统相同：高 52，各项高 36，间隔和边距都是 8，相邻的图标按钮连在一起。
	assert(base->height == 52 && base->width == 760 && back->view->x == 8 && back->view->y == 8 && back->view->width == 36 && back->view->height == 36);
	assert(get_toolbar_end(find) == 752 && find->view->height == 36 && find->view->width > 120 && find->view->width <= 325);
	assert(get_toolbar_end(plus) == find->view->x - 8 && get_toolbar_end(share) == plus->view->x && get_toolbar_end(edit) == share->view->x - 8);
	assert(share->platter->x == share->view->x && share->platter->width == 72 && !share->platter->hidden && plus->platter->hidden);
	// 宽的时候搜索框最多 325，多出来的给标题。
	resize_toolbar(&root, 1400);
	assert(find->view->width == 325 && get_toolbar_end(find) == 1392);
	// 点按钮。
	press_times(&root, share->view->x + 5, 26, 1);
	release_held(&root, share->view->x + 5, 26);
	assert(toolbar_calls.clicks == 1);
	// 放不下时从后面开始收起，导航的按钮始终在。
	resize_toolbar(&root, 360);
	assert(find->clipped && find->view->hidden && !edit->clipped && !back->clipped && get_toolbar_end(back) == 44);
	share->visibility_priority = edit->visibility_priority = plus->visibility_priority = -1;
	resize_toolbar(&root, 420);
	assert(!find->clipped && share->clipped && plus->clipped); // 优先级低的先收起
	share->visibility_priority = edit->visibility_priority = plus->visibility_priority = 0;
	resize_toolbar(&root, 220);
	assert(edit->clipped && !back->clipped);
	resize_toolbar(&root, 760);
	assert(!edit->clipped && !find->clipped && !find->view->hidden);
	// 没有标题时从左边开始排列，可以变宽的空白把后面的推到右边。
	toolbar_set_title(toolbar, "");
	resize_toolbar(&root, 1000);
	assert(edit->view->x == get_toolbar_end(back) + 8);
	toolbar_remove_item(toolbar, space);
	ToolbarItem *flexible = toolbar_add_flexible_space(toolbar), *last = add_toolbar_icon(toolbar, "最后");
	resize_toolbar(&root, 1000);
	assert(get_toolbar_end(last) == 992 && flexible->next == last);
	// 其他视图保持自己的大小，上下居中。
	SegmentedControl *views = segmented_control_create(SEGMENT_SWITCH_TRACKING_SELECT_ONE);
	segmented_control_add_segment(views, "列表", NULL);
	ToolbarItem *custom = toolbar_add_view(toolbar, "显示", segmented_control_as_view(views));
	view_release(segmented_control_as_view(views));
	resize_toolbar(&root, 1000);
	assert(is_close(custom->view->y + custom->view->height / 2, 26, 0.51f) && get_toolbar_end(custom) == 992 && !custom->platter);
	// 移除，包括第一个和最后一个。
	toolbar_remove_item(toolbar, custom);
	toolbar_remove_item(toolbar, back);
	toolbar_remove_item(toolbar, custom); // 已经移除
	assert(toolbar_get_first_item(toolbar) == edit && toolbar_calls.destroyed == 1);
	resize_toolbar(&root, 1000);
	assert(edit->view->x == 8);
	view_destroy(&root);
	assert(toolbar_calls.destroyed == 5);
	printf("PASS: %s\n", __func__);
}

// 放进窗口，再移走。macOS 上与标题栏合在一起时，内容的大小不变。
static void test_toolbar_window(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	Window *window = ready ? window_create("文稿", 500, 300, WINDOW_STYLE_TITLED | WINDOW_STYLE_RESIZABLE) : NULL;
	if (!window) {
		printf("SKIP: %s，没有可用的窗口或显卡\n", __func__);
		if (ready) SDL_QuitSubSystem(SDL_INIT_VIDEO);
		return;
	}
	SDL_SetWindowOpacity(window->handle, 0);
	Toolbar *toolbar = toolbar_create();
	ToolbarItem *back = add_toolbar_icon(toolbar, "返回");
	back->is_navigational = true;
	window->content_view->axis = AXIS_VERTICAL;
	view_add_subview(window->content_view, toolbar_as_view(toolbar));
	window_order_front(window);
	update_application();
	update_application();
	assert(window->content_view->width == 500 && window->content_view->height == 300 && toolbar_as_view(toolbar)->width == 500);
#ifdef SDL_PLATFORM_MACOS
	assert(back->view->x == 96); // 让出左上角的三个按钮
#else
	assert(back->view->x == 8);
#endif
	view_remove_from_superview(toolbar_as_view(toolbar));
	update_application();
	assert(window->content_view->width == 500 && window->content_view->height == 300);
	view_add_subview(window->content_view, toolbar_as_view(toolbar));
	update_application();
	view_release(toolbar_as_view(toolbar));
	window_close(window); // 连同工具栏一起销毁
	update_application();
	window_take_closed();
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
	printf("PASS: %s\n", __func__);
}
