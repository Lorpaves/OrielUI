#include "GridView.h"
#include "View/SubviewInternal.h"
#include "Foundation/math.h"
#include "Menu.h"
#include "Reorder.h"
#include <float.h>
#include <stdlib.h>

#ifdef SDL_PLATFORM_APPLE
#define COMMAND_MOD SDL_KMOD_GUI
#else
#define COMMAND_MOD SDL_KMOD_CTRL
#endif

#define FLICK_VELOCITY 100.0f // 松手时超过这个速度就翻到下一页
#define DRAG_DISTANCE 5.0f    // 按住移动多远才算拖动，与拖动手势相同
#define DROP_LINE_WIDTH 2.0f  // 与 NSCollectionView 相同
#define MOVE_ANIMATION ANIMATION_EASE_IN_OUT(0.25f)

// 按同一个分区中从前到后的顺序排列。
typedef enum ElementKind {
	ELEMENT_BACKGROUND,
	ELEMENT_HEADER,
	ELEMENT_ITEM,
	ELEMENT_FOOTER
} ElementKind;

// 网格中的一个视图。path.section 小于 0 时没有，不是项时 path.item 为 0。
typedef struct GridElement {
	ElementKind kind;
	GridPath path;
} GridElement;

typedef struct GridCell {
	View *view;
	const char *identifier; // 指向 identifiers 中的一项，为 NULL 时不能重复使用
	GridElement element;    // 没有时等待重复使用
	GridElement last;       // 上次显示的内容
	bool wanted;
	bool floating; // 停在顶部或底部的标题
	bool moving;   // 刚刚增删过项，移动的动画还没有开始
} GridCell;

// 横向滚动的分区中，各项位于单独的 ScrollView。
typedef struct GridScroller {
	union {
		View base;
		ScrollView scroll;
	};
	GridView *grid;
	int section; // -1 表示等待重复使用
	bool wanted;
} GridScroller;

typedef struct GridSectionState {
	GridSectionLayout layout;
	int count;     // 项数
	double top;    // 相对于第一个分区
	double offset; // 横向滚动的位置，没有显示时也要保留
	GridScroller *scroller;
	Uint8 *selected; // 每一项是否选中，没有选择过时为 NULL
	int selected_count;
} GridSectionState;

typedef struct GridMove {
	GridPath from, to; // 先取出再放入
} GridMove;

// 改变之前的布局，用来得到动画的起点。
typedef struct GridChange {
	GridPath path; // 从这里开始，把 removed 项换成 inserted 项
	int removed, inserted;
	GridSectionLayout *layouts;
	double *tops;
	int count;
	double moved; // 同时滚动的距离
	const GridMove *moves; // 移动时依次移动了哪些项
	int move_count;
} GridChange;

typedef struct GridDrag {
	GridPath pressed; // 按下的项，还不知道是点击还是拖动，没有时为 GRID_PATH_NONE
	SDL_FPoint pressed_point;
	SDL_Keymod pressed_modifiers;
	Uint64 pressed_time;
	bool refused; // 这一项不能拖动，松开时仍然选择

	Reorder *reorder;  // 正在拖动自己的项。只要不为 NULL，这些项就隐藏着
	bool sorts;        // 可以拖动排序
	GridPath *paths;   // 拖动的项在数据中的位置，用于 ended
	int path_count;
	GridPath landing;  // 刚刚放下的项，预览图滑到之后才显示
	int landing_count;

	bool drop_shown; // 正在接收，显示放在哪里
	GridPath drop_path;
	GridDropOperation drop;
} GridDrag;

static const GridElement no_element = {ELEMENT_ITEM, {-1, -1}};

static bool is_same_path(GridPath a, GridPath b) {
	return a.section == b.section && a.item == b.item;
}

static bool is_same_element(GridElement a, GridElement b) {
	return a.kind == b.kind && is_same_path(a.path, b.path);
}

static bool is_shown(const GridCell *cell) {
	return cell->element.path.section >= 0;
}

static bool has_path(const GridView *grid, GridPath path) {
	return path.section >= 0 && path.section < grid->count && path.item >= 0 && path.item < grid->sections[path.section].layout.count;
}

static bool scrolls_across(const GridSectionState *state) {
	return state->layout.section.orthogonal_scrolling != GRID_ORTHOGONAL_NONE;
}

// MARK: ---拖动时的位置---
// 拖动排序时，path 都是显示的位置，只有询问应用时换算为数据的位置。
static ReorderPath to_reorder(GridPath path) {
	return (ReorderPath){path.section, path.item};
}

static GridPath from_reorder(ReorderPath path) {
	return GRID_PATH(path.section, path.item);
}

static GridPath get_source_path(const GridView *grid, GridPath path) {
	bool moved = grid->drag && grid->drag->reorder && path.section >= 0;
	return moved ? from_reorder(reorder_get_source(grid->drag->reorder, to_reorder(path))) : path;
}

static GridPath get_shown_path(const GridView *grid, GridPath path) {
	bool moved = grid->drag && grid->drag->reorder && path.section >= 0;
	return moved ? from_reorder(reorder_get_shown(grid->drag->reorder, to_reorder(path))) : path;
}

// 正在拖动，由预览图代替。
static bool is_dragged(const GridView *grid, GridElement element) {
	const GridDrag *drag = grid->drag;
	if (!drag || element.kind != ELEMENT_ITEM || element.path.section < 0) return false;
	if (drag->reorder && reorder_is_gap(drag->reorder, to_reorder(element.path))) return true;
	return drag->landing_count && element.path.section == drag->landing.section && element.path.item >= drag->landing.item && element.path.item < drag->landing.item + drag->landing_count;
}

// 把 from 移到 to 之后，path 在哪里。
static GridPath get_moved_path(GridPath path, GridPath from, GridPath to) {
	if (is_same_path(path, from)) return to;
	if (path.section == from.section && path.item > from.item) path.item--;
	if (path.section == to.section && path.item >= to.item) path.item++;
	return path;
}

// MARK: ---位置---
// 看得见的部分的起点，相对于第一个分区。
static double get_top(const GridView *grid) {
	return (double)(scroll_view_get_offset(&grid->scroll).y - grid->base.padding.top);
}

static SDL_FRect get_layout_frame(const GridSectionLayout *layout, GridElement element) {
	switch (element.kind) {
		case ELEMENT_BACKGROUND: return layout->background;
		case ELEMENT_HEADER: return layout->header;
		case ELEMENT_FOOTER: return layout->footer;
		default: return grid_layout_get_slot(layout, element.path.item).frame;
	}
}

static SDL_FRect get_frame_in(const GridView *grid, const GridSectionLayout *layout, double top, GridElement element) {
	const View *view = &grid->base;
	SDL_FRect frame = get_layout_frame(layout, element);
	frame.x += view->x + view->padding.left;
	frame.y = (float)((double)frame.y + top + (double)(view->y + view->padding.top));
	return frame;
}

static SDL_FRect get_frame(const GridView *grid, GridElement element) {
	const GridSectionState *state = &grid->sections[element.path.section];
	return get_frame_in(grid, &state->layout, state->top, element);
}

static SDL_FRect get_item_frame(const GridView *grid, GridPath path) {
	return get_frame(grid, (GridElement){ELEMENT_ITEM, path});
}

static double get_shown_offset(const GridSectionState *state) {
	return state->scroller ? (double)scroll_view_get_offset(&state->scroller->scroll).x : state->offset;
}

// 现在看到的位置，包括横向滚动。
static SDL_FRect get_shown_frame(const GridView *grid, GridPath path) {
	const GridSectionState *state = &grid->sections[path.section];
	SDL_FRect frame = get_item_frame(grid, path);
	if (scrolls_across(state)) frame.x -= (float)get_shown_offset(state);
	return frame;
}

static SDL_FRect get_scroller_frame(const GridView *grid, int section) {
	const GridSectionState *state = &grid->sections[section];
	const GridSectionLayout *layout = &state->layout;
	const View *view = &grid->base;
	return (SDL_FRect){
		view->x + view->padding.left, (float)((double)(view->y + view->padding.top + layout->origin.y) + state->top), layout->container.width,
		maxf(0, (float)layout->height - layout->origin.y - layout->section.content_insets.bottom - layout->footer.h)
	};
}

static void update_tops(GridView *grid) {
	double top = 0;
	for (int i = 0; i < grid->count; i++) {
		GridSectionState *state = &grid->sections[i];
		state->top = top;
		top += state->layout.height + (double)grid->base.spacing;
	}
	grid->content_height = grid->count ? top - (double)grid->base.spacing : 0;
}

// 滚动的位置改变了 dy，动画的起点一起移动，这样只有在屏幕上的位置改变时才会动。
static void shift_starts(GridView *grid, double dy) {
	if (dy == 0) return;
	if (grid->change) grid->change->moved += dy;
	for (View *child = grid->base.first_child; child; child = child->next_sibling) animation_shift_start(child, (float)dy);
}

static Size get_container(const GridView *grid);

static void update_content(GridView *grid) {
	const EdgeInset *padding = &grid->base.padding;
	double before = get_top(grid);
	scroll_view_set_content(&grid->scroll, get_container(grid).width + padding->left + padding->right, (float)(grid->content_height + (double)(padding->top + padding->bottom)));
	shift_starts(grid, get_top(grid) - before); // 内容变短后停在了新的末尾
}

static void resize_content(GridView *grid) {
	update_content(grid);
	if (grid->base.sizing_rule_vertical == SIZING_RULE_FIT) view_set_needs_layout(&grid->base);
}

// MARK: ---锚点---
// 布局改变后保持不动的一项，为屏幕上最前面的完整的一项。没有滚动时不需要。
typedef struct Anchor {
	GridPath path;
	double y;
} Anchor;

static double get_item_y(const GridView *grid, GridPath path) {
	const GridSectionState *state = &grid->sections[path.section];
	return state->top + (double)grid_layout_get_slot(&state->layout, path.item).frame.y;
}

static Anchor find_anchor(const GridView *grid) {
	Anchor best = {GRID_PATH_NONE, 0};
	double top = get_top(grid);
	if (top <= 0) return best;
	for (int i = 0; i < grid->cell_count; i++) {
		const GridCell *cell = &grid->cells[i];
		if (cell->element.kind != ELEMENT_ITEM || !has_path(grid, cell->element.path)) continue;
		double y = get_item_y(grid, cell->element.path);
		bool better = best.path.section < 0 || (y >= top ? best.y < top || y < best.y : best.y < top && y > best.y);
		if (better) best = (Anchor){cell->element.path, y};
	}
	return best;
}

static void restore_anchor(GridView *grid, Anchor anchor) {
	if (!has_path(grid, anchor.path)) return;
	double moved = get_item_y(grid, anchor.path) - anchor.y;
	if (moved == 0) return;
	scroll_view_shift(&grid->scroll, moved);
	shift_starts(grid, moved);
}

// MARK: ---读取---
static void release_scroller(GridView *grid, GridScroller *scroller);

static void free_section(GridView *grid, GridSectionState *state) {
	if (state->scroller) release_scroller(grid, state->scroller);
	grid_layout_deinit(&state->layout);
	SDL_free(state->selected);
	*state = (GridSectionState){0};
}

static bool resize_sections(GridView *grid, int count) {
	for (int i = count; i < grid->count; i++) free_section(grid, &grid->sections[i]);
	if (count > grid->count) {
		GridSectionState *sections = SDL_realloc(grid->sections, (size_t)count * sizeof *sections);
		if (!sections) return false;
		SDL_memset(sections + grid->count, 0, (size_t)(count - grid->count) * sizeof *sections);
		grid->sections = sections;
	}
	grid->count = count;
	return true;
}

static void set_flag(GridSectionState *state, int item, bool selected) {
	state->selected_count += selected - state->selected[item];
	state->selected[item] = selected;
}

// 把 item 开始的 removed 项换成 inserted 项，更新选中的项。
static void change_flags(GridSectionState *state, int item, int removed, int inserted) {
	int next = state->count - removed + inserted;
	if (!state->selected) return;
	for (int i = item; i < item + removed; i++) set_flag(state, i, false);
	Uint8 *grown = next > state->count ? SDL_realloc(state->selected, (size_t)next + 1) : state->selected;
	if (!grown) { // 内存不足
		SDL_free(state->selected);
		state->selected = NULL;
		state->selected_count = 0;
		return;
	}
	state->selected = grown;
	SDL_memmove(grown + item + inserted, grown + item + removed, (size_t)(state->count - item - removed));
	SDL_memset(grown + item, 0, (size_t)inserted);
}

