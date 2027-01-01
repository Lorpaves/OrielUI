#include "ScrollView.h"
#include "Platform/TouchpadGesture.h"
#include "View/Animation.h"
#include "Foundation/utils.h"
#include <float.h>

// 以下数值与 macOS 的 NSScrollView 一致，由系统函数和 NSScroller 实测得到。
#define STRETCH_RESISTANCE 20.0f // 手指移动 20，内容只移动 1
#define SNAP_AMPLITUDE 0.31f     // 惯性撞到边缘时冲出的幅度
#define SNAP_DAMPING 12.5f       // 回弹的衰减速度
// 以下用于屏幕上的手指，从 NSScrollingBehaviorConcurrentVBL、_NSScrollingRubberbandFilter 和 _NSScrollingMomentumBasCalculator 中读取。
#define DIRECT_STRETCH 0.55f       // 拉过头时，开始的一小段移动手指的多少
#define DIRECT_DECELERATION 0.998f // 速度每毫秒变为多少倍
#define DIRECT_SNAP 0.99f          // 超出边缘的距离每毫秒变为多少倍
#define DIRECT_BAR_LANE 20.0f      // 可以从滑块旁边多远处按住它
#define DETENT_RANGE 0.05f        // 缩放经过 1 倍和 0.5 倍时，在 5% 以内变慢
#define SMART_MAGNIFICATION 1.5f // 两指轻点两下放大多少
#define MAGNIFY_ANIMATION ANIMATION_CURVE(0.25f, 0.25f, 0.1f, 0.25f, 1) // 系统动画默认的时间和曲线
#define BAR_INSET 3.0f

// 以下用于键盘，从 UIKit 的 _UIScrollViewScrollingAnimator 中读取，与 WebKit 相同。
#define KEY_LINE 40.0f        // 方向键一次的距离
#define KEY_PAGE 0.8f         // 一页为可见长度的多少倍
#define KEY_SPEED 25.0f       // 按住时最快每秒移动多少次
#define KEY_BOUNCE 5000.0f    // 到头之后继续按住时的力
#define KEY_STIFFNESS 109.0f
#define KEY_DAMPING 20.0f

// 以下没有公开的数值，按观感选取。
#define BAR_HOLD_TIME 0.5
#define BAR_FADE_TIME 0.25
#define BAR_EXPAND_TIME 0.15
#define PAGE_SPEED 18.0f         // 点按滚动条翻页时移动的快慢
#define REVEAL_MARGIN 8.0f       // 滚动到某个子视图时，四周多露出一些
#define GLIDE_RATE 11.0          // 松手后滑到指定位置的快慢
#define MOMENTUM_TIME 0.325f     // 按惯性会继续移动 velocity 的多少倍
#define WHEEL_REST 0.12          // 滚轮停止多久后，停到指定的位置
#define WHEEL_VELOCITY 1000.0f

// 滚动条的尺寸，从 NSScrollerImp 的几种子类中读取。
typedef struct BarMetrics {
	float width, expanded_width, min_length; // 只在滚动时显示的
	float legacy_width, legacy_min_length;   // 始终显示的
} BarMetrics;

static const BarMetrics *get_bar_metrics(const ScrollView *scroll) {
	static const BarMetrics regular = {6, 11, 26, 11, 20}, small = {4, 9, 26, 7, 16};
	return scroll->bar_size == CONTROL_SIZE_SMALL || scroll->bar_size == CONTROL_SIZE_MINI ? &small : &regular;
}

static bool has_legacy_bars(const ScrollView *scroll) {
	return scroll->bar_style == SCROLL_BAR_LEGACY || (scroll->bar_style == SCROLL_BAR_AUTOMATIC && scroll->prefers_legacy_bars);
}

// 始终显示时占用的一列，也是指针可以按住滚动条的范围。
static float get_bar_lane(const ScrollView *scroll) {
	const BarMetrics *metrics = get_bar_metrics(scroll);
	return (has_legacy_bars(scroll) ? metrics->legacy_width : metrics->expanded_width) + BAR_INSET * 2;
}

static EdgeInset SDLCALL get_occupied_edges(const View *view) {
	const ScrollView *scroll = TO_VIEW(view, ScrollView);
	return (EdgeInset){.right = scroll->y.occupies ? get_bar_lane(scroll) : 0, .bottom = scroll->x.occupies ? get_bar_lane(scroll) : 0};
}

// 显示内容的范围，不包括始终显示的滚动条。
static Size get_visible_size(const ScrollView *scroll) {
	const EdgeInset edges = get_occupied_edges(&scroll->base);
	return (Size){SDL_max(0, scroll->base.width - edges.right), SDL_max(0, scroll->base.height - edges.bottom)};
}

// MARK: ---Axis---
static double get_max(const ScrollAxis *axis) {
	return SDL_max(0.0, axis->content - (double)axis->viewport);
}

static double clamp_position(const ScrollAxis *axis, double position) {
	return SDL_clamp(position, 0.0, get_max(axis));
}

// 拉动 force 时超出边缘的距离，手指拉得越远阻力越大，最多为可见的长度。
static float get_stretch(const ScrollAxis *axis, float force) {
	if (!axis->direct) return force / STRETCH_RESISTANCE;
	float pull = SDL_fabsf(force) * DIRECT_STRETCH;
	return axis->viewport > 0 ? SDL_copysignf(pull * axis->viewport / (axis->viewport + pull), force) : 0;
}

// 与 get_stretch 相反。
static float get_force(const ScrollAxis *axis, float stretch) {
	if (!axis->direct) return stretch * STRETCH_RESISTANCE;
	float distance = SDL_min(SDL_fabsf(stretch), axis->viewport * 0.95f);
	return axis->viewport > 0 ? SDL_copysignf(distance * axis->viewport / (DIRECT_STRETCH * (axis->viewport - distance)), stretch) : 0;
}

static bool can_scroll(const ScrollAxis *axis, bool enabled, float delta) {
	if (!enabled) return false;
	double from = axis->animating ? axis->target : axis->position;
	return clamp_position(axis, from + delta) != from;
}

static void start_snap(ScrollAxis *axis, float velocity, double time) {
	axis->snapping = true;
	axis->snap_time = time;
	axis->snap_stretch = axis->stretch;
	axis->snap_velocity = velocity;
	axis->force = 0;
}

static void stop_motion(ScrollAxis *axis) {
	axis->animating = axis->snapping = false;
	axis->glide_rate = 0;
}

// 从现在的位置和速度滑到 target，不会冲过头。
static void start_glide(ScrollAxis *axis, double target, float velocity, double time) {
	target = clamp_position(axis, target);
	double rest = axis->position - target;
	if (rest * (double)velocity > 0) velocity = 0; // 方向相反，先停下
	double rate = SDL_fabs(rest) > 0.01 ? SDL_max(GLIDE_RATE, SDL_fabs((double)velocity / rest)) : GLIDE_RATE;
	stop_motion(axis);
	axis->animating = true;
	axis->target = target;
	axis->glide_time = time;
	axis->glide_rest = rest;
	axis->glide_push = (double)velocity + rest * rate;
	axis->glide_rate = rate;
}

// 跟随手指或惯性移动。返回惯性是否撞到边缘，此后剩余的惯性不再起作用。
static bool move_axis(ScrollAxis *axis, float delta, bool momentum, bool bounces, double time) {
	if (axis->force != 0) {
		float force = axis->force + delta;
		if (force * axis->force > 0) {
			axis->force = force;
			axis->stretch = get_stretch(axis, force);
			return false;
		}
		axis->force = axis->stretch = 0; // 拉回边缘以内，剩余的距离继续滚动
		delta = force;
	}
	double position = clamp_position(axis, axis->position + (double)delta);
	float rest = (float)(axis->position + (double)delta - position);
	axis->position = position;
	if (rest == 0) return false;
	if (momentum) {
		if (bounces) start_snap(axis, axis->velocity, time);
		return true;
	}
	if (bounces && get_max(axis) > 0) {
		axis->force = rest;
		axis->stretch = get_stretch(axis, rest);
	}
	return false;
}

// 回弹开始后 t 秒时超出边缘的距离。
static float get_snap(const ScrollAxis *axis, float t) {
	if (!axis->direct) return (axis->snap_stretch + axis->snap_velocity * t * SNAP_AMPLITUDE) * SDL_expf(-SNAP_DAMPING * t);
	float slide = axis->snap_velocity / 1000 * DIRECT_DECELERATION / (1 - DIRECT_DECELERATION) * (1 - SDL_powf(DIRECT_DECELERATION, t * 1000));
	return (axis->snap_stretch + slide) * SDL_powf(DIRECT_SNAP, t * 1000);
}

