#include "GridLayout.h"
#include "Foundation/math.h"

// 规则与 NSCollectionViewCompositionalLayout 一致，由随机生成的布局逐个比较位置得到。
#define TOLERANCE 0.25f // 超出不到这么多时仍然算放得下，如三个 1/3 相加略大于 1
enum { MAX_GROUP_ITEMS = 4096 };

// 计算一组时使用。最后一组放不满时，多出的部分仍然占着位置，算作估计的大小。
typedef struct Solver {
	const GridSectionLayout *layout;
	int next, count;  // 正在放置的项，以及总数
	GridSlot *slots;  // 这一组中的每一项
	int slot_count, slot_capacity;
	bool failed;
} Solver;

// 组中的一个子项，占用 slots 中的 [first, last)。
typedef struct Child {
	const GridItem *item;
	int first, last;
	Size size;
} Child;

// MARK: ---复制---
static size_t count_items(const GridItem *item) {
	size_t count = 1;
	for (int i = 0; i < GRID_MAX_SUBITEMS && item->subitems[i]; i++) count += count_items(item->subitems[i]);
	return count;
}

// 依次放到 *next 开始的数组中，返回 item 的副本。
static const GridItem *copy_item(const GridItem *item, GridItem **next) {
	GridItem *copy = (*next)++;
	*copy = *item;
	for (int i = 0; i < GRID_MAX_SUBITEMS && item->subitems[i]; i++) copy->subitems[i] = copy_item(item->subitems[i], next);
	return copy;
}

typedef struct SectionCopy {
	GridSection section; // 第一个成员，与 GridSection 的地址相同
	GridItem items[];
} SectionCopy;

GridSection *grid_section_copy(const GridSection *section) {
	if (!section) return NULL;
	SectionCopy *copy = SDL_malloc(sizeof *copy + (section->group ? count_items(section->group) : 0) * sizeof copy->items[0]);
	if (!copy) return NULL;
	copy->section = *section;
	GridItem *next = copy->items;
	if (section->group) copy->section.group = copy_item(section->group, &next);
	return &copy->section;
}

void grid_section_destroy(GridSection *section) {
	SDL_free(section);
}

// MARK: ---计算---
static bool is_group(const GridItem *item) {
	return item->subitems[0] != NULL;
}

static float resolve(GridDimension dimension, Size container) {
	switch (dimension.type) {
		case GRID_DIMENSION_FRACTIONAL_WIDTH: return dimension.value * container.width;
		case GRID_DIMENSION_FRACTIONAL_HEIGHT: return dimension.value * container.height;
		default: return dimension.value;
	}
}

static bool is_estimated(GridDimension dimension) {
	return dimension.type == GRID_DIMENSION_ESTIMATED;
}

// 估计的方向上，内边距不起作用。
static EdgeInset get_insets(const GridItem *item, bool estimated_width, bool estimated_height) {
	EdgeInset insets = item->content_insets;
	if (estimated_width) insets.left = insets.right = 0;
	if (estimated_height) insets.top = insets.bottom = 0;
	return insets;
}

// 开头一侧的间距。free 为除去项以后剩余的空间，两侧都有弹性时居中。
static float get_leading(GridSpacing leading, GridSpacing trailing, float free) {
	if (!leading.flexible) return leading.value;
	return trailing.flexible ? free / 2 : maxf(0, free - trailing.value);
}

static float get_gap(GridSpacing spacing, bool stretches, float stretched) {
	return spacing.flexible && stretches ? stretched : spacing.value;
}

static void shift_slots(Solver *solver, int first, int last, float dx, float dy) {
	for (int i = first; i < last; i++) {
		solver->slots[i].frame.x += dx;
		solver->slots[i].frame.y += dy;
	}
}

static void add_slot(Solver *solver, GridSlot slot) {
	if (solver->slot_count == solver->slot_capacity) {
		int capacity = SDL_max(16, solver->slot_capacity * 2);
		GridSlot *slots = SDL_realloc(solver->slots, (size_t)capacity * sizeof *slots);
		if (!slots) {
			solver->failed = true;
			return;
		}
		solver->slots = slots;
		solver->slot_capacity = capacity;
	}
	solver->slots[solver->slot_count++] = slot;
}

