#pragma once
#include "View/View.h"

// 液态玻璃，用法与 NSGlassEffectView 相同：内容直接添加为子视图，圆角设置 base.corner_radius。
//
//	GlassEffectView *glass = glass_effect_view_create();
//	glass->base.corner_radius = (CornerRadii){22, 22, 22, 22};
//	view_add_subview(&glass->base, &button->base);
//
// 后面的画面会在边缘折射，窗口激活时上下边缘有高光。自带阴影，设置 base.shadow 后用自己的。
// 只能透出同一个窗口中的内容。每一块都需要单独取景，不要在列表的每一行中使用。
typedef struct GlassEffectView {
	View base;
	GlassEffect effect; // 样式、染色、色调和深浅，默认为浅色的 Regular，最透明
} GlassEffectView;

GlassEffectView *glass_effect_view_create(void);
void glass_effect_view_init(GlassEffectView *glass);

// 与 NSGlassEffectContainerView 相同：里面的几块玻璃画成一个整体，靠近时像水滴一样连在一起，绘制也更快。
// 最多合并 8 块，样式以第一块为准。
typedef struct GlassEffectContainerView {
	View base;
} GlassEffectContainerView;

GlassEffectContainerView *glass_effect_container_view_create(void);
void glass_effect_container_view_init(GlassEffectContainerView *container);
// 两块玻璃相距多少时开始连接，默认为 0。
void glass_effect_container_view_set_spacing(GlassEffectContainerView *container, float spacing);