static bool update_axis(ScrollAxis *axis, double time, float elapsed) {
	bool changed = false;
	if (axis->snapping) {
		float t = (float)SDL_max(0.0, time - axis->snap_time);
		float stretch = get_snap(axis, t);
		// 冲出边缘时从 0 开始变大，过了最高点（约 0.1 秒）才判断是否结束。
		if (t > (axis->direct ? 0.1f : 1 / SNAP_DAMPING) && SDL_fabsf(stretch) < 0.25f) {
			stretch = 0;
			axis->snapping = false;
		}
		changed |= stretch != axis->stretch;
		axis->stretch = stretch;
	}
	if (axis->animating && axis->glide_rate > 0) {
		double t = SDL_max(0.0, time - axis->glide_time);
		double rest = (axis->glide_rest + axis->glide_push * t) * SDL_exp(-axis->glide_rate * t);
		if (t > 1 / axis->glide_rate && SDL_fabs(rest) < 0.25) {
			rest = 0;
			stop_motion(axis);
		}
		changed |= axis->position != axis->target + rest;
		axis->position = axis->target + rest;
	} else if (axis->animating) {
		float distance = (float)(axis->target - axis->position);
		if (SDL_fabsf(distance) < 0.5f) {
			axis->animating = false;
			axis->position = axis->target;
		} else {
			axis->position += (double)(distance * (1 - SDL_expf(-PAGE_SPEED * elapsed)));
		}
		changed |= distance != 0;
	}
	float expansion = axis->expansion + elapsed / (float)BAR_EXPAND_TIME * (axis->hovered || axis->dragging ? 1 : -1);
	expansion = SDL_clamp(expansion, 0.0f, 1.0f);
	changed |= expansion != axis->expansion;
	axis->expansion = expansion;
	return changed;
}

// MARK: ---Sampling---
#define MAX_LATENCY 0.03
#define MAX_PREDICTION 0.01
#define EVENT_TIMEOUT 0.04 // 超过这个时间没有事件，说明手指停住了

static SDL_FPoint get_current(const ScrollView *scroll) {
	return (SDL_FPoint){(float)(scroll->x.position + (double)scroll->x.stretch), (float)(scroll->y.position + (double)scroll->y.stretch)};
}

// bounds_origin 使用内容的坐标，其他的都是放大之后的距离。
static void show_offset(ScrollView *scroll, SDL_FPoint offset) {
	float scale = scroll->magnification.value;
	scroll->base.bounds_origin = (SDL_FPoint){offset.x / scale, offset.y / scale};
}

static SDL_FPoint get_shown(const ScrollView *scroll) {
	float scale = scroll->magnification.value;
	return (SDL_FPoint){scroll->base.bounds_origin.x * scale, scroll->base.bounds_origin.y * scale};
}

// 位置被直接改变（跳转、拖动、滚轮）时，立即显示。
static void reset_samples(ScrollView *scroll) {
	scroll->sample_count = 0;
	show_offset(scroll, get_current(scroll));
}

static void add_sample(ScrollView *scroll, double time) {
	int count = scroll->sample_count;
	if (count && time <= scroll->samples[count - 1].time) {
		scroll->samples[count - 1].offset = get_current(scroll);
		return;
	}
	if (count == SCROLL_SAMPLE_COUNT) {
		count--;
		SDL_memmove(scroll->samples, scroll->samples + 1, (size_t)count * sizeof scroll->samples[0]);
	}
	scroll->samples[count].time = time;
	scroll->samples[count].offset = get_current(scroll);
	scroll->sample_count = count + 1;
}

// 需要的延迟等于每帧与最新事件的最大间隔：事件与屏幕同步时很小，有偏差时最多一个事件间隔。
static void adjust_latency(ScrollView *scroll, double time) {
	if (!scroll->tracking || scroll->sample_count < 2 || scroll->x.snapping || scroll->y.snapping) return;
	double gap = time - scroll->samples[scroll->sample_count - 1].time;
	if (gap < 0 || gap > EVENT_TIMEOUT) return;
	// 不够时较快增加，多余时缓慢减少，变化过程中看不出速度差别。
	scroll->latency += SDL_clamp(gap + 0.0005 - scroll->latency, -0.00002, 0.002);
	scroll->latency = SDL_clamp(scroll->latency, 0.0, MAX_LATENCY);
}

// 延迟还不够时，下一个事件尚未送达，按最近的速度短暂预测，避免停顿一帧。
static float predict(const ScrollAxis *axis, float previous, float last, double span, double ahead) {
	if (axis->snapping || axis->stretch != 0) return last;
	return clamp_position(axis, last + (last - previous) * (float)(SDL_min(ahead, MAX_PREDICTION) / span));
}

// 返回 time 时刻的位置。最后一次事件之后由回弹动画决定，两者在交界处连续。
static SDL_FPoint sample_offset(const ScrollView *scroll, double time) {
	int count = scroll->sample_count;
	SDL_FPoint current = get_current(scroll);
	if (!count) return current;
	double ahead = time - scroll->samples[count - 1].time;
	if (ahead >= 0) {
		double span = count > 1 ? scroll->samples[count - 1].time - scroll->samples[count - 2].time : 0;
		if (!scroll->tracking || span <= 0 || span + ahead > EVENT_TIMEOUT) return current;
		SDL_FPoint previous = scroll->samples[count - 2].offset;
		return (SDL_FPoint){
			predict(&scroll->x, previous.x, current.x, span, ahead),
			predict(&scroll->y, previous.y, current.y, span, ahead)
		};
	}
	for (int i = count - 1; i > 0; i--) {
		if (time < scroll->samples[i - 1].time) continue;
		double span = scroll->samples[i].time - scroll->samples[i - 1].time;
		float t = (float)((time - scroll->samples[i - 1].time) / span);
		SDL_FPoint a = scroll->samples[i - 1].offset, b = scroll->samples[i].offset;
		return (SDL_FPoint){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
	}
	return scroll->samples[0].offset;
}

// MARK: ---LifeCycle---
static void show_bars(ScrollView *scroll, double time) {
	scroll->bar_alpha = 1;
	scroll->bar_hide_time = time + BAR_HOLD_TIME;
}

static void settle(ScrollView *scroll, bool vertical, float velocity, double time);
static bool update_keyboard(ScrollView *scroll, float elapsed, double time);
static bool update_magnification(ScrollView *scroll, double time);
static void finish_magnification(ScrollView *scroll);

static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	double time = (double)now / SDL_NS_PER_SECOND;
	// 静止时不会更新，恢复后的第一帧按正常的间隔计算，动画才不会一开始就跳一大步。
	float elapsed = (float)SDL_max(0.0, time - scroll->update_time);
	if (elapsed > 0.05f) elapsed = 1 / 60.0f;
	scroll->update_time = time;
	adjust_latency(scroll, time);
	// 手势和回弹使用同一个稍早的时刻，从跟随手指过渡到回弹时不会跳动。
	double shown_time = scroll->sample_count ? time - scroll->latency : time;
	if (scroll->wheel_time > 0 && time >= scroll->wheel_time + WHEEL_REST) {
		scroll->wheel_time = 0;
		if (scroll->target_offset) settle(scroll, scroll->tracking_vertical, scroll->wheel_direction > 0 ? WHEEL_VELOCITY : -WHEEL_VELOCITY, time);
	} else if (scroll->wheel_time > 0) {
		view_request_update(next, (Uint64)((scroll->wheel_time + WHEEL_REST) * SDL_NS_PER_SECOND) + 1);
	}
	bool moved = update_axis(&scroll->x, shown_time, elapsed);
	moved |= update_axis(&scroll->y, shown_time, elapsed);
	moved |= update_keyboard(scroll, elapsed, time);
	SDL_FPoint before = scroll->base.bounds_origin;
	show_offset(scroll, sample_offset(scroll, shown_time));
	moved |= update_magnification(scroll, time);
	moved |= before.x != scroll->base.bounds_origin.x || before.y != scroll->base.bounds_origin.y;

	const ScrollAxis *x = &scroll->x, *y = &scroll->y;
	bool active = x->snapping || y->snapping || x->animating || y->animating || x->force != 0 || y->force != 0 ||
		x->hovered || y->hovered || x->dragging || y->dragging;
	if (active && scroll->bar_alpha > 0) scroll->bar_hide_time = time + BAR_HOLD_TIME;
	float alpha = scroll->bar_alpha;
	if (time > scroll->bar_hide_time)
		alpha = SDL_max(0.0f, 1 - (float)((time - scroll->bar_hide_time) / BAR_FADE_TIME));
	bool prefers_legacy_bars = scroll_get_preferences().bars_always_visible;
	if (prefers_legacy_bars != scroll->prefers_legacy_bars) {
		scroll->prefers_legacy_bars = prefers_legacy_bars;
		if (scroll->bar_style == SCROLL_BAR_AUTOMATIC) view_set_needs_layout(view);
	}
	bool always_visible = has_legacy_bars(scroll);
	if (always_visible) alpha = 1;
	bool faded = alpha != scroll->bar_alpha;
	scroll->bar_alpha = alpha;

	// 手指停下后，显示的位置还要一小段时间才追上。
	bool settling = scroll->sample_count &&
		time - scroll->samples[scroll->sample_count - 1].time < EVENT_TIMEOUT + scroll->latency;
	bool expanding = x->expansion != (x->hovered || x->dragging) || y->expansion != (y->hovered || y->dragging);
	if (settling || expanding || scroll->keyboard.active || scroll->magnification.animating || x->snapping || y->snapping || x->animating || y->animating) {
		view_request_update(next, now);
	} else if (alpha > 0 && !active && !always_visible) {
		// 滚动条到时间才开始淡出，之前不需要更新。
		view_request_update(next, SDL_max(now, (Uint64)(scroll->bar_hide_time * SDL_NS_PER_SECOND) + 1));
	}
	return moved || faded;
}