// 以 (0, 0) 为左上角放置 item，返回占用的大小，由调用者移动到最终的位置。
// share 不小于 0 时代替 axis 方向的尺寸，这时不再由内容决定。
static Size place(Solver *solver, const GridItem *item, Size container, Direction axis, float share);

static void place_children(Solver *solver, const GridGroup *group, Size *size, EdgeInset insets, bool grows_along, bool grows_across) {
	bool horizontal = group->axis == AXIS_HORIZONTAL;
	Size content = {maxf(0, size->width - insets.left - insets.right), maxf(0, size->height - insets.top - insets.bottom)};
	float available = horizontal ? content.width : content.height, spacing = group->interitem_spacing.value;
	float share = -1;
	if (group->count) { // 子项的比例也不包括间距，这样仍能得到固定的宽高比
		available = maxf(0, available - spacing * (float)(group->count - 1));
		*(horizontal ? &content.width : &content.height) = available;
		share = available / (float)group->count;
	}
	int kinds = 0;
	while (kinds < GRID_MAX_SUBITEMS && group->subitems[kinds]) kinds++;
	int limit = group->count ? group->count : grows_along ? kinds : MAX_GROUP_ITEMS;

	// 依次放置，直到放不下。
	Child fixed[32], *children = fixed;
	int count = 0, capacity = (int)SDL_arraysize(fixed), flexible = 0;
	float used = 0, stretched = 0, across = 0; // stretched 为 used 中弹性间距的最小值
	while (count < limit && !solver->failed) {
		const GridItem *item = group->subitems[group->count ? 0 : count % kinds];
		const GridEdgeSpacing *edge = &item->edge_spacing;
		GridSpacing leading = horizontal ? edge->left : edge->top, trailing = horizontal ? edge->right : edge->bottom;
		int first = solver->slot_count, next = solver->next;
		Size placed = place(solver, item, content, group->axis, share);
		float length = (horizontal ? placed.width : placed.height) + leading.value + trailing.value + (count ? spacing : 0);
		if (count && !group->count && !grows_along && used + length > available + TOLERANCE) {
			solver->slot_count = first;
			solver->next = next;
			break;
		}
		if (count == capacity) {
			Child *grown = SDL_malloc((size_t)capacity * 2 * sizeof *children);
			if (!grown) {
				solver->failed = true;
				break;
			}
			SDL_memcpy(grown, children, (size_t)capacity * sizeof *children);
			if (children != fixed) SDL_free(children);
			children = grown;
			capacity *= 2;
		}
		children[count++] = (Child){item, first, solver->slot_count, placed};
		used += length;
		GridSpacing gaps[] = {leading, trailing, count > 1 ? group->interitem_spacing : (GridSpacing){0}};
		for (int i = 0; i < 3; i++) {
			flexible += gaps[i].flexible;
			stretched += gaps[i].flexible ? gaps[i].value : 0;
		}
		across = maxf(across, horizontal ? placed.height + edge->top.value + edge->bottom.value : placed.width + edge->left.value + edge->right.value);
		if (length <= 0 || solver->slot_count >= MAX_GROUP_ITEMS) break; // 没有大小的项放不满
	}
	// 剩余的空间由所有的弹性间距平分。
	bool stretches = flexible && !grows_along && !group->count;
	float gap = stretches ? maxf(0, available - used + stretched) / (float)flexible : 0;
	if (!grows_across) across = horizontal ? content.height : content.width;

	float position = horizontal ? insets.left : insets.top;
	for (int i = 0; i < count; i++) {
		const Child *child = &children[i];
		const GridEdgeSpacing *edge = &child->item->edge_spacing;
		GridSpacing leading = horizontal ? edge->left : edge->top, trailing = horizontal ? edge->right : edge->bottom;
		if (i) position += get_gap(group->interitem_spacing, stretches, gap);
		position += get_gap(leading, stretches, gap);
		if (horizontal) shift_slots(solver, child->first, child->last, position, insets.top + get_leading(edge->top, edge->bottom, across - child->size.height));
		else shift_slots(solver, child->first, child->last, insets.left + get_leading(edge->left, edge->right, across - child->size.width), position);
		position += (horizontal ? child->size.width : child->size.height) + get_gap(trailing, stretches, gap);
	}
	if (children != fixed) SDL_free(children);
	if (grows_along) *(horizontal ? &size->width : &size->height) = position;
	if (grows_across) *(horizontal ? &size->height : &size->width) = across;
}

