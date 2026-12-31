#pragma once
#include "Control.h"
#include "Graphics/Gradient.h"
#include "View/View.h"

// 与 NSProgressIndicator.Style 相同。
typedef enum ProgressIndicatorStyle {
	PROGRESS_INDICATOR_STYLE_BAR,     // 长条，默认占满父视图的宽度
	PROGRESS_INDICATOR_STYLE_SPINNING // 不知道进度时为转圈，知道时为圆环
} ProgressIndicatorStyle;

// 进度条、圆环和转圈，用法与 NSProgressIndicator 相同，外观与 macOS 27 一致，三个平台都一样。
//
//	ProgressIndicator *download = progress_indicator_create(PROGRESS_INDICATOR_STYLE_BAR);
//	progress_indicator_set_indeterminate(download, false); // 默认为不知道进度
//	progress_indicator_set_value(download, 40);            // 默认从 0 到 100
//
//	ProgressIndicator *loading = progress_indicator_create(PROGRESS_INDICATOR_STYLE_SPINNING);
//	progress_indicator_start_animation(loading);
//
// 滚动到看不见的地方时不更新，不占用 CPU。
typedef struct ProgressIndicator {
	View base;
	ProgressIndicatorStyle style;
	ControlSize control_size;
	// 不知道进度，默认为 true，与 NSProgressIndicator 相同。这时不显示 value，用 progress_indicator_start_animation 开始动。
	bool indeterminate;
	double value;                // 用 progress_indicator_set_value 修改
	double min_value, max_value; // 默认为 0 和 100，用同名的 progress_indicator_set_* 修改
	// 停止之后是否仍然显示，默认为 true。为 false 时留出位置但是不显示。只用于不知道进度的时候。
	bool displayed_when_stopped;

	// 以下由 ProgressIndicator 管理。
	bool animating;    // 只读，已经开始
	bool displayed;    // 已经画出来过，之前设置进度时直接到位
	bool drawn;        // 上次更新之后画出来过，否则在看不见的地方，不需要更新
	Uint64 start_time; // 开始动的时间，还没有画过时为 0
	Uint64 elapsed;    // 已经动了多久
	float position;    // 显示的进度，0–1，动画途中由动画填写
	Gradient pill;     // 来回移动的一段的颜色
	struct PathCache *caches; // 转圈中斜着的四条，或者圆环
} ProgressIndicator;

ProgressIndicator *progress_indicator_create(ProgressIndicatorStyle style);
static inline View *progress_indicator_as_view(ProgressIndicator *control) { return control ? &control->base : NULL; }
void progress_indicator_init(ProgressIndicator *indicator, ProgressIndicatorStyle style);
void progress_indicator_deinit(ProgressIndicator *indicator); // 不释放 ProgressIndicator 本身

// 用 0.5 秒变到新的进度，与系统相同，第一次显示之前直接到位。超出范围时为最近的一端。
void progress_indicator_set_value(ProgressIndicator *indicator, double value);
void progress_indicator_set_indeterminate(ProgressIndicator *indicator, bool indeterminate);
void progress_indicator_set_control_size(ProgressIndicator *indicator, ControlSize size);
void progress_indicator_set_min_value(ProgressIndicator *indicator, double min_value);
void progress_indicator_set_max_value(ProgressIndicator *indicator, double max_value);
void progress_indicator_set_displayed_when_stopped(ProgressIndicator *indicator, bool displayed_when_stopped);
void progress_indicator_start_animation(ProgressIndicator *indicator);
void progress_indicator_stop_animation(ProgressIndicator *indicator);
