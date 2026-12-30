#pragma once
#include "Controls/GridView.h"
#include "Controls/Label.h"
#include "Controls/Menu.h"
#include "Graphics/Renderer.h"
#include "test_menu.h"
#include "test_view_draw.h"
#include <assert.h>
#include <stdio.h>

// MARK: ---布局---
static bool is_grid_frame(const GridSectionLayout *layout, int item, float x, float y, float w, float h) {
	SDL_FRect frame = grid_layout_get_slot(layout, item).frame;
	bool same = is_close(frame.x, x, 0.02f) && is_close(frame.y, y, 0.02f) && is_close(frame.w, w, 0.02f) && is_close(frame.h, h, 0.02f);
	if (!same) printf("item %d: %.2f %.2f %.2f %.2f\n", item, (double)frame.x, (double)frame.y, (double)frame.w, (double)frame.h);
	return same;
}

// 以下位置与 NSCollectionViewCompositionalLayout 的结果相同。
static void test_grid_layout(void) {
	GridSectionLayout layout = {0};
	const Size container = {300, 400};

	// 三个 1/3 正好放满一行。
	static const GridItem third = {.width = GRID_FRACTIONAL_WIDTH(1 / 3.0f), .height = GRID_FRACTIONAL_HEIGHT(1)};
	static const GridGroup row = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(60), .axis = AXIS_HORIZONTAL, .subitems = {&third}};
	const GridSection thirds = {.group = &row};
	assert(grid_layout_init(&layout, &thirds, 7, container, false) && layout.uniform && layout.capacity == 3 && layout.group_count == 3 && layout.height == 180);
	assert(is_grid_frame(&layout, 4, 100, 60, 100, 60) && is_grid_frame(&layout, 6, 0, 120, 100, 60));

	// 各种边距、标题和页脚。标题在 content_insets 以外。
	static const GridItem half = {.width = GRID_FRACTIONAL_WIDTH(0.5f), .height = GRID_FRACTIONAL_HEIGHT(1), .content_insets = {.top = 2, .left = 3, .bottom = 4, .right = 5}};
	static const GridGroup inset_row = {
		.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(60), .axis = AXIS_HORIZONTAL, .subitems = {&half},
		.content_insets = {.top = 6, .left = 7, .bottom = 8, .right = 9}
	};
	const GridSection inset = {
		.group = &inset_row, .inter_group_spacing = 5, .content_insets = {.top = 10, .left = 11, .bottom = 12, .right = 13},
		.header.height = GRID_ABSOLUTE(30), .footer.height = GRID_ABSOLUTE(20), .has_background = true
	};
	grid_layout_init(&layout, &inset, 4, container, false);
	assert(layout.height == 197 && layout.header.x == 11 && layout.header.w == 276 && layout.footer.y == 177 && layout.background.w == 300 && layout.background.h == 197);
	assert(is_grid_frame(&layout, 0, 21, 48, 122, 40) && is_grid_frame(&layout, 3, 151, 113, 122, 40));

	// 嵌套：左边一个大的，右边两个小的。
	static const GridItem large = {.width = GRID_FRACTIONAL_WIDTH(0.5f), .height = GRID_FRACTIONAL_HEIGHT(1)};
	static const GridItem small = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_HEIGHT(0.5f)};
	static const GridGroup pair = {.width = GRID_FRACTIONAL_WIDTH(0.5f), .height = GRID_FRACTIONAL_HEIGHT(1), .axis = AXIS_VERTICAL, .subitems = {&small}};
	static const GridGroup mosaic = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_WIDTH(0.5f), .axis = AXIS_HORIZONTAL, .subitems = {&large, &pair}};
	const GridSection mosaics = {.group = &mosaic};
	grid_layout_init(&layout, &mosaics, 8, (Size){400, 400}, false);
	assert(layout.capacity == 3 && layout.height == 600);
	assert(is_grid_frame(&layout, 3, 0, 200, 200, 200) && is_grid_frame(&layout, 5, 200, 300, 200, 100) && is_grid_frame(&layout, 7, 200, 400, 200, 100));

	// 固定间距、弹性间距，以及平分为 3 份。平分时宽高使用同样的比例仍是正方形。
	static const GridItem fixed = {.width = GRID_ABSOLUTE(90), .height = GRID_FRACTIONAL_HEIGHT(1)};
	GridGroup spaced = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(60), .axis = AXIS_HORIZONTAL, .subitems = {&fixed}, .interitem_spacing.value = 10};
	const GridSection spaces = {.group = &spaced};
	grid_layout_init(&layout, &spaces, 5, container, false);
	assert(is_grid_frame(&layout, 2, 200, 0, 90, 60) && is_grid_frame(&layout, 3, 0, 60, 90, 60));
	spaced.interitem_spacing.flexible = true;
	grid_layout_init(&layout, &spaces, 5, container, false);
	assert(is_grid_frame(&layout, 2, 210, 0, 90, 60) && is_grid_frame(&layout, 4, 105, 60, 90, 60));
	static const GridItem square = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_WIDTH(1 / 3.0f)};
	const GridGroup shared = {
		.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ESTIMATED(100), .axis = AXIS_HORIZONTAL, .subitems = {&square}, .count = 3, .interitem_spacing.value = 10
	};
	const GridSection squares = {.group = &shared, .inter_group_spacing = 10};
	grid_layout_init(&layout, &squares, 5, container, false);
	assert(is_grid_frame(&layout, 1, 103.333f, 0, 93.333f, 93.333f) && is_grid_frame(&layout, 4, 103.333f, 103.333f, 93.333f, 93.333f));

	// 居中：一行只放得下两个时，两侧留出相同的空白。
	static const GridItem centered = {
		.width = GRID_ABSOLUTE(100), .height = GRID_ABSOLUTE(20),
		.edge_spacing = {.top.flexible = true, .bottom.flexible = true, .left = {.value = 10, .flexible = true}, .right = {.value = 10, .flexible = true}}
	};
	static const GridGroup centers = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(60), .axis = AXIS_HORIZONTAL, .subitems = {&centered}};
	const GridSection center = {.group = &centers};
	grid_layout_init(&layout, &center, 3, container, false);
	assert(is_grid_frame(&layout, 0, 25, 20, 100, 20) && is_grid_frame(&layout, 1, 175, 20, 100, 20) && is_grid_frame(&layout, 2, 25, 80, 100, 20));

	// 描述有误或者没有项。
	const GridSection broken = {0};
	assert(!grid_layout_init(&layout, &broken, 5, container, false) && layout.count == 0 && layout.height == 0);
	assert(grid_layout_init(&layout, &inset, 0, container, false) && layout.height == 72);
	grid_layout_deinit(&layout);
	printf("PASS: %s\n", __func__);
}