void scroll_view_init(ScrollView *scroll) {
	scroll_gesture_init();
	*scroll = (ScrollView){
		.vertical = true, .bounces = true, .shows_bars = true,
		.prefers_legacy_bars = scroll_get_preferences().bars_always_visible, .latency = 0.008, .line_scroll = 10,
		.header_distance = FLT_MAX, .footer_distance = FLT_MAX, .min_magnification = 0.25f, .max_magnification = 4, .magnification = {.value = 1},
		.allows_keyboard_scrolling = true
	};
	view_init(&scroll->base);
	scroll->base.view_class = &scroll_view_class;
	scroll->base.responder = &scroll_view_responder;
	scroll->base.clip_to_bounds = true;
	scroll->base.axis = AXIS_VERTICAL;
	scroll->base.sizing_rule_horizontal = scroll->base.sizing_rule_vertical = SIZING_RULE_GROW;
}

ScrollView *scroll_view_create(void) {
	ScrollView *scroll = calloc(1, sizeof(ScrollView));
	if (!scroll) return NULL;
	scroll_view_init(scroll);
	view_manage_allocation(&scroll->base);
	return scroll;
}

void scroll_view_set_axes(ScrollView *scroll, bool horizontal, bool vertical) {
	scroll->horizontal = horizontal;
	scroll->vertical = vertical;
	view_set_needs_layout(&scroll->base);
}

void scroll_view_set_shows_bars(ScrollView *scroll, bool shows_bars) {
	scroll->shows_bars = shows_bars;
	view_set_needs_layout(&scroll->base);
}

void scroll_view_set_bar_color(ScrollView *scroll, SDL_Color bar_color) {
	scroll->bar_color = bar_color;
	view_set_needs_display(&scroll->base);
}

void scroll_view_set_bar_style(ScrollView *scroll, ScrollBarStyle bar_style) {
	scroll->bar_style = bar_style;
	view_set_needs_layout(&scroll->base);
}

void scroll_view_set_bar_size(ScrollView *scroll, ControlSize bar_size) {
	scroll->bar_size = bar_size;
	view_set_needs_layout(&scroll->base);
}

void scroll_view_set_edge_fade(ScrollView *scroll, float edge_fade) {
	scroll->edge_fade = edge_fade;
	view_set_needs_display(&scroll->base);
}

// MARK: ---Position---
// 放大之后，两个方向都可以滚动。
static bool is_enabled(const ScrollView *scroll, bool vertical) {
	return (vertical ? scroll->vertical : scroll->horizontal) || scroll->magnification.value > 1;
}

void scroll_view_set_content(ScrollView *scroll, float width, float height) {
	float scale = scroll->magnification.value;
	scroll->magnification.content = (SDL_FPoint){width, height};
	scroll->x.content = width * scale;
	scroll->y.content = height * scale;
	const Size visible = get_visible_size(scroll);
	scroll->x.viewport = visible.width;
	scroll->y.viewport = visible.height;
	// 内容变短后不能停在末尾之外。
	ScrollAxis *axes[] = {&scroll->x, &scroll->y};
	for (int i = 0; i < 2; i++) {
		axes[i]->position = clamp_position(axes[i], axes[i]->position);
		axes[i]->target = clamp_position(axes[i], axes[i]->target);
	}
	if (!scroll->tracking) reset_samples(scroll);
}

// 放大之后才放不下的方向不占用位置，否则放大的途中内容会重新排列。
static bool needs_lane(const ScrollView *scroll, bool vertical) {
	if (!scroll->shows_bars || !has_legacy_bars(scroll) || !(vertical ? scroll->vertical : scroll->horizontal)) return false;
	const Size visible = get_visible_size(scroll);
	return vertical ? scroll->magnification.content.y > visible.height : scroll->magnification.content.x > visible.width;
}

bool scroll_view_tile(ScrollView *scroll) {
	View *view = &scroll->base;
	const SDL_FPoint size = {view->width, view->height}, content = scroll->magnification.content;
	bool occupies = scroll->x.occupies || scroll->y.occupies;
	// 上次已经试过，去掉之后仍然放不下。
	if (scroll->tiling || (occupies && has_legacy_bars(scroll) && content.x == scroll->tiled_content.x && content.y == scroll->tiled_content.y &&
		size.x == scroll->tiled_size.x && size.y == scroll->tiled_size.y)) return false;
	bool changed = false;
	scroll->tiling = true;
	// 占用一列之后，内容可能反而变短（如高度跟随宽度的图片），所以第一次之后只增加，不会来回改变。
	for (int pass = 0; pass < 3; pass++) {
		bool x = needs_lane(scroll, false) || (pass && scroll->x.occupies), y = needs_lane(scroll, true) || (pass && scroll->y.occupies);
		if (x == scroll->x.occupies && y == scroll->y.occupies) break;
		scroll->x.occupies = x;
		scroll->y.occupies = y;
		view->internal.layout.valid = false;
		view_layout_in(view, (SDL_FRect){view->x, view->y, size.x, size.y});
		changed = true;
	}
	scroll->tiling = false;
	scroll->tiled_content = scroll->magnification.content;
	scroll->tiled_size = size;
	// 自己的大小跟随内容时，外层也要重新分配。
	if (changed && (view->sizing_rule_horizontal == SIZING_RULE_FIT || view->sizing_rule_vertical == SIZING_RULE_FIT)) view_set_needs_layout(view->parent);
	return changed;
}

void scroll_view_shift(ScrollView *scroll, double dy) {
	scroll->base.bounds_origin.y += (float)dy;
	dy *= (double)scroll->magnification.value;
	scroll->y.position += dy;
	scroll->y.target += dy;
	for (int i = 0; i < scroll->sample_count; i++) scroll->samples[i].offset.y += (float)dy;
}

SDL_FPoint scroll_view_get_offset(const ScrollView *scroll) {
	return scroll->base.bounds_origin;
}

static void jump_to(ScrollAxis *axis, double position) {
	stop_motion(axis);
	axis->position = clamp_position(axis, position);
	axis->force = axis->stretch = 0;
}

bool scroll_view_scroll_to(ScrollView *scroll, float x, float y) {
	SDL_FPoint before = scroll_view_get_offset(scroll);
	scroll->keyboard.active = false;
	finish_magnification(scroll);
	double scale = (double)scroll->magnification.value;
	if (is_enabled(scroll, false)) jump_to(&scroll->x, (double)x * scale);
	if (is_enabled(scroll, true)) jump_to(&scroll->y, (double)y * scale);
	scroll->ignore_momentum = true; // 之前的惯性不应改变新的位置
	reset_samples(scroll);
	SDL_FPoint after = scroll_view_get_offset(scroll);
	return before.x != after.x || before.y != after.y;
}

