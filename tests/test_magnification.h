#pragma once
#include "test_gestures.h"

// 400×300 的 ScrollView，内容为 800×600。
typedef struct MagnifyFixture {
	View root, document, box;
	ScrollView scroll;
	int changes;
	double time;
} MagnifyFixture;

static MagnifyFixture *magnified;

static void SDLCALL count_magnification(ScrollView *scroll) {
	(void)scroll;
	magnified->changes++;
}

static void create_magnified(MagnifyFixture *fixture) {
	SDL_zerop(fixture);
	magnified = fixture;
	fixture->time = 10;
	View *root = &fixture->root, *document = &fixture->document, *box = &fixture->box;
	view_init(root);
	root->sizing_rule_horizontal = root->sizing_rule_vertical = SIZING_RULE_FIXED;
	root->width = 400;
	root->height = 300;
	scroll_view_init(&fixture->scroll);
	fixture->scroll.bar_style = SCROLL_BAR_OVERLAY;
	fixture->scroll.horizontal = fixture->scroll.allows_magnification = true;
	fixture->scroll.magnification_changed = count_magnification;
	View *views[] = {document, box};
	const float sizes[][2] = {{800, 600}, {40, 20}};
	for (int i = 0; i < 2; i++) init_box(views[i], sizes[i][0], sizes[i][1]);
	document->padding = (EdgeInset){.top = 150, .left = 200};
	view_add_subview(root, &fixture->scroll.base);
	view_add_subview(&fixture->scroll.base, document);
	view_add_subview(document, box);
	view_layout(root);
}

static void pinch_step(MagnifyFixture *fixture, TouchpadPhase phase, float change) {
	send_pinch(&fixture->root, false, phase, 100, 100, change);
}

static bool shows(const MagnifyFixture *fixture, float value, float x, float y) {
	SDL_FPoint origin = scroll_view_get_offset(&fixture->scroll);
	float now = scroll_view_get_magnification(&fixture->scroll);
	bool same = is_close(now, value, 0.0002f) && is_close(origin.x, x, 0.02f) && is_close(origin.y, y, 0.02f);
	if (!same) printf("%.4f 倍 %.2f,%.2f，应为 %.4f 倍 %.2f,%.2f\n", (double)now, (double)origin.x, (double)origin.y, (double)value, (double)x, (double)y);
	return same;
}

static void wait_seconds(MagnifyFixture *fixture, double seconds) {
	Uint64 next;
	view_update(&fixture->root, (Uint64)(fixture->time * SDL_NS_PER_SECOND), &next);
	fixture->time += seconds;
	view_update(&fixture->root, (Uint64)(fixture->time * SDL_NS_PER_SECOND), &next);
}