static Size place(Solver *solver, const GridItem *item, Size container, Direction axis, float share) {
	Size size = {resolve(item->width, container), resolve(item->height, container)};
	bool estimated_width = is_estimated(item->width), estimated_height = is_estimated(item->height);
	if (share >= 0 && axis == AXIS_HORIZONTAL) size.width = share, estimated_width = false;
	if (share >= 0 && axis == AXIS_VERTICAL) size.height = share, estimated_height = false;
	EdgeInset insets = get_insets(item, estimated_width, estimated_height);
	if (is_group(item)) {
		bool horizontal = item->axis == AXIS_HORIZONTAL;
		place_children(solver, item, &size, insets, horizontal ? estimated_width : estimated_height, horizontal ? estimated_height : estimated_width);
		return size;
	}
	int index = solver->next++;
	const Size *known = index < solver->count && solver->layout->sizes ? &solver->layout->sizes[index] : NULL;
	if (known && known->width >= 0) {
		if (estimated_width) size.width = known->width;
		if (estimated_height) size.height = known->height;
	}
	add_slot(solver, (GridSlot){
		.frame = {insets.left, insets.top, maxf(0, size.width - insets.left - insets.right), maxf(0, size.height - insets.top - insets.bottom)},
		.estimated_width = estimated_width, .estimated_height = estimated_height
	});
	return size;
}

// MARK: ---组---
static bool scrolls_across(const GridSectionLayout *layout) {
	return layout->section.orthogonal_scrolling != GRID_ORTHOGONAL_NONE;
}

// 组的比例相对于垂直于滚动方向上、content_insets 以内的大小，滚动方向上不减去 content_insets。
static Size get_group_container(const GridSectionLayout *layout) {
	Size container = layout->container;
	const EdgeInset *insets = &layout->section.content_insets;
	if (scrolls_across(layout)) container.height = maxf(0, container.height - insets->top - insets->bottom);
	else container.width = maxf(0, container.width - insets->left - insets->right);
	return container;
}

// 从 solver->next 开始放置一组，返回占用的大小，包括组自己的边缘间距。没有放满的部分不算在滚动方向的长度中。
static Size place_group(Solver *solver) {
	const GridSectionLayout *layout = solver->layout;
	const GridGroup *group = layout->section.group;
	const GridEdgeSpacing *edge = &group->edge_spacing;
	Size container = get_group_container(layout);
	bool across = scrolls_across(layout);
	int first = solver->next;
	solver->slot_count = 0;
	Size size = place(solver, group, container, group->axis, -1);
	float x = across ? edge->left.value : get_leading(edge->left, edge->right, container.width - size.width);
	shift_slots(solver, 0, solver->slot_count, x, edge->top.value);
	size.width += edge->left.value + edge->right.value;
	size.height += edge->top.value + edge->bottom.value;
	float all = 0, shown = 0;
	for (int i = 0; i < solver->slot_count; i++) {
		const SDL_FRect *frame = &solver->slots[i].frame;
		float end = across ? frame->x + frame->w : frame->y + frame->h;
		all = maxf(all, end);
		if (first + i < solver->count) shown = maxf(shown, end);
	}
	float *length = across ? &size.width : &size.height;
	*length = maxf(minf(*length, shown), *length - (all - shown));
	solver->next = SDL_min(solver->next, solver->count);
	return size;
}

// 是否有大小由内容决定的项。shared 表示这个方向的尺寸由所在的组平分。
static bool has_estimated_item(const GridItem *item, bool shares_width, bool shares_height) {
	if (!is_group(item)) return (is_estimated(item->width) && !shares_width) || (is_estimated(item->height) && !shares_height);
	bool shared = item->count > 0;
	for (int i = 0; i < GRID_MAX_SUBITEMS && item->subitems[i] && (!shared || !i); i++) {
		if (has_estimated_item(item->subitems[i], shared && item->axis == AXIS_HORIZONTAL, shared && item->axis == AXIS_VERTICAL)) return true;
	}
	return false;
}

static double get_pitch(const GridSectionLayout *layout) {
	return (double)(layout->groups[0].length + layout->section.inter_group_spacing);
}