static void animate_to(ScrollView *scroll, ScrollAxis *axis, double target) {
	scroll->keyboard.active = false;
	jump_to(axis, axis->position);
	axis->target = clamp_position(axis, target);
	axis->animating = true;
	scroll->ignore_momentum = true;
	reset_samples(scroll);
}

static float reveal_axis(ScrollView *scroll, ScrollAxis *axis, bool enabled, float start, float length) {
	double from = axis->animating ? axis->target : axis->position;
	if (!enabled || axis->viewport <= 0) return (float)from;
	double target = SDL_max(from, (double)start + (double)(length + REVEAL_MARGIN - axis->viewport));
	target = clamp_position(axis, SDL_min(target, (double)start - (double)REVEAL_MARGIN));
	if (target != from) {
		animate_to(scroll, axis, target);
		show_bars(scroll, (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND);
	}
	return (float)target;
}

void scroll_view_scroll_to_animated(ScrollView *scroll, float x, float y) {
	finish_magnification(scroll);
	const double scale = (double)scroll->magnification.value;
	if (is_enabled(scroll, false)) animate_to(scroll, &scroll->x, (double)x * scale);
	if (is_enabled(scroll, true)) animate_to(scroll, &scroll->y, (double)y * scale);
	view_set_needs_display(&scroll->base);
}

SDL_FPoint scroll_view_reveal(ScrollView *scroll, SDL_FRect rect) {
	finish_magnification(scroll);
	float scale = scroll->magnification.value;
	return (SDL_FPoint){
		reveal_axis(scroll, &scroll->x, is_enabled(scroll, false), (rect.x - scroll->base.x) * scale, rect.w * scale) / scale,
		reveal_axis(scroll, &scroll->y, is_enabled(scroll, true), (rect.y - scroll->base.y) * scale, rect.h * scale) / scale
	};
}

// MARK: ---放大---
// 规则来自 NSScrollView 的 _applyMagnificationDelta:centeredAroundContentPoint: 和 _endMagnifyGesture。
static bool can_magnify(const ScrollView *scroll) {
	return scroll->base.view_class->get_content_magnification && scroll->base.width > 0 && scroll->base.height > 0;
}

static float clamp_magnification(const ScrollView *scroll, float value) {
	return SDL_max(SDL_max(SDL_min(value, scroll->max_magnification), scroll->min_magnification), 0.0001f);
}

// 左上角显示的位置不超出内容，放得下时从开头显示。
static SDL_FPoint clamp_origin(const ScrollView *scroll, float value, SDL_FPoint origin) {
	const SDL_FPoint content = scroll->magnification.content;
	const Size visible = get_visible_size(scroll);
	return (SDL_FPoint){
		SDL_max(0, SDL_min(origin.x, content.x - visible.width / value)), SDL_max(0, SDL_min(origin.y, content.y - visible.height / value))
	};
}

// 放大到 value 并且 point 不动时，左上角显示的位置。point 与子视图的 x、y 使用同一坐标。
static SDL_FPoint get_origin_around(const ScrollView *scroll, float value, SDL_FPoint point) {
	const View *view = &scroll->base;
	float ratio = scroll->magnification.value / value;
	point = (SDL_FPoint){point.x - view->x, point.y - view->y};
	return clamp_origin(scroll, value, (SDL_FPoint){
		point.x - (point.x - view->bounds_origin.x) * ratio, point.y - (point.y - view->bounds_origin.y) * ratio
	});
}

static void show_magnified(ScrollView *scroll, float value, SDL_FPoint origin) {
	ScrollMagnification *magnification = &scroll->magnification;
	bool changed = value != magnification->value;
	magnification->value = value;
	scroll->x.content = (double)magnification->content.x * (double)value;
	scroll->y.content = (double)magnification->content.y * (double)value;
	jump_to(&scroll->x, 0);
	jump_to(&scroll->y, 0);
	scroll->x.position = (double)origin.x * (double)value;
	scroll->y.position = (double)origin.y * (double)value;
	reset_samples(scroll);
	view_set_needs_display(&scroll->base);
	if (changed && scroll->magnification_changed) scroll->magnification_changed(scroll);
}

static void finish_magnification(ScrollView *scroll) {
	ScrollMagnification *magnification = &scroll->magnification;
	if (!magnification->animating) return;
	magnification->animating = false;
	show_magnified(scroll, magnification->to.value, magnification->to.origin);
}

// 看到的范围均匀地变化，所以 point 途中也不动。
static bool update_magnification(ScrollView *scroll, double time) {
	ScrollMagnification *magnification = &scroll->magnification;
	if (!magnification->animating) return false;
	if (magnification->start_time == 0) magnification->start_time = time;
	double elapsed = time - magnification->start_time;
	show_bars(scroll, time);
	if (elapsed >= (double)MAGNIFY_ANIMATION.duration) {
		finish_magnification(scroll);
		return true;
	}
	float t = animation_get_progress(MAGNIFY_ANIMATION, elapsed);
	float from = 1 / magnification->from.value, to = 1 / magnification->to.value;
	SDL_FPoint start = magnification->from.origin, end = magnification->to.origin;
	show_magnified(scroll, 1 / (from + (to - from) * t), (SDL_FPoint){start.x + (end.x - start.x) * t, start.y + (end.y - start.y) * t});
	return true;
}

static void magnify_to(ScrollView *scroll, float value, SDL_FPoint origin, bool animated) {
	ScrollMagnification *magnification = &scroll->magnification;
	magnification->animating = false;
	scroll->keyboard.active = false;
	scroll->tracking = false;
	scroll->ignore_momentum = true;
	if (!animated) {
		show_magnified(scroll, value, origin);
		return;
	}
	magnification->from.value = magnification->value;
	magnification->from.origin = scroll->base.bounds_origin;
	magnification->to.value = value;
	magnification->to.origin = origin;
	if (value == magnification->value && origin.x == scroll->base.bounds_origin.x && origin.y == scroll->base.bounds_origin.y) return;
	magnification->start_time = 0;
	magnification->animating = true;
	view_set_needs_display(&scroll->base);
}

float scroll_view_get_magnification(const ScrollView *scroll) {
	return scroll->magnification.value;
}

void scroll_view_set_magnification(ScrollView *scroll, float value, SDL_FPoint point, bool animated) {
	if (!can_magnify(scroll)) return;
	value = clamp_magnification(scroll, value);
	magnify_to(scroll, value, get_origin_around(scroll, value, point), animated);
}

void scroll_view_magnify_to_fit(ScrollView *scroll, SDL_FRect rect, bool animated) {
	const View *view = &scroll->base;
	if (!can_magnify(scroll) || rect.w <= 0 || rect.h <= 0) return;
	const Size visible = get_visible_size(scroll);
	float value = clamp_magnification(scroll, SDL_min(visible.width / rect.w, visible.height / rect.h));
	magnify_to(scroll, value, clamp_origin(scroll, value, (SDL_FPoint){
		rect.x - view->x + (rect.w - visible.width / value) / 2, rect.y - view->y + (rect.h - visible.height / value) / 2
	}), animated);
}

// 从一侧刚好越过 1 倍或 0.5 倍时返回它，否则返回 0。
static float get_detent(const ScrollView *scroll, float value) {
	const float detents[] = {1, 0.5f};
	float start = scroll->magnification.start;
	for (int i = 0; i < 2; i++) {
		float detent = detents[i], range = detent * DETENT_RANGE;
		if (start < detent && value > detent && value < detent + range) return detent;
		if (start > detent && value < detent && value > detent - range) return detent;
	}
	return 0;
}

// 超出范围，或者刚好越过 1 倍和 0.5 倍时，移动得慢很多。
static void magnify_by(ScrollView *scroll, float change, SDL_FPoint point) {
	float value = scroll->magnification.value, moved = value * change, target = value + moved;
	if (target != clamp_magnification(scroll, target) || get_detent(scroll, target) != 0) target = value + moved / STRETCH_RESISTANCE;
	target = SDL_max(target, 0.0001f);
	magnify_to(scroll, target, get_origin_around(scroll, target, point), false);
}

static bool SDLCALL magnify(View *view, const TouchpadGesture *gesture) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	ScrollMagnification *magnification = &scroll->magnification;
	if (!magnification->live && (!scroll->allows_magnification || !can_magnify(scroll))) return false;
	// 指针下面的内容不动。
	SDL_FPoint point = view_convert_from_root(view, (SDL_FPoint){gesture->x, gesture->y}), origin = view->bounds_origin;
	point = (SDL_FPoint){
		view->x + origin.x + (point.x - view->x) / magnification->value, view->y + origin.y + (point.y - view->y) / magnification->value
	};
	show_bars(scroll, (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND);
	if (gesture->type == TOUCHPAD_SMART_MAGNIFY) {
		scroll_view_set_magnification(scroll, magnification->value == 1 ? SMART_MAGNIFICATION : 1, point, true);
		return true;
	}
	if (gesture->phase == TOUCHPAD_PHASE_BEGAN) {
		magnification->live = true;
		magnification->start = magnification->value;
		magnify_to(scroll, magnification->value, clamp_origin(scroll, magnification->value, origin), false); // 停住滚动和动画
	}
	if (gesture->change != 0) magnify_by(scroll, gesture->change, point);
	if (gesture->phase >= TOUCHPAD_PHASE_ENDED) {
		magnification->live = false;
		float detent = get_detent(scroll, magnification->value);
		float target = detent != 0 ? detent : clamp_magnification(scroll, magnification->value);
		if (target != magnification->value) magnify_to(scroll, target, get_origin_around(scroll, target, point), true);
		view_set_needs_display(view); // 重新画清楚
	}
	return true;
}

// MARK: ---Gesture---
// 把窗口中的位移换算到 view 内部，依次经过每一层祖先的旋转和缩放。
static SDL_FPoint get_local_delta(const View *view, SDL_FPoint delta) {
	if (view->parent) {
		delta = get_local_delta(view->parent, delta);
		if (view_is_kind_of(view->parent, &scroll_view_class)) {
			float scale = TO_VIEW(view->parent, ScrollView)->magnification.value;
			delta = (SDL_FPoint){delta.x / scale, delta.y / scale};
		}
	}
	return view_to_local_delta(view, delta);
}

// 一次滚动只沿一个方向。
typedef struct Movement {
	bool vertical;
	float delta;
} Movement;

static Movement get_movement(const ScrollView *scroll, const ScrollGesture *gesture) {
	SDL_FPoint delta = get_local_delta(&scroll->base, (SDL_FPoint){gesture->dx, gesture->dy});
	bool vertical = SDL_fabsf(delta.y) >= SDL_fabsf(delta.x);
	return (Movement){vertical, vertical ? delta.y : delta.x};
}

// 这个方向上内容超出了可见区域。
static bool has_overflow(const ScrollView *scroll, bool vertical) {
	return is_enabled(scroll, vertical) && get_max(vertical ? &scroll->y : &scroll->x) > 0;
}

static bool can_move(const ScrollView *scroll, Movement movement) {
	return can_scroll(movement.vertical ? &scroll->y : &scroll->x, is_enabled(scroll, movement.vertical), movement.delta);
}

// 外层有还能继续滚动的 ScrollView，自己到头后交给它。
static bool can_outer_move(const ScrollView *scroll, const ScrollGesture *gesture) {
	const View *view = &scroll->base;
	while (view->parent && !(view->floating && view->responder)) { // 菜单打开时，下面的视图不滚动
		view = view->parent;
		if (!view_is_kind_of(view, &scroll_view_class)) continue;
		const ScrollView *outer = TO_VIEW(view, ScrollView);
		if (can_move(outer, get_movement(outer, gesture))) return true;
	}
	return false;
}

static void begin_gesture(ScrollView *scroll, double time, bool direct) {
	// 显示的位置比实际稍早，从显示的位置停住，按住正在滚动的内容时不会跳动。
	ScrollAxis *axes[] = {&scroll->x, &scroll->y};
	const float shown[] = {get_shown(scroll).x, get_shown(scroll).y};
	for (int i = 0; i < 2; i++) {
		axes[i]->position = clamp_position(axes[i], shown[i]);
		axes[i]->stretch = shown[i] - axes[i]->position;
		stop_motion(axes[i]);
		axes[i]->direct = direct;
		axes[i]->force = get_force(axes[i], axes[i]->stretch); // 从当前的拉伸继续拉动
	}
	scroll->keyboard.active = false;
	scroll->x.velocity = scroll->y.velocity = 0;
	scroll->x.start = scroll->x.position;
	scroll->y.start = scroll->y.position;
	scroll->wheel_time = 0;
	scroll->ignore_momentum = false;
	scroll->event_time = time;
	reset_samples(scroll);
	add_sample(scroll, time);
	show_bars(scroll, time);
}

// 停到 target_offset 决定的位置。
static void settle(ScrollView *scroll, bool vertical, float velocity, double time) {
	ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
	float coast = axis->direct ? DIRECT_DECELERATION / (1 - DIRECT_DECELERATION) / 1000 : MOMENTUM_TIME;
	double target = clamp_position(axis, axis->position + (double)(velocity * coast));
	float scale = scroll->magnification.value;
	target = scroll->target_offset(scroll, vertical, axis->start / (double)scale, target / (double)scale, velocity / scale) * (double)scale;
	start_glide(axis, target, velocity, time);
	reset_samples(scroll);
	scroll->ignore_momentum = true;
}

// 松手后，超出边缘的部分弹回。屏幕上的手指甩开时先继续向外一段，往回甩时由惯性滚动。
static void release(ScrollView *scroll, double time, bool rested) {
	ScrollAxis *axes[] = {&scroll->x, &scroll->y};
	for (int i = 0; i < 2; i++) {
		ScrollAxis *axis = axes[i];
		float velocity = axis->direct && !rested ? axis->velocity : 0;
		if (axis->force == 0 || velocity * axis->force < 0) continue;
		start_snap(axis, velocity, time);
		scroll->ignore_momentum = true;
	}
}

// 与 NSScrollView 一致，普通滚轮立即移动，到头不回弹。
static bool handle_wheel(ScrollView *scroll, const ScrollGesture *gesture) {
	Movement movement = get_movement(scroll, gesture);
	if (!can_move(scroll, movement)) return false;
	ScrollAxis *axis = movement.vertical ? &scroll->y : &scroll->x;
	if (scroll->target_offset) {
		if (!scroll->wheel_time) axis->start = axis->animating ? axis->target : axis->position;
		scroll->wheel_time = gesture->time;
		scroll->wheel_direction = movement.delta;
		scroll->tracking_vertical = movement.vertical;
	}
	scroll->keyboard.active = false;
	jump_to(axis, (axis->animating ? axis->target : axis->position) + movement.delta);
	reset_samples(scroll);
	show_bars(scroll, gesture->time);
	return true;
}

// 手指放上时停住正在进行的惯性和回弹，返回是否继续由它响应。
static bool interrupt(ScrollView *scroll, double time, bool direct) {
	scroll->tracking = false;
	// 继续滑向指定的位置，否则会停在中途。之后再次滚动它时才会接手。
	if (scroll->x.glide_rate > 0 || scroll->y.glide_rate > 0) return false;
	begin_gesture(scroll, time, direct);
	// 仍有拉伸时继续由它响应，否则会停在超出边缘的位置。
	scroll->tracking = scroll->x.force != 0 || scroll->y.force != 0;
	return scroll->tracking;
}

// 用两根手指缩放时，放大的内容始终在手指下面，不限制方向。
static void move_magnified(ScrollView *scroll, const ScrollGesture *gesture) {
	float value = scroll->magnification.value;
	SDL_FPoint moved = get_local_delta(&scroll->base, (SDL_FPoint){gesture->dx, gesture->dy}), origin = scroll->base.bounds_origin;
	magnify_to(scroll, value, clamp_origin(scroll, value, (SDL_FPoint){origin.x + moved.x / value, origin.y + moved.y / value}), false);
}

static bool SDLCALL scroll_wheel(View *view, const ScrollGesture *gesture) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	ScrollPhase phase = gesture->phase;
	if (scroll->magnification.live && gesture->direct) move_magnified(scroll, gesture);
	if (scroll->magnification.live || scroll->magnification.animating) return true; // 正在缩放时不滚动
	if (phase == SCROLL_PHASE_WHEEL) return handle_wheel(scroll, gesture);
	if (phase == SCROLL_PHASE_CANCELLED) return scroll->tracking && interrupt(scroll, gesture->time, gesture->direct);
	if (scroll->tracking && phase == SCROLL_PHASE_BEGAN) interrupt(scroll, gesture->time, gesture->direct);
	if (!scroll->tracking) {
		if (phase != SCROLL_PHASE_BEGAN && phase != SCROLL_PHASE_CHANGED) return false;
		Movement movement = get_movement(scroll, gesture);
		if (!has_overflow(scroll, movement.vertical)) return false;
		if (gesture->dx == 0 && gesture->dy == 0) { // 只是把手指放上，先显示滚动条
			show_bars(scroll, gesture->time);
			return true;
		}
		// 自己和外层都到头时，由最里面的回弹。
		if (!can_move(scroll, movement) && can_outer_move(scroll, gesture)) return false;
		begin_gesture(scroll, gesture->time, gesture->direct);
		scroll->tracking = true;
		scroll->tracking_vertical = movement.vertical;
	}

	bool vertical = scroll->tracking_vertical;
	ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
	if (phase == SCROLL_PHASE_ENDED) {
		bool rested = gesture->time - scroll->event_time > EVENT_TIMEOUT; // 停住之后才松手
		scroll->event_time = gesture->time; // 惯性的速度从松手时算起
		add_sample(scroll, gesture->time);
		if (scroll->target_offset && axis->force == 0) settle(scroll, vertical, rested ? 0 : axis->velocity, gesture->time);
		else release(scroll, gesture->time, rested);
		return true;
	}
	bool momentum = phase == SCROLL_PHASE_MOMENTUM || phase == SCROLL_PHASE_MOMENTUM_ENDED;
	if (momentum && scroll->ignore_momentum && gesture->direct) { // 系统的惯性不能提前结束，自己的可以
		scroll->tracking = false;
		return false;
	}
	if (!momentum || !scroll->ignore_momentum) {
		SDL_FPoint local = get_local_delta(view, (SDL_FPoint){gesture->dx, gesture->dy});
		float delta = vertical ? local.y : local.x;
		double elapsed = gesture->time - scroll->event_time;
		if (delta != 0) axis->velocity = elapsed > 0 && elapsed < 0.1 ? delta / (float)elapsed : 0;
		scroll->event_time = gesture->time;
		if (move_axis(axis, delta, momentum, scroll->bounces, gesture->time)) scroll->ignore_momentum = true;
		add_sample(scroll, gesture->time);
		show_bars(scroll, gesture->time);
	}
	if (phase == SCROLL_PHASE_MOMENTUM_ENDED) {
		release(scroll, gesture->time, true); // 往回甩得不够远
		scroll->tracking = false;
	}
	return true;
}

