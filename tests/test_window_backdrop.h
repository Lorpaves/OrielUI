#pragma once
#include "Graphics/RenderCapture.h"
#include "View/ViewInternal.h"
#include "test_capture.h"

// 假装窗口后面的桌面看得见，只检查我们画的部分。
static void build_desktop(View *root, Renderer *r, bool visible) {
	renderer_reset_list(r);
	r->desktop.checked = true;
	r->desktop.visible = visible;
	bool ok = view_build_list(root, r, (SDL_FPoint){0}, view_is_dark(root));
	assert(ok);
	renderer_finish_list(r, true);
}

static int count_kind(const Renderer *r, DrawKind kind) {
	int count = 0;
	for (Uint32 i = 0; i < r->list.command_count; i++) {
		if (r->list.commands[i].kind == kind) count += (int)r->list.commands[i].count;
	}
	return count;
}

static void test_window_backdrop(void) {
	Renderer *r = renderer_create();
	View root, panel, child;
	init_box(&root, 300, 200);
	root.padding = (EdgeInset){.top = 20, .left = 30};
	init_box(&panel, 100, 50);
	panel.corner_radius = (CornerRadii){8, 8, 8, 8};
	panel.background = background_material_behind_window(material_get_dynamic(MATERIAL_SIDEBAR));
	init_box(&child, 10, 10);
	view_add_subview(&root, &panel);
	view_add_subview(&panel, &child);
	view_layout(&root);

	// 依次为窗口的底色、挖洞、子视图。
	build_desktop(&root, r, true);
	const RenderList *list = &r->list;
	const WindowBackdrop *backdrop = list->window_backdrops;
	assert(list->window_backdrop_count == 1 && list->command_count == 3 && list->commands[1].kind == DRAW_VIEW_ERASE && list->commands[2].kind == DRAW_VIEW);
	assert(backdrop->view == 1 && backdrop->system.frame.x == 30 && backdrop->system.frame.y == 20 && backdrop->system.frame.w == 100 && backdrop->system.frame.h == 50);
	assert(backdrop->system.blur == 30 && is_close(backdrop->system.saturation, 2.2f, 1e-4f) && is_close(backdrop->system.tint.a, 0.84f, 1e-4f) && is_close(backdrop->system.wallpaper, 0.05f, 1e-4f));
	root.appearance = APPEARANCE_DARK;
	build_desktop(&root, r, true);
	assert(is_close(backdrop->system.saturation, 2.4f, 1e-4f) && is_close(backdrop->system.darkest, 0.14f, 1e-4f));

	// 窗口激活或者不再激活时需要重新绘制。
	const SDL_Event events[] = {{.type = SDL_EVENT_WINDOW_FOCUS_GAINED}, {.type = SDL_EVENT_WINDOW_FOCUS_LOST}};
	for (int i = 0; i < 2; i++) {
		bool redraws = view_handle_event(&root, &events[i]);
		assert(redraws);
	}
	panel.background = background_color((SDL_Color){255, 255, 255, 255});
	build_desktop(&root, r, true);
	bool redraws = view_handle_event(&root, &events[0]);
	assert(!redraws);
	panel.background = background_material_behind_window(material_get_dynamic(MATERIAL_SIDEBAR));

	// 看不到桌面时画不透明的颜色，两种外观不同。
	build_desktop(&root, r, false);
	assert(!list->window_backdrop_count && !count_kind(r, DRAW_VIEW_ERASE) && list->view_count == 3 && is_close(r->views[1].color[0], 0.2196f, 0.003f) && r->views[1].color[3] == 1);
	root.appearance = APPEARANCE_LIGHT;
	view_prepare_draw(&root, r); // 没有窗口
	assert(!list->window_backdrop_count && is_close(r->views[1].color[0], 0.9647f, 0.003f));
	// 自己填写的材质没有 opaque 时，使用不透明的 tint。
	const Material own = {.blur = 10, .saturation = 1, .tint = {1, 0, 0, 0.3f}, .brightest = 1};
	panel.background = background_material_behind_window(&own);
	view_prepare_draw(&root, r);
	assert(r->views[1].color[0] == 1 && r->views[1].color[1] == 0 && r->views[1].color[3] == 1);

	// 半透明时整个面板先画到离屏纹理，挖洞要在它之前，组中再去掉一次阴影。
	panel.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 10, .opacity = 1};
	panel.opacity = 0.5f;
	build_desktop(&root, r, true);
	assert(list->window_backdrop_count == 1 && list->group_count == 1 && list->commands[1].kind == DRAW_VIEW_ERASE && list->commands[2].kind == DRAW_GROUP);
	assert(r->views[1].opacity == 0.5f && count_kind(r, DRAW_VIEW_ERASE) == 2);

	// 外层是离屏纹理时挖不到窗口。
	panel.opacity = 1;
	panel.transform.rotation = 10;
	build_desktop(&root, r, true);
	assert(!list->window_backdrop_count && !count_kind(r, DRAW_VIEW_ERASE));
	panel.transform = TRANSFORM_IDENTITY;
	panel.blur_radius = 3;
	build_desktop(&root, r, true);
	assert(!list->window_backdrop_count);
	panel.blur_radius = 0;

	// 只有平移时不受影响，滚出范围的部分不需要。
	panel.transform.translation.x = 15;
	root.clip_to_bounds = true;
	panel.x = 240;
	build_desktop(&root, r, true);
	assert(list->window_backdrop_count == 1 && backdrop->system.frame.x == 255 && backdrop->system.frame.w == 45);
	view_destroy(&root);

	// 太多时，其余的画不透明的颜色。
	View many[20];
	init_box(&root, 400, 30);
	root.axis = AXIS_HORIZONTAL;
	for (int i = 0; i < 20; i++) {
		init_box(&many[i], 10, 10);
		many[i].background = background_material_behind_window(material_get(MATERIAL_MENU, false));
		view_add_subview(&root, &many[i]);
	}
	view_layout(&root);
	build_desktop(&root, r, true);
	assert(list->window_backdrop_count == MAX_WINDOW_BACKDROPS && count_kind(r, DRAW_VIEW_ERASE) == MAX_WINDOW_BACKDROPS && count_kind(r, DRAW_VIEW) == 1 + 20 - MAX_WINDOW_BACKDROPS);
	view_destroy(&root);
	renderer_destory(r);
	printf("PASS: %s\n", __func__);
}

