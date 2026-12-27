#pragma once
#include "ScrollGesture.h"
#include "View.h"

// 一个方向的滚动状态。
typedef struct ScrollAxis {
	float position; // 已滚动的距离，始终在内容范围以内
	float content;  // 内容总长度，包含内边距，由 view_layout 计算
	float viewport; // 可见长度

	// 回弹。stretch 为超出边缘的距离，开头为负，末尾为正。
	float stretch;
	float force;    // 手指拉动的距离，阻力使实际移动的距离小得多
	float velocity; // 最近一次移动的速度，每秒
	bool snapping;
	double snap_time;
	float snap_stretch, snap_velocity;

	// 滚轮和翻页的平滑移动。
	bool animating;
	float target;

	// 滚动条。
	bool hovered, dragging;
	float grab;      // 按下的位置到滑块起点的距离
	float expansion; // 指针悬停时变宽，0–1
} ScrollAxis;

enum { SCROLL_SAMPLE_COUNT = 8 };

// 子视图直接添加到 base，布局方式与普通 View 相同，超出的部分通过滚动查看。
// 需要每帧调用 view_update 推进动画，并把所有事件交给 scroll_view_handle_event。
// 主循环应以 renderer_wait_frame 开头，否则画面会明显落后于手指。
typedef struct ScrollView {
	View base;
	bool horizontal, vertical; // 允许滚动的方向，默认只有纵向
	bool bounces;              // 到头后可以继续拉动并回弹，默认开启
	bool shows_bars;           // 默认开启
	SDL_Color bar_color;       // 默认为系统浅色外观的颜色，深色背景上可以换成浅色

	ScrollAxis x, y;
	bool tracking;          // 正在响应当前手势，直到下一次手势开始
	bool tracking_vertical; // 一次手势只沿一个方向滚动
	bool ignore_momentum;   // 已经开始回弹，忽略剩余的惯性
	double event_time, update_time;

	// 触控板事件与屏幕刷新的节奏不同，直接使用会有的帧不动、有的帧移动两次。
	// 所以按时间戳记录位置，显示时取稍早一点的时刻并插值，每帧移动的距离就是均匀的。
	struct { double time; SDL_FPoint offset; } samples[SCROLL_SAMPLE_COUNT];
	int sample_count;
	double latency;   // 显示的时刻比现在早多少秒，自动调整到刚好够用
	SDL_FPoint shown; // 当前显示的位置
	float bar_alpha;
	double bar_hide_time;   // 此后开始淡出
} ScrollView;

ScrollView *scroll_view_create(void);
void scroll_view_init(ScrollView *scroll);

// 立即滚动到指定位置，超出内容范围时停在边缘。返回位置是否有变化。
bool scroll_view_scroll_to(ScrollView *scroll, float x, float y);

// 处理 root 中所有 ScrollView 的滚轮、触控板和滚动条事件。返回 true 时需要重新 view_draw，不需要重新布局。
bool scroll_view_handle_event(View *root, const SDL_Event *event);
bool scroll_view_handle_gesture(View *root, const ScrollGesture *gesture);

// 以下由 View 调用。
void scroll_view_set_content(ScrollView *scroll, float width, float height);
SDL_FPoint scroll_view_get_offset(const ScrollView *scroll); // 当前显示的位置，包含回弹
bool scroll_view_draw_bars(const ScrollView *scroll, ViewDrawContext *ctx);

// 滚动条滑块的起点和长度，相对于视图边缘。内容没有超出时长度为 0。
void scroll_view_get_bar(const ScrollView *scroll, bool vertical, float *start, float *length);
