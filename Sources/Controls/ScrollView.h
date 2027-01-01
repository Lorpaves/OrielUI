#pragma once
#include "Control.h"
#include "Platform/ScrollGesture.h"
#include "View/View.h"

// 一个方向的滚动状态。
typedef struct ScrollAxis {
	double position; // 已滚动的距离，始终在内容范围以内。内容很长时，单精度会丢掉很小的移动
	double content;  // 内容总长度，包含内边距，由 view_layout 计算。这里的长度都是放大之后的
	float viewport; // 可见长度

	// 回弹。stretch 为超出边缘的距离，开头为负，末尾为正。
	float stretch;
	float force;    // 手指拉动的距离，阻力使实际移动的距离小得多
	float velocity; // 最近一次移动的速度，每秒
	bool snapping;
	double snap_time;
	float snap_stretch, snap_velocity;

	// 点按滚动条翻页时的平滑移动。
	bool animating;
	double target;
	// 松手后滑到 target_offset 返回的位置，从松手时的速度开始减速。glide_rate 为 0 时没有。
	double glide_time, glide_rest, glide_push, glide_rate;
	double start; // 这次滚动开始时的位置
	bool direct;  // 这次滚动由屏幕上的手指产生

	// 滚动条。
	bool hovered, dragging;
	float grab;      // 按下的位置到滑块起点的距离
	float expansion; // 指针悬停时变宽，0–1
	bool occupies;   // 滚动条占用一列，内容让出它的位置
} ScrollAxis;

// 与 NSScroller.Style 相同。
typedef enum ScrollBarStyle {
	SCROLL_BAR_AUTOMATIC, // 跟随系统设置，接上鼠标时系统一般会始终显示
	SCROLL_BAR_OVERLAY,   // 盖在内容上面，只在滚动时显示
	SCROLL_BAR_LEGACY     // 内容放不下时始终显示，占用一列，不盖住内容
} ScrollBarStyle;

// 放大的状态。
typedef struct ScrollMagnification {
	float value;        // 现在的倍数
	SDL_FPoint content; // 没有放大时内容的大小
	bool live;          // 正在用两指缩放
	float start;        // 这次缩放开始时的倍数
	bool animating;
	double start_time;  // 动画第一帧的时间，0 为还没有开始
	struct { float value; SDL_FPoint origin; } from, to; // 倍数，以及左上角显示的位置
} ScrollMagnification;

// 用键盘滚动的状态。
typedef struct ScrollKeyboard {
	bool active, vertical;
	SDL_Keycode key;  // 正在按住的键，松开之后为 0
	float direction, speed, velocity; // speed 为最快的速度
	double position;  // 可能超出边缘
	double minimum, target; // 轻按一次到达的位置，以及松开后停下的位置
} ScrollKeyboard;

enum { SCROLL_SAMPLE_COUNT = 8 };

// 子视图直接添加到 base，布局方式与普通 View 相同，超出的部分通过滚动查看。
// 主循环以 renderer_wait_frame 开头，用 view_update 推进动画，并把所有事件交给 view_handle_event。
// 缺少开头的等待时，画面会明显落后于手指。
typedef struct ScrollView ScrollView;

struct ScrollView {
	View base;
	bool horizontal, vertical; // 允许滚动的方向，默认只有纵向
	bool bounces;              // 到头后可以继续拉动并回弹，默认开启
	bool shows_bars;           // 默认开启
	SDL_Color bar_color;       // a 为 0 时使用系统的颜色，随外观变化。外观为浅色但背景很深时，可以换成浅色
	ScrollBarStyle bar_style;  // 与 scrollerStyle 相同，改变后需要 view_set_needs_layout。Linux 和 Windows 上默认为 SCROLL_BAR_OVERLAY
	ControlSize bar_size;      // 与 NSScroller 的 controlSize 相同，小号和最小的更窄
	// 那一边还有内容时，靠近边缘的这段距离逐渐变得透明，滚到头时逐渐恢复。默认为 0，不淡出。
	// 只影响内容，不包括自己的背景和滚动条。停住的标题下面不淡出。
	float edge_fade;
	float line_scroll;         // 一行有多高，与 verticalLineScroll 相同，默认 10。拖放停在边缘时按它决定滚动的快慢，TableView 使用行高
	// 决定松手后停在哪里，用来分页或对齐内容，与 scrollViewWillEndDragging:withVelocity:targetContentOffset: 相同。
	// start 为开始滚动时的位置，velocity 为松手时每秒移动的距离，target 为按惯性会停下的位置。返回真正停下的位置。
	// 没有设置时按系统的惯性滚动。鼠标滚轮在停止转动后调用。放大之后，这些距离仍然使用内容的坐标。
	double (SDLCALL *target_offset)(ScrollView *scroll, bool vertical, double start, double target, float velocity);

