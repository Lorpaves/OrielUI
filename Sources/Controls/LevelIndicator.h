#pragma once
#include "View/View.h"

typedef struct LevelIndicator LevelIndicator;

// 与 NSLevelIndicator.Style 相同。
typedef enum LevelIndicatorStyle {
	LEVEL_INDICATOR_STYLE_CONTINUOUS_CAPACITY, // 连续的一条，如剩余空间
	LEVEL_INDICATOR_STYLE_DISCRETE_CAPACITY,   // 一格一格，如电量，格数为 max_value - min_value
	LEVEL_INDICATOR_STYLE_RATING               // 星级
} LevelIndicatorStyle;

// 电量、剩余空间和星级，用法与 NSLevelIndicator 相同，尺寸与 macOS 27 一致，三个平台都一样。
//
//	LevelIndicator *battery = level_indicator_create(LEVEL_INDICATOR_STYLE_DISCRETE_CAPACITY);
//	battery->max_value = 10;
//	level_indicator_set_thresholds(battery, 7, 9); // 达到 7 为黄色，达到 9 为红色
//	level_indicator_set_value(battery, 4);
//
// 数值越小越需要注意时（如电量），让 critical 小于 warning：小于等于 critical 为红色，小于等于 warning 为黄色，与 NSLevelIndicator 相同。
struct LevelIndicator {
	View base;
	LevelIndicatorStyle style; // 创建之后不能改变
	// 以下直接修改后调用 view_set_needs_display。
	double value;
	double min_value, max_value; // 默认为 0 和 5
	double warning_value, critical_value; // 相等时不使用，默认都为 0
	SDL_Color fill_color, warning_color, critical_color; // 默认为系统的绿色、黄色和红色，星级默认为灰色
	bool enabled;
	bool editable; // 用户可以点击和拖动来修改，星级再点一次最后一颗时清空，默认关闭
	void (SDLCALL *on_change)(LevelIndicator *indicator); // 用户改变数值之后调用，里面可以释放控件自己

	// 以下由 LevelIndicator 管理。
	bool tracking;
	double pressed_value; // 按下之前的数值
	struct PathCache *star_cache;
};

LevelIndicator *level_indicator_create(LevelIndicatorStyle style);
static inline View *level_indicator_as_view(LevelIndicator *control) { return control ? &control->base : NULL; }
void level_indicator_set_value(LevelIndicator *indicator, double value); // 限制在范围以内，不调用 on_change
void level_indicator_set_thresholds(LevelIndicator *indicator, double warning, double critical);
void level_indicator_set_editable(LevelIndicator *indicator, bool editable);