// 所有的组都相同时，只计算一组。
static bool solve_uniform(GridSectionLayout *layout) {
	bool across = scrolls_across(layout);
	Solver solver = {.layout = layout, .count = SDL_MAX_SINT32};
	Size size = place_group(&solver);
	layout->capacity = solver.slot_count;
	layout->slots = solver.slots;
	layout->groups = SDL_malloc(sizeof *layout->groups);
	if (solver.failed || !solver.slot_count || !layout->groups) return false;
	layout->groups[0] = (GridGroupFrame){.length = across ? size.width : size.height, .cross_length = across ? size.height : size.width};
	layout->group_count = (layout->count + layout->capacity - 1) / layout->capacity;
	// 最后一组
	Solver last = {.layout = layout, .count = layout->count - SDL_max(0, layout->group_count - 1) * layout->capacity};
	size = place_group(&last);
	SDL_free(last.slots);
	layout->last_length = across ? size.width : size.height;
	return !last.failed;
}

// item 所在的组。
static int find_group_of(const GridSectionLayout *layout, int item) {
	int low = 0, high = layout->group_count - 1;
	while (low < high) {
		int middle = low + (high - low + 1) / 2;
		if (layout->groups[middle].first <= item) low = middle;
		else high = middle - 1;
	}
	return low;
}

// 重新计算大小改变了的组。之后的组内容不变时只移动位置，所以项很多时也很快。
static bool solve_groups(GridSectionLayout *layout) {
	bool across = scrolls_across(layout);
	// 从前一组开始，变小后可能移到那里。
	int begin = layout->group_count ? SDL_max(0, find_group_of(layout, layout->dirty_first) - 1) : 0, rest = begin;
	Solver solver = {.layout = layout, .count = layout->count, .next = layout->group_count ? layout->groups[begin].first : 0};
	double start = layout->group_count ? layout->groups[begin].start : 0;
	GridGroupFrame *groups = NULL;
	int count = 0, capacity = 0;
	while (solver.next < layout->count) {
		int first = solver.next;
		while (rest < layout->group_count && layout->groups[rest].first < first) rest++;
		if (first > layout->dirty_last && rest < layout->group_count && layout->groups[rest].first == first) break;
		if (count == capacity) {
			capacity = SDL_max(16, capacity * 2);
			GridGroupFrame *grown = SDL_realloc(groups, (size_t)capacity * sizeof *groups);
			if (!grown) solver.failed = true;
			else groups = grown;
		}
		Size size = solver.failed ? (Size){0} : place_group(&solver);
		if (solver.failed || solver.next == first) {
			SDL_free(solver.slots);
			SDL_free(groups);
			return false;
		}
		SDL_memcpy(layout->slots + first, solver.slots, (size_t)(solver.next - first) * sizeof *layout->slots);
		groups[count++] = (GridGroupFrame){
			.first = first, .start = start, .length = across ? size.width : size.height, .cross_length = across ? size.height : size.width
		};
		start += (double)(groups[count - 1].length + layout->section.inter_group_spacing);
	}
	SDL_free(solver.slots);
	if (solver.next >= layout->count) rest = layout->group_count;

	int kept = layout->group_count - rest, total = begin + count + kept;
	if (total > layout->group_capacity) {
		int grown_capacity = SDL_max(total, layout->group_capacity * 2);
		GridGroupFrame *grown = SDL_realloc(layout->groups, (size_t)grown_capacity * sizeof *grown);
		if (!grown) {
			SDL_free(groups);
			return false;
		}
		layout->groups = grown;
		layout->group_capacity = grown_capacity;
	}
	double moved = kept ? start - layout->groups[rest].start : 0;
	if (kept) SDL_memmove(layout->groups + begin + count, layout->groups + rest, (size_t)kept * sizeof *groups);
	if (count) SDL_memcpy(layout->groups + begin, groups, (size_t)count * sizeof *groups);
	for (int i = begin + count; i < total && moved != 0; i++) layout->groups[i].start += moved;
	layout->group_count = total;
	SDL_free(groups);
	return true;
}

// MARK: ---分区---
static float get_boundary_height(GridDimension height, float measured, Size container) {
	return is_estimated(height) && measured >= 0 ? measured : resolve(height, container);
}