// 期望的数值都由 NSScrollView 得到。
static void test_magnify_gesture(void) {
	MagnifyFixture fixture;
	create_magnified(&fixture);
	ScrollView *scroll = &fixture.scroll;

	// 指针下面的内容不动。
	scroll_view_scroll_to(scroll, 120, 60);
	pinch_step(&fixture, TOUCHPAD_PHASE_BEGAN, 0);
	pinch_step(&fixture, TOUCHPAD_PHASE_CHANGED, 0.25f);
	assert(shows(&fixture, 1.25f, 140, 80) && fixture.changes == 1);
	pinch_step(&fixture, TOUCHPAD_PHASE_CHANGED, 0.25f);
	assert(shows(&fixture, 1.5625f, 156, 96));
	pinch_step(&fixture, TOUCHPAD_PHASE_ENDED, 0);
	assert(shows(&fixture, 1.5625f, 156, 96) && !scroll->magnification.animating && !scroll->magnification.live);

	// 超过最大和最小之后变慢，松手后弹回。
	const float limits[2][4] = {{3.8f, 0.1f, 3.819f, 3.8381f}, {0.27f, -0.1f, 0.2686f, 0.2673f}};
	for (int i = 0; i < 2; i++) {
		scroll_view_set_magnification(scroll, limits[i][0], (SDL_FPoint){0, 0}, false);
		pinch_step(&fixture, TOUCHPAD_PHASE_BEGAN, 0);
		pinch_step(&fixture, TOUCHPAD_PHASE_CHANGED, limits[i][1]);
		assert(is_close(scroll_view_get_magnification(scroll), limits[i][2], 0.0002f));
		pinch_step(&fixture, TOUCHPAD_PHASE_CHANGED, limits[i][1]);
		assert(is_close(scroll_view_get_magnification(scroll), limits[i][3], 0.0002f));
		for (int step = 0; step < 40; step++) pinch_step(&fixture, TOUCHPAD_PHASE_CHANGED, limits[i][1]);
		float limit = i ? 0.25f : 4, value = scroll_view_get_magnification(scroll);
		assert(i ? value < limit : value > limit);
		pinch_step(&fixture, TOUCHPAD_PHASE_ENDED, 0);
		wait_seconds(&fixture, 0.1);
		float halfway = scroll_view_get_magnification(scroll);
		assert(i ? halfway > value && halfway < limit : halfway < value && halfway > limit);
		wait_seconds(&fixture, 0.2);
		assert(scroll_view_get_magnification(scroll) == limit && !scroll->magnification.animating);
	}

	// 越过 1 倍时变慢，在附近松手时停在 1 倍。
	const float crossings[][4] = {{0.97f, 0.01f, 24, 1.0099f}, {1.02f, -0.01f, 24, 0.9983f}};
	for (int i = 0; i < 2; i++) {
		scroll_view_set_magnification(scroll, crossings[i][0], (SDL_FPoint){0, 0}, false);
		pinch_step(&fixture, TOUCHPAD_PHASE_BEGAN, 0);
		for (int step = 0; step < (int)crossings[i][2]; step++) pinch_step(&fixture, TOUCHPAD_PHASE_CHANGED, crossings[i][1]);
		assert(is_close(scroll_view_get_magnification(scroll), crossings[i][3], 0.0002f));
		pinch_step(&fixture, TOUCHPAD_PHASE_ENDED, 0);
		wait_seconds(&fixture, 0.3);
		assert(scroll_view_get_magnification(scroll) == 1);
	}
	scroll_view_set_magnification(scroll, 0.9f, (SDL_FPoint){0, 0}, false);
	pinch_step(&fixture, TOUCHPAD_PHASE_BEGAN, 0);
	pinch_step(&fixture, TOUCHPAD_PHASE_CHANGED, 0.2f); // 很快时直接越过
	assert(is_close(scroll_view_get_magnification(scroll), 1.08f, 0.0002f));
	pinch_step(&fixture, TOUCHPAD_PHASE_CANCELLED, 0);
	assert(is_close(scroll_view_get_magnification(scroll), 1.08f, 0.0002f) && !scroll->magnification.live);

	// 两指轻点两下。
	const float toggles[][2] = {{1, 1.5f}, {1.5f, 1}, {0.4f, 1}, {4, 1}};
	for (int i = 0; i < 4; i++) {
		scroll_view_set_magnification(scroll, toggles[i][0], (SDL_FPoint){0, 0}, false);
		scroll_view_scroll_to(scroll, 120, 60);
		view_send_touchpad(&fixture.root, &(TouchpadGesture){.type = TOUCHPAD_SMART_MAGNIFY, .phase = TOUCHPAD_PHASE_ENDED, .x = 100, .y = 100});
		wait_seconds(&fixture, 0.1);
		assert(scroll->magnification.animating);
		if (i == 0) {
			SDL_FPoint origin = scroll_view_get_offset(scroll);
			float value = scroll_view_get_magnification(scroll);
			assert(value > 1.2f && value < 1.45f && is_close(origin.x + 100 / value, 220, 0.01f) && is_close(origin.y + 100 / value, 160, 0.01f));
		}
		wait_seconds(&fixture, 0.2);
		assert(scroll_view_get_magnification(scroll) == toggles[i][1]);
		if (i == 0) assert(shows(&fixture, 1.5f, 153.33f, 93.33f));
	}
	scroll->max_magnification = 1.2f;
	view_send_touchpad(&fixture.root, &(TouchpadGesture){.type = TOUCHPAD_SMART_MAGNIFY, .phase = TOUCHPAD_PHASE_ENDED, .x = 100, .y = 100});
	wait_seconds(&fixture, 0.3);
	assert(scroll_view_get_magnification(scroll) == 1.2f);

	// 没有开启时不响应。
	scroll->allows_magnification = false;
	pinch_step(&fixture, TOUCHPAD_PHASE_BEGAN, 0);
	pinch_step(&fixture, TOUCHPAD_PHASE_CHANGED, 0.5f);
	pinch_step(&fixture, TOUCHPAD_PHASE_ENDED, 0);
	assert(scroll_view_get_magnification(scroll) == 1.2f);
	view_destroy(&fixture.root);
	printf("PASS: %s\n", __func__);
}