// MARK: ---键盘---
// 按住时逐渐加快，松开后顺势停下，轻按一次正好移动一行或一页。到头之后继续按住时稍微拉过头，松开后弹回。
typedef struct KeyScroll {
	bool vertical, document; // document 为直接到头
	float direction;         // -1 为向前，1 为向后，0 为不是滚动的键
	float pages, lines;
} KeyScroll;

static KeyScroll get_key_scroll(const KeyPress *press) {
	const SDL_Keymod mod = press->modifiers;
	const bool option = mod & SDL_KMOD_ALT, command = mod & SDL_KMOD_GUI, control = mod & SDL_KMOD_CTRL, plain = !(mod & (SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_CTRL | SDL_KMOD_SHIFT));
	const SDL_Keycode key = press->key;
	const float direction = key == SDLK_LEFT || key == SDLK_UP || key == SDLK_PAGEUP || key == SDLK_HOME ? -1 : 1;
	if (key == SDLK_HOME || key == SDLK_END) {
		const bool matches = plain || (control && !option && !command && !(mod & SDL_KMOD_SHIFT));
		return (KeyScroll){.vertical = true, .document = true, .direction = matches ? direction : 0};
	}
	if (plain && (key == SDLK_PAGEUP || key == SDLK_PAGEDOWN)) return (KeyScroll){.vertical = true, .direction = direction, .pages = 1};
	if (plain && (key == SDLK_LEFT || key == SDLK_RIGHT)) return (KeyScroll){.direction = direction, .lines = 1};
	if ((key != SDLK_UP && key != SDLK_DOWN) || control || mod & SDL_KMOD_SHIFT || (option && command)) return (KeyScroll){0};
	return (KeyScroll){.vertical = true, .document = command, .direction = direction, .pages = option, .lines = !option};
}