// 大小由内容决定：标签依次排列，放不下时换行。
static void test_grid_layout_estimated(void) {
	static const GridItem tag = {.width = GRID_ESTIMATED(60), .height = GRID_ESTIMATED(30)};
	static const GridGroup line = {
		.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ESTIMATED(30), .axis = AXIS_HORIZONTAL, .subitems = {&tag}, .interitem_spacing.value = 8
	};
	const GridSection tags = {.group = &line, .inter_group_spacing = 6};
	GridSectionLayout layout = {0};
	grid_layout_init(&layout, &tags, 9, (Size){300, 400}, false);
	assert(!layout.uniform && layout.group_count == 3 && is_grid_frame(&layout, 8, 0, 72, 60, 30));
	for (int i = 0; i < 9; i++) grid_layout_set_size(&layout, i, (Size){(float)(30 + i * 53 % 90), (float)(20 + i * 37 % 60)});
	assert(grid_layout_needs_update(&layout) && grid_layout_update(&layout) && !grid_layout_needs_update(&layout));
	assert(is_grid_frame(&layout, 3, 183, 0, 99, 71) && is_grid_frame(&layout, 4, 0, 77, 62, 48) && is_grid_frame(&layout, 8, 49, 145, 94, 76) && layout.height == 221);

	// 随机改变大小、增删，每次都与从头计算的结果相同。
	Uint64 seed = 3;
	for (int round = 0; round < 400; round++) {
		int count = layout.count, item = count ? (int)SDL_rand_r(&seed, count) : 0;
		int kind = (int)SDL_rand_r(&seed, 8);
		if (kind == 0) grid_layout_change(&layout, item, 0, 1 + (int)SDL_rand_r(&seed, 20));
		else if (kind == 1) grid_layout_change(&layout, item, (int)SDL_rand_r(&seed, count - item + 1), (int)SDL_rand_r(&seed, 3));
		else for (int i = 0; i < 3 && count; i++) grid_layout_set_size(&layout, (int)SDL_rand_r(&seed, count), (Size){(float)(10 + SDL_rand_r(&seed, 320)), (float)(10 + SDL_rand_r(&seed, 60))});
		grid_layout_update(&layout);
		GridSectionLayout fresh = {0};
		grid_layout_init(&fresh, &tags, layout.count, (Size){300, 400}, false);
		for (int i = 0; i < layout.count; i++) {
			if (layout.sizes[i].width >= 0) grid_layout_set_size(&fresh, i, layout.sizes[i]);
		}
		grid_layout_update(&fresh);
		assert(fresh.group_count == layout.group_count && SDL_fabs(fresh.height - layout.height) < 0.05);
		for (int i = 0; i < layout.count; i++) {
			SDL_FRect frame = grid_layout_get_slot(&fresh, i).frame;
			if (!is_grid_frame(&layout, i, frame.x, frame.y, frame.w, frame.h)) assert(false);
			int first, last;
			grid_layout_find_items(&layout, (double)frame.y + 0.01, (double)frame.y + 0.01, 0, &first, &last);
			assert(i >= first && i <= last);
		}
		grid_layout_deinit(&fresh);
	}
	grid_layout_deinit(&layout);
	printf("PASS: %s\n", __func__);
}

// MARK: ---网格---
typedef struct GridStage {
	GridView grid;
	int counts[4], section_count;
	int created, requested;
	const GridSection *layouts[4];
	const float *heights;
	int select_count;
	Renderer renderer;
} GridStage;

static int SDLCALL stage_section_count(GridView *grid) {
	return ((GridStage *)grid->userdata)->section_count;
}

static int SDLCALL stage_item_count(GridView *grid, int section) {
	return ((GridStage *)grid->userdata)->counts[section];
}

static const GridSection *SDLCALL stage_layout(GridView *grid, int section, Size container) {
	(void)container;
	return ((GridStage *)grid->userdata)->layouts[section];
}

static View *SDLCALL stage_grid_cell(GridView *grid, GridPath path) {
	GridStage *stage = grid->userdata;
	stage->requested++;
	View *cell = grid_view_dequeue(grid, "cell");
	if (!cell) {
		cell = view_create();
		stage->created++;
	}
	cell->background = background_color((SDL_Color){(Uint8)(path.section + 1), (Uint8)(path.item >> 8), (Uint8)path.item, 255});
	if (stage->heights) cell->min_height = stage->heights[path.item];
	return cell;
}