static bool is_selected(const GridView *grid, GridPath path);

static void update_selected_path(GridView *grid) {
	if (!is_selected(grid, grid->selected_path)) grid->selected_path = grid_view_next_selected(grid, GRID_PATH_NONE);
}

// 按 container 重新计算每个分区。
static void arrange(GridView *grid, bool keeps) {
	static const GridSection empty = {0};
	for (int i = 0; i < grid->count; i++) {
		GridSectionState *state = &grid->sections[i];
		const GridSection *section = grid->layout_for_section ? grid->layout_for_section(grid, i, grid->container) : grid->layout;
		grid_layout_init(&state->layout, section ? section : &empty, section ? state->count : 0, grid->container, keeps);
	}
	update_tops(grid);
}

// 需要时重新读取项数和布局。
static void load(GridView *grid, Size container) {
	bool resized = container.width != grid->container.width || container.height != grid->container.height;
	if ((grid->loaded && !resized) || container.width <= 0) return;
	Anchor anchor = grid->loaded ? find_anchor(grid) : (Anchor){GRID_PATH_NONE, 0};
	grid->container = container;
	if (!grid->loaded) {
		grid->loaded = true;
		int count = grid->section_count ? SDL_max(0, grid->section_count(grid)) : 1;
		if (!resize_sections(grid, count)) resize_sections(grid, 0);
		for (int i = 0; i < grid->count; i++) {
			GridSectionState *state = &grid->sections[i];
			int items = grid->item_count ? SDL_max(0, grid->item_count(grid, i)) : 0;
			int kept = SDL_min(items, state->count);
			change_flags(state, kept, state->count - kept, items - kept);
			state->count = items;
		}
	}
	arrange(grid, true);
	GridPath *paths[] = {&grid->selected_path, &grid->anchor_path, &grid->lead_path};
	for (size_t i = 0; i < SDL_arraysize(paths); i++) {
		if (!has_path(grid, *paths[i])) *paths[i] = GRID_PATH_NONE;
	}
	update_selected_path(grid);
	restore_anchor(grid, anchor);
}

static Size get_container(const GridView *grid) {
	const View *view = &grid->base;
	const EdgeInset insets = view_get_content_insets(view);
	return (Size){maxf(0, view->width - insets.left - insets.right), maxf(0, view->height - insets.top - insets.bottom)};
}

// MARK: ---横向滚动---
// 第 group 组停下时，横向滚动的位置。
static double get_group_offset(const GridSectionState *state, int group) {
	const GridSectionLayout *layout = &state->layout;
	const EdgeInset *insets = &layout->section.content_insets;
	double width = (double)layout->container.width, limit = layout->content_length + (double)(insets->left + insets->right) - width;
	GridGroupFrame frame = grid_layout_get_group_frame(layout, group);
	double offset = frame.start;
	if (layout->section.orthogonal_scrolling == GRID_ORTHOGONAL_GROUP_PAGING_CENTERED)
		offset += (double)insets->left + ((double)frame.length - width) / 2;
	return SDL_clamp(offset, 0.0, SDL_max(0.0, limit));
}

static int find_nearest_group(const GridSectionState *state, double offset) {
	int last = state->layout.group_count - 1, best = SDL_clamp(grid_layout_find_group(&state->layout, offset) - 1, 0, SDL_max(0, last));
	for (int i = best + 1; i <= SDL_min(last, best + 3); i++) {
		if (SDL_fabs(get_group_offset(state, i) - offset) < SDL_fabs(get_group_offset(state, best) - offset) - 0.01) best = i;
	}
	return best;
}

static double SDLCALL get_target_offset(ScrollView *scroll, bool vertical, double start, double target, float velocity) {
	const GridScroller *scroller = (const GridScroller *)scroll;
	if (vertical || scroller->section < 0) return target;
	const GridSectionState *state = &scroller->grid->sections[scroller->section];
	int direction = velocity > FLICK_VELOCITY ? 1 : velocity < -FLICK_VELOCITY ? -1 : 0, last = state->layout.group_count - 1;
	if (last < 0) return target;
	GridOrthogonalScrolling scrolling = state->layout.section.orthogonal_scrolling;
	if (scrolling == GRID_ORTHOGONAL_PAGING) {
		double width = SDL_max(1.0, (double)state->layout.container.width), page = SDL_round(start / width);
		return (direction ? page + direction : SDL_clamp(SDL_round(target / width), page - 1, page + 1)) * width;
	}
	int from = find_nearest_group(state, start), group = find_nearest_group(state, target);
	if (scrolling != GRID_ORTHOGONAL_CONTINUOUS_GROUP_LEADING_BOUNDARY) group = direction ? from + direction : SDL_clamp(group, from - 1, from + 1);
	else if (group == from) group += direction; // 至少移动一组
	return get_group_offset(state, SDL_clamp(group, 0, last));
}

static bool SDLCALL layout_scroller(View *view, LayoutStep step) {
	GridScroller *scroller = TO_VIEW(view, GridScroller);
	if (step != LAYOUT_POSITION || scroller->section < 0) return true;
	const GridSectionLayout *layout = &scroller->grid->sections[scroller->section].layout;
	const EdgeInset *insets = &layout->section.content_insets;
	scroll_view_set_content(&scroller->scroll, (float)layout->content_length + insets->left + insets->right, view->height);
	return true;
}

static bool SDLCALL draw_scroller(const View *view, ViewDrawContext *ctx);

static const ViewClass *get_scroller_class(void) {
	static ViewClass view_class;
	if (view_class.superclass) return &view_class;
	view_class = view_class_inherit(&scroll_view_class);
	view_class.get_content_magnification = NULL;
	view_class.layout_subviews = layout_scroller;
	view_class.draw_content = draw_scroller;
	return &view_class;
}

static GridScroller *create_scroller(GridView *grid) {
	GridScroller **grown = SDL_realloc(grid->scrollers, (size_t)(grid->scroller_count + 1) * sizeof *grown);
	if (!grown) return NULL;
	grid->scrollers = grown;
	GridScroller *scroller = calloc(1, sizeof *scroller);
	if (!scroller) return NULL;
	scroll_view_init(&scroller->scroll);
	View *view = &scroller->base;
	view_manage_allocation(view);
	view->clip_to_bounds = false; // 只由网格裁剪，上下的阴影和选中的边框才会完整
	view->view_class = get_scroller_class();
	view->transition = TRANSITION_NONE;
	scroller->scroll.horizontal = true;
	scroller->scroll.vertical = false;
	scroller->scroll.bar_style = SCROLL_BAR_OVERLAY; // 高度正好放下每一项，滚动条占用一列时会盖住它们
	scroller->grid = grid;
	scroller->section = -1;
	view_attach_subview(&grid->base, view);
	return grid->scrollers[grid->scroller_count++] = scroller;
}

static GridScroller *acquire_scroller(GridView *grid, int section, bool *changed) {
	GridSectionState *state = &grid->sections[section];
	GridScroller *scroller = state->scroller;
	if (!scroller) {
		*changed = true;
		for (int i = 0; i < grid->scroller_count && !scroller; i++) {
			if (grid->scrollers[i]->section < 0) scroller = grid->scrollers[i];
		}
		if (!scroller) scroller = create_scroller(grid);
		if (!scroller) return NULL;
		state->scroller = scroller;
		scroller->section = section;
		View *view = &scroller->base;
		animation_reset(view);
		view->omitted = false;
		view_layout_in(view, get_scroller_frame(grid, section));
		scroll_view_scroll_to(&scroller->scroll, (float)state->offset, 0);
		scroller->scroll.bar_alpha = 0;
	}
	scroller->scroll.target_offset = state->layout.section.orthogonal_scrolling > GRID_ORTHOGONAL_CONTINUOUS ? get_target_offset : NULL;
	scroller->wanted = true;
	return scroller;
}

static void release_scroller(GridView *grid, GridScroller *scroller) {
	if (scroller->section < 0) return;
	GridSectionState *state = &grid->sections[scroller->section];
	state->offset = scroller->scroll.x.animating ? scroller->scroll.x.target : scroller->scroll.x.position;
	state->scroller = NULL;
	scroller->section = -1;
	scroller->scroll.tracking = false;
	view_cancel_scroll(&scroller->base);
	scroller->scroll.wheel_time = 0;
	scroller->base.omitted = true;
}

static View *get_parent(GridView *grid, GridElement element) {
	GridSectionState *state = &grid->sections[element.path.section];
	return element.kind == ELEMENT_ITEM && state->scroller && scrolls_across(state) ? &state->scroller->base : &grid->base;
}

// MARK: ---视图---
static bool has_focus(const View *view) {
	if (view->is_first_responder) return true;
	for (const View *child = view->first_child; child; child = child->next_sibling) {
		if (has_focus(child)) return true;
	}
	return false;
}

static void remove_cell(GridView *grid, int index) {
	grid->cells[index] = grid->cells[--grid->cell_count];
}

// 滚出去之后隐藏，等待重复使用。
static void recycle(GridView *grid, int index) {
	GridCell *cell = &grid->cells[index];
	View *view = cell->view;
	view_end_editing(view);
	if (cell->identifier) {
		cell->element = no_element;
		cell->floating = cell->moving = false;
		view->omitted = true;
		view->shift = (SDL_FPoint){0};
		return;
	}
	remove_cell(grid, index);
	view_detach_subview(view);
	view_destroy(view);
}

View *grid_view_dequeue(GridView *grid, const char *identifier) {
	grid->requested = identifier = string_pool_add(&grid->identifiers, identifier); // 相同的内容得到同一个指针
	View *found = NULL;
	for (int i = 0; identifier && i < grid->cell_count; i++) {
		const GridCell *cell = &grid->cells[i];
		if (is_shown(cell) || !cell->identifier || cell->identifier != identifier) continue;
		if (grid->showing && is_same_element(cell->last, *grid->showing)) return cell->view; // 重新读取时，仍然使用原来的视图
		if (!found) found = cell->view;
	}
	return found;
}

static GridCell *find_cell(const GridView *grid, GridElement element) {
	for (int i = 0; i < grid->cell_count; i++) {
		if (is_same_element(grid->cells[i].element, element)) return &grid->cells[i];
	}
	return NULL;
}

static GridCell *add_cell(GridView *grid, View *view) {
	if (grid->cell_count == grid->cell_capacity) {
		int capacity = SDL_max(32, grid->cell_capacity * 2);
		GridCell *cells = SDL_realloc(grid->cells, (size_t)capacity * sizeof *cells);
		if (!cells) return NULL;
		grid->cells = cells;
		grid->cell_capacity = capacity;
	}
	GridCell *cell = &grid->cells[grid->cell_count++];
	*cell = (GridCell){.view = view, .identifier = grid->requested, .element = no_element, .last = no_element};
	return cell;
}

static View *request_view(GridView *grid, GridElement element) {
	View *(SDLCALL *provider)(GridView *grid, int section) = element.kind == ELEMENT_HEADER ? grid->header_for_section :
		element.kind == ELEMENT_FOOTER ? grid->footer_for_section : grid->background_for_section;
	grid->requested = NULL;
	grid->showing = &element;
	View *view = element.kind == ELEMENT_ITEM ? (grid->cell_for_item ? grid->cell_for_item(grid, get_source_path(grid, element.path)) : NULL) :
		provider ? provider(grid, element.path.section) : NULL;
	grid->showing = NULL;
	return view;
}

// 大小由内容决定时，计算实际的大小，与布局中不同时返回 true。
static bool measure(GridView *grid, View *view, GridElement element) {
	GridSectionLayout *layout = &grid->sections[element.path.section].layout;
	if (element.kind == ELEMENT_BACKGROUND) return false;
	SDL_FRect frame = get_frame(grid, element);
	if (element.kind != ELEMENT_ITEM) {
		bool footer = element.kind == ELEMENT_FOOTER;
		if ((footer ? &layout->section.footer : &layout->section.header)->height.type != GRID_DIMENSION_ESTIMATED) return false;
		view_layout_in(view, (SDL_FRect){frame.x, frame.y, frame.w, -1});
		return grid_layout_set_boundary_height(layout, footer, view->height);
	}
	GridSlot slot = grid_layout_get_slot(layout, element.path.item);
	if (!slot.estimated_width && !slot.estimated_height) return false;
	if (slot.estimated_width) { // 比分区还宽时换行
		const EdgeInset *insets = &layout->section.content_insets;
		view_fit_width(view);
		frame.w = minf(view->width, maxf(0, layout->container.width - insets->left - insets->right));
	}
	if (slot.estimated_height) {
		view_layout_in(view, (SDL_FRect){frame.x, frame.y, frame.w, -1});
		frame.h = view->height;
	}
	return grid_layout_set_size(layout, element.path.item, (Size){frame.w, frame.h});
}