// 外层有还能向这个方向滚动的 ScrollView，自己到头后交给它，与触控板相同。
static bool can_outer_scroll(const ScrollView *scroll, KeyScroll key) {
	for (const View *view = scroll->base.parent; view; view = view->parent) {
		if (!view_is_kind_of(view, &scroll_view_class)) continue;
		const ScrollView *outer = TO_VIEW(view, ScrollView);
		if (outer->allows_keyboard_scrolling && can_scroll(key.vertical ? &outer->y : &outer->x, is_enabled(outer, key.vertical), key.direction)) return true;
	}
	return false;
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	ScrollKeyboard *keyboard = &scroll->keyboard;
	const KeyScroll key = get_key_scroll(press);
	if (!scroll->allows_keyboard_scrolling || key.direction == 0 || !has_overflow(scroll, key.vertical)) return false;
	if (press->repeats && keyboard->active && keyboard->key == press->key) return true;
	ScrollAxis *axis = key.vertical ? &scroll->y : &scroll->x;
	if (!can_scroll(axis, true, key.direction) && can_outer_scroll(scroll, key)) return false;
	finish_magnification(scroll);
	show_bars(scroll, (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND);
	view_set_needs_display(view);
	if (key.document) {
		animate_to(scroll, axis, key.direction < 0 ? 0 : get_max(axis));
		return true;
	}
	const bool continues = keyboard->active && keyboard->vertical == key.vertical;
	const float velocity = continues ? keyboard->velocity : 0, scale = scroll->magnification.value;
	const double position = axis->position + (double)axis->stretch;
	const float step = key.pages * axis->viewport * KEY_PAGE + key.lines * KEY_LINE * scale;
	jump_to(&scroll->x, scroll->x.position);
	jump_to(&scroll->y, scroll->y.position);
	*keyboard = (ScrollKeyboard){
		.active = true, .key = press->key, .vertical = key.vertical, .direction = key.direction, .speed = step * KEY_SPEED,
		.velocity = velocity, .position = position, .minimum = position + (double)(step * key.direction)
	};
	axis->start = axis->position;
	scroll->ignore_momentum = true;
	scroll->tracking = false;
	reset_samples(scroll);
	return true;
}

// 松开后停在哪里：现在的动能正好用完的地方，轻按时至少移动一次的距离。
static void release_key(ScrollView *scroll) {
	ScrollKeyboard *keyboard = &scroll->keyboard;
	ScrollAxis *axis = keyboard->vertical ? &scroll->y : &scroll->x;
	double target = keyboard->position + (double)(keyboard->velocity * SDL_sqrtf(1 / KEY_STIFFNESS));
	target = keyboard->direction < 0 ? SDL_min(target, keyboard->minimum) : SDL_max(target, keyboard->minimum);
	target = clamp_position(axis, target);
	if (scroll->target_offset) {
		const double scale = (double)scroll->magnification.value;
		target = clamp_position(axis, scroll->target_offset(scroll, keyboard->vertical, axis->start / scale, target / scale, keyboard->velocity / (float)scale) * scale);
	}
	keyboard->key = 0;
	keyboard->target = target;
}

static bool SDLCALL press_ended(View *view, const KeyPress *press) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	if (!scroll->keyboard.active || scroll->keyboard.key != press->key) return false;
	release_key(scroll);
	view_set_needs_display(view);
	return true;
}

// 按住途中焦点移到了别处，不会再收到松开。
static bool has_first_responder(const View *view) {
	const View *root = view, *responder;
	while (root->parent) root = root->parent;
	for (responder = view_get_first_responder((View *)root); responder && responder != view;) responder = responder->parent;
	return responder != NULL;
}