static View *SDLCALL stage_boundary(GridView *grid, int section) {
	View *view = grid_view_dequeue(grid, "boundary");
	if (!view) view = view_create();
	view->background = background_color((SDL_Color){200, (Uint8)section, 0, 255});
	return view;
}

static void SDLCALL stage_grid_select(GridView *grid, GridPath path) {
	(void)path;
	((GridStage *)grid->userdata)->select_count++;
}

static void grid_stage_init(GridStage *stage, const GridSection *layout, int count) {
	*stage = (GridStage){.section_count = 1, .counts = {count, count, count, count}, .layouts = {layout, layout, layout, layout}};
	GridView *grid = &stage->grid;
	grid_view_init(grid);
	View *base = &grid->base;
	base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_FIXED;
	base->width = 300;
	base->height = 200;
	grid->userdata = stage;
	grid->section_count = stage_section_count;
	grid->item_count = stage_item_count;
	grid->layout_for_section = stage_layout;
	grid->cell_for_item = stage_grid_cell;
	grid->header_for_section = grid->footer_for_section = grid->background_for_section = stage_boundary;
	grid->on_select = stage_grid_select;
	grid->selected_color.a = 0;
	grid->scroll.shows_bars = false;
	view_layout(base);
}

static void grid_stage_draw(GridStage *stage) {
	bool ok = view_prepare_draw(&stage->grid.base, &stage->renderer);
	assert(ok);
}

static void grid_stage_destroy(GridStage *stage) {
	view_destroy(&stage->grid.base);
	renderer_deinit(&stage->renderer);
}

// 画出来的内容与直接按布局计算的相同，没有多也没有少。
static bool matches_layout(GridStage *stage) {
	GridView *grid = &stage->grid;
	const Renderer *r = &stage->renderer;
	SDL_FPoint offset = scroll_view_get_offset(&grid->scroll);
	int expected = 0, drawn = 0;
	for (int s = 0; s < grid->count; s++) {
		for (int i = 0; i < stage->counts[s]; i++) {
			SDL_FRect frame = grid_view_get_item_frame(grid, GRID_PATH(s, i));
			frame.y -= offset.y;
			if (frame.y >= 200 || frame.y + frame.h <= 0 || frame.x >= 300 || frame.w <= 0 || frame.h <= 0) continue;
			expected++;
			bool found = false;
			for (Uint32 k = 0; k < r->view_count && !found; k++) {
				const float *color = r->views[k].color, *rect = r->views[k].rect;
				found = SDL_lroundf(color[0] * 255) == s + 1 && SDL_lroundf(color[1] * 255) == i >> 8 && SDL_lroundf(color[2] * 255) == (i & 255) &&
					is_close(rect[0], frame.x, 0.6f) && is_close(rect[1], frame.y, 0.6f) && is_close(rect[2], frame.w, 0.6f) && is_close(rect[3], frame.h, 0.6f);
			}
			if (!found) {
				printf("missing %d-%d at %.1f %.1f %.1f %.1f\n", s, i, (double)frame.x, (double)frame.y, (double)frame.w, (double)frame.h);
				return false;
			}
		}
	}
	for (Uint32 k = 0; k < r->view_count; k++) drawn += SDL_lroundf(r->views[k].color[0] * 255) < 10 && r->views[k].rect[1] + r->views[k].rect[3] > 0 && r->views[k].rect[1] < 200;
	if (drawn != expected) printf("drawn %d expected %d\n", drawn, expected);
	return drawn == expected;
}

static const GridItem grid_third = {.width = GRID_FRACTIONAL_WIDTH(1 / 3.0f), .height = GRID_FRACTIONAL_HEIGHT(1)};
static const GridGroup grid_row = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(50), .axis = AXIS_HORIZONTAL, .subitems = {&grid_third}};
static const GridSection grid_plain = {.group = &grid_row};