// 改变之前所在的位置，新插入的项返回 false。
static bool get_old_frame(const GridView *grid, GridElement element, SDL_FRect *frame) {
	const GridChange *change = grid->change;
	int section = element.path.section;
	for (int i = change->move_count - 1; i >= 0 && element.kind == ELEMENT_ITEM; i--) element.path = get_moved_path(element.path, change->moves[i].to, change->moves[i].from);
	const GridSectionState *state = &grid->sections[element.path.section];
	if (element.path.section >= change->count || element.path.section != section) return false; // 从其他分区移来的直接出现
	const GridSectionLayout *old = &change->layouts[element.path.section];
	if (!change->move_count && element.kind == ELEMENT_ITEM && element.path.section == change->path.section && element.path.item >= change->path.item) {
		if (element.path.item < change->path.item + change->inserted) return false;
		element.path.item += change->removed - change->inserted;
	}
	if (element.kind == ELEMENT_ITEM && element.path.item >= old->count) return false;
	bool across = element.kind == ELEMENT_ITEM && scrolls_across(state);
	// 横向滚动的分区自己会移动，其中的项只需要相对于分区的位置。
	*frame = get_frame_in(grid, old, across ? state->top : change->tops[element.path.section], element);
	if (!across) frame->y += (float)change->moved;
	return true;
}

// 显示 element，返回实际的大小是否与布局中不同。keeps 表示仍然是原来的内容，变化可以带动画。
static bool show(GridView *grid, GridElement element, bool keeps) {
	View *view = request_view(grid, element);
	if (!view) return false;
	GridCell *cell = NULL;
	for (int i = 0; i < grid->cell_count && !cell; i++) {
		if (grid->cells[i].view == view) cell = &grid->cells[i];
	}
	if (!cell) cell = add_cell(grid, view);
	if (!cell) {
		view_destroy(view);
		return false;
	}
	View *parent = get_parent(grid, element);
	if (view->parent != parent) view_attach_subview(parent, view);
	SDL_FRect old;
	bool existed = !grid->change || get_old_frame(grid, element, &old);
	if (!keeps || !is_same_element(cell->last, element)) animation_reset(view); // 换成了其他内容，不从原来的位置移动过来
	view->transition = existed ? TRANSITION_NONE : grid->item_transition; // 滚动时直接出现
	view->omitted = is_dragged(grid, element);
	view->shift = (SDL_FPoint){0};
	cell->element = cell->last = element;
	cell->wanted = true;
	cell->floating = false;
	cell->moving = grid->change != NULL;
	bool resized = measure(grid, view, element);
	if (grid->change && existed && !keeps) { // 改变之前在屏幕以外，从原来的位置移动进来
		view_layout_in(view, old);
		animation_start_from(view);
	}
	view_layout_in(view, get_frame(grid, element));
	return resized;
}

// MARK: ---显示---
static void want(GridView *grid, ElementKind kind, int section, int item) {
	if (grid->wanted_count == grid->wanted_capacity) {
		int capacity = SDL_max(64, grid->wanted_capacity * 2);
		GridElement *wanted = SDL_realloc(grid->wanted, (size_t)capacity * sizeof *wanted);
		if (!wanted) return;
		grid->wanted = wanted;
		grid->wanted_capacity = capacity;
	}
	grid->wanted[grid->wanted_count++] = (GridElement){kind, {section, item}};
}

// 与 [start, end] 相交的项，前后各多准备一组，方便用 Tab 键切换。组很大时跳过其中离得远的项。
static void want_items(GridView *grid, int section, double start, double end) {
	const GridSectionLayout *layout = &grid->sections[section].layout;
	bool across = scrolls_across(&grid->sections[section]);
	double margin = end - start;
	int first, last;
	grid_layout_find_items(layout, start, end, 1, &first, &last);
	for (int i = first; i <= last; i++) {
		SDL_FRect frame = grid_layout_get_slot(layout, i).frame;
		double low = (double)(across ? frame.x - layout->origin.x : frame.y - layout->origin.y), high = low + (double)(across ? frame.w : frame.h);
		if (high >= start - margin && low <= end + margin) want(grid, ELEMENT_ITEM, section, i);
	}
}

static int find_section(const GridView *grid, double y) {
	int low = 0, high = grid->count - 1;
	while (low < high) {
		int middle = low + (high - low + 1) / 2;
		if (grid->sections[middle].top <= y) low = middle;
		else high = middle - 1;
	}
	return low;
}

// 计算需要显示的内容，返回是否有分区换了 scroller。
static bool collect_wanted(GridView *grid) {
	double top = get_top(grid), height = (double)grid->base.height, bottom = top + height;
	grid->wanted_count = 0;
	for (int i = 0; i < grid->scroller_count; i++) grid->scrollers[i]->wanted = false;
	bool changed = false;
	if (!grid->count || height <= 0 || grid->base.width <= 0) return changed;
	for (int i = SDL_max(0, find_section(grid, top) - 1); i < grid->count && grid->sections[i].top <= bottom + height; i++) {
		const GridSectionState *state = &grid->sections[i];
		const GridSectionLayout *layout = &state->layout;
		double start = top - state->top, end = bottom - state->top; // 相对于分区
		bool visible = start < layout->height && end > 0;
		if (visible && layout->section.has_background) want(grid, ELEMENT_BACKGROUND, i, 0);
		if (visible && layout->header.h > 0 && (layout->section.header.pins_to_visible_bounds || start < (double)layout->header.h)) want(grid, ELEMENT_HEADER, i, 0);
		start -= (double)layout->origin.y;
		end -= (double)layout->origin.y;
		if (!scrolls_across(state)) {
			if (layout->count && start < layout->content_length + height && end > -height) want_items(grid, i, start, end);
		} else if (layout->count && visible && acquire_scroller(grid, i, &changed)) {
			double offset = get_shown_offset(state) - (double)layout->origin.x;
			want_items(grid, i, offset, offset + (double)layout->container.width);
		}
		if (visible && layout->footer.h > 0 && (layout->section.footer.pins_to_visible_bounds || end + (double)layout->origin.y > (double)layout->footer.y)) want(grid, ELEMENT_FOOTER, i, 0);
	}
	return changed;
}

// 收回不再需要的视图。
static bool recycle_unwanted(GridView *grid, bool drawing) {
	bool changed = false;
	for (int i = 0; i < grid->cell_count; i++) grid->cells[i].wanted = false;
	for (int i = 0; i < grid->wanted_count; i++) {
		GridCell *cell = find_cell(grid, grid->wanted[i]);
		if (cell) cell->wanted = true;
	}
	for (int i = grid->cell_count - 1; i >= 0; i--) {
		GridCell *cell = &grid->cells[i];
		if (!is_shown(cell)) continue;
		bool moving = cell->moving;
		if (drawing) cell->moving = false;
		if (cell->wanted) continue;
		GridPath path = cell->element.path;
		bool exists = path.section < grid->count && (cell->element.kind != ELEMENT_ITEM || has_path(grid, path));
		// 正在输入的项滚出去后也要保留，正在移出屏幕的也一样。
		if (exists && (moving || animation_is_active(cell->view) || has_focus(cell->view))) {
			GridSectionState *state = &grid->sections[path.section];
			if (state->scroller) state->scroller->wanted = true;
			continue;
		}
		recycle(grid, i);
		changed = true;
	}
	for (int i = 0; i < grid->scroller_count; i++) {
		if (!grid->scrollers[i]->wanted) release_scroller(grid, grid->scrollers[i]);
	}
	return changed;
}

static bool is_placed(const View *view, SDL_FRect frame) {
	return view->x == frame.x && view->y == frame.y && view->width == frame.w && view->height == frame.h;
}

// 布局改变后，移动正在显示的视图。
static bool place_views(GridView *grid) {
	bool changed = false;
	for (int i = 0; i < grid->scroller_count; i++) {
		GridScroller *scroller = grid->scrollers[i];
		if (scroller->section < 0) continue;
		View *view = &scroller->base;
		const GridSectionLayout *layout = &grid->sections[scroller->section].layout;
		const EdgeInset *insets = &layout->section.content_insets;
		SDL_FRect frame = get_scroller_frame(grid, scroller->section);
		double content = (double)((float)layout->content_length + insets->left + insets->right);
		if (!is_placed(view, frame) || scroller->scroll.x.content != content) view_layout_in(view, frame);
	}
	for (int i = 0; i < grid->cell_count; i++) {
		const GridCell *cell = &grid->cells[i];
		if (!is_shown(cell)) continue;
		SDL_FRect frame = get_frame(grid, cell->element);
		View *parent = get_parent(grid, cell->element);
		if (cell->view->parent != parent) {
			view_attach_subview(parent, cell->view);
			changed = true;
		}
		if (!is_placed(cell->view, frame)) view_layout_in(cell->view, frame);
	}
	return changed;
}

// 从下到上的顺序：背景、其他、停住的标题、等待重复使用的。中间按显示的顺序，Tab 键才会按顺序切换。
typedef struct Entry {
	View *view;
	int rank;
	GridElement element;
} Entry;

static int SDLCALL compare_entries(const void *a, const void *b) {
	const Entry *left = a, *right = b;
	if (left->rank != right->rank) return left->rank - right->rank;
	const GridPath *x = &left->element.path, *y = &right->element.path;
	if (x->section != y->section) return x->section < y->section ? -1 : 1;
	if (left->element.kind != right->element.kind) return (int)left->element.kind - (int)right->element.kind;
	return (x->item > y->item) - (x->item < y->item);
}

static void move_to_end(View *view) {
	View *parent = view->parent, *next = view->next_sibling, *previous = view->prev_sibling;
	if (!next) return;
	if (previous) previous->next_sibling = next;
	else parent->first_child = next;
	next->prev_sibling = previous;
	view->prev_sibling = parent->last_child;
	view->next_sibling = NULL;
	parent->last_child->next_sibling = view;
	parent->last_child = view;
}

static void sort_views(GridView *grid) {
	int count = 0;
	Entry *entries = SDL_malloc((size_t)(grid->cell_count + grid->scroller_count + 1) * sizeof *entries);
	if (!entries) return;
	for (int i = 0; i < grid->cell_count; i++) {
		const GridCell *cell = &grid->cells[i];
		int rank = !is_shown(cell) ? 3 : cell->floating ? 2 : cell->element.kind != ELEMENT_BACKGROUND;
		entries[count++] = (Entry){cell->view, rank, cell->element};
	}
	for (int i = 0; i < grid->scroller_count; i++) {
		int section = grid->scrollers[i]->section;
		entries[count++] = (Entry){&grid->scrollers[i]->base, section < 0 ? 3 : 1, {ELEMENT_ITEM, {section, -1}}};
	}
	SDL_qsort(entries, (size_t)count, sizeof *entries, compare_entries);
	const View *first = NULL;
	for (int i = 0; i < count; i++) {
		if (!first && entries[i].view->parent == &grid->base) first = entries[i].view;
		move_to_end(entries[i].view);
	}
	SDL_free(entries);
	// 其他子视图仍然在最上面，如网格是最外层的视图时打开的菜单。
	while (first && grid->base.first_child != first) move_to_end(grid->base.first_child);
}

// 标题离边缘还有多远，用于 ScrollView 的 edge_fade。ahead 为再滚动多远才会停住，负数为已经停住。
// 滚动超过 room 之后被推走，跟在后面的 neighbor 也有停住的标题时，边缘仍然是标题。
static float get_pinned_distance(const GridView *grid, double ahead, float room, int neighbor, bool header) {
	double pushed = -ahead - (double)maxf(0, room);
	if (ahead >= 0 || pushed <= 0) return (float)SDL_max(ahead, 0);
	const GridSectionLayout *layout = neighbor >= 0 && neighbor < grid->count ? &grid->sections[neighbor].layout : NULL;
	bool followed = layout && (header ? layout->section.header.pins_to_visible_bounds && layout->header.h > 0 :
		layout->section.footer.pins_to_visible_bounds && layout->footer.h > 0);
	return followed ? 0 : (float)pushed;
}