static bool update_keyboard(ScrollView *scroll, float elapsed, double time) {
	ScrollKeyboard *keyboard = &scroll->keyboard;
	if (!keyboard->active) return false;
	ScrollAxis *axis = keyboard->vertical ? &scroll->y : &scroll->x;
	if (keyboard->key && !has_first_responder(&scroll->base)) release_key(scroll);
	const double max = get_max(axis);
	while (elapsed > 0 && keyboard->active) {
		const float step = SDL_min(elapsed, 1 / 60.0f);
		const bool held = keyboard->key, moves = held && (keyboard->direction > 0 ? keyboard->position < max : keyboard->position > 0);
		float force = !held ? 0 : moves ? keyboard->direction * keyboard->speed : keyboard->direction * KEY_BOUNCE;
		if (SDL_fabsf(keyboard->velocity) >= keyboard->speed) force = 0;
		if (!moves) { // 弹簧
			const double rest = clamp_position(axis, held ? keyboard->position : keyboard->target);
			force -= (float)(keyboard->position - rest) * KEY_STIFFNESS + keyboard->velocity * KEY_DAMPING;
		}
		keyboard->velocity += force * step;
		keyboard->position += (double)(keyboard->velocity * step);
		elapsed -= step;
		if (!scroll->bounces && keyboard->position != clamp_position(axis, keyboard->position)) {
			keyboard->position = clamp_position(axis, keyboard->position);
			keyboard->velocity = 0;
		}
		if (held || SDL_fabsf(keyboard->velocity) >= 1) continue;
		keyboard->position = keyboard->target;
		keyboard->active = false;
	}
	axis->position = clamp_position(axis, keyboard->position);
	axis->stretch = (float)(keyboard->position - axis->position);
	scroll->sample_count = 0;
	show_bars(scroll, time);
	return true;
}

// MARK: ---Scroll Bar---
// 轨道的可用长度，两端留出边距。
static float get_track_length(const ScrollView *scroll, bool vertical) {
	float length = (vertical ? scroll->y.viewport : scroll->x.viewport) - BAR_INSET * 2;
	bool both = has_overflow(scroll, false) && has_overflow(scroll, true);
	if (!both || (vertical ? scroll->x.occupies : scroll->y.occupies)) return length; // 另一个方向占用的一列已经不在 viewport 中
	return length - (has_legacy_bars(scroll) ? get_bar_lane(scroll) : get_bar_metrics(scroll)->width + BAR_INSET);
}

void scroll_view_get_bar(const ScrollView *scroll, bool vertical, float *start, float *length) {
	const ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
	bool enabled = is_enabled(scroll, vertical);
	float max = (float)get_max(axis), track = get_track_length(scroll, vertical);
	float min_length = has_legacy_bars(scroll) ? get_bar_metrics(scroll)->legacy_min_length : get_bar_metrics(scroll)->min_length;
	*start = *length = 0;
	if (!enabled || max <= 0 || track < min_length) return;
	// 超出边缘时滑块随之变短。
	float shown = vertical ? get_shown(scroll).y : get_shown(scroll).x, position = (float)clamp_position(axis, (double)shown);
	*length = SDL_max(min_length, track * axis->viewport / ((float)axis->content + SDL_fabsf(shown - position)));
	*start = BAR_INSET + (track - *length) * position / max;
}

// 靠近边缘的一段圆角矩形，start 和 length 沿滚动的方向。
static bool draw_capsule(const ScrollView *scroll, bool vertical, float start, float length, float width, SDL_Color color, float opacity, ViewDrawContext *ctx) {
	const View *base = &scroll->base;
	const float radius = width / 2;
	const View capsule = {
		.x = vertical ? base->x + base->width - BAR_INSET - width : base->x + start, .y = vertical ? base->y + start : base->y + base->height - BAR_INSET - width,
		.width = vertical ? width : length, .height = vertical ? length : width,
		.opacity = opacity, .background = background_color(color), .corner_radius = {radius, radius, radius, radius}
	};
	return view_draw_background(&capsule, ctx);
}

// 始终显示的滚动条，指针经过和按住时都不改变，与 NSScroller 相同。
static bool draw_legacy_bar(const ScrollView *scroll, bool vertical, ViewDrawContext *ctx) {
	const float width = get_bar_metrics(scroll)->legacy_width, track = get_track_length(scroll, vertical);
	float start, length;
	scroll_view_get_bar(scroll, vertical, &start, &length);
	if (track <= 0 || (length <= 0 && !(vertical ? scroll->y.occupies : scroll->x.occupies))) return true;
	const SDL_Color track_color = color_create_dynamic((SDL_Color){0, 0, 0, 12}, (SDL_Color){255, 255, 255, 12});
	const SDL_Color color = scroll->bar_color.a ? scroll->bar_color : color_create_dynamic((SDL_Color){0, 0, 0, 127}, (SDL_Color){255, 255, 255, 140});
	return draw_capsule(scroll, vertical, BAR_INSET, track, width, track_color, 1, ctx) &&
		(length <= 0 || draw_capsule(scroll, vertical, start, length, width, color, 1, ctx));
}

static bool draw_bar(const ScrollView *scroll, bool vertical, ViewDrawContext *ctx) {
	float start, length;
	scroll_view_get_bar(scroll, vertical, &start, &length);
	if (length <= 0) return true;
	const View *base = &scroll->base;
	const ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
	const BarMetrics *metrics = get_bar_metrics(scroll);
	float width = metrics->width + (metrics->expanded_width - metrics->width) * axis->expansion;

	if (axis->expansion > 0) {
		// 变宽时露出轨道。
		float box = metrics->expanded_width + BAR_INSET;
		View track = {.opacity = scroll->bar_alpha * axis->expansion, .background = background_color(color_create_dynamic((SDL_Color){250, 250, 250, 217}, (SDL_Color){44, 44, 44, 217}))};
		track.x = vertical ? base->x + base->width - box : base->x;
		track.y = vertical ? base->y : base->y + base->height - box;
		track.width = vertical ? box : base->width;
		track.height = vertical ? base->height : box;
		if (!view_draw_background(&track, ctx)) return false;
	}
	const SDL_Color color = scroll->bar_color.a ? scroll->bar_color : color_create_dynamic((SDL_Color){33, 33, 33, 147}, (SDL_Color){255, 255, 255, 145});
	return draw_capsule(scroll, vertical, start, length, width, color, scroll->bar_alpha, ctx);
}

static bool SDLCALL draw_bars(const View *view, ViewDrawContext *ctx) {
	const ScrollView *scroll = TO_VIEW(view, ScrollView);
	if (!scroll->shows_bars) return true;
	if (has_legacy_bars(scroll)) return draw_legacy_bar(scroll, false, ctx) && draw_legacy_bar(scroll, true, ctx);
	if (scroll->bar_alpha <= 0) return true;
	return draw_bar(scroll, false, ctx) && draw_bar(scroll, true, ctx);
}

static void drag_bar(ScrollView *scroll, bool vertical, float point) {
	ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
	float start, length;
	scroll_view_get_bar(scroll, vertical, &start, &length);
	float range = get_track_length(scroll, vertical) - length;
	if (range > 0) jump_to(axis, (double)((point - BAR_INSET - axis->grab) / range) * get_max(axis));
	reset_samples(scroll);
}

static bool has_bar_at(const ScrollView *scroll, bool vertical, SDL_FPoint point) {
	const View *view = &scroll->base;
	if (!scroll->shows_bars || (scroll->bar_alpha <= 0 && !has_legacy_bars(scroll)) || !view_contains(view, point)) return false;
	float distance = vertical ? view->x + view->width - point.x : view->y + view->height - point.y;
	float start, length;
	scroll_view_get_bar(scroll, vertical, &start, &length);
	float along = vertical ? point.y - view->y : point.x - view->x;
	if (view_get_touch_type() == TOUCH_MOUSE) return length > 0 && distance <= get_bar_lane(scroll) && along <= (vertical ? scroll->y.viewport : scroll->x.viewport);
	// 手指只能按住滑块，空白处由下面的内容响应。
	return length > 0 && distance <= get_bar_lane(scroll) + DIRECT_BAR_LANE && along >= start && along <= start + length;
}

// 滚动条显示在子视图上面，由自己响应。
static View *SDLCALL hit_test(View *view, SDL_FPoint point) {
	const ScrollView *scroll = TO_VIEW(view, ScrollView);
	return has_bar_at(scroll, false, point) || has_bar_at(scroll, true, point) ? view : view_default_hit_test(view, point);
}

// 在滚动条上按下：滑块跟随拖动，空白处翻一页或跳到该位置。
static void press_bar(ScrollView *scroll, bool vertical, float point) {
	ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
	float start, length;
	scroll_view_get_bar(scroll, vertical, &start, &length);
	scroll->ignore_momentum = true;
	scroll->keyboard.active = false;
	if (point >= start && point < start + length) {
		axis->dragging = true;
		axis->grab = point - start;
	} else if (scroll_get_preferences().click_jumps) {
		axis->dragging = true;
		axis->grab = length / 2;
		drag_bar(scroll, vertical, point);
	} else {
		double from = axis->animating ? axis->target : axis->position;
		animate_to(scroll, axis, from + (double)(point < start ? -axis->viewport : axis->viewport));
	}
}

