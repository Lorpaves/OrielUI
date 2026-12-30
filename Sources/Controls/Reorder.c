#include "Reorder.h"

static int SDLCALL compare_paths(const void *a, const void *b) {
	const ReorderPath *x = a, *y = b;
	return x->section != y->section ? x->section - y->section : x->item - y->item;
}

static bool is_same(ReorderPath a, ReorderPath b) {
	return a.section == b.section && a.item == b.item;
}

Reorder *reorder_create(const ReorderPath *paths, int count) {
	Reorder *reorder = SDL_malloc(sizeof *reorder + (size_t)count * sizeof *paths);
	if (!reorder) return NULL;
	*reorder = (Reorder){.dragged = (ReorderPath *)(reorder + 1), .count = count, .crossed = {-1, -1}};
	SDL_memcpy(reorder->dragged, paths, (size_t)count * sizeof *paths);
	SDL_qsort(reorder->dragged, (size_t)count, sizeof *paths, compare_paths);
	return reorder;
}

// path 之前有几个拖动的项，只计算同一个分区。
static int count_before(const Reorder *reorder, ReorderPath path) {
	int count = 0;
	for (int i = 0; i < reorder->count; i++) count += reorder->dragged[i].section == path.section && reorder->dragged[i].item < path.item;
	return count;
}

static int find_dragged(const Reorder *reorder, ReorderPath source) {
	for (int i = 0; i < reorder->count; i++) {
		if (is_same(reorder->dragged[i], source)) return i;
	}
	return -1;
}

bool reorder_is_dragged(const Reorder *reorder, ReorderPath source) {
	return find_dragged(reorder, source) >= 0;
}

bool reorder_is_gap(const Reorder *reorder, ReorderPath shown) {
	if (!reorder->gathered) return reorder_is_dragged(reorder, shown);
	return shown.section == reorder->gap.section && shown.item >= reorder->gap.item && shown.item < reorder->gap.item + reorder->count;
}

ReorderPath reorder_get_source(const Reorder *reorder, ReorderPath shown) {
	if (!reorder->gathered) return shown;
	if (reorder_is_gap(reorder, shown)) return reorder->dragged[shown.item - reorder->gap.item];
	if (shown.section == reorder->gap.section && shown.item >= reorder->gap.item) shown.item -= reorder->count;
	// 现在是第几个没有拖动的项，再加上它前面拖动的。
	for (int i = 0; i < reorder->count; i++) shown.item += reorder->dragged[i].section == shown.section && reorder->dragged[i].item <= shown.item;
	return shown;
}

ReorderPath reorder_get_place(const Reorder *reorder, ReorderPath source) {
	source.item -= count_before(reorder, source);
	return source;
}

ReorderPath reorder_get_shown(const Reorder *reorder, ReorderPath source) {
	if (!reorder->gathered) return source;
	int index = find_dragged(reorder, source);
	if (index >= 0) return (ReorderPath){reorder->gap.section, reorder->gap.item + index};
	source.item -= count_before(reorder, source);
	if (source.section == reorder->gap.section && source.item >= reorder->gap.item) source.item += reorder->count;
	return source;
}

bool reorder_cross(Reorder *reorder, ReorderPath shown, ReorderPath *gap) {
	if (reorder_is_gap(reorder, shown)) {
		reorder_leave(reorder);
		return false;
	}
	ReorderPath source = reorder_get_source(reorder, shown);
	if (is_same(source, reorder->crossed)) return false; // 大小不同时，越过之后指针可能仍然在它上面
	reorder->crossed = source;
	*gap = shown;
	// 与系统相同，指针一进入某一项，它就让到另一边。
	if (shown.section == reorder->gap.section && shown.item >= reorder->gap.item) gap->item += 1 - reorder->count;
	return true;
}

void reorder_leave(Reorder *reorder) {
	reorder->crossed = (ReorderPath){-1, -1};
}

void reorder_get_move(const Reorder *reorder, int index, ReorderPath *from, ReorderPath *to) {
	// 前面的几项已经依次放在缺口中，后面的还在原来的位置。
	ReorderPath source = reorder->dragged[index], gap = reorder->gap;
	Reorder moved = {.dragged = reorder->dragged, .count = index, .gathered = true, .gap = gap};
	// 缺口前面没有拖动的项，加上夹在其中、还没有移动的项。
	int waiting = 0;
	for (int i = index; i < reorder->count; i++) {
		ReorderPath path = reorder->dragged[i];
		if (path.section != gap.section) continue;
		waiting += reorder_get_place(reorder, path).item < gap.item;
	}
	moved.gap.item = gap.item + waiting;
	*from = index ? reorder_get_shown(&moved, source) : source;
	bool before = from->section == gap.section && from->item < moved.gap.item;
	*to = (ReorderPath){gap.section, moved.gap.item + index - before};
}