// 哪些标题已经离开原来的位置，停在顶部或底部。
static bool update_floating(GridView *grid) {
	double top = get_top(grid), bottom = top + (double)grid->base.height;
	ScrollView *scroll = &grid->scroll;
	scroll->header_distance = scroll->footer_distance = FLT_MAX;
	bool changed = false;
	for (int i = 0; i < grid->cell_count; i++) {
		GridCell *cell = &grid->cells[i];
		if (!is_shown(cell) || (cell->element.kind != ELEMENT_HEADER && cell->element.kind != ELEMENT_FOOTER)) continue;
		const GridSectionState *state = &grid->sections[cell->element.path.section];
		const GridSectionLayout *layout = &state->layout;
		bool header = cell->element.kind == ELEMENT_HEADER;
		bool pins = header ? layout->section.header.pins_to_visible_bounds : layout->section.footer.pins_to_visible_bounds;
		double ahead = header ? state->top - top : bottom - state->top - (double)(layout->footer.y + layout->footer.h);
		bool floating = pins && ahead < 0;
		if (pins) {
			float room = (float)layout->height - layout->header.h - layout->footer.h, *nearest = header ? &scroll->header_distance : &scroll->footer_distance;
			*nearest = SDL_min(*nearest, get_pinned_distance(grid, ahead, room, cell->element.path.section + (header ? 1 : -1), header));
		}
		changed |= floating != cell->floating;
		cell->floating = floating;
	}
	return changed;
}

// 使用新的大小重新计算位置，看到的内容不动。
static bool apply_sizes(GridView *grid) {
	bool dirty = false;
	for (int i = 0; i < grid->count && !dirty; i++) dirty = grid_layout_needs_update(&grid->sections[i].layout);
	if (!dirty) return false;
	Anchor anchor = find_anchor(grid);
	for (int i = 0; i < grid->count; i++) grid_layout_update(&grid->sections[i].layout);
	update_tops(grid);
	restore_anchor(grid, anchor);
	resize_content(grid);
	return true;
}

// 停在上面和下面的标题挡住的高度。
static void get_covered(const GridView *grid, int section, float *top, float *bottom) {
	const GridSectionLayout *layout = &grid->sections[section].layout;
	*top = layout->section.header.pins_to_visible_bounds ? layout->header.h : 0;
	*bottom = layout->section.footer.pins_to_visible_bounds ? layout->footer.h : 0;
}

static float get_scroll_position(const GridView *grid, GridPath path) {
	float top, bottom;
	get_covered(grid, path.section, &top, &bottom);
	return (float)(get_item_y(grid, path) - (double)top);
}

// 横向滚动的分区中，滚动到 path 所在的组。
static void reveal_across(GridView *grid, GridPath path) {
	GridSectionState *state = &grid->sections[path.section];
	SDL_FRect frame = get_item_frame(grid, path);
	float width = state->layout.container.width;
	if (state->layout.section.orthogonal_scrolling > GRID_ORTHOGONAL_PAGING || !state->scroller) {
		// 与停下时的位置相同。reveal 会在四周多留 8。
		double offset = get_group_offset(state, grid_layout_get_group(&state->layout, path.item));
		if (!state->scroller) state->offset = offset;
		frame.x = grid->base.x + grid->base.padding.left + (float)offset + 8;
		frame.w = width - 16;
	} else if (state->layout.section.orthogonal_scrolling == GRID_ORTHOGONAL_PAGING && width > 0) {
		float left = grid->base.x + grid->base.padding.left;
		frame.x = left + SDL_floorf((frame.x - left) / width) * width + 8;
		frame.w = width - 16;
	}
	if (state->scroller) scroll_view_reveal(&state->scroller->scroll, frame);
}

static void reveal_item(GridView *grid, GridPath path) {
	SDL_FRect frame = get_item_frame(grid, path);
	float top, bottom;
	get_covered(grid, path.section, &top, &bottom);
	scroll_view_reveal(&grid->scroll, (SDL_FRect){frame.x, frame.y - top, frame.w, frame.h + top + bottom});
}

static void fill(GridView *grid, bool drawing) {
	bool changed = false;
	if (!grid->loaded) return;
	// 实际的大小与估计的不同时，看得见的范围也会改变，一般两次就能确定。
	for (int pass = 0; pass < 10; pass++) {
		if (has_path(grid, grid->pending.path) && grid->pending.top)
			scroll_view_scroll_to(&grid->scroll, 0, get_scroll_position(grid, grid->pending.path));
		changed |= collect_wanted(grid);
		changed |= recycle_unwanted(grid, drawing && !pass);
		for (int i = 0; i < grid->wanted_count; i++) {
			GridElement element = grid->wanted[i];
			if (find_cell(grid, element)) continue;
			changed = true;
			show(grid, element, false);
		}
		if (!apply_sizes(grid)) break;
	}
	if (grid->pending.top) grid->pending.path = GRID_PATH_NONE;
	if (has_path(grid, grid->pending.path)) {
		if (grid->scroll.y.animating) reveal_item(grid, grid->pending.path);
		else grid->pending.path = GRID_PATH_NONE;
	}
	changed |= place_views(grid);
	changed |= update_floating(grid);
	if (changed) sort_views(grid);
}

static void SDLCALL prepare_draw(View *view) {
	GridView *grid = TO_VIEW(view, GridView);
	if (!grid->loaded) {
		load(grid, get_container(grid));
		update_content(grid);
	}
	fill(grid, view_is_drawing_to_screen());
	if (scroll_view_tile(&grid->scroll)) fill(grid, false); // 自动大小确定之后，滚动条可能出现或消失
}

// MARK: ---布局---
static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	GridView *grid = TO_VIEW(view, GridView);
	if (step == LAYOUT_PREPARE) return true;
	if (step == LAYOUT_POSITION) {
		load(grid, get_container(grid));
		for (int i = 0; i < grid->cell_count; i++) {
			const GridCell *cell = &grid->cells[i];
			bool exists = is_shown(cell) && cell->element.path.section < grid->count && (cell->element.kind != ELEMENT_ITEM || has_path(grid, cell->element.path));
			if (exists) measure(grid, cell->view, cell->element); // 内容或宽度可能改变了
		}
		apply_sizes(grid);
		update_content(grid);
		if (place_views(grid)) sort_views(grid);
		scroll_view_tile(&grid->scroll);
		return true;
	}
	// 横向滚动的分区在外层统一处理。
	for (int i = 0; i < grid->scroller_count; i++) {
		if (grid->scrollers[i]->section < 0) continue;
		SDL_FRect frame = get_scroller_frame(grid, grid->scrollers[i]->section);
		if (step == LAYOUT_WIDTH) grid->scrollers[i]->base.width = frame.w;
		else grid->scrollers[i]->base.height = frame.h;
	}
	for (int i = 0; i < grid->cell_count; i++) {
		const GridCell *cell = &grid->cells[i];
		if (!is_shown(cell) || cell->element.path.section >= grid->count || (cell->element.kind == ELEMENT_ITEM && !has_path(grid, cell->element.path))) continue;
		SDL_FRect frame = get_frame(grid, cell->element);
		if (step == LAYOUT_WIDTH) cell->view->width = frame.w;
		else cell->view->height = frame.h;
	}
	return true;
}

// 高度跟随内容，不受正在显示的项影响。宽度确定之后才能计算。
static Size SDLCALL fitting_size(View *view, float width, float height) {
	GridView *grid = TO_VIEW(view, GridView);
	(void)height;
	if (width == FLT_MAX) return (Size){0};
	load(grid, (Size){width, grid->container.width > 0 ? grid->container.height : get_container(grid).height});
	return (Size){.height = (float)grid->content_height};
}

// MARK: ---改变---
// 记录现在的布局，之后的变化以它为起点。
static bool mark(GridView *grid, GridPath path, bool selected);
static void clear_drag(GridView *grid);

static void begin_change(GridView *grid, GridChange *change) {
	change->layouts = SDL_calloc((size_t)grid->count + 1, sizeof *change->layouts);
	change->tops = SDL_calloc((size_t)grid->count + 1, sizeof *change->tops);
	for (; change->layouts && change->tops && change->count < grid->count; change->count++) {
		if (!grid_layout_copy(&change->layouts[change->count], &grid->sections[change->count].layout)) break;
		change->tops[change->count] = grid->sections[change->count].top;
	}
	grid->change = change;
	for (int i = 0; i < grid->cell_count; i++) grid->cells[i].moving = is_shown(&grid->cells[i]);
}

static void end_change(GridView *grid) {
	GridChange *change = grid->change;
	fill(grid, false);
	grid->change = NULL;
	for (int i = 0; i < change->count; i++) grid_layout_deinit(&change->layouts[i]);
	SDL_free(change->layouts);
	SDL_free(change->tops);
}

static GridPath shift_path(GridPath path, GridPath from, int removed, int inserted) {
	if (path.section != from.section || path.item < from.item) return path;
	return path.item < from.item + removed ? GRID_PATH_NONE : GRID_PATH(path.section, path.item + inserted - removed);
}

static void change_items(GridView *grid, GridPath path, int removed, int inserted) {
	if (!grid->loaded) return; // 显示时会读取新的内容
	bool dragging = grid->drag && grid->drag->reorder; // 显示的顺序与数据不同，重新读取全部内容
	GridSectionState *state = path.section >= 0 && path.section < grid->count ? &grid->sections[path.section] : NULL;
	bool valid = !dragging && state && path.item >= 0 && removed >= 0 && inserted >= 0 && path.item + removed <= state->count && state->layout.count == state->count;
	if (!valid || !grid->item_count || grid->item_count(grid, path.section) != state->count - removed + inserted) {
		grid_view_reload(grid);
		return;
	}
	if (!removed && !inserted) return;
	// 从看得见的部分以上开始改变时，看到的内容不动。
	double start = path.item < state->count ? get_item_y(grid, path) : state->top + state->layout.height;
	Anchor anchor = start < get_top(grid) - 0.01 ? find_anchor(grid) : (Anchor){GRID_PATH_NONE, 0};
	GridChange change = {.path = path, .removed = removed, .inserted = inserted};
	begin_change(grid, &change);
	change_flags(state, path.item, removed, inserted);
	state->count += inserted - removed;
	if (!grid_layout_change(&state->layout, path.item, removed, inserted) && state->count) grid->loaded = false; // 内存不足，之后重新读取
	update_tops(grid);
	GridPath *paths[] = {&grid->selected_path, &grid->anchor_path, &grid->lead_path, &grid->pending.path, &anchor.path};
	for (size_t i = 0; i < SDL_arraysize(paths); i++) *paths[i] = shift_path(*paths[i], path, removed, inserted);
	update_selected_path(grid);

	for (int i = grid->cell_count - 1; i >= 0; i--) {
		GridCell *cell = &grid->cells[i];
		if (!is_shown(cell)) {
			cell->last = no_element;
			continue;
		}
		if (cell->element.kind != ELEMENT_ITEM) continue;
		GridPath next = shift_path(cell->element.path, path, removed, inserted);
		if (next.section >= 0) {
			cell->element.path = cell->last.path = next;
			continue;
		}
		View *view = cell->view;
		view->transition = grid->item_transition;
		cell->last = no_element;
		if (view_dismiss_subview(view)) remove_cell(grid, i);
		else recycle(grid, i);
	}
	restore_anchor(grid, anchor);
	resize_content(grid);
	end_change(grid);
}

void grid_view_insert_items(GridView *grid, GridPath path, int count) {
	change_items(grid, path, 0, count);
}

void grid_view_remove_items(GridView *grid, GridPath path, int count) {
	change_items(grid, path, count, 0);
}

