#pragma once
#include "View/View.h"

// 液态玻璃，用法与 NSGlassEffectView 相同：内容直接添加为子视图，圆角设置 base.corner_radius。
//
//	GlassEffectView *glass = glass_effect_view_create();
//	glass->base.corner_radius = (CornerRadii){22, 22, 22, 22};
//	view_add_subview(&glass->base, &button->base);
//
// 后面的画面会在边缘折射，窗口激活时上下边缘有高光。自带阴影，设置 base.shadow 后用自己的。
// 没有染色时，文字用 COLOR_TEXT 就会随外观变化；染色后用 glass_get_content_color 得到合适的颜色。
// 只能透出同一个窗口中的内容。每一块都需要单独取景，不要在列表的每一行中使用。
typedef struct GlassEffectView {
	View base;
	GlassEffect effect; // 样式、染色、色调和深浅，默认为 Regular，深浅随外观变化，色调跟随系统
	// 与 NSGlassEffectView 的 effectIsInteractive 相同：按住时有弹性地放大，手指处有淡淡的光。
	// 默认关闭。只有变化的效果，需要点击时使用玻璃样式的 Button。
	bool effect_is_interactive;

	GlassEffect shown; // 动画途中显示的样子，由动画填写
	bool tracking;     // 正在按住
} GlassEffectView;

GlassEffectView *glass_effect_view_create(void);
static inline View *glass_effect_view_as_view(GlassEffectView *control) { return control ? &control->base : NULL; }
void glass_effect_view_init(GlassEffectView *glass);
void glass_effect_view_set_effect(GlassEffectView *glass, GlassEffect effect); // 忽略 effect.press，它由控件填写

// 与 NSGlassEffectContainerView 相同：里面的几块玻璃画成一个整体，靠近时像水滴一样连在一起，绘制也更快。
// 最多合并 8 块，样式以第一块为准。
typedef struct GlassEffectContainerView {
	View base;
} GlassEffectContainerView;

GlassEffectContainerView *glass_effect_container_view_create(void);
static inline View *glass_effect_container_view_as_view(GlassEffectContainerView *control) { return control ? &control->base : NULL; }
void glass_effect_container_view_init(GlassEffectContainerView *container);
// 与 NSGlassEffectContainerView 的 spacing 相同，默认为 0。两块玻璃的距离小于它时边缘互相凸起，
// 小于一半时连上，重叠后成为一整块。为 0 时碰到才连上。
void glass_effect_container_view_set_spacing(GlassEffectContainerView *container, float spacing);