static void set_hovered(ScrollView *scroll, ScrollAxis *axis, bool hovered) {
	bool changed = axis->hovered != hovered;
	axis->hovered = hovered;
	if (changed || hovered) show_bars(scroll, (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND); // 离开后重新计算淡出的时间
	if (changed) view_set_needs_display(&scroll->base);
}

static void SDLCALL hover(View *view, SDL_FPoint location, bool inside) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	set_hovered(scroll, &scroll->x, inside && has_bar_at(scroll, false, location));
	set_hovered(scroll, &scroll->y, inside && has_bar_at(scroll, true, location));
}

// 只有滚动条，内容由里面的视图决定。
static bool SDLCALL accepts_first_mouse(View *view, SDL_FPoint location) {
	const ScrollView *scroll = TO_VIEW(view, ScrollView);
	return has_bar_at(scroll, true, location) || has_bar_at(scroll, false, location);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	SDL_FPoint location = touch_get_location(touch, view);
	bool vertical = has_bar_at(scroll, true, location);
	if (!vertical && !has_bar_at(scroll, false, location)) { // 点击空白处之后可以用键盘滚动
		if (view->focus_rule == FOCUS_ALWAYS && view->responder == &scroll_view_responder) view_become_first_responder(view); // TableView 等由自己决定
		return false;
	}
	press_bar(scroll, vertical, vertical ? location.y - view->y : location.x - view->x);
	set_hovered(scroll, vertical ? &scroll->y : &scroll->x, touch->type == TOUCH_MOUSE);
	view_set_needs_display(view);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	SDL_FPoint location = touch_get_location(touch, view);
	if (!scroll->x.dragging && !scroll->y.dragging) return;
	drag_bar(scroll, scroll->y.dragging, scroll->y.dragging ? location.y - view->y : location.x - view->x);
	view_set_needs_display(view);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	scroll->x.dragging = scroll->y.dragging = false;
	show_bars(scroll, (double)touch->timestamp / SDL_NS_PER_SECOND);
	hover(view, touch_get_location(touch, view), touch->type == TOUCH_MOUSE);
	view_set_needs_display(view);
}

static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	const ScrollView *scroll = TO_VIEW(view, ScrollView);
	(void)touch;
	(void)vertical;
	return !scroll->x.dragging && !scroll->y.dragging;
}

// MARK: ---拖放时滚动---
// 算法和数值来自 NSClipView 的 _autoscrollForDraggingInfo:timeDelta: 和 NSScrollView 的 _repeatMultiplier:。
#define AUTOSCROLL_EDGE 20.0f    // 离边缘多近时开始滚动
#define AUTOSCROLL_RAMP 8.0      // 多少秒后最快
#define AUTOSCROLL_FASTEST 8.0

// 离边缘越近滚动得越多。edge 为 0–1，1 为正好在边缘上。
static double get_autoscroll(double line, double edge, double viewport, double *held) {
	double speed = 1 + (AUTOSCROLL_FASTEST - 1) * SDL_min(*held / AUTOSCROLL_RAMP, 1);
	if (edge < 0.5 && !(edge > 0.25 && speed > 1.5)) { // 离得较远时不会越来越快
		*held = 0;
		speed = 1;
	}
	return SDL_min(line * speed, viewport / 4) * SDL_max(edge, 0.1);
}

static bool autoscroll_axis(ScrollAxis *axis, bool enabled, float line, float point, double *held, double steps) {
	float zone = SDL_max(line, AUTOSCROLL_EDGE), before = point, after = axis->viewport - point;
	if (!enabled || before < 0 || after < 0) return false;
	bool backward = before < zone, forward = !backward && after < zone;
	if ((!backward && !forward) || !can_scroll(axis, true, backward ? -1 : 1)) return false;
	if (!held) return true;
	double distance = steps * get_autoscroll(line, 1 - (double)((backward ? before : after) / zone), axis->viewport, held);
	jump_to(axis, axis->position + (backward ? -distance : distance));
	return true;
}

static bool SDLCALL autoscroll(View *view, SDL_FPoint location, double *held, double steps) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	SDL_FPoint point = view_convert_from_root(view, location);
	point.x -= view->x;
	point.y -= view->y;
	if (point.x < 0 || point.y < 0 || point.x > view->width || point.y > view->height) return false;
	bool scrolls = autoscroll_axis(&scroll->x, is_enabled(scroll, false), scroll->line_scroll, point.x, held, steps);
	scrolls |= autoscroll_axis(&scroll->y, is_enabled(scroll, true), scroll->line_scroll, point.y, held, steps);
	if (!scrolls || !held) return scrolls;
	scroll->ignore_momentum = true;
	reset_samples(scroll);
	show_bars(scroll, (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND);
	return true;
}

const ViewResponder scroll_view_responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_ended,
	.can_cancel_tracking = can_cancel_tracking, .accepts_first_mouse = accepts_first_mouse, .hover = hover, .scroll_wheel = scroll_wheel, .magnify = magnify, .hit_test = hit_test, .autoscroll = autoscroll,
	.press_began = press_began, .press_ended = press_ended
};

// MARK: ---淡出---
// distance 为这一边还能滚动多远。返回边缘处的颜色，只有不透明度有用。
static SDL_Color get_edge_color(double distance, float header_distance, float length) {
	double amount = SDL_clamp(SDL_min(distance, (double)header_distance) / (double)length, 0.0, 1.0);
	return (SDL_Color){0, 0, 0, (Uint8)SDL_lround(255 * (1 - amount))};
}

static int SDLCALL get_content_masks(const View *view, Gradient masks[2]) {
	const ScrollView *scroll = TO_VIEW(view, ScrollView);
	const SDL_Color opaque = {0, 0, 0, 255};
	int count = 0;
	for (int vertical = 0; vertical < 2 && scroll->edge_fade > 0; vertical++) {
		const ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
		// 渐变按整个视图计算，始终显示的滚动条占用的一段不算在内。
		float size = axis->viewport, whole = vertical ? view->height : view->width, length = SDL_min(scroll->edge_fade, size / 2);
		if (!is_enabled(scroll, vertical) || length <= 0) continue;
		double before = (double)(vertical ? get_shown(scroll).y : get_shown(scroll).x);
		SDL_Color start = get_edge_color(before, vertical ? scroll->header_distance : FLT_MAX, length);
		SDL_Color end = get_edge_color(axis->content - (double)size - before, vertical ? scroll->footer_distance : FLT_MAX, length);
		if (start.a == 255 && end.a == 255) continue;
		masks[count++] = (Gradient){
			.end = {vertical ? 0 : 1, vertical ? 1 : 0}, .stop_count = 4,
			.stops = {{start, 0}, {opaque, length / whole}, {opaque, (size - length) / whole}, {end, size / whole}}
		};
	}
	return count;
}

// MARK: ---Class---
// 可滚动的方向上不压缩子视图，自己则可以缩小到 min_width、min_height。
static float SDLCALL get_min_width(View *view) {
	return TO_VIEW(view, ScrollView)->horizontal ? 0 : -1;
}

static float SDLCALL get_min_height(View *view) {
	return TO_VIEW(view, ScrollView)->vertical ? 0 : -1;
}

static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	Size content = view_default_layout_subviews(view, step, scroll->horizontal, scroll->vertical);
	if (step == LAYOUT_POSITION) {
		scroll_view_set_content(scroll, content.width, content.height);
		scroll_view_tile(scroll);
	}
	return true;
}

static SDL_FPoint SDLCALL scroll_rect_to_visible(View *view, SDL_FRect rect) {
	return scroll_view_reveal(TO_VIEW(view, ScrollView), rect);
}

static void SDLCALL get_content_magnification(const View *view, ContentMagnification *magnification) {
	const ScrollView *scroll = TO_VIEW(view, ScrollView);
	magnification->scale = scroll->magnification.value;
	magnification->changing = scroll->magnification.live || scroll->magnification.animating;
}

const ViewClass scroll_view_class = {
	.get_min_width = get_min_width, .get_min_height = get_min_height, .layout_subviews = layout_subviews, .get_occupied_edges = get_occupied_edges,
	.draw_above = draw_bars, .get_content_masks = get_content_masks, .get_drawn_bounds = view_draws_nearby, .update = update, .scroll_rect_to_visible = scroll_rect_to_visible, .get_content_magnification = get_content_magnification
};