// 只改变记录的顺序和布局，内存不足时返回 false。
static bool move_item(GridView *grid, GridPath from, GridPath to) {
	GridSectionState *source = &grid->sections[from.section], *target = &grid->sections[to.section];
	Size size = source->layout.uniform ? (Size){-1, -1} : source->layout.sizes[from.item];
	bool selected = is_selected(grid, from);
	change_flags(source, from.item, 1, 0);
	source->count--;
	bool ok = grid_layout_change(&source->layout, from.item, 1, 0) || !source->count;
	change_flags(target, to.item, 0, 1);
	target->count++;
	ok &= grid_layout_change(&target->layout, to.item, 0, 1);
	if (size.width >= 0 && size.height >= 0 && grid_layout_set_size(&target->layout, to.item, size)) grid_layout_update(&target->layout);
	if (selected) mark(grid, to, true);
	GridPath *paths[] = {&grid->selected_path, &grid->anchor_path, &grid->lead_path, &grid->clicked_path};
	for (size_t i = 0; i < SDL_arraysize(paths); i++) *paths[i] = get_moved_path(*paths[i], from, to);
	for (int i = 0; i < grid->cell_count; i++) {
		GridCell *cell = &grid->cells[i];
		if (!is_shown(cell)) cell->last = no_element;
		else if (cell->element.kind == ELEMENT_ITEM) cell->element.path = cell->last.path = get_moved_path(cell->element.path, from, to);
	}
	return ok;
}

static void update_dragged_cells(GridView *grid) {
	for (int i = 0; i < grid->cell_count; i++) {
		if (is_shown(&grid->cells[i])) grid->cells[i].view->omitted = is_dragged(grid, grid->cells[i].element);
	}
}

// 依次移动，再一起移到新的位置。
static void move_items(GridView *grid, const GridMove *moves, int count) {
	Anchor anchor = {GRID_PATH_NONE, 0};
	GridChange change = {.path = GRID_PATH_NONE, .moves = moves, .move_count = count};
	begin_change(grid, &change);
	bool ok = true;
	for (int i = 0; i < count; i++) ok &= move_item(grid, moves[i].from, moves[i].to);
	if (!ok) grid->loaded = false; // 内存不足，之后重新读取
	grid->pending.path = GRID_PATH_NONE;
	update_tops(grid);
	update_dragged_cells(grid);
	restore_anchor(grid, anchor);
	resize_content(grid);
	end_change(grid);
	sort_views(grid);
	view_set_needs_display(&grid->base);
}

void grid_view_move_item(GridView *grid, GridPath from, GridPath to) {
	if (!grid->loaded) return;
	bool valid = !(grid->drag && grid->drag->reorder) && has_path(grid, from) && to.section >= 0 && to.section < grid->count && to.item >= 0 && grid->item_count;
	bool same = from.section == to.section;
	valid = valid && to.item <= grid->sections[to.section].count - same;
	valid = valid && grid->item_count(grid, from.section) == grid->sections[from.section].count - !same && grid->item_count(grid, to.section) == grid->sections[to.section].count + !same;
	if (!valid) grid_view_reload(grid);
	else if (!is_same_path(from, to)) move_items(grid, &(GridMove){from, to}, 1);
}

void grid_view_invalidate_layout(GridView *grid) {
	if (!grid->loaded || grid->container.width <= 0) return;
	Anchor anchor = find_anchor(grid);
	GridChange change = {.path = GRID_PATH_NONE};
	begin_change(grid, &change);
	arrange(grid, true);
	restore_anchor(grid, anchor);
	for (int i = 0; i < grid->cell_count; i++) {
		const GridCell *cell = &grid->cells[i];
		if (is_shown(cell) && (cell->element.kind != ELEMENT_ITEM || has_path(grid, cell->element.path))) measure(grid, cell->view, cell->element);
	}
	apply_sizes(grid);
	resize_content(grid);
	end_change(grid);
}

static void SDLCALL destroy_section(void *section) {
	grid_section_destroy(section);
}

void grid_view_set_layout(GridView *grid, const GridSection *layout) {
	GridSection *copy = grid_section_copy(layout);
	grid->layout = copy;
	grid_view_invalidate_layout(grid); // 已经算好的分区还在使用原来的组，重新计算之后才能释放
	if (view_set_associated_object(&grid->base, &grid->layout, copy, destroy_section)) return;
	grid->layout = NULL;
	grid_view_reload(grid);
}

void grid_view_set_dragging(GridView *grid, const GridDragging *dragging) {
	grid->dragging = view_copy_associated_value(&grid->base, &grid->dragging, dragging, sizeof *dragging);
}

void grid_view_set_selected_style(GridView *grid, SDL_Color color, float corner_radius, float outset) {
	grid->selected_color = color;
	grid->selected_corner_radius = corner_radius;
	grid->selected_outset = outset;
	view_set_needs_display(&grid->base);
}

void grid_view_reload(GridView *grid) {
	grid->loaded = false;
	clear_drag(grid);
	grid->pending.path = GRID_PATH_NONE;
	for (int i = grid->cell_count - 1; i >= 0; i--) {
		if (is_shown(&grid->cells[i])) recycle(grid, i);
	}
	view_set_needs_layout(&grid->base);
}

void grid_view_reload_item(GridView *grid, GridPath path) {
	path = get_shown_path(grid, path);
	const GridElement element = {ELEMENT_ITEM, path};
	GridCell *cell = grid->loaded && has_path(grid, path) ? find_cell(grid, element) : NULL;
	if (!cell) return;
	const View *view = cell->view;
	cell->element = no_element; // grid_view_dequeue 会优先返回它
	show(grid, element, true);
	apply_sizes(grid);
	for (int i = grid->cell_count - 1; i >= 0; i--) {
		if (grid->cells[i].view == view && !is_shown(&grid->cells[i])) recycle(grid, i); // 换成了另一种样式
	}
	for (int i = 0; i < grid->cell_count; i++) grid->cells[i].moving = is_shown(&grid->cells[i]);
	fill(grid, false);
	sort_views(grid);
}

// MARK: ---选择---
static bool is_selected(const GridView *grid, GridPath path) {
	return has_path(grid, path) && grid->sections[path.section].selected && grid->sections[path.section].selected[path.item];
}

bool grid_view_is_selected(const GridView *grid, GridPath path) {
	return is_selected(grid, get_shown_path(grid, path));
}

int grid_view_get_selected_count(const GridView *grid) {
	int count = 0;
	for (int i = 0; i < grid->count; i++) count += grid->sections[i].selected_count;
	return count;
}

GridPath grid_view_next_selected(const GridView *grid, GridPath path) {
	for (int i = SDL_max(0, path.section); i < grid->count; i++) {
		const GridSectionState *state = &grid->sections[i];
		if (!state->selected_count) continue;
		for (int k = i == path.section ? path.item + 1 : 0; k < state->layout.count; k++) {
			if (state->selected[k]) return GRID_PATH(i, k);
		}
	}
	return GRID_PATH_NONE;
}

static void clear_selection(GridView *grid) {
	for (int i = 0; i < grid->count; i++) {
		GridSectionState *state = &grid->sections[i];
		if (state->selected_count) SDL_memset(state->selected, 0, (size_t)state->count);
		state->selected_count = 0;
	}
}

static bool mark(GridView *grid, GridPath path, bool selected) {
	GridSectionState *state = &grid->sections[path.section];
	if (!state->selected) state->selected = SDL_calloc((size_t)state->count + 1, 1);
	if (!state->selected) return false;
	set_flag(state, path.item, selected);
	return true;
}

bool grid_view_select(GridView *grid, GridPath path) {
	load(grid, get_container(grid));
	if (!has_path(grid, path)) path = GRID_PATH_NONE;
	bool changed = !is_same_path(grid->selected_path, path) || grid_view_get_selected_count(grid) != (path.section >= 0);
	clear_selection(grid);
	if (path.section >= 0 && !mark(grid, path, true)) path = GRID_PATH_NONE;
	grid->selected_path = grid->anchor_path = grid->lead_path = path;
	return changed;
}

bool grid_view_set_selected(GridView *grid, GridPath path, bool selected) {
	load(grid, get_container(grid));
	if (!has_path(grid, path)) return false;
	bool changed = is_selected(grid, path) != selected;
	if (!grid->allows_multiple_selection) return changed && grid_view_select(grid, selected ? path : GRID_PATH_NONE);
	if (!mark(grid, path, selected)) return false;
	grid->anchor_path = grid->lead_path = path;
	if (selected) grid->selected_path = path;
	update_selected_path(grid);
	return changed;
}

static int compare_paths(GridPath a, GridPath b) {
	return a.section != b.section ? a.section - b.section : a.item - b.item;
}

// 从 anchor 选择到 lead。
static bool select_range(GridView *grid, GridPath anchor, GridPath lead) {
	GridPath first = compare_paths(anchor, lead) < 0 ? anchor : lead, last = compare_paths(anchor, lead) < 0 ? lead : anchor;
	clear_selection(grid);
	for (int i = first.section; i <= last.section; i++) {
		int end = i == last.section ? last.item : grid->sections[i].layout.count - 1;
		for (int k = i == first.section ? first.item : 0; k <= end; k++) mark(grid, GRID_PATH(i, k), true);
	}
	grid->anchor_path = anchor;
	grid->lead_path = grid->selected_path = lead;
	return true;
}

// 第一个或最后一个分区中的项，direction 为寻找的方向。
static GridPath find_edge(const GridView *grid, int direction) {
	for (int i = direction > 0 ? 0 : grid->count - 1; i >= 0 && i < grid->count; i += direction) {
		int count = grid->sections[i].layout.count;
		if (count) return GRID_PATH(i, direction > 0 ? 0 : count - 1);
	}
	return GRID_PATH_NONE;
}

bool grid_view_select_all(GridView *grid) {
	load(grid, get_container(grid));
	int before = grid_view_get_selected_count(grid);
	GridPath first = find_edge(grid, 1), kept = grid->selected_path;
	if (!grid->allows_multiple_selection || first.section < 0) return false;
	select_range(grid, first, find_edge(grid, -1));
	if (kept.section >= 0) grid->selected_path = kept;
	return grid_view_get_selected_count(grid) != before;
}

// MARK: ---点击---
// point 处的项，point 使用网格的坐标。被停住的标题挡住或者在空白处时没有。
static GridPath find_path_at(const GridView *grid, SDL_FPoint point) {
	SDL_FPoint offset = scroll_view_get_offset(&grid->scroll);
	point = (SDL_FPoint){point.x + offset.x, point.y + offset.y};
	for (int i = 0; i < grid->cell_count; i++) {
		const View *view = grid->cells[i].view;
		if (grid->cells[i].floating && view_contains(view, (SDL_FPoint){point.x, point.y - view->shift.y})) return GRID_PATH_NONE;
	}
	for (int i = 0; i < grid->cell_count; i++) {
		const GridCell *cell = &grid->cells[i];
		if (!is_shown(cell) || cell->element.kind != ELEMENT_ITEM) continue;
		SDL_FRect frame = {cell->view->x, cell->view->y, cell->view->width, cell->view->height};
		const GridSectionState *state = &grid->sections[cell->element.path.section];
		if (cell->view->parent != &grid->base) frame.x -= (float)get_shown_offset(state);
		if (SDL_PointInRectFloat(&point, &frame)) return cell->element.path;
	}
	return GRID_PATH_NONE;
}

// 里面可能重新读取或销毁网格，之后不能再使用 grid。
static void send_selection(GridView *grid, GridPath path) {
	view_set_needs_display(&grid->base);
	if (grid->on_select && has_path(grid, path)) grid->on_select(grid, path);
}

static Menu *SDLCALL menu_for_location(View *view, SDL_FPoint location) {
	GridView *grid = TO_VIEW(view, GridView);
	grid->clicked_path = find_path_at(grid, location);
	return view->menu;
}

static bool SDLCALL selection_anchor_rect(View *view, SDL_FRect *rect) {
	const GridView *grid = TO_VIEW(view, GridView);
	if (!grid->loaded || !has_path(grid, grid->selected_path)) return false;
	SDL_FPoint offset = scroll_view_get_offset(&grid->scroll);
	*rect = get_shown_frame(grid, grid->selected_path);
	rect->x -= offset.x;
	rect->y -= offset.y;
	return true;
}

static void select_pressed(GridView *grid, GridPath path, SDL_Keymod modifiers) {
	bool multiple = grid->allows_multiple_selection;
	if (multiple && modifiers & SDL_KMOD_SHIFT) select_range(grid, has_path(grid, grid->anchor_path) ? grid->anchor_path : path, path);
	else if (multiple && modifiers & COMMAND_MOD) grid_view_set_selected(grid, path, !is_selected(grid, path));
	else grid_view_select(grid, path);
	send_selection(grid, path);
}

