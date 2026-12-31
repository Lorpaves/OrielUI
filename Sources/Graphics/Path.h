#pragma once
#include <SDL3/SDL.h>

// 由直线和曲线组成的图形，用 Shape 显示。y 轴向下，角度以度为单位，从右侧开始顺时针增加。
//
//	Path *check = path_create();
//	path_move_to(check, 4, 12);
//	path_line_to(check, 10, 18);
//	path_line_to(check, 20, 6);
//
//	Path *heart = path_create_svg("M12 21C5 15 2 12 2 8a5 5 0 0 1 10-2 5 5 0 0 1 10 2c0 4-3 7-10 13z");
typedef struct Path Path;

Path *path_create(void);
// data 为 SVG 中 <path> 的 d 属性，支持全部命令。格式错误时返回 NULL。
Path *path_create_svg(const char *data);
// 多持有一份引用，之后多调用一次 path_destroy，与 SDL_Surface 相同。返回 path。
Path *path_retain(Path *path);
void path_destroy(Path *path); // 归还一份引用，最后一份归还时释放
void path_clear(Path *path);

void path_move_to(Path *path, float x, float y);
void path_line_to(Path *path, float x, float y);
void path_quad_to(Path *path, float control_x, float control_y, float x, float y);
void path_curve_to(Path *path, float control1_x, float control1_y, float control2_x, float control2_y, float x, float y);
void path_close(Path *path); // 用直线连接到这一段的起点

// 圆弧从 start 度开始，经过 sweep 度，负数为逆时针。前面还有没闭合的内容时，先用直线连接到圆弧的起点。
void path_add_arc(Path *path, float center_x, float center_y, float radius, float start, float sweep);
void path_add_rect(Path *path, SDL_FRect rect, float corner_radius);
void path_add_ellipse(Path *path, SDL_FRect rect);
bool path_add_svg(Path *path, const char *data); // 格式错误时返回 false，之前的部分仍然添加

SDL_FRect path_get_bounds(const Path *path); // 包括曲线的控制点，可能略大
// point 是否在填充的范围以内。
bool path_contains(const Path *path, SDL_FPoint point, bool even_odd);
Uint32 path_get_version(const Path *path);   // 每次修改后都不同，不同的对象也不会相同

typedef enum LineCap {
	LINE_CAP_BUTT, // 到端点为止
	LINE_CAP_ROUND,
	LINE_CAP_SQUARE // 向外延长线宽的一半
} LineCap;

typedef enum LineJoin {
	LINE_JOIN_MITER, // 尖角，过于尖锐时改为斜角
	LINE_JOIN_ROUND,
	LINE_JOIN_BEVEL
} LineJoin;

typedef struct StrokeStyle {
	float width;
	LineCap cap;
	LineJoin join;
	float dash, gap;  // 虚线每一段和间隔的长度，dash 为 0 时是实线
	float dash_phase; // 从虚线的什么位置开始，逐渐改变时虚线会流动
	float trim_start, trim_end; // 只画其中的一段，0–1
} StrokeStyle;

// 以下由 Shape 使用。蒙版为白色，不透明度表示每个像素被盖住了多少。
typedef struct PathMask {
	SDL_Surface *surface; // 没有内容时为 NULL
	SDL_Rect rect;        // 以像素为单位的位置
} PathMask;

// 坐标先乘以 scale 再加上 offset，得到像素。region 不为 NULL 时只生成这个范围。style 中的长度已经以像素为单位。
bool path_fill_mask(const Path *path, float scale, SDL_FPoint offset, bool even_odd, const SDL_Rect *region, PathMask *mask);
bool path_stroke_mask(const Path *path, float scale, SDL_FPoint offset, const StrokeStyle *style, const SDL_Rect *region, PathMask *mask);
