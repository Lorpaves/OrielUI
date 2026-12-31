#pragma once
#include "Graphics/Path.h"
#include "View/PathDraw.h"
#include "View/View.h"

// 显示一个 Path，可以填充和描边，颜色、线宽和显示的范围都能带动画。
//
//	Path *check = path_create_svg("M4 12l6 6L20 6");
//	Shape *icon = shape_create(check);
//	icon->view_box = (SDL_FRect){0, 0, 24, 24}; // 图标设计时的大小，显示时缩放到视图的大小
//	icon->fill_color.a = 0;
//	icon->stroke_color = blue;
//	icon->stroke.width = 2;
typedef struct Shape {
	View base;
	Path *path; // 借用，多个 Shape 可以共用。修改后重新 view_draw，大小由内容决定时还要重新布局
	// 宽和高不为 0 时，把 path 中的这个范围等比例缩放到整个视图，线宽一起缩放。
	// 否则 path 的坐标从视图的左上角算起，不缩放。
	SDL_FRect view_box;

	SDL_Color fill_color; // 默认黑色，深色外观为白色
	// 渐变，设置后代替上面的颜色。借用，可以由多个视图共用，start 和 end 相对于视图的大小。
	const Gradient *fill_gradient;
	bool even_odd;        // 重叠奇数次的部分才填充，默认重叠的部分都填充
	SDL_Color stroke_color; // 默认透明，不描边
	const Gradient *stroke_gradient; // 与 fill_gradient 相同
	StrokeStyle stroke;     // 默认宽 1。trim_start 和 trim_end 默认为 0 和 1

	// 生成的蒙版，形状和大小没有变化时重复使用，改变颜色不需要重新生成。
	PathCache fill_mask, stroke_mask;
} Shape;

Shape *shape_create(Path *path);
static inline View *shape_as_view(Shape *control) { return control ? &control->base : NULL; }
void shape_init(Shape *shape, Path *path);
void shape_deinit(Shape *shape);

// 由 View 调用，画出的范围，可能超出视图。
SDL_FRect shape_get_drawn_bounds(const Shape *shape);