// MARK: ---拖动自己的项---
static GridDrag *get_drag(GridView *grid) {
	if (!grid->drag) grid->drag = SDL_calloc(1, sizeof *grid->drag);
	if (grid->drag) grid->drag->pressed = GRID_PATH_NONE;
	return grid->drag;
}

static bool can_sort(GridView *grid, GridPath path) {
	const GridDragging *dragging = grid->dragging;
	return dragging && dragging->move_item && (!dragging->can_move_item || dragging->can_move_item(grid, path));
}

static bool can_drag(GridView *grid, GridPath path) {
	return path.section >= 0 && grid->dragging && (grid->dragging->item_for_path || can_sort(grid, path));
}

static void clear_drag(GridView *grid) {
	GridDrag *drag = grid->drag;
	if (!drag) return;
	SDL_free(drag->reorder);
	SDL_free(drag->paths);
	*drag = (GridDrag){.pressed = GRID_PATH_NONE};
	update_dragged_cells(grid);
}

static void animate_moves(GridView *grid, const GridMove *moves, int count) {
	animation_begin(&grid->base, MOVE_ANIMATION);
	move_items(grid, moves, count);
	animation_end();
}

// 按现在的缺口，把拖动的几项连在一起，或者放回各自原来的位置。
static void set_gathered(GridView *grid, bool gathered) {
	Reorder *reorder = grid->drag->reorder;
	GridMove *moves = reorder->gathered == gathered ? NULL : SDL_malloc((size_t)reorder->count * sizeof *moves);
	if (!moves) return;
	int count = 0;
	for (int k = 0; k < reorder->count; k++) {
		ReorderPath from, to;
		reorder_get_move(reorder, gathered ? k : reorder->count - 1 - k, &from, &to);
		GridPath a = from_reorder(from), b = from_reorder(to);
		if (!is_same_path(a, b)) moves[count++] = gathered ? (GridMove){a, b} : (GridMove){b, a};
	}
	reorder->gathered = gathered;
	animate_moves(grid, moves, count);
	SDL_free(moves);
}

static void move_gap(GridView *grid, GridPath to) {
	Reorder *reorder = grid->drag->reorder;
	GridPath from = from_reorder(reorder->gap);
	int count = reorder->count;
	GridMove *moves = is_same_path(from, to) ? NULL : SDL_malloc((size_t)count * sizeof *moves);
	if (!moves) return;
	for (int i = 0; i < count; i++) {
		bool forward = from.section == to.section && to.item > from.item; // 向后移动时，每次都取第一个
		moves[i] = forward ? (GridMove){from, GRID_PATH(to.section, to.item + count - 1)} :
			(GridMove){GRID_PATH(from.section, from.item + (from.section == to.section ? i : 0)), GRID_PATH(to.section, to.item + i)};
	}
	reorder->gap = to_reorder(to);
	animate_moves(grid, moves, count);
	SDL_free(moves);
}

// 按应用的限制调整后，移动或打开缺口。
static void place_gap(GridView *grid, GridPath gap) {
	Reorder *reorder = grid->drag->reorder;
	const GridDragging *dragging = grid->dragging;
	if (dragging->target_path) gap = dragging->target_path(grid, from_reorder(reorder->dragged[0]), gap);
	if (gap.section < 0 || gap.section >= grid->count) return;
	int count = grid->sections[gap.section].count; // 不包括拖动的项
	for (int i = 0; i < reorder->count; i++) count -= reorder->gathered ? reorder->gap.section == gap.section : reorder->dragged[i].section == gap.section;
	gap.item = SDL_clamp(gap.item, 0, count);
	if (reorder->gathered) {
		move_gap(grid, gap);
	} else {
		reorder->gap = to_reorder(gap);
		set_gathered(grid, true);
	}
}

// point 在某个分区的最后一项之后时，返回这个分区。
static int find_section_end(const GridView *grid, SDL_FPoint point) {
	if (!grid->count) return -1;
	double y = (double)(point.y - grid->base.y) + get_top(grid);
	int section = find_section(grid, y);
	const GridSectionState *state = &grid->sections[section];
	if (y < state->top) return -1; // 最后一个分区下面的空白也算
	if (!state->count) return section;
	SDL_FRect last = get_shown_frame(grid, GRID_PATH(section, state->count - 1));
	point.y += scroll_view_get_offset(&grid->scroll).y;
	return point.y >= last.y + last.h || (point.y >= last.y && point.x >= last.x + last.w) ? section : -1;
}

// 指针移到 point 处，让其他项让开。
static void sort_at(GridView *grid, SDL_FPoint point) {
	Reorder *reorder = grid->drag->reorder;
	GridPath path = find_path_at(grid, point);
	if (!reorder->gathered) {
		int end = path.section < 0 ? find_section_end(grid, point) : -1;
		GridPath source = path.section >= 0 ? path : end >= 0 ? GRID_PATH(end, grid->sections[end].count) : from_reorder(reorder->dragged[0]);
		place_gap(grid, from_reorder(reorder_get_place(reorder, to_reorder(source))));
		path = find_path_at(grid, point);
	}
	ReorderPath gap;
	if (path.section < 0) { // 在空白处
		reorder_leave(reorder);
		int end = find_section_end(grid, point);
		if (end >= 0) place_gap(grid, GRID_PATH(end, grid->sections[end].count));
	} else if (reorder_cross(reorder, to_reorder(path), &gap)) {
		place_gap(grid, from_reorder(gap));
		path = find_path_at(grid, point);
		if (path.section < 0 || reorder_is_gap(reorder, to_reorder(path))) reorder_leave(reorder); // 指针已经不在越过的项上
	}
}

static SDL_FRect get_window_frame(GridView *grid, GridPath path) {
	const GridElement element = {ELEMENT_ITEM, path};
	SDL_FRect frame = get_frame(grid, element);
	const View probe = {.parent = get_parent(grid, element), .x = frame.x, .y = frame.y, .width = frame.w, .height = frame.h, .transform = TRANSFORM_IDENTITY};
	SDL_FPoint origin = view_convert_to_root(&probe, (SDL_FPoint){frame.x, frame.y});
	return (SDL_FRect){origin.x, origin.y, frame.w, frame.h};
}

// 放下：依次修改应用的数据。显示的顺序已经是这样，不需要再改变。
static bool finish_sorting(GridView *grid) {
	GridDrag *drag = grid->drag;
	Reorder *reorder = drag->reorder;
	int count = reorder->count;
	const GridDragging *dragging = grid->dragging;
	GridPath gap = from_reorder(reorder->gap);
	SDL_FRect *frames = SDL_malloc((size_t)count * sizeof *frames);
	for (int i = 0; frames && i < count; i++) frames[i] = get_window_frame(grid, GRID_PATH(gap.section, gap.item + i));
	if (frames) dragging_animate_to(frames, count);
	SDL_free(frames);
	drag->reorder = NULL; // 从现在起两种位置相同
	drag->landing = gap;
	drag->landing_count = count;
	for (int i = 0; i < count; i++) {
		ReorderPath from, to;
		reorder_get_move(reorder, i, &from, &to);
		if (!is_same_path(from_reorder(from), from_reorder(to))) dragging->move_item(grid, from_reorder(from), from_reorder(to));
	}
	SDL_free(reorder);
	return true;
}

static void SDLCALL source_ended(View *view, SDL_FPoint location, DragOperation operation) {
	(void)location;
	GridView *grid = TO_VIEW(view, GridView);
	GridDrag *drag = grid->drag;
	if (!drag || !drag->reorder) return; // 已经在自己里面放下，或者重新读取过
	set_gathered(grid, false);
	GridPath *paths = drag->paths;
	int count = drag->path_count;
	drag->paths = NULL;
	clear_drag(grid);
	if (grid->dragging && grid->dragging->ended) grid->dragging->ended(grid, paths, count, operation); // 可能销毁网格
	SDL_free(paths);
}

static const char *copy_text(const char *text) {
	return text ? SDL_strdup(text) : NULL;
}

// 几项的预览图斜着叠在按下的一项周围，与 NSDraggingFormationStack 相同。
static void stack_previews(DraggingItem *items, const ReorderPath *paths, int count, GridPath pressed) {
	const float step = 6;
	int first = 0;
	while (first < count - 1 && !is_same_path(from_reorder(paths[first]), pressed)) first++;
	const SDL_FRect base = items[first].frame;
	for (int i = 0; i < count; i++) {
		SDL_FRect *frame = &items[i].frame;
		float offset = (float)SDL_clamp(i - first, -3, 3) * step;
		if (frame->w < 0) continue;
		frame->x = base.x + (base.w - frame->w) / 2 + offset;
		frame->y = base.y + (base.h - frame->h) / 2 + offset;
	}
}

static bool begin_dragging(GridView *grid, GridPath pressed) {
	GridDrag *drag = grid->drag;
	const GridDragging *dragging = grid->dragging;
	bool several = is_selected(grid, pressed) && grid_view_get_selected_count(grid) > 1, sorts = can_sort(grid, pressed);
	int capacity = several ? grid_view_get_selected_count(grid) : 1, count = 0;
	DraggingItem *items = SDL_calloc((size_t)capacity, sizeof *items);
	ReorderPath *paths = SDL_malloc((size_t)capacity * sizeof *paths);
	GridPath path = several ? grid_view_next_selected(grid, GRID_PATH_NONE) : pressed;
	for (; items && paths && path.section >= 0 && count < capacity; path = several ? grid_view_next_selected(grid, path) : GRID_PATH_NONE) {
		DraggingItem item = {0};
		bool provides = dragging->item_for_path && dragging->item_for_path(grid, path, &item);
		if (!provides && !can_sort(grid, path)) continue;
		sorts &= can_sort(grid, path);
		item.text = copy_text(item.text); // 应用可能每次使用同一个缓冲区
		item.url = copy_text(item.url);
		item.file = copy_text(item.file);
		const GridCell *cell = find_cell(grid, (GridElement){ELEMENT_ITEM, path});
		if (cell) {
			SDL_FRect frame = get_window_frame(grid, path);
			SDL_FPoint origin = view_convert_from_root(&grid->base, (SDL_FPoint){frame.x, frame.y});
			item.frame = (SDL_FRect){origin.x, origin.y, frame.w, frame.h};
			if (item.image) item.image->refcount++;
			else item.image = view_create_dragging_image(cell->view);
		} else {
			item.image = NULL;
			item.frame.w = -1; // 不在屏幕上，没有预览图
		}
		paths[count] = to_reorder(path);
		items[count++] = item;
	}
	if (count > 1) stack_previews(items, paths, count, pressed);
	const DraggingSource source = {
		.within_application = dragging->within_application | (sorts ? DRAG_OPERATION_MOVE : 0), .outside_application = dragging->outside_application,
		.ignores_modifier_keys = !dragging->item_for_path, .ended = source_ended
	};
	bool begun = false;
	Reorder *reorder = count ? reorder_create(paths, count) : NULL;
	GridPath *dragged = reorder ? SDL_malloc((size_t)count * sizeof *dragged) : NULL;
	if (dragged) {
		for (int i = 0; i < count; i++) dragged[i] = from_reorder(reorder->dragged[i]);
		*drag = (GridDrag){.pressed = GRID_PATH_NONE, .reorder = reorder, .paths = dragged, .path_count = count, .sorts = sorts};
		update_dragged_cells(grid);
		begun = view_begin_dragging_session(&grid->base, items, count, &source);
		if (!begun) clear_drag(grid);
	} else {
		SDL_free(reorder);
	}
	for (int i = 0; i < count; i++) {
		SDL_free((char *)items[i].text);
		SDL_free((char *)items[i].url);
		SDL_free((char *)items[i].file);
		SDL_DestroySurface(items[i].image);
	}
	SDL_free(items);
	SDL_free(paths);
	return begun;
}

// MARK: ---接收拖放---
static bool sorts_own(const GridView *grid, const DraggingInfo *info) {
	return info->source == &grid->base && grid->drag && grid->drag->reorder && grid->drag->sorts;
}

static bool SDLCALL accepts_drag(const View *view, const DraggingInfo *info) {
	const GridView *grid = TO_VIEW(view, GridView);
	const GridDragging *dragging = grid->dragging;
	return sorts_own(grid, info) || (dragging && dragging->validate_drop && dragging->types & info->types);
}