static void test_grid_reuse(void) {
	GridStage stage;
	grid_stage_init(&stage, &grid_plain, 60000);
	GridView *grid = &stage.grid;
	assert(grid->scroll.y.content == 1000000 && !stage.created);
	grid_stage_draw(&stage);
	assert(matches_layout(&stage) && stage.created <= 18);
	int created = stage.created, requested = stage.requested;
	grid_stage_draw(&stage);
	assert(stage.requested == requested && !view_layout_if_needed(&grid->base));
	for (int i = 1; i <= 500; i++) {
		scroll_view_scroll_to(&grid->scroll, 0, (float)i * 17);
		grid_stage_draw(&stage);
		assert(matches_layout(&stage));
	}
	assert(stage.created <= created + 3);
	grid_view_scroll_to_item(grid, GRID_PATH(0, 59999));
	grid_stage_draw(&stage);
	assert(matches_layout(&stage) && grid->scroll.y.position == 1000000 - 200);
	View *cell = grid_view_get_cell(grid, GRID_PATH(0, 59998));
	GridPath path = grid_view_get_path(grid, cell);
	assert(cell && path.section == 0 && path.item == 59998 && !grid_view_get_cell(grid, GRID_PATH(0, 5)));
	assert(grid_view_get_path(grid, &grid->base).item == -1);

	// 项数变少后，停在新的末尾。
	stage.counts[0] = 10;
	grid_view_reload(grid);
	view_layout(&grid->base);
	grid_stage_draw(&stage);
	assert(matches_layout(&stage) && grid->scroll.y.position == 0);
	grid_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 多个分区，标题停在顶部、页脚停在底部。
static void test_grid_sections(void) {
	static const GridSection pinned = {
		.group = &grid_row, .content_insets = {.top = 10, .bottom = 10}, .has_background = true,
		.header = {.height = GRID_ABSOLUTE(20), .pins_to_visible_bounds = true}, .footer = {.height = GRID_ABSOLUTE(16), .pins_to_visible_bounds = true}
	};
	GridStage stage;
	grid_stage_init(&stage, &pinned, 9);
	GridView *grid = &stage.grid;
	stage.section_count = 3;
	stage.counts[1] = 0;
	grid->base.spacing = 5;
	grid_view_reload(grid);
	view_layout(&grid->base);
	const double full = 20 + 10 + 150 + 10 + 16, empty = 20 + 20 + 16;
	assert(is_close((float)grid->content_height, (float)(full * 2 + empty + 10), 0.01f));
	grid_stage_draw(&stage);
	assert(matches_layout(&stage));
	const View *header = NULL, *footer = NULL, *background = grid->base.first_child;
	for (const View *child = grid->base.first_child; child; child = child->next_sibling) {
		if (child->omitted) continue;
		if (child->height == 20 && child->y == 0) header = child;
		if (child->height == 16 && child->y == (float)full - 16) footer = child;
	}
	assert(header && footer && background->height == (float)full && header->shift.y == 0 && footer->shift.y == 200 - (float)full);
	assert(footer == grid->base.last_child || footer->next_sibling->omitted); // 停住时画在最上面
	scroll_view_scroll_to(&grid->scroll, 0, 100);
	grid_stage_draw(&stage);
	assert(header->shift.y == 100 && footer->shift.y == 0 && matches_layout(&stage));
	scroll_view_scroll_to(&grid->scroll, 0, 190); // 被分区的末尾推走
	grid_stage_draw(&stage);
	assert(header->shift.y == (float)full - 36);

	// 点在停住的标题上，不会选中下面的项。
	scroll_view_scroll_to(&grid->scroll, 0, 40);
	grid_stage_draw(&stage);
	click_at(&grid->base, 50, 10);
	assert(grid->selected_path.item == -1 && !stage.select_count);
	click_at(&grid->base, 50, 30);
	assert(grid->selected_path.item == 0 && stage.select_count == 1);
	grid_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 高度由内容决定，与逐个排列的结果相同，向上滚动时看到的内容不跳动。
static void test_grid_self_sizing(void) {
	enum { COUNT = 300 };
	static float heights[COUNT];
	Uint64 seed = 5;
	for (int i = 0; i < COUNT; i++) heights[i] = (float)(20 + SDL_rand_r(&seed, 60));
	static const GridItem item = {.width = GRID_FRACTIONAL_WIDTH(1 / 3.0f), .height = GRID_ESTIMATED(30)};
	static const GridGroup row = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ESTIMATED(30), .axis = AXIS_HORIZONTAL, .subitems = {&item}};
	static const GridSection section = {.group = &row, .inter_group_spacing = 4};
	GridStage stage;
	grid_stage_init(&stage, &section, COUNT);
	GridView *grid = &stage.grid;
	stage.heights = heights;
	grid_stage_draw(&stage);
	assert(matches_layout(&stage));
	for (int i = 0; i < 200; i++) {
		scroll_view_scroll_to(&grid->scroll, 0, scroll_view_get_offset(&grid->scroll).y + 37);
		grid_stage_draw(&stage);
		assert(matches_layout(&stage));
	}
	float total = -4;
	for (int i = 0; i < COUNT; i += 3) total += SDL_max(heights[i], SDL_max(heights[i + 1], heights[i + 2])) + 4;
	assert(is_close((float)grid->content_height, total, 0.5f));

	// 直接跳到末尾，再慢慢向上：每一帧中，两次都看得见的项移动的距离与滚动的相同。
	grid_stage_destroy(&stage);
	grid_stage_init(&stage, &section, COUNT);
	stage.heights = heights;
	grid_view_scroll_to_item(grid, GRID_PATH(0, COUNT - 1));
	grid_stage_draw(&stage);
	assert(matches_layout(&stage));
	for (int i = 0; i < 150; i++) {
		int probe = -1;
		for (int k = COUNT - 1; k >= 0; k--) {
			float y = grid_view_get_item_frame(grid, GRID_PATH(0, k)).y - scroll_view_get_offset(&grid->scroll).y;
			if (grid_view_get_cell(grid, GRID_PATH(0, k)) && y >= 0 && y < 160) probe = k;
		}
		float before = probe >= 0 ? grid_view_get_item_frame(grid, GRID_PATH(0, probe)).y - scroll_view_get_offset(&grid->scroll).y : 0;
		float top = scroll_view_get_offset(&grid->scroll).y;
		if (top < 40) break;
		scroll_view_scroll_to(&grid->scroll, 0, top - 23);
		grid_stage_draw(&stage);
		assert(matches_layout(&stage));
		float after = probe >= 0 ? grid_view_get_item_frame(grid, GRID_PATH(0, probe)).y - scroll_view_get_offset(&grid->scroll).y : 23;
		assert(is_close(after - before, 23, 0.05f));
	}
	grid_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

static const GridItem grid_fill = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_HEIGHT(1)};
static const GridGroup grid_card = {.width = GRID_FRACTIONAL_WIDTH(0.6f), .height = GRID_ABSOLUTE(80), .axis = AXIS_HORIZONTAL, .subitems = {&grid_fill}};

static bool scroll_grid(GridStage *stage, ScrollPhase phase, float x, float y, float dx, float dy, double time) {
	return view_send_scroll(&stage->grid.base, &(ScrollGesture){.phase = phase, .x = x, .y = y, .dx = dx, .dy = dy, .time = time});
}

// 用手指横向滑动 dx 后松手，返回停下的位置。
static double swipe(GridStage *stage, float dx, bool flick) {
	static double time = 10000;
	time += 10;
	scroll_grid(stage, SCROLL_PHASE_BEGAN, 150, 40, 0, 0, time);
	for (int i = 1; i <= 10; i++) scroll_grid(stage, SCROLL_PHASE_CHANGED, 150, 40, dx / 10, 0, time + i * (flick ? 0.008 : 0.09));
	time += flick ? 0.09 : 1.2;
	scroll_grid(stage, SCROLL_PHASE_ENDED, 150, 40, 0, 0, time);
	if (flick) scroll_grid(stage, SCROLL_PHASE_MOMENTUM, 150, 40, dx, 0, time + 0.01); // 系统的惯性不再起作用
	Uint64 next;
	for (int i = 0; i < 200; i++) view_update(&stage->grid.base, (Uint64)((time + i / 60.0) * SDL_NS_PER_SECOND), &next);
	time += 4;
	return grid_view_get_scroll_view(&stage->grid, 0)->x.position;
}

// 横向滚动的分区，以及停下的位置。
static void test_grid_orthogonal(void) {
	GridSection cards = {
		.group = &grid_card, .inter_group_spacing = 10, .content_insets = {.top = 5, .left = 20, .bottom = 5, .right = 20}, .orthogonal_scrolling = GRID_ORTHOGONAL_CONTINUOUS
	};
	GridStage stage;
	grid_stage_init(&stage, &cards, 30);
	stage.section_count = 2;
	stage.layouts[1] = &grid_plain;
	GridView *grid = &stage.grid;
	grid_view_reload(grid);
	view_layout(&grid->base);
	grid_stage_draw(&stage);
	assert(grid_view_get_item_frame(grid, GRID_PATH(1, 0)).y == 90 && stage.created < 30);
	const View *first = grid_view_get_cell(grid, GRID_PATH(0, 0)), *second = grid_view_get_cell(grid, GRID_PATH(0, 1));
	assert(first->x == 20 && first->y == 5 && first->width == 180 && first->height == 80 && second->x == 210 && first->parent != &grid->base);

	// 横向滑动只移动这个分区，纵向滑动移动整体。
	assert(scroll_grid(&stage, SCROLL_PHASE_WHEEL, 100, 40, 200, 0, 1) && grid_view_get_scroll_view(grid, 0)->x.position == 200 && grid->scroll.y.position == 0);
	grid_stage_draw(&stage);
	assert(grid_view_get_cell(grid, GRID_PATH(0, 2)));
	click_at(&grid->base, 100, 40);
	assert(grid->selected_path.section == 0 && grid->selected_path.item == 1); // 200 + 100 在第二张上
	assert(scroll_grid(&stage, SCROLL_PHASE_WHEEL, 100, 40, 0, 300, 2) && grid->scroll.y.position == 300);
	grid_stage_draw(&stage);
	assert(!grid_view_get_scroll_view(grid, 0) && !grid_view_get_cell(grid, GRID_PATH(0, 1)));
	scroll_view_scroll_to(&grid->scroll, 0, 0); // 回来时仍在原来的位置
	grid_stage_draw(&stage);
	assert(grid_view_get_scroll_view(grid, 0)->x.position == 200);

	const double group = 190, limit = 20 + 30 * 190 - 10 + 20 - 300;
	const struct { GridOrthogonalScrolling scrolling; double first, second, back, last; } modes[] = {
		{GRID_ORTHOGONAL_GROUP_PAGING, group, group * 2, group, limit},
		{GRID_ORTHOGONAL_GROUP_PAGING_CENTERED, group - 40, group * 2 - 40, group - 40, limit},
		{GRID_ORTHOGONAL_PAGING, 300, 600, 300, limit}
	};
	for (size_t i = 0; i < SDL_arraysize(modes); i++) {
		cards.orthogonal_scrolling = modes[i].scrolling;
		grid_view_invalidate_layout(grid);
		scroll_view_scroll_to(grid_view_get_scroll_view(grid, 0), 0, 0);
		grid_stage_draw(&stage);
		assert(is_close((float)swipe(&stage, 60, true), (float)modes[i].first, 0.01f)); // 轻轻一滑就到下一页
		assert(is_close((float)swipe(&stage, 60, true), (float)modes[i].second, 0.01f));
		assert(is_close((float)swipe(&stage, 20, false), (float)modes[i].second, 0.01f)); // 移动很少再松手，回到原处
		assert(is_close((float)swipe(&stage, -60, true), (float)modes[i].back, 0.01f));
		grid_view_scroll_to_item(grid, GRID_PATH(0, 29));
		assert(is_close((float)grid_view_get_scroll_view(grid, 0)->x.position, (float)modes[i].last, 0.01f));
		assert(is_close((float)swipe(&stage, 60, true), (float)modes[i].last, 0.01f));
	}
	// 还在滑向下一组时，纵向滑动仍然滚动整体，这一组照常停好。
	cards.orthogonal_scrolling = GRID_ORTHOGONAL_GROUP_PAGING;
	grid_view_invalidate_layout(grid);
	scroll_view_scroll_to(grid_view_get_scroll_view(grid, 0), 0, 0);
	scroll_view_scroll_to(&grid->scroll, 0, 0);
	scroll_grid(&stage, SCROLL_PHASE_BEGAN, 150, 40, 0, 0, 20000);
	scroll_grid(&stage, SCROLL_PHASE_CHANGED, 150, 40, 10, 0, 20000.01);
	scroll_grid(&stage, SCROLL_PHASE_CHANGED, 150, 40, 10, 0, 20000.02);
	scroll_grid(&stage, SCROLL_PHASE_ENDED, 150, 40, 0, 0, 20000.03);
	Uint64 later;
	view_update(&grid->base, (Uint64)(20000.1 * SDL_NS_PER_SECOND), &later);
	double midway = grid_view_get_scroll_view(grid, 0)->x.position;
	assert(midway > 30 && midway < group - 10);
	scroll_grid(&stage, SCROLL_PHASE_BEGAN, 150, 40, 0, 0, 20000.1);
	scroll_grid(&stage, SCROLL_PHASE_CHANGED, 150, 40, 0, 25, 20000.11);
	assert(grid->scroll.y.position == 25);
	scroll_grid(&stage, SCROLL_PHASE_ENDED, 150, 40, 0, 0, 20000.12);
	for (int i = 0; i < 100; i++) view_update(&grid->base, (Uint64)((20000.2 + i / 60.0) * SDL_NS_PER_SECOND), &later);
	assert(is_close((float)grid_view_get_scroll_view(grid, 0)->x.position, (float)group, 0.01f));
	scroll_view_scroll_to(&grid->scroll, 0, 0);
	grid_stage_draw(&stage);

	// 对齐到某一组，但可以一次滑过很多组。
	cards.orthogonal_scrolling = GRID_ORTHOGONAL_CONTINUOUS_GROUP_LEADING_BOUNDARY;
	grid_view_invalidate_layout(grid);
	scroll_view_scroll_to(grid_view_get_scroll_view(grid, 0), 0, 0);
	double stopped = swipe(&stage, 400, true);
	assert(stopped > group * 3 && is_close((float)(stopped / group), SDL_roundf((float)(stopped / group)), 0.001f));

	// 滚轮转一格，停下后到下一组。
	cards.orthogonal_scrolling = GRID_ORTHOGONAL_GROUP_PAGING;
	grid_view_invalidate_layout(grid);
	scroll_view_scroll_to(grid_view_get_scroll_view(grid, 0), 0, 0);
	grid_stage_draw(&stage);
	Uint64 now = SDL_GetTicksNS(), next;
	scroll_grid(&stage, SCROLL_PHASE_WHEEL, 150, 40, 40, 0, (double)now / SDL_NS_PER_SECOND);
	view_update(&grid->base, now, &next);
	assert(next > now && next <= now + SDL_MS_TO_NS(121));
	for (int i = 0; i < 200; i++) view_update(&grid->base, now + (Uint64)i * SDL_NS_PER_SECOND / 60, &next);
	assert(is_close((float)grid_view_get_scroll_view(grid, 0)->x.position, (float)group, 0.01f));

	// 没有显示时也能滚动到其中的项。
	scroll_view_scroll_to(&grid->scroll, 0, 400);
	grid_stage_draw(&stage);
	assert(!grid_view_get_scroll_view(grid, 0));
	grid_view_scroll_to_item(grid, GRID_PATH(0, 10));
	grid_stage_draw(&stage);
	assert(grid->scroll.y.position == 5 && is_close((float)grid_view_get_scroll_view(grid, 0)->x.position, (float)group * 10, 0.01f) && grid_view_get_cell(grid, GRID_PATH(0, 10)));
	grid_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

static void grid_key(GridStage *stage, SDL_Keycode key, SDL_Keymod mod) {
	SDL_Event event = {.type = SDL_EVENT_KEY_DOWN};
	event.key.key = key;
	event.key.mod = mod;
	view_handle_event(&stage->grid.base, &event);
}

static bool is_grid_selected(const GridStage *stage, int section, int item) {
	const GridView *grid = &stage->grid;
	return grid->selected_path.section == section && grid->selected_path.item == item && grid_view_is_selected(grid, grid->selected_path);
}

static void test_grid_select(void) {
	GridStage stage;
	grid_stage_init(&stage, &grid_plain, 8);
	GridView *grid = &stage.grid;
	stage.section_count = 2;
	grid_view_reload(grid);
	view_layout(&grid->base);
	grid_stage_draw(&stage);
	click_at(&grid->base, 150, 25);
	assert(is_grid_selected(&stage, 0, 1) && grid->base.is_first_responder && stage.select_count == 1);
	const struct { SDL_Keycode key; int section, item; } steps[] = {
		{SDLK_RIGHT, 0, 2}, {SDLK_RIGHT, 0, 3}, {SDLK_LEFT, 0, 2}, {SDLK_DOWN, 0, 5}, {SDLK_DOWN, 0, 7}, // 最后一排没有第三个，选择最近的
		{SDLK_DOWN, 1, 1}, {SDLK_UP, 0, 7}, {SDLK_RIGHT, 1, 0}, {SDLK_END, 1, 7}, {SDLK_DOWN, 1, 7}, {SDLK_RIGHT, 1, 7}, {SDLK_HOME, 0, 0}, {SDLK_LEFT, 0, 0},
		{SDLK_PAGEDOWN, 1, 3}, {SDLK_PAGEUP, 0, 0}
	};
	for (size_t i = 0; i < SDL_arraysize(steps); i++) {
		grid_key(&stage, steps[i].key, SDL_KMOD_NONE);
		if (!is_grid_selected(&stage, steps[i].section, steps[i].item)) {
			printf("step %d: %d-%d\n", (int)i, grid->selected_path.section, grid->selected_path.item);
			assert(false);
		}
	}

	// 选择多项，跨越分区。
	grid->allows_multiple_selection = true;
	grid_view_select(grid, GRID_PATH(0, 6));
	grid_key(&stage, SDLK_RIGHT, SDL_KMOD_LSHIFT);
	grid_key(&stage, SDLK_RIGHT, SDL_KMOD_LSHIFT);
	assert(grid_view_get_selected_count(grid) == 3 && grid_view_is_selected(grid, GRID_PATH(1, 0)) && !grid_view_is_selected(grid, GRID_PATH(1, 1)));
	int count = 0;
	for (GridPath path = grid_view_next_selected(grid, GRID_PATH_NONE); path.item >= 0; path = grid_view_next_selected(grid, path)) count++;
	assert(count == 3 && grid_view_set_selected(grid, GRID_PATH(0, 7), false) && grid_view_get_selected_count(grid) == 2);
	assert(grid_view_select_all(grid) && grid_view_get_selected_count(grid) == 16);
	stage.counts[1] = 3;
	grid_view_reload(grid);
	view_layout(&grid->base);
	assert(grid_view_get_selected_count(grid) == 11);

	// 右键菜单针对点击的一项，不改变选择。
	Menu *menu = menu_create();
	menu_add_item(menu, "Open", NULL, 0);
	grid->base.menu = menu;
	scroll_view_scroll_to(&grid->scroll, 0, 0);
	grid_stage_draw(&stage);
	menu_right_click(&grid->base, 250, 60);
	assert(menu->is_open && grid->clicked_path.item == 5 && grid_view_get_selected_count(grid) == 11);
	const View *window = grid->base.last_child;
	assert(window->floating);
	grid_view_reload(grid); // 网格是最外层的视图，重新排列之后菜单仍在最上面
	view_layout(&grid->base);
	view_prepare_draw(&grid->base, &stage.renderer); // 没有字体，画不出菜单
	assert(grid->base.last_child == window && menu->is_open);
	menu_cancel_tracking();
	menu_destroy(menu);
	grid_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

static SDL_FRect get_presented(const GridStage *stage, int item) {
	const Renderer *r = &stage->renderer;
	for (Uint32 k = 0; k < r->view_count; k++) {
		if (SDL_lroundf(r->views[k].color[0] * 255) == 1 && SDL_lroundf(r->views[k].color[2] * 255) == item)
			return (SDL_FRect){r->views[k].rect[0], r->views[k].rect[1], r->views[k].rect[2], r->views[k].rect[3]};
	}
	return (SDL_FRect){-1, -1, -1, -1};
}

// 增删和更换布局时，每一项从原来的位置平滑移动。
static void test_grid_animation(void) {
	static const GridSection two_rows = {.group = &grid_row, .inter_group_spacing = 2};
	GridStage stage;
	grid_stage_init(&stage, &two_rows, 30);
	GridView *grid = &stage.grid;
	View *base = &grid->base;
	Uint64 now = SDL_GetTicksNS() + 1, next; // 0 表示动画还没有开始
	grid_stage_draw(&stage);
	animation_begin(base, ANIMATION_LINEAR(1));
	stage.counts[0] = 28;
	grid_view_remove_items(grid, GRID_PATH(0, 0), 2);
	animation_end();
	view_layout(base);
	grid_stage_draw(&stage);
	view_update(base, now, &next);
	grid_stage_draw(&stage);
	const View *third = grid_view_get_cell(grid, GRID_PATH(0, 0)); // 原来的第三项，颜色仍是 2
	assert(third && third->background.color.b == 2 && third->x == 0 && third->y == 0 && is_close(get_presented(&stage, 2).x, 200, 1));
	view_update(base, now + SDL_NS_PER_SECOND / 2, &next);
	grid_stage_draw(&stage);
	assert(is_close(get_presented(&stage, 2).x, 100, 2) && is_close(get_presented(&stage, 3).x, 50, 2) && is_close(get_presented(&stage, 3).y, 26, 2));
	view_update(base, now + SDL_NS_PER_SECOND * 2, &next);
	grid_stage_draw(&stage);
	view_update(base, now + SDL_NS_PER_SECOND * 3, &next);
	grid_stage_draw(&stage);
	assert(is_close(get_presented(&stage, 2).x, 0, 0.1f));

	// 从三列变为一列。
	static const GridGroup wide = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(40), .axis = AXIS_HORIZONTAL, .subitems = {&grid_fill}};
	static const GridSection list = {.group = &wide};
	now += SDL_NS_PER_SECOND * 4;
	animation_begin(base, ANIMATION_LINEAR(1));
	stage.layouts[0] = &list;
	grid_view_invalidate_layout(grid);
	animation_end();
	grid_stage_draw(&stage);
	view_update(base, now, &next);
	view_update(base, now + SDL_NS_PER_SECOND / 2, &next);
	grid_stage_draw(&stage);
	assert(grid_view_get_cell(grid, GRID_PATH(0, 1))->y == 40 && is_close(get_presented(&stage, 3).y, 20, 2) && is_close(get_presented(&stage, 3).w, 200, 2));
	view_update(base, now + SDL_NS_PER_SECOND * 2, &next);
	grid_stage_draw(&stage);
	view_update(base, now + SDL_NS_PER_SECOND * 3, &next);
	grid_stage_draw(&stage);

	// 选中的项跟着移动，删除后换成没有选中。
	grid_view_select(grid, GRID_PATH(0, 5));
	stage.counts[0]++;
	grid_view_insert_items(grid, GRID_PATH(0, 5), 1);
	assert(grid->selected_path.item == 6 && grid_view_is_selected(grid, GRID_PATH(0, 6)) && !grid_view_is_selected(grid, GRID_PATH(0, 5)));
	stage.counts[0]--;
	grid_view_remove_items(grid, GRID_PATH(0, 6), 1);
	assert(grid->selected_path.item == -1 && !grid_view_get_selected_count(grid));

	// 在看得见的部分以上插入时，看到的内容不动。
	scroll_view_scroll_to(&grid->scroll, 0, 400);
	grid_stage_draw(&stage);
	const View *seen = grid_view_get_cell(grid, GRID_PATH(0, 12));
	float y = seen->y - scroll_view_get_offset(&grid->scroll).y;
	stage.counts[0] += 5;
	grid_view_insert_items(grid, GRID_PATH(0, 3), 5);
	grid_stage_draw(&stage);
	assert(grid_view_get_cell(grid, GRID_PATH(0, 17)) == seen && is_close(seen->y - scroll_view_get_offset(&grid->scroll).y, y, 0.01f));
	grid_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 随机滚动、增删、改变大小和布局，每一步都与布局相同，也没有漏掉的标记。
static void test_grid_random(void) {
	static const GridItem small = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_HEIGHT(0.5f), .content_insets = {2, 2, 2, 2}};
	static const GridItem large = {.width = GRID_FRACTIONAL_WIDTH(0.6f), .height = GRID_FRACTIONAL_HEIGHT(1), .content_insets = {2, 2, 2, 2}};
	static const GridGroup pair = {.width = GRID_FRACTIONAL_WIDTH(0.4f), .height = GRID_FRACTIONAL_HEIGHT(1), .axis = AXIS_VERTICAL, .subitems = {&small}};
	static const GridGroup mosaic = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(90), .axis = AXIS_HORIZONTAL, .subitems = {&large, &pair}};
	static const GridItem sized = {.width = GRID_FRACTIONAL_WIDTH(0.5f), .height = GRID_ESTIMATED(20)};
	static const GridGroup sized_row = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ESTIMATED(20), .axis = AXIS_HORIZONTAL, .subitems = {&sized}};
	static const GridSection sections[] = {
		{.group = &mosaic, .inter_group_spacing = 3, .header = {GRID_ABSOLUTE(18), true}},
		{.group = &sized_row, .inter_group_spacing = 5, .content_insets = {4, 4, 10, 10}, .footer = {GRID_ABSOLUTE(12), true}},
		{.group = &grid_row, .has_background = true}
	};
	static float heights[512];
	Uint64 seed = 11, now = SDL_GetTicksNS() + 1, next;
	for (int i = 0; i < 512; i++) heights[i] = (float)(10 + SDL_rand_r(&seed, 50));
	for (int animated = 0; animated < 2; animated++) {
		GridStage stage;
		grid_stage_init(&stage, &sections[0], 40);
		GridView *grid = &stage.grid;
		stage.section_count = 3;
		stage.heights = heights;
		for (int i = 0; i < 3; i++) stage.layouts[i] = &sections[i];
		grid_view_reload(grid);
		view_layout(&grid->base);
		for (int round = 0; round < 1500; round++) {
			int section = (int)SDL_rand_r(&seed, 3), count = stage.counts[section], item = (int)SDL_rand_r(&seed, count + 1);
			if (animated) animation_begin(&grid->base, ANIMATION_LINEAR(0.2f));
			switch (SDL_rand_r(&seed, 8)) {
				case 0: {
					int inserted = 1 + (int)SDL_rand_r(&seed, 6);
					if (count + inserted > 200) break;
					stage.counts[section] += inserted;
					grid_view_insert_items(grid, GRID_PATH(section, item), inserted);
					break;
				}
				case 1: {
					int most = 1 + (int)SDL_rand_r(&seed, 8), removed = SDL_min(count - item, most);
					stage.counts[section] -= removed;
					grid_view_remove_items(grid, GRID_PATH(section, item), removed);
					break;
				}
				case 2: grid_view_reload_item(grid, GRID_PATH(section, item)); break;
				case 3: stage.layouts[section] = &sections[SDL_rand_r(&seed, 3)]; grid_view_invalidate_layout(grid); break;
				case 4: grid_view_scroll_to_item(grid, GRID_PATH(section, item)); break;
				default: scroll_view_scroll_to(&grid->scroll, 0, scroll_view_get_offset(&grid->scroll).y + (float)SDL_rand_r(&seed, 400) - 200); break;
			}
			if (animated) animation_end();
			view_layout_if_needed(&grid->base);
			grid_stage_draw(&stage);
			now += SDL_NS_PER_SECOND / 60;
			view_update(&grid->base, now, &next);
			if (animated && round % 25) continue;
			for (int i = 0; animated && i < 40; i++) view_update(&grid->base, now += SDL_NS_PER_SECOND / 60, &next);
			grid_stage_draw(&stage);
			grid_stage_draw(&stage);
			// 重新使用的视图内容仍是原来的序号，全部重新读取之后再比较。
			grid_view_reload(grid);
			view_layout(&grid->base);
			grid_stage_draw(&stage);
			assert(matches_layout(&stage));
			assert(grid->cell_count < 150 && grid->scroll.y.position <= SDL_max(0, grid->scroll.y.content - 200) + 0.01);
		}
		grid_stage_destroy(&stage);
	}
	printf("PASS: %s\n", __func__);
}
