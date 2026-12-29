#pragma once
#include "Graphics/Path.h"
#include "View.h"

// 在视图中使用 Path，由 Shape 和 View 的 clip_path 共用。

// path 的坐标怎样换算到视图中：先乘以 scale，再加上 x、y，相对于视图的左上角。
typedef struct PathPlacement {
	float scale, x, y;
} PathPlacement;

// view_box 的宽和高不为 0 时，把这个范围等比例缩放到整个视图并居中，否则不缩放。
PathPlacement path_get_placement(const View *view, SDL_FRect view_box);

// 生成的蒙版，形状和大小没有变化时重复使用。
typedef struct PathCache {
	PathMask mask;
	struct { Uint32 version, even_odd; float scale, x, y; StrokeStyle style; SDL_Rect region; } key;
} PathCache;

// 需要时重新生成。style 为 NULL 时填充。rect 返回蒙版的位置，已经加上 ctx 的 offset，正好对齐到像素。
// 没有任何内容时 cache->mask.surface 为 NULL。
bool path_cache_update(PathCache *cache, const Path *path, const View *view, SDL_FRect view_box, const StrokeStyle *style,
	bool even_odd, const ViewDrawContext *ctx, SDL_FRect *rect);
void path_cache_clear(PathCache *cache);