static SDL_Surface *draw_desktop(View *root, Renderer *r) {
	Renderer *offscreen = renderer_begin_capture(r, (int)root->width, (int)root->height, 1);
	assert(offscreen);
	build_desktop(root, offscreen, true);
	SDL_Surface *image = renderer_finish_capture(offscreen);
	assert(image);
	return image;
}

static void test_window_backdrop_pixels(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root, panel, child;
	init_box(&root, 120, 80);
	root.background = background_color((SDL_Color){0, 0, 255, 255});
	root.padding = (EdgeInset){.top = 10, .left = 10};
	init_box(&panel, 80, 60);
	panel.corner_radius = (CornerRadii){10, 10, 10, 10};
	panel.background = background_material_behind_window(material_get(MATERIAL_MENU, false));
	init_box(&child, 20, 20);
	child.background = background_color((SDL_Color){255, 0, 0, 255});
	view_add_subview(&root, &panel);
	view_add_subview(&panel, &child);
	panel.alignment_x = panel.alignment_y = 0.5f;
	view_layout(&root);

	// 洞里完全透明，圆角外面和子视图不变。
	SDL_Surface *image = draw_desktop(&root, r);
	assert(pixel_is(image, 5, 5, 0, 0, 255, 255) && pixel_is(image, 20, 40, 0, 0, 0, 0) && pixel_is(image, 50, 40, 255, 0, 0, 255) && pixel_is(image, 10, 10, 0, 0, 255, 255));
	SDL_DestroySurface(image);
	// 淡出到一半，阴影不会透到面板里面。
	panel.opacity = 0.5f;
	panel.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 6, .opacity = 1};
	image = draw_desktop(&root, r);
	assert(pixel_is(image, 20, 40, 0, 0, 255, 128));
	SDL_DestroySurface(image);
	panel.opacity = 1;
	panel.shadow = (Shadow){0};
	// 有广色域的内容时也一样。
	child.background = background_color(color_create_display_p3(1, 0, 0, 1));
	image = draw_desktop(&root, r);
	assert(image->format == SDL_PIXELFORMAT_RGBA64_FLOAT && get_pixel(image, 20, 40).a == 0 && get_pixel(image, 5, 5).a == 1);
	SDL_DestroySurface(image);

	// 毛玻璃叠在上面时读不到桌面，用不透明的颜色代替，不会变黑。
	child.background = background_material(material_get(MATERIAL_HUD, false));
	image = draw_desktop(&root, r);
	SDL_FColor color = get_pixel(image, 50, 40);
	assert(color.a > 0.99f && color.r > 0.85f && color.g > 0.85f && color.b > 0.85f && get_pixel(image, 20, 40).a == 0);
	SDL_DestroySurface(image);

	// 存成图片时使用不透明的颜色。
	child.hidden = true;
	image = view_cache_display(&panel, r, 1);
	assert(image && pixel_is(image, 40, 30, 236, 236, 236, 255) && pixel_is(image, 0, 0, 0, 0, 0, 0));
	SDL_DestroySurface(image);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}
