#include "ScrollView.h"
#include "Foundation/utils.h"
#include <float.h>

// 以下数值与 macOS 的 NSScrollView 一致，由系统函数和 NSScroller 实测得到。
#define STRETCH_RESISTANCE 20.0f // 手指移动 20，内容只移动 1
#define SNAP_AMPLITUDE 0.31f     // 惯性撞到边缘时冲出的幅度
#define SNAP_DAMPING 12.5f       // 回弹的衰减速度
#define BAR_WIDTH 6.0f
#define BAR_EXPANDED_WIDTH 11.0f
#define BAR_INSET 3.0f
#define BAR_MIN_LENGTH 26.0f
#define BAR_LANE 17.0f           // 指针进入这个范围时滑块变宽
#define BAR_CORNER 9.0f          // 两个方向都有滚动条时，让出的长度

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

// MARK: ---Axis---
static double get_max(const ScrollAxis *axis) {
	return SDL_max(0.0, axis->content - (double)axis->viewport);
}

static double clamp_position(const ScrollAxis *axis, double position) {
	return SDL_clamp(position, 0.0, get_max(axis));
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
			axis->stretch = force / STRETCH_RESISTANCE;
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
		axis->stretch = rest / STRETCH_RESISTANCE;
	}
	return false;
}

static bool update_axis(ScrollAxis *axis, double time, float elapsed) {
	bool changed = false;
	if (axis->snapping) {
		float t = (float)SDL_max(0.0, time - axis->snap_time);
		float stretch = (axis->snap_stretch + axis->snap_velocity * t * SNAP_AMPLITUDE) * SDL_expf(-SNAP_DAMPING * t);
		// 冲出边缘时从 0 开始变大，过了最高点（1 / SNAP_DAMPING 秒）才判断是否结束。
		if (t > 1 / SNAP_DAMPING && SDL_fabsf(stretch) < 0.25f) {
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

// 位置被直接改变（跳转、拖动、滚轮）时，立即显示。
static void reset_samples(ScrollView *scroll) {
	scroll->sample_count = 0;
	scroll->base.bounds_origin = get_current(scroll);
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
	SDL_FPoint offset = sample_offset(scroll, shown_time);
	moved |= offset.x != scroll->base.bounds_origin.x || offset.y != scroll->base.bounds_origin.y;
	scroll->base.bounds_origin = offset;

	const ScrollAxis *x = &scroll->x, *y = &scroll->y;
	bool active = x->snapping || y->snapping || x->animating || y->animating || x->force != 0 || y->force != 0 ||
		x->hovered || y->hovered || x->dragging || y->dragging;
	if (active && scroll->bar_alpha > 0) scroll->bar_hide_time = time + BAR_HOLD_TIME;
	float alpha = scroll->bar_alpha;
	if (time > scroll->bar_hide_time)
		alpha = SDL_max(0.0f, 1 - (float)((time - scroll->bar_hide_time) / BAR_FADE_TIME));
	bool always_visible = scroll_get_preferences().bars_always_visible;
	if (always_visible) alpha = 1;
	bool faded = alpha != scroll->bar_alpha;
	scroll->bar_alpha = alpha;

	// 手指停下后，显示的位置还要一小段时间才追上。
	bool settling = scroll->sample_count &&
		time - scroll->samples[scroll->sample_count - 1].time < EVENT_TIMEOUT + scroll->latency;
	bool expanding = x->expansion != (x->hovered || x->dragging) || y->expansion != (y->hovered || y->dragging);
	if (settling || expanding || x->snapping || y->snapping || x->animating || y->animating) {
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
		.bar_color = color_create_dynamic((SDL_Color){33, 33, 33, 147}, (SDL_Color){255, 255, 255, 145}), .latency = 0.008, .line_scroll = 10,
		.header_distance = FLT_MAX, .footer_distance = FLT_MAX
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
	scroll->base.allocated = true;
	return scroll;
}

// MARK: ---Position---
void scroll_view_set_content(ScrollView *scroll, float width, float height) {
	scroll->x.content = width;
	scroll->y.content = height;
	scroll->x.viewport = scroll->base.width;
	scroll->y.viewport = scroll->base.height;
	// 内容变短后不能停在末尾之外。
	ScrollAxis *axes[] = {&scroll->x, &scroll->y};
	for (int i = 0; i < 2; i++) {
		axes[i]->position = clamp_position(axes[i], axes[i]->position);
		axes[i]->target = clamp_position(axes[i], axes[i]->target);
	}
	if (!scroll->tracking) reset_samples(scroll);
}

void scroll_view_shift(ScrollView *scroll, double dy) {
	scroll->y.position += dy;
	scroll->y.target += dy;
	scroll->base.bounds_origin.y += (float)dy;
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
	if (scroll->horizontal) jump_to(&scroll->x, x);
	if (scroll->vertical) jump_to(&scroll->y, y);
	scroll->ignore_momentum = true; // 之前的惯性不应改变新的位置
	reset_samples(scroll);
	SDL_FPoint after = scroll_view_get_offset(scroll);
	return before.x != after.x || before.y != after.y;
}

static void animate_to(ScrollView *scroll, ScrollAxis *axis, double target) {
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

SDL_FPoint scroll_view_reveal(ScrollView *scroll, SDL_FRect rect) {
	return (SDL_FPoint){
		reveal_axis(scroll, &scroll->x, scroll->horizontal, rect.x - scroll->base.x, rect.w),
		reveal_axis(scroll, &scroll->y, scroll->vertical, rect.y - scroll->base.y, rect.h)
	};
}

// MARK: ---Gesture---
// 把窗口中的位移换算到 view 内部，依次经过每一层祖先的旋转和缩放。
static SDL_FPoint get_local_delta(const View *view, SDL_FPoint delta) {
	if (view->parent) delta = get_local_delta(view->parent, delta);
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
	return vertical ? scroll->vertical && get_max(&scroll->y) > 0 : scroll->horizontal && get_max(&scroll->x) > 0;
}

static bool can_move(const ScrollView *scroll, Movement movement) {
	return movement.vertical ? can_scroll(&scroll->y, scroll->vertical, movement.delta) : can_scroll(&scroll->x, scroll->horizontal, movement.delta);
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

static void begin_gesture(ScrollView *scroll, double time) {
	// 显示的位置比实际稍早，从显示的位置停住，按住正在滚动的内容时不会跳动。
	ScrollAxis *axes[] = {&scroll->x, &scroll->y};
	const float shown[] = {scroll->base.bounds_origin.x, scroll->base.bounds_origin.y};
	for (int i = 0; i < 2; i++) {
		axes[i]->position = clamp_position(axes[i], shown[i]);
		axes[i]->stretch = shown[i] - axes[i]->position;
		stop_motion(axes[i]);
		axes[i]->force = axes[i]->stretch * STRETCH_RESISTANCE; // 从当前的拉伸继续拉动
	}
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
	double target = clamp_position(axis, axis->position + (double)(velocity * MOMENTUM_TIME));
	target = scroll->target_offset(scroll, vertical, axis->start, target, velocity);
	start_glide(axis, target, velocity, time);
	reset_samples(scroll);
	scroll->ignore_momentum = true;
}

// 松手后，超出边缘的部分弹回。
static void release(ScrollView *scroll, double time) {
	ScrollAxis *axes[] = {&scroll->x, &scroll->y};
	for (int i = 0; i < 2; i++) {
		if (axes[i]->force == 0) continue;
		start_snap(axes[i], 0, time);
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
	jump_to(axis, (axis->animating ? axis->target : axis->position) + movement.delta);
	reset_samples(scroll);
	show_bars(scroll, gesture->time);
	return true;
}

// 手指放上时停住正在进行的惯性和回弹，返回是否继续由它响应。
static bool interrupt(ScrollView *scroll, double time) {
	scroll->tracking = false;
	// 继续滑向指定的位置，否则会停在中途。之后再次滚动它时才会接手。
	if (scroll->x.glide_rate > 0 || scroll->y.glide_rate > 0) return false;
	begin_gesture(scroll, time);
	// 仍有拉伸时继续由它响应，否则会停在超出边缘的位置。
	scroll->tracking = scroll->x.force != 0 || scroll->y.force != 0;
	return scroll->tracking;
}

static bool SDLCALL scroll_wheel(View *view, const ScrollGesture *gesture) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	ScrollPhase phase = gesture->phase;
	if (phase == SCROLL_PHASE_WHEEL) return handle_wheel(scroll, gesture);
	if (phase == SCROLL_PHASE_CANCELLED) return scroll->tracking && interrupt(scroll, gesture->time);
	if (scroll->tracking && phase == SCROLL_PHASE_BEGAN) interrupt(scroll, gesture->time);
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
		begin_gesture(scroll, gesture->time);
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
		else release(scroll, gesture->time);
		return true;
	}
	bool momentum = phase == SCROLL_PHASE_MOMENTUM || phase == SCROLL_PHASE_MOMENTUM_ENDED;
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
	if (phase == SCROLL_PHASE_MOMENTUM_ENDED) scroll->tracking = false;
	return true;
}

// MARK: ---Scroll Bar---
// 轨道的可用长度，两端留出边距。
static float get_track_length(const ScrollView *scroll, bool vertical) {
	float length = (vertical ? scroll->y.viewport : scroll->x.viewport) - BAR_INSET * 2;
	bool both = scroll->horizontal && scroll->vertical && get_max(&scroll->x) > 0 && get_max(&scroll->y) > 0;
	return both ? length - BAR_CORNER : length;
}

void scroll_view_get_bar(const ScrollView *scroll, bool vertical, float *start, float *length) {
	const ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
	bool enabled = vertical ? scroll->vertical : scroll->horizontal;
	float max = (float)get_max(axis), track = get_track_length(scroll, vertical);
	*start = *length = 0;
	if (!enabled || max <= 0 || track < BAR_MIN_LENGTH) return;
	// 超出边缘时滑块随之变短。
	float shown = vertical ? scroll->base.bounds_origin.y : scroll->base.bounds_origin.x, position = (float)clamp_position(axis, (double)shown);
	*length = SDL_max(BAR_MIN_LENGTH, track * axis->viewport / ((float)axis->content + SDL_fabsf(shown - position)));
	*start = BAR_INSET + (track - *length) * position / max;
}

static bool draw_bar(const ScrollView *scroll, bool vertical, ViewDrawContext *ctx) {
	float start, length;
	scroll_view_get_bar(scroll, vertical, &start, &length);
	if (length <= 0) return true;
	const View *base = &scroll->base;
	const ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
	float width = BAR_WIDTH + (BAR_EXPANDED_WIDTH - BAR_WIDTH) * axis->expansion;

	if (axis->expansion > 0) {
		// 变宽时露出轨道。
		float box = BAR_EXPANDED_WIDTH + BAR_INSET;
		View track = {.opacity = scroll->bar_alpha * axis->expansion, .background = background_color(color_create_dynamic((SDL_Color){250, 250, 250, 217}, (SDL_Color){44, 44, 44, 217}))};
		track.x = vertical ? base->x + base->width - box : base->x;
		track.y = vertical ? base->y : base->y + base->height - box;
		track.width = vertical ? box : base->width;
		track.height = vertical ? base->height : box;
		if (!view_draw_background(&track, ctx)) return false;
	}
	float radius = width / 2;
	View bar = {
		.opacity = scroll->bar_alpha, .background = background_color(scroll->bar_color),
		.corner_radius = {radius, radius, radius, radius}
	};
	bar.x = vertical ? base->x + base->width - BAR_INSET - width : base->x + start;
	bar.y = vertical ? base->y + start : base->y + base->height - BAR_INSET - width;
	bar.width = vertical ? width : length;
	bar.height = vertical ? length : width;
	return view_draw_background(&bar, ctx);
}

static bool SDLCALL draw_bars(const View *view, ViewDrawContext *ctx) {
	const ScrollView *scroll = TO_VIEW(view, ScrollView);
	if (!scroll->shows_bars || scroll->bar_alpha <= 0) return true;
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
	if (!scroll->shows_bars || scroll->bar_alpha <= 0 || !view_contains(view, point)) return false;
	float distance = vertical ? view->x + view->width - point.x : view->y + view->height - point.y;
	float start, length;
	scroll_view_get_bar(scroll, vertical, &start, &length);
	return length > 0 && distance <= BAR_LANE;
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

static bool SDLCALL touch_began(View *view, Touch *touch) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	SDL_FPoint location = touch_get_location(touch, view);
	bool vertical = has_bar_at(scroll, true, location);
	if (!vertical && !has_bar_at(scroll, false, location)) return false;
	press_bar(scroll, vertical, vertical ? location.y - view->y : location.x - view->x);
	set_hovered(scroll, vertical ? &scroll->y : &scroll->x, true);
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
	hover(view, touch_get_location(touch, view), true);
	view_set_needs_display(view);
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
	bool scrolls = autoscroll_axis(&scroll->x, scroll->horizontal, scroll->line_scroll, point.x, held, steps);
	scrolls |= autoscroll_axis(&scroll->y, scroll->vertical, scroll->line_scroll, point.y, held, steps);
	if (!scrolls || !held) return scrolls;
	scroll->ignore_momentum = true;
	reset_samples(scroll);
	show_bars(scroll, (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND);
	return true;
}

const ViewResponder scroll_view_responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_ended,
	.hover = hover, .scroll_wheel = scroll_wheel, .hit_test = hit_test, .autoscroll = autoscroll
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
		float size = vertical ? view->height : view->width, length = SDL_min(scroll->edge_fade, size / 2);
		if (!(vertical ? scroll->vertical : scroll->horizontal) || length <= 0) continue;
		double before = (double)(vertical ? view->bounds_origin.y : view->bounds_origin.x);
		SDL_Color start = get_edge_color(before, vertical ? scroll->header_distance : FLT_MAX, length);
		SDL_Color end = get_edge_color(axis->content - (double)size - before, vertical ? scroll->footer_distance : FLT_MAX, length);
		if (start.a == 255 && end.a == 255) continue;
		masks[count++] = (Gradient){
			.end = {vertical ? 0 : 1, vertical ? 1 : 0}, .stop_count = 4,
			.stops = {{start, 0}, {opaque, length / size}, {opaque, 1 - length / size}, {end, 1}}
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
	if (step == LAYOUT_POSITION) scroll_view_set_content(scroll, content.width, content.height);
	return true;
}

static SDL_FPoint SDLCALL scroll_rect_to_visible(View *view, SDL_FRect rect) {
	return scroll_view_reveal(TO_VIEW(view, ScrollView), rect);
}

const ViewClass scroll_view_class = {
	.get_min_width = get_min_width, .get_min_height = get_min_height, .layout_subviews = layout_subviews,
	.draw_above = draw_bars, .get_content_masks = get_content_masks, .get_drawn_bounds = view_draws_nearby, .update = update, .scroll_rect_to_visible = scroll_rect_to_visible
};