static void test_magnify_position(void) {
	MagnifyFixture fixture;
	create_magnified(&fixture);
	ScrollView *scroll = &fixture.scroll;
	View *root = &fixture.root, *box = &fixture.box;

	// 期望的数值由 setMagnification:centeredAtPoint: 和 magnifyToFitRect: 得到，后者会对齐到像素，相差不到 1。
	scroll_view_scroll_to(scroll, 120, 60);
	scroll_view_set_magnification(scroll, 1.25f, (SDL_FPoint){500, 80}, false);
	assert(shows(&fixture, 1.25f, 196, 64));
	scroll_view_set_magnification(scroll, 9, (SDL_FPoint){500, 80}, false);
	assert(scroll_view_get_magnification(scroll) == 4);
	scroll_view_magnify_to_fit(scroll, (SDL_FRect){300, 200, 100, 50}, false);
	assert(shows(&fixture, 4, 300, 187.5f));
	scroll_view_magnify_to_fit(scroll, (SDL_FRect){0, 0, 800, 600}, false);
	assert(shows(&fixture, 0.5f, 0, 0));
	scroll_view_magnify_to_fit(scroll, (SDL_FRect){0, 0, 200, 600}, true);
	wait_seconds(&fixture, 0.3);
	assert(shows(&fixture, 0.5f, 0, 0));

	// 缩小时不露出内容以外的部分，放得下时从左上角显示。
	scroll_view_set_magnification(scroll, 1, (SDL_FPoint){0, 0}, false);
	scroll_view_scroll_to(scroll, 300, 200);
	const float shrinking[][3] = {{0.85f, 282.35f, 182.35f}, {0.7225f, 246.37f, 161.59f}, {0.6141f, 148.66f, 111.49f}, {0.45f, 0, 0}, {0.3f, 0, 0}};
	for (int i = 0; i < 5; i++) {
		scroll_view_set_magnification(scroll, shrinking[i][0], (SDL_FPoint){400, 300}, false);
		SDL_FPoint origin = scroll_view_get_offset(scroll);
		assert(is_close(origin.x, shrinking[i][1], 0.1f) && is_close(origin.y, shrinking[i][2], 0.1f));
	}

	// 点击和坐标换算。
	scroll_view_set_magnification(scroll, 2, (SDL_FPoint){0, 0}, false);
	scroll_view_scroll_to(scroll, 150, 100);
	assert(shows(&fixture, 2, 150, 100));
	SDL_FPoint corner = view_convert_to_root(box, (SDL_FPoint){200, 150}), back = view_convert_from_root(box, corner);
	assert(corner.x == 100 && corner.y == 100 && back.x == 200 && back.y == 150);
	assert(view_hit_test(root, (SDL_FPoint){179, 139}) == box && view_hit_test(root, (SDL_FPoint){181, 139}) == &fixture.document);
	assert(view_hit_test(root, (SDL_FPoint){99, 101}) == &fixture.document);

	// 滚动的距离为屏幕上的距离，可以滚动到内容的末尾。
	view_send_scroll(root, &(ScrollGesture){.phase = SCROLL_PHASE_WHEEL, .x = 50, .y = 50, .dy = 30, .time = 1});
	assert(shows(&fixture, 2, 150, 115));
	view_send_scroll(root, &(ScrollGesture){.phase = SCROLL_PHASE_WHEEL, .x = 50, .y = 50, .dy = 9999, .time = 2});
	assert(shows(&fixture, 2, 150, 450));
	float start, length;
	scroll_view_get_bar(scroll, true, &start, &length);
	assert(length > 60 && length < 80); // 只看得见四分之一

	// 露出子视图，外层使用缩放之后的位置。
	view_scroll_rect_to_visible(box, (SDL_FRect){200, 150, 40, 20});
	for (int i = 0; i < 90; i++) wait_seconds(&fixture, 0.01);
	SDL_FPoint shown = view_convert_to_root(box, (SDL_FPoint){200, 150});
	assert(is_close(shown.y, 8, 0.1f) && shown.x >= 8 && shown.x <= 312);

	// 重新布局之后倍数和位置不变。
	SDL_FPoint before = scroll_view_get_offset(scroll);
	view_layout(root);
	assert(shows(&fixture, 2, before.x, before.y) && scroll->y.content == 1200);

	// 只允许纵向滚动时，放大之后也能横向滚动，恢复后回到开头。
	scroll->horizontal = false;
	scroll_view_set_magnification(scroll, 2, (SDL_FPoint){0, 0}, false);
	scroll_view_scroll_to(scroll, 40, 0);
	assert(scroll_view_get_offset(scroll).x == 40);

	// 正在缩放时不滚动。
	pinch_step(&fixture, TOUCHPAD_PHASE_BEGAN, 0);
	before = scroll_view_get_offset(scroll);
	view_send_scroll(root, &(ScrollGesture){.phase = SCROLL_PHASE_WHEEL, .x = 50, .y = 50, .dy = 30, .time = 3});
	assert(shows(&fixture, 2, before.x, before.y));
	pinch_step(&fixture, TOUCHPAD_PHASE_ENDED, 0);
	view_send_scroll(root, &(ScrollGesture){.phase = SCROLL_PHASE_WHEEL, .x = 50, .y = 50, .dy = 30, .time = 4});
	assert(shows(&fixture, 2, before.x, before.y + 15));
	view_destroy(root);

	// 只创建看得见的行，不能放大。
	View window;
	TableView table;
	view_init(&window);
	table_view_init(&table);
	table.scroll.allows_magnification = true;
	table.base.sizing_rule_horizontal = table.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	table.base.width = table.base.height = 200;
	view_add_subview(&window, &table.base);
	view_layout(&window);
	send_pinch(&window, false, TOUCHPAD_PHASE_BEGAN, 50, 50, 0);
	send_pinch(&window, false, TOUCHPAD_PHASE_CHANGED, 50, 50, 0.5f);
	send_pinch(&window, false, TOUCHPAD_PHASE_ENDED, 50, 50, 0);
	scroll_view_set_magnification(&table.scroll, 2, (SDL_FPoint){0, 0}, false);
	assert(scroll_view_get_magnification(&table.scroll) == 1);
	view_destroy(&window);
	printf("PASS: %s\n", __func__);
}