static void update_frames(GridSectionLayout *layout) {
	const GridSection *section = &layout->section;
	const EdgeInset *insets = &section->content_insets, *outer = &section->background_insets;
	const Size container = layout->container, content = {maxf(0, container.width - insets->left - insets->right), container.height};
	bool across = scrolls_across(layout);
	float cross_length = 0;
	layout->content_length = 0;
	if (layout->group_count) {
		GridGroupFrame last = grid_layout_get_group_frame(layout, layout->group_count - 1);
		layout->content_length = last.start + (double)last.length;
		for (int i = 0; i < (layout->uniform ? 1 : layout->group_count); i++) cross_length = maxf(cross_length, layout->groups[i].cross_length);
	}
	layout->boundary_changed = false;
	layout->header = (SDL_FRect){insets->left, 0, content.width, get_boundary_height(section->header.height, layout->header_height, content)};
	layout->origin = (SDL_FPoint){insets->left, layout->header.h + insets->top};
	double end = (double)(layout->origin.y + insets->bottom) + (across ? (double)cross_length : layout->content_length);
	layout->footer = (SDL_FRect){insets->left, (float)end, content.width, get_boundary_height(section->footer.height, layout->footer_height, content)};
	layout->height = end + (double)layout->footer.h;
	layout->background = section->has_background ? (SDL_FRect){
		outer->left, outer->top, maxf(0, container.width - outer->left - outer->right), maxf(0, (float)layout->height - outer->top - outer->bottom)
	} : (SDL_FRect){0};
}

static void clear_layout(GridSectionLayout *layout) {
	SDL_free(layout->groups);
	SDL_free(layout->slots);
	layout->groups = NULL;
	layout->slots = NULL;
	layout->group_count = layout->group_capacity = layout->capacity = 0;
}

void grid_layout_deinit(GridSectionLayout *layout) {
	clear_layout(layout);
	SDL_free(layout->sizes);
	*layout = (GridSectionLayout){0};
}

static void *copy_array(const void *array, size_t size, bool *ok) {
	void *copy = array ? SDL_malloc(size) : NULL;
	if (copy) SDL_memcpy(copy, array, size);
	else if (array) *ok = false;
	return copy;
}

bool grid_layout_copy(GridSectionLayout *copy, const GridSectionLayout *layout) {
	size_t groups = layout->uniform ? 1 : (size_t)layout->group_count, items = (size_t)(layout->uniform ? layout->capacity : layout->count);
	bool ok = true;
	*copy = *layout;
	copy->groups = copy_array(layout->groups, SDL_max(1, groups) * sizeof *layout->groups, &ok);
	copy->slots = copy_array(layout->slots, SDL_max(1, items) * sizeof *layout->slots, &ok);
	copy->sizes = NULL; // 只用来查找位置
	if (!ok) grid_layout_deinit(copy);
	return ok;
}

static bool resize_items(GridSectionLayout *layout, int count) {
	size_t size = (size_t)count + 1;
	Size *sizes = SDL_realloc(layout->sizes, size * sizeof *sizes);
	if (sizes) layout->sizes = sizes;
	GridSlot *slots = SDL_realloc(layout->slots, size * sizeof *slots);
	if (slots) layout->slots = slots;
	return sizes && slots;
}

static void reset_items(GridSectionLayout *layout, int first, int count) {
	for (int i = first; i < first + count; i++) layout->sizes[i] = (Size){-1, -1};
}

bool grid_layout_init(GridSectionLayout *layout, const GridSection *section, int count, Size container, bool keeps) {
	keeps = keeps && layout->sizes && layout->count == count;
	clear_layout(layout);
	layout->section = *section;
	layout->count = count;
	if (!keeps) layout->header_height = layout->footer_height = -1;
	layout->container = container;
	layout->dirty_first = 0;
	layout->dirty_last = -1;
	bool ok = count == 0 || (section->group && is_group(section->group));
	layout->uniform = !count || !ok || !has_estimated_item(section->group, false, false);
	if (layout->uniform) {
		SDL_free(layout->sizes);
		layout->sizes = NULL;
		if (ok && count) ok = solve_uniform(layout);
	} else {
		ok = resize_items(layout, count);
		if (ok && !keeps) reset_items(layout, 0, count);
		layout->dirty_last = count - 1;
		if (ok) ok = grid_layout_update(layout);
	}
	if (!ok) {
		clear_layout(layout);
		layout->count = 0;
	}
	update_frames(layout);
	return ok;
}