	// 触控板或触屏两指缩放内容，触控板轻点两下在 1 倍和 1.5 倍之间切换，与 NSScrollView 的同名属性相同。默认关闭。
	// 只改变显示的大小，不重新布局。放大之后，即使没有开启那个方向的滚动，也可以滚动查看。
	// TableView 和 GridView 不支持。不要用在最外层的视图上，否则菜单也会跟着放大。
	bool allows_magnification;
	float min_magnification, max_magnification; // 默认 0.25 和 4。手指可以稍微超过，松手后弹回
	void (SDLCALL *magnification_changed)(ScrollView *scroll); // 倍数改变时调用，包括动画的每一帧。相当于观察 magnification

	// 自己或者里面的视图是第一响应者，并且没有处理这个键时，用方向键、PageUp、PageDown、Home 和 End 滚动，按住 Option 为一页，Command 为到头。
	// 与 UIScrollView 的同名属性相同，默认开启。里面没有可以取得焦点的控件时（如文章），把 base.focus_rule 设为 FOCUS_ALWAYS，
	// 再关闭 shows_focus_ring，点击之后就可以用键盘滚动。TableView、GridView 和 TextView 有自己的规则。
	bool allows_keyboard_scrolling;

	ScrollMagnification magnification;
	ScrollKeyboard keyboard;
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
	bool prefers_legacy_bars; // 系统设置为始终显示滚动条
	bool tiling;              // 正在 scroll_view_tile 中
	SDL_FPoint tiled_content, tiled_size; // 上一次 scroll_view_tile 时内容和自己的大小
	float bar_alpha;
	double bar_hide_time;   // 此后开始淡出
	double wheel_time;      // 滚轮最近一次转动的时间，之后需要停到 target_offset。没有时为 0
	float wheel_direction;
	// 停住的标题离顶部和底部还有多远，已经停住时为 0，没有时为 FLT_MAX。标题靠近时，这一边不再淡出。由 TableView 和 GridView 填写。
	float header_distance, footer_distance;
};

ScrollView *scroll_view_create(void);
static inline View *scroll_view_as_view(ScrollView *control) { return control ? &control->base : NULL; }
void scroll_view_init(ScrollView *scroll);
void scroll_view_set_axes(ScrollView *scroll, bool horizontal, bool vertical); // 允许滚动的方向
void scroll_view_set_shows_bars(ScrollView *scroll, bool shows_bars);
void scroll_view_set_bar_color(ScrollView *scroll, SDL_Color bar_color);
void scroll_view_set_bar_style(ScrollView *scroll, ScrollBarStyle bar_style);
void scroll_view_set_bar_size(ScrollView *scroll, ControlSize bar_size);
void scroll_view_set_edge_fade(ScrollView *scroll, float edge_fade);

// 在 ScrollView 的基础上实现新的控件时，复制它们再添加自己的方法，见 view_class_inherit。
extern const ViewClass scroll_view_class;
extern const ViewResponder scroll_view_responder;

// 立即滚动到指定位置，超出内容范围时停在边缘。返回位置是否有变化。放大之后仍然使用内容的坐标，与 scrollPoint: 相同。
bool scroll_view_scroll_to(ScrollView *scroll, float x, float y);
// 与上面相同，但是平滑滚动，相当于 setContentOffset:animated:。途中再次调用时从现在的位置继续。
void scroll_view_scroll_to_animated(ScrollView *scroll, float x, float y);

// 平滑滚动最短的距离，让 rect 完整显示，放不下时显示开头。rect 与子视图的 x、y 使用同一坐标。
// 返回滚动结束后的位置。
SDL_FPoint scroll_view_reveal(ScrollView *scroll, SDL_FRect rect);

float scroll_view_get_magnification(const ScrollView *scroll);
// 与 setMagnification:centeredAtPoint: 相同，超出范围时取最小或最大的倍数。point 的位置不动，与子视图的 x、y 使用同一坐标。
// 不需要开启 allows_magnification。
void scroll_view_set_magnification(ScrollView *scroll, float magnification, SDL_FPoint point, bool animated);
// 与 magnifyToFitRect: 相同，让 rect 刚好放得下，并位于中间。
void scroll_view_magnify_to_fit(ScrollView *scroll, SDL_FRect rect, bool animated);

// 设置内容的大小。自己排列子视图时（如 TableView）在 LAYOUT_POSITION 中调用，其他时候由 ScrollView 自己调用。
void scroll_view_set_content(ScrollView *scroll, float width, float height);
// 与 NSScrollView 的 tile 相同，内容的大小改变之后，决定始终显示的滚动条是否占用一列，改变时重新排列自己。返回是否改变。
// 自己排列子视图时，在 LAYOUT_POSITION 的最后调用。在 prepare_draw 中改变了内容的大小时也要调用。
bool scroll_view_tile(ScrollView *scroll);
// 内容在可见区域上方增加或减少了 dy，同步移动位置，让看到的内容不动。不会打断正在进行的滚动，之后需要重新设置内容的大小。
void scroll_view_shift(ScrollView *scroll, double dy);
SDL_FPoint scroll_view_get_offset(const ScrollView *scroll); // 当前显示的位置，包含回弹，保存在 base.bounds_origin 中

// 滚动条滑块的起点和长度，相对于视图边缘。内容没有超出时长度为 0。
void scroll_view_get_bar(const ScrollView *scroll, bool vertical, float *start, float *length);