static int count_different_pixels(const SDL_Surface *a, const SDL_Surface *b) {
	assert(a->w == b->w && a->h == b->h);
	int count = 0;
	for (int y = 0; y < a->h; y++) {
		for (int x = 0; x < a->w; x++) {
			SDL_FColor one = get_pixel(a, x, y), other = get_pixel(b, x, y);
			count += one.r != other.r || one.g != other.g || one.b != other.b || one.a != other.a;
		}
	}
	return count;
}

// 停下之后与直接按这个倍数画的完全相同，不是把画面拉大。
static void test_magnify_drawing(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	MagnifyFixture fixture;
	create_magnified(&fixture);
	ScrollView *scroll = &fixture.scroll;
	scroll->shows_bars = false;
	fixture.root.background = background_color((SDL_Color){255, 255, 255, 255});
	fixture.document.background = background_color((SDL_Color){0, 0, 255, 255});
	fixture.box.background = background_color((SDL_Color){255, 0, 0, 255});
	Label label;
	label_init(&label, "放大 Text");
	label.text_color = (SDL_Color){255, 255, 255, 255};
	view_add_subview(&fixture.document, &label.base);
	view_layout(&fixture.root);

	scroll_view_scroll_to(scroll, 200, 150);
	SDL_Surface *expected = view_cache_display_in_rect(&fixture.root, (SDL_FRect){0, 0, 200, 150}, r, 2);
	scroll_view_set_magnification(scroll, 2, (SDL_FPoint){200, 150}, false);
	SDL_Surface *drawn = view_cache_display(&fixture.root, r, 1);
	assert(expected && drawn && count_different_pixels(expected, drawn) <= 4); // 方块的四个角落在奇数像素上时略微透明
	assert(pixel_is(drawn, 79, 20, 255, 0, 0, 255) && pixel_is(drawn, 81, 20, 0, 0, 255, 255));
	SDL_DestroySurface(drawn);

	// 缩放途中位置也相同，只是文字略微模糊。
	pinch_step(&fixture, TOUCHPAD_PHASE_BEGAN, 0);
	assert(scroll->magnification.live);
	drawn = view_cache_display(&fixture.root, r, 1);
	assert(drawn && pixel_is(drawn, 79, 20, 255, 0, 0, 255) && pixel_is(drawn, 81, 20, 0, 0, 255, 255));
	pinch_step(&fixture, TOUCHPAD_PHASE_ENDED, 0);
	SDL_DestroySurface(drawn);

	// 滚动到很远的地方，以及内容比窗口小时。
	scroll_view_scroll_to(scroll, 600, 450);
	drawn = view_cache_display(&fixture.root, r, 1);
	assert(drawn && pixel_is(drawn, 0, 0, 0, 0, 255, 255) && pixel_is(drawn, 390, 290, 0, 0, 255, 255));
	SDL_DestroySurface(drawn);
	scroll_view_set_magnification(scroll, 0.25f, (SDL_FPoint){0, 0}, false);
	drawn = view_cache_display(&fixture.root, r, 1);
	assert(drawn && pixel_is(drawn, 198, 148, 0, 0, 255, 255) && pixel_is(drawn, 201, 100, 255, 255, 255, 255) && pixel_is(drawn, 55, 40, 255, 0, 0, 255));
	SDL_DestroySurface(drawn);

	// 恢复之后与没有放大过相同。
	scroll_view_set_magnification(scroll, 1, (SDL_FPoint){0, 0}, false);
	scroll_view_scroll_to(scroll, 200, 150);
	drawn = view_cache_display_in_rect(&fixture.root, (SDL_FRect){0, 0, 200, 150}, r, 2);
	assert(drawn && same_pixels(expected, drawn));
	SDL_DestroySurface(drawn);
	SDL_DestroySurface(expected);
	view_destroy(&fixture.root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

static SDL_Rect find_text(const SDL_Surface *surface) {
	int left = surface->w, top = surface->h, right = 0, bottom = 0;
	for (int y = 0; y < surface->h; y++) {
		for (int x = 0; x < surface->w; x++) {
			if (get_pixel(surface, x, y).a < 0.5f) continue;
			left = SDL_min(left, x);
			top = SDL_min(top, y);
			right = SDL_max(right, x + 1);
			bottom = SDL_max(bottom, y + 1);
		}
	}
	return (SDL_Rect){left, top, right - left, bottom - top};
}

// 字形比图集还大时按较小的尺寸生成再放大，位置和大小不变。
static void test_huge_text(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	Label label;
	label_init(&label, "字g");
	label_set_font(&label, 100, FONT_WEIGHT_BOLD);
	label.text_color = (SDL_Color){255, 0, 0, 255};
	view_layout(&label.base);
	SDL_Surface *small = view_cache_display(&label.base, r, 5), *huge = view_cache_display(&label.base, r, 15);
	assert(small && huge);
	SDL_Rect expected = find_text(small), drawn = find_text(huge);
	assert(expected.w > 300 && expected.h > 400);
	assert(SDL_abs(drawn.x - expected.x * 3) <= 6 && SDL_abs(drawn.y - expected.y * 3) <= 6);
	assert(SDL_abs(drawn.w - expected.w * 3) <= 9 && SDL_abs(drawn.h - expected.h * 3) <= 9);
	SDL_DestroySurface(small);
	SDL_DestroySurface(huge);
	view_destroy(&label.base);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}