// 一行只有一项时上下排列，否则左右排列。
static bool stacks_vertically(const GridView *grid, GridPath path) {
	const GridSectionState *state = &grid->sections[path.section];
	if (scrolls_across(state)) return false;
	int beside = path.item + 1 < state->count ? path.item + 1 : path.item - 1;
	if (beside < 0) return true;
	SDL_FRect a = get_item_frame(grid, path), b = get_item_frame(grid, GRID_PATH(path.section, beside));
	return a.y >= b.y + b.h || b.y >= a.y + a.h ? a.w >= state->layout.container.width / 2 : false;
}

// 与 TableView 相同：离前后边缘不到四分之一时插入，否则放到这一项上。
static GridPath propose_drop(const GridView *grid, SDL_FPoint point, GridDropOperation *drop) {
	GridPath path = find_path_at(grid, point);
	*drop = GRID_DROP_BEFORE;
	if (path.section < 0) {
		int end = find_section_end(grid, point);
		return end >= 0 ? GRID_PATH(end, grid->sections[end].count) : GRID_PATH_NONE;
	}
	SDL_FRect frame = get_shown_frame(grid, path);
	bool vertical = stacks_vertically(grid, path);
	float before = vertical ? point.y + scroll_view_get_offset(&grid->scroll).y - frame.y : point.x - frame.x, length = vertical ? frame.h : frame.w;
	if (before < length / 4) return path;
	if (length - before < length / 4) return GRID_PATH(path.section, path.item + 1);
	*drop = GRID_DROP_ON;
	return path;
}

static void hide_drop(GridView *grid) {
	if (grid->drag && grid->drag->drop_shown) view_set_needs_display(&grid->base);
	if (grid->drag) grid->drag->drop_shown = false;
}

static DragOperation SDLCALL drag_updated(View *view, const DraggingInfo *info) {
	GridView *grid = TO_VIEW(view, GridView);
	const GridDragging *dragging = grid->dragging;
	if (!dragging || !grid->loaded) return DRAG_OPERATION_NONE;
	SDL_FPoint point = dragging_info_get_location(info, view);
	if (sorts_own(grid, info)) {
		sort_at(grid, point);
		return DRAG_OPERATION_MOVE;
	}
	GridDrag *drag = grid->drag ? grid->drag : get_drag(grid);
	if (!drag || !dragging->validate_drop) return DRAG_OPERATION_NONE;
	GridDropOperation drop;
	GridPath path = propose_drop(grid, point, &drop);
	DragOperation operation = path.section >= 0 ? dragging->validate_drop(grid, info, &path, &drop) & info->source_operations : DRAG_OPERATION_NONE;
	bool shown = operation != DRAG_OPERATION_NONE && path.section >= 0 && path.section < grid->count && path.item >= 0 &&
		path.item <= grid->sections[path.section].count - (drop == GRID_DROP_ON);
	if (shown != drag->drop_shown || !is_same_path(path, drag->drop_path) || drop != drag->drop) view_set_needs_display(view);
	drag->drop_shown = shown;
	drag->drop_path = path;
	drag->drop = drop;
	return shown ? operation : DRAG_OPERATION_NONE;
}

static void SDLCALL drag_exited(View *view, const DraggingInfo *info) {
	GridView *grid = TO_VIEW(view, GridView);
	hide_drop(grid);
	if (sorts_own(grid, info)) set_gathered(grid, false); // 拖到外面时恢复原来的顺序
}

static bool SDLCALL perform_drag(View *view, const DraggingInfo *info) {
	GridView *grid = TO_VIEW(view, GridView);
	if (sorts_own(grid, info)) return finish_sorting(grid);
	if (!grid->drag || !grid->drag->drop_shown || !grid->dragging || !grid->dragging->accept_drop) return false;
	hide_drop(grid);
	return grid->dragging->accept_drop(grid, info, grid->drag->drop_path, grid->drag->drop);
}

static void SDLCALL drag_ended(View *view, const DraggingInfo *info) {
	GridView *grid = TO_VIEW(view, GridView);
	(void)info;
	hide_drop(grid);
	if (grid->drag && grid->drag->landing_count) clear_drag(grid);
}

static const DraggingDestination drag_destination = {
	.accepts = accepts_drag, .entered = drag_updated, .updated = drag_updated, .exited = drag_exited, .perform = perform_drag, .ended = drag_ended
};

// MARK: ---按下---
static bool SDLCALL touch_began(View *view, Touch *touch) {
	GridView *grid = TO_VIEW(view, GridView);
	if (scroll_view_responder.touch_began(view, touch)) return true;
	if (!grid->loaded || !grid->count) return false;
	GridPath path = find_path_at(grid, touch_get_location(touch, view));
	bool drags = can_drag(grid, path) && get_drag(grid), direct = touch->type == TOUCH_DIRECT;
	if (!grid->allows_selection && !drags) return false;
	if (grid->allows_selection && !direct) view_become_first_responder(view);
	if (drags || (direct && path.section >= 0 && get_drag(grid))) { // 移动之后才知道是不是拖动或滚动，所以松开时才选择
		grid->drag->pressed = path;
		grid->drag->pressed_point = touch->location;
		grid->drag->pressed_modifiers = touch->modifiers;
		grid->drag->pressed_time = touch->timestamp;
		grid->drag->refused = !drags;
	} else if (path.section >= 0) {
		select_pressed(grid, path, touch->modifiers);
	}
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	GridView *grid = TO_VIEW(view, GridView);
	if (!grid->drag || grid->drag->pressed.section < 0) {
		scroll_view_responder.touch_moved(view, touch);
		return;
	}
	if (grid->drag->refused) return;
	SDL_FPoint start = grid->drag->pressed_point;
	if (SDL_fabsf(touch->location.x - start.x) < DRAG_DISTANCE && SDL_fabsf(touch->location.y - start.y) < DRAG_DISTANCE) return;
	bool early = touch->type == TOUCH_DIRECT && touch->timestamp < grid->drag->pressed_time + TOUCH_DRAG_TIME;
	grid->drag->refused = early || !has_path(grid, grid->drag->pressed) || !begin_dragging(grid, grid->drag->pressed); // 按住时项数可能改变
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	GridView *grid = TO_VIEW(view, GridView);
	GridPath path = grid->drag ? grid->drag->pressed : GRID_PATH_NONE;
	if (path.section < 0) {
		scroll_view_responder.touch_ended(view, touch);
		return;
	}
	grid->drag->pressed = GRID_PATH_NONE;
	if (!grid->allows_selection || !has_path(grid, path) || !touch->tap_count) return;
	if (touch->type == TOUCH_DIRECT) view_become_first_responder(view);
	select_pressed(grid, path, grid->drag->pressed_modifiers);
}

static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	const GridDrag *drag = TO_VIEW(view, GridView)->drag;
	bool drags = drag && drag->pressed.section >= 0 && !drag->refused && touch->timestamp >= drag->pressed_time + TOUCH_DRAG_TIME;
	return !drags && scroll_view_responder.can_cancel_tracking(view, touch, vertical);
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	GridView *grid = TO_VIEW(view, GridView);
	if (grid->drag && grid->drag->reorder) return; // 改为拖动
	if (grid->drag && grid->drag->pressed.section >= 0) grid->drag->pressed = GRID_PATH_NONE;
	else scroll_view_responder.touch_cancelled(view, touch);
}

// MARK: ---键盘---
static GridPath find_beside(const GridView *grid, GridPath path, int direction) {
	path.item += direction;
	while (!has_path(grid, path)) {
		path.section += direction;
		if (path.section < 0 || path.section >= grid->count) return GRID_PATH_NONE;
		path.item = direction > 0 ? 0 : grid->sections[path.section].layout.count - 1;
	}
	return path;
}

// 在 [first, last] 中找到 path 上面或下面、左右离它最近的一项。
static GridPath find_nearest(const GridView *grid, GridPath path, int section, int first, int last, int direction) {
	SDL_FRect from = get_shown_frame(grid, path);
	float center = from.x + from.w / 2, edge = direction > 0 ? from.y + from.h : from.y;
	GridPath best = GRID_PATH_NONE;
	float best_side = 0, best_gap = 0;
	for (int i = first; i <= last; i++) {
		if (section == path.section && i == path.item) continue;
		SDL_FRect frame = get_shown_frame(grid, GRID_PATH(section, i));
		float gap = direction > 0 ? frame.y - edge : edge - frame.y - frame.h;
		float side = maxf(0, maxf(frame.x - center, center - frame.x - frame.w));
		if (gap < -1 || (best.section >= 0 && (side > best_side || (side == best_side && gap >= best_gap)))) continue;
		best = GRID_PATH(section, i);
		best_side = side;
		best_gap = gap;
	}
	return best;
}

// 上面或下面一排中最近的一项。横向滚动的分区只考虑看得见的项。
static GridPath find_vertical(const GridView *grid, GridPath path, int direction) {
	int group = scrolls_across(&grid->sections[path.section]) ? -1 : grid_layout_get_group(&grid->sections[path.section].layout, path.item);
	for (int section = path.section; section >= 0 && section < grid->count; section += direction, group = -1) {
		const GridSectionState *state = &grid->sections[section];
		const GridSectionLayout *layout = &state->layout;
		if (!layout->count) continue;
		if (scrolls_across(state)) {
			int first, last;
			double offset = get_shown_offset(state) - (double)layout->origin.x;
			grid_layout_find_items(layout, offset, offset + (double)layout->container.width, 0, &first, &last);
			GridPath found = find_nearest(grid, path, section, first, last, direction);
			if (found.section >= 0) return found;
			continue;
		}
		if (group < 0) group = direction > 0 ? 0 : layout->group_count - 1;
		for (; group >= 0 && group < layout->group_count; group += direction) {
			int first = grid_layout_get_group_frame(layout, group).first;
			int last = group + 1 < layout->group_count ? grid_layout_get_group_frame(layout, group + 1).first - 1 : layout->count - 1;
			GridPath found = find_nearest(grid, path, section, first, last, direction);
			if (found.section >= 0) return found;
		}
	}
	return GRID_PATH_NONE;
}

static GridPath find_page(const GridView *grid, GridPath path, int direction) {
	float start = get_item_frame(grid, path).y;
	for (int i = 0; i < 1000; i++) {
		GridPath next = find_vertical(grid, path, direction);
		if (next.section < 0) break;
		path = next;
		if (SDL_fabsf(get_item_frame(grid, path).y - start) >= grid->base.height * 0.8f) break;
	}
	return path;
}

// 拷贝等由外层的视图响应，它才知道内容是什么。
static CommandState SDLCALL validate_command(View *view, Command command, MenuItem *item) {
	(void)item;
	const GridView *grid = TO_VIEW(view, GridView);
	if (command != COMMAND_SELECT_ALL || !grid->allows_selection) return COMMAND_UNHANDLED;
	return grid->allows_multiple_selection && grid->loaded && find_edge(grid, 1).section >= 0 ? COMMAND_ENABLED : COMMAND_DISABLED;
}

static void SDLCALL perform_command(View *view, Command command) {
	(void)command; // 只有全选
	GridView *grid = TO_VIEW(view, GridView);
	grid_view_select_all(grid);
	send_selection(grid, grid->selected_path);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	GridView *grid = TO_VIEW(view, GridView);
	if (!grid->allows_selection || !grid->loaded) return false;
	SDL_Keymod mod = press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT);
	if (press->key == SDLK_A && mod & COMMAND_MOD && !(mod & ~COMMAND_MOD) && grid->allows_multiple_selection) {
		perform_command(view, COMMAND_SELECT_ALL);
		return true;
	}
	bool extends = mod & SDL_KMOD_SHIFT && grid->allows_multiple_selection;
	if (mod & ~SDL_KMOD_SHIFT || (mod && !extends)) return false;
	GridPath from = extends && has_path(grid, grid->lead_path) ? grid->lead_path : grid->selected_path, path = from;
	bool forward = press->key == SDLK_RIGHT || press->key == SDLK_DOWN || press->key == SDLK_PAGEDOWN || press->key == SDLK_HOME;
	switch (press->key) {
		case SDLK_LEFT: case SDLK_RIGHT: case SDLK_UP: case SDLK_DOWN: case SDLK_PAGEUP: case SDLK_PAGEDOWN: case SDLK_HOME: case SDLK_END: break;
		default: return false;
	}
	if (!has_path(grid, from) || press->key == SDLK_HOME || press->key == SDLK_END) path = find_edge(grid, forward ? 1 : -1);
	else if (press->key == SDLK_LEFT || press->key == SDLK_RIGHT) path = find_beside(grid, from, forward ? 1 : -1);
	else if (press->key == SDLK_UP || press->key == SDLK_DOWN) path = find_vertical(grid, from, forward ? 1 : -1);
	else path = find_page(grid, from, forward ? 1 : -1);
	if (path.section < 0) path = from; // 已经到头
	if (path.section < 0) return true;
	bool changed = extends ? select_range(grid, has_path(grid, grid->anchor_path) ? grid->anchor_path : path, path) : grid_view_select(grid, path);
	view_set_needs_display(view);
	grid_view_reveal_item(grid, path);
	if (changed) send_selection(grid, path);
	return true;
}