bool grid_layout_change(GridSectionLayout *layout, int item, int removed, int inserted) {
	int count = layout->count + inserted - removed;
	if (layout->uniform || !count) {
		const GridSection section = layout->section;
		return grid_layout_init(layout, &section, count, layout->container, false);
	}
	if (inserted > removed && !resize_items(layout, count)) return false;
	size_t rest = (size_t)(layout->count - item - removed);
	SDL_memmove(layout->sizes + item + inserted, layout->sizes + item + removed, rest * sizeof *layout->sizes);
	reset_items(layout, item, inserted);
	layout->count = count;
	layout->group_count = 0; // 之后每一组的内容都不同
	layout->dirty_first = 0;
	layout->dirty_last = count - 1;
	return grid_layout_update(layout);
}

bool grid_layout_set_size(GridSectionLayout *layout, int item, Size size) {
	if (layout->uniform || item < 0 || item >= layout->count) return false;
	const GridSlot *slot = &layout->slots[item];
	bool changed = (slot->estimated_width && slot->frame.w != size.width) || (slot->estimated_height && slot->frame.h != size.height);
	layout->sizes[item] = size;
	if (!changed) return false;
	bool clean = layout->dirty_last < layout->dirty_first;
	layout->dirty_first = clean ? item : SDL_min(layout->dirty_first, item);
	layout->dirty_last = clean ? item : SDL_max(layout->dirty_last, item);
	return true;
}

bool grid_layout_set_boundary_height(GridSectionLayout *layout, bool footer, float height) {
	const GridBoundaryItem *item = footer ? &layout->section.footer : &layout->section.header;
	float *measured = footer ? &layout->footer_height : &layout->header_height;
	if (!is_estimated(item->height) || *measured == height) return false;
	bool changed = (footer ? layout->footer.h : layout->header.h) != height;
	*measured = height;
	layout->boundary_changed |= changed;
	return changed;
}

bool grid_layout_needs_update(const GridSectionLayout *layout) {
	return layout->boundary_changed || layout->dirty_last >= layout->dirty_first;
}

bool grid_layout_update(GridSectionLayout *layout) {
	if (!grid_layout_needs_update(layout)) return true;
	bool ok = layout->dirty_last < layout->dirty_first || solve_groups(layout);
	layout->dirty_first = 0;
	layout->dirty_last = -1;
	update_frames(layout);
	return ok;
}

// MARK: ---查找---
int grid_layout_get_group(const GridSectionLayout *layout, int item) {
	return layout->uniform ? item / layout->capacity : find_group_of(layout, item);
}

GridGroupFrame grid_layout_get_group_frame(const GridSectionLayout *layout, int group) {
	if (!layout->uniform) return layout->groups[group];
	GridGroupFrame frame = layout->groups[0];
	frame.first = group * layout->capacity;
	frame.start = (double)group * get_pitch(layout);
	if (group == layout->group_count - 1) frame.length = layout->last_length;
	return frame;
}

GridSlot grid_layout_get_slot(const GridSectionLayout *layout, int item) {
	GridGroupFrame group = grid_layout_get_group_frame(layout, grid_layout_get_group(layout, item));
	GridSlot slot = layout->slots[layout->uniform ? item - group.first : item];
	bool across = scrolls_across(layout);
	slot.frame.x += (float)((double)layout->origin.x + (across ? group.start : 0));
	slot.frame.y = (float)((double)slot.frame.y + (double)layout->origin.y + (across ? 0 : group.start));
	return slot;
}

int grid_layout_find_group(const GridSectionLayout *layout, double start) {
	int last = layout->group_count - 1;
	if (layout->uniform) {
		double pitch = last > 0 ? get_pitch(layout) : 0;
		return pitch > 0 ? (int)SDL_clamp(SDL_floor(start / pitch), 0.0, (double)last) : 0;
	}
	int low = 0, high = last;
	while (low < high) {
		int middle = low + (high - low + 1) / 2;
		if (layout->groups[middle].start <= start) low = middle;
		else high = middle - 1;
	}
	return low;
}

void grid_layout_find_items(const GridSectionLayout *layout, double start, double end, int extra, int *first, int *last) {
	*first = 0;
	*last = -1;
	if (!layout->group_count) return;
	int group = SDL_min(grid_layout_find_group(layout, end) + extra, layout->group_count - 1);
	*first = grid_layout_get_group_frame(layout, SDL_max(0, grid_layout_find_group(layout, start) - extra)).first;
	*last = group + 1 < layout->group_count ? grid_layout_get_group_frame(layout, group + 1).first - 1 : layout->count - 1;
}