// MARK: ---绘制---
// 标题停在顶部，页脚停在底部，直到分区离开时被推走。按动画途中看到的位置计算。top 为网格顶部，与子视图使用同一坐标。
static void float_views(const GridView *grid, float top) {
	float bottom = top + grid->base.height;
	for (int i = 0; i < grid->cell_count; i++) {
		const GridCell *cell = &grid->cells[i];
		if (!is_shown(cell) || (cell->element.kind != ELEMENT_HEADER && cell->element.kind != ELEMENT_FOOTER)) continue;
		View *view = cell->view;
		view->shift = (SDL_FPoint){0};
		const GridSectionState *state = &grid->sections[cell->element.path.section];
		const GridSectionLayout *layout = &state->layout;
		float room = (float)layout->height - layout->header.h - layout->footer.h; // 可以移动的距离
		if (cell->element.kind == ELEMENT_HEADER && layout->section.header.pins_to_visible_bounds) {
			view->shift.y = SDL_clamp(top - view->y, 0, maxf(0, room));
		} else if (cell->element.kind == ELEMENT_FOOTER && layout->section.footer.pins_to_visible_bounds) {
			view->shift.y = SDL_clamp(bottom - view->height - view->y, -maxf(0, room), 0);
		}
	}
}

static bool draw_frame(const GridView *grid, const View *view, ViewDrawContext *ctx, bool outlined) {
	float outset = outlined ? 1 : grid->selected_outset, radius = grid->selected_corner_radius;
	View frame = {
		.x = view->x - outset, .y = view->y - outset, .width = view->width + outset * 2, .height = view->height + outset * 2,
		.opacity = 1, .corner_radius = {radius, radius, radius, radius}
	};
	if (outlined) frame.border = (Border){.width = 2, .color = COLOR_ACCENT};
	else frame.background = background_color(grid->selected_color);
	return view_draw_background(&frame, ctx);
}

// 选中的颜色画在 parent 的子视图下面，动画途中跟随它们。
static bool draw_selection(const GridView *grid, const View *parent, SDL_FPoint offset, ViewDrawContext *ctx) {
	const GridDrag *drag = grid->drag;
	bool targeted = drag && drag->drop_shown && drag->drop == GRID_DROP_ON;
	const View *base = &grid->base;
	bool outlined = base->menu && base->menu->is_open && base->menu->view == base && grid->clicked_path.section >= 0;
	SDL_FPoint shift = animation_get_shift(parent);
	ViewDrawContext inner = *ctx;
	inner.offset_x += shift.x - offset.x;
	inner.offset_y += shift.y - offset.y;
	for (int i = 0; i < grid->cell_count; i++) {
		const GridCell *cell = &grid->cells[i];
		if (!is_shown(cell) || cell->element.kind != ELEMENT_ITEM || cell->view->parent != parent) continue;
		if (grid->selected_color.a && is_selected(grid, cell->element.path) && !is_dragged(grid, cell->element) && !draw_frame(grid, cell->view, &inner, false)) return false;
		if (outlined && is_same_path(cell->element.path, grid->clicked_path) && !draw_frame(grid, cell->view, &inner, true)) return false;
		if (targeted && is_same_path(cell->element.path, drag->drop_path) && (!draw_frame(grid, cell->view, &inner, false) || !draw_frame(grid, cell->view, &inner, true))) return false;
	}
	return true;
}

// 子视图的滚动距离对齐到像素，这里使用相同的方式。
static SDL_FPoint get_drawn_offset(const ScrollView *scroll, const ViewDrawContext *ctx) {
	SDL_FPoint offset = scroll_view_get_offset(scroll);
	return (SDL_FPoint){SDL_roundf(offset.x * ctx->scale) / ctx->scale, SDL_roundf(offset.y * ctx->scale) / ctx->scale};
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	const GridView *grid = TO_VIEW(view, GridView);
	SDL_FPoint offset = get_drawn_offset(&grid->scroll, ctx);
	float_views(grid, view->y - animation_get_shift(view).y + offset.y);
	return draw_selection(grid, view, offset, ctx);
}

static bool SDLCALL draw_scroller(const View *view, ViewDrawContext *ctx) {
	const GridScroller *scroller = TO_VIEW(view, GridScroller);
	return scroller->section < 0 || draw_selection(scroller->grid, view, get_drawn_offset(&scroller->scroll, ctx), ctx);
}

// 插到两项之间时的线，画在间隔的中间。
static bool SDLCALL draw_above(const View *view, ViewDrawContext *ctx) {
	const GridView *grid = TO_VIEW(view, GridView);
	const GridDrag *drag = grid->drag;
	const GridSectionState *state = drag && drag->drop_shown && drag->drop == GRID_DROP_BEFORE ? &grid->sections[drag->drop_path.section] : NULL;
	if (state && state->count) {
		GridPath path = drag->drop_path;
		bool at_end = path.item == state->count;
		if (at_end) path.item--;
		SDL_FRect frame = get_shown_frame(grid, path), previous = frame;
		bool vertical = stacks_vertically(grid, path);
		if (!at_end && path.item) previous = get_shown_frame(grid, GRID_PATH(path.section, path.item - 1));
		float start = vertical ? frame.y : frame.x, end = vertical ? frame.y + frame.h : frame.x + frame.w;
		float before = vertical ? previous.y + previous.h : previous.x + previous.w, position = at_end ? end : start;
		if (!at_end && before < start) position = (before + start) / 2;
		View line = {.opacity = 1, .background = background_color(COLOR_SELECTED_CONTENT)};
		frame.y -= scroll_view_get_offset(&grid->scroll).y;
		position -= vertical ? scroll_view_get_offset(&grid->scroll).y : 0;
		line.x = vertical ? frame.x : position - DROP_LINE_WIDTH / 2;
		line.y = vertical ? position - DROP_LINE_WIDTH / 2 : frame.y;
		line.width = vertical ? frame.w : DROP_LINE_WIDTH;
		line.height = vertical ? DROP_LINE_WIDTH : frame.h;
		if (!view_draw_background(&line, ctx)) return false;
	}
	return scroll_view_class.draw_above(view, ctx);
}

// MARK: ---公开---
void grid_view_reveal_item(GridView *grid, GridPath path) {
	load(grid, get_container(grid));
	if (!has_path(grid, path)) return;
	if (scrolls_across(&grid->sections[path.section])) reveal_across(grid, path);
	reveal_item(grid, path);
	grid->pending.path = path;
	grid->pending.top = false;
}

bool grid_view_scroll_to_item(GridView *grid, GridPath path) {
	load(grid, get_container(grid));
	update_content(grid);
	if (!has_path(grid, path)) return false;
	GridSectionState *state = &grid->sections[path.section];
	if (scrolls_across(state)) {
		double offset = get_group_offset(state, grid_layout_get_group(&state->layout, path.item));
		if (state->scroller) scroll_view_scroll_to(&state->scroller->scroll, (float)offset, 0);
		else state->offset = offset;
	}
	grid->pending.path = path; // 附近的项显示之后，位置可能改变
	grid->pending.top = true;
	return scroll_view_scroll_to(&grid->scroll, 0, get_scroll_position(grid, path));
}

ScrollView *grid_view_get_scroll_view(const GridView *grid, int section) {
	GridScroller *scroller = section >= 0 && section < grid->count ? grid->sections[section].scroller : NULL;
	return scroller ? &scroller->scroll : NULL;
}

View *grid_view_get_cell(const GridView *grid, GridPath path) {
	const GridCell *cell = path.section >= 0 ? find_cell(grid, (GridElement){ELEMENT_ITEM, get_shown_path(grid, path)}) : NULL;
	return cell ? cell->view : NULL;
}

GridPath grid_view_get_path(const GridView *grid, const View *view) {
	for (; view && view != &grid->base; view = view->parent) {
		for (int i = 0; i < grid->cell_count; i++) {
			const GridCell *cell = &grid->cells[i];
			if (cell->view == view && is_shown(cell) && cell->element.kind == ELEMENT_ITEM) return get_source_path(grid, cell->element.path);
		}
	}
	return GRID_PATH_NONE;
}

SDL_FRect grid_view_get_item_frame(GridView *grid, GridPath path) {
	load(grid, get_container(grid));
	path = get_shown_path(grid, path);
	return has_path(grid, path) ? get_item_frame(grid, path) : (SDL_FRect){0};
}

// MARK: ---创建---
static void SDLCALL deinit_view(View *view) {
	GridView *grid = TO_VIEW(view, GridView);
	if (grid->drag) {
		SDL_free(grid->drag->reorder);
		SDL_free(grid->drag->paths);
		SDL_free(grid->drag);
		grid->drag = NULL;
	}
	for (int i = 0; i < grid->count; i++) grid->sections[i].scroller = NULL; // 已经随子视图释放
	resize_sections(grid, 0);
	SDL_free(grid->sections);
	SDL_free(grid->cells);
	SDL_free(grid->scrollers);
	SDL_free(grid->wanted);
	string_pool_clear(&grid->identifiers);
	grid->sections = NULL;
	grid->cells = NULL;
	grid->scrollers = NULL;
	grid->wanted = NULL;
	grid->cell_count = grid->cell_capacity = grid->scroller_count = grid->wanted_count = grid->wanted_capacity = 0;
	grid->loaded = false;
}

static const ViewClass *get_class(void) {
	static ViewClass view_class;
	if (view_class.superclass) return &view_class;
	view_class = view_class_inherit(&scroll_view_class);
	view_class.get_content_magnification = NULL; // 按可见的范围创建内容，不能放大
	view_class.fitting_size = fitting_size;
	view_class.layout_subviews = layout_subviews;
	view_class.prepare_draw = prepare_draw;
	view_class.draw_content = draw_content;
	view_class.draw_above = draw_above;
	view_class.deinit = deinit_view;
	return &view_class;
}

static const ViewResponder *get_responder(void) {
	static ViewResponder responder;
	responder = scroll_view_responder;
	responder.touch_began = touch_began;
	responder.touch_moved = touch_moved;
	responder.touch_ended = touch_ended;
	responder.touch_cancelled = touch_cancelled;
	responder.can_cancel_tracking = can_cancel_tracking;
	responder.accepts_first_mouse = view_always_accepts_first_mouse;
	responder.dragging_destination = &drag_destination;
	responder.press_began = press_began;
	responder.validate_command = validate_command;
	responder.perform_command = perform_command;
	responder.menu_for_location = menu_for_location;
	responder.selection_anchor_rect = selection_anchor_rect;
	return &responder;
}

void grid_view_init(GridView *grid) {
	*grid = (GridView){
		.allows_selection = true, .selected_path = GRID_PATH_NONE, .clicked_path = GRID_PATH_NONE, .anchor_path = GRID_PATH_NONE,
		.lead_path = GRID_PATH_NONE, .pending.path = GRID_PATH_NONE,
		.selected_color = color_create_dynamic((SDL_Color){0, 122, 255, 90}, (SDL_Color){0, 145, 255, 120}),
		.selected_corner_radius = 10, .selected_outset = 4, .item_transition = TRANSITION_OPACITY | TRANSITION_SCALE
	};
	scroll_view_init(&grid->scroll);
	View *base = &grid->base;
	base->view_class = get_class();
	base->responder = get_responder();
	base->focus_rule = FOCUS_ALWAYS;
	base->shows_focus_ring = false; // 选中的项已经表示了焦点
	base->leaves_below = true; // 不会盖住停住的标题
}

GridView *grid_view_create(void) {
	GridView *grid = calloc(1, sizeof(GridView));
	if (!grid) return NULL;
	grid_view_init(grid);
	view_manage_allocation(&grid->base);
	return grid;
}
