#include "ScrollView.h"
#include "utils.h"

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
#define WHEEL_SPEED 18.0f        // 滚轮平滑移动的快慢

// MARK: ---Axis---
static float get_max(const ScrollAxis *axis) {
	return SDL_max(0.0f, axis->content - axis->viewport);
}

static float clamp_position(const ScrollAxis *axis, float position) {
	return SDL_clamp(position, 0.0f, get_max(axis));
}

static bool can_scroll(const ScrollAxis *axis, bool enabled, float delta) {
	if (!enabled) return false;
	float from = axis->animating ? axis->target : axis->position;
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
	float position = clamp_position(axis, axis->position + delta);
	float rest = axis->position + delta - position;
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
	if (axis->animating) {
		float distance = axis->target - axis->position;
		if (SDL_fabsf(distance) < 0.5f) {
			axis->animating = false;
			axis->position = axis->target;
		} else {
			axis->position += distance * (1 - SDL_expf(-WHEEL_SPEED * elapsed));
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
	return (SDL_FPoint){scroll->x.position + scroll->x.stretch, scroll->y.position + scroll->y.stretch};
}

// 位置被直接改变（跳转、拖动、滚轮）时，立即显示。
static void reset_samples(ScrollView *scroll) {
	scroll->sample_count = 0;
	scroll->shown = get_current(scroll);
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

static bool SDLCALL scroll_view_update(View *view, Uint64 now) {
	ScrollView *scroll = TO_VIEW(view, ScrollView);
	double time = (double)now / SDL_NS_PER_SECOND;
	// 间隔过长（如窗口曾经最小化）时不跳跃。
	float elapsed = scroll->update_time > 0 ? (float)SDL_clamp(time - scroll->update_time, 0.0, 0.05) : 0;
	scroll->update_time = time;
	adjust_latency(scroll, time);
	// 手势和回弹使用同一个稍早的时刻，从跟随手指过渡到回弹时不会跳动。
	double shown_time = scroll->sample_count ? time - scroll->latency : time;
	bool moved = update_axis(&scroll->x, shown_time, elapsed);
	moved |= update_axis(&scroll->y, shown_time, elapsed);
	SDL_FPoint offset = sample_offset(scroll, shown_time);
	moved |= offset.x != scroll->shown.x || offset.y != scroll->shown.y;
	scroll->shown = offset;

	const ScrollAxis *x = &scroll->x, *y = &scroll->y;
	bool active = x->snapping || y->snapping || x->animating || y->animating || x->force != 0 || y->force != 0 ||
		x->hovered || y->hovered || x->dragging || y->dragging;
	if (active && scroll->bar_alpha > 0) scroll->bar_hide_time = time + BAR_HOLD_TIME;
	float alpha = scroll->bar_alpha;
	if (time > scroll->bar_hide_time)
		alpha = SDL_max(0.0f, 1 - (float)((time - scroll->bar_hide_time) / BAR_FADE_TIME));
	if (scroll_get_preferences().bars_always_visible) alpha = 1;
	bool faded = alpha != scroll->bar_alpha;
	scroll->bar_alpha = alpha;
	return moved || faded;
}

void scroll_view_init(ScrollView *scroll) {
	scroll_gesture_init();
	*scroll = (ScrollView){
		.vertical = true, .bounces = true, .shows_bars = true,
		.bar_color = {33, 33, 33, 147}, .latency = 0.008
	};
	view_init(&scroll->base);
	scroll->base.type = VIEW_TYPE_SCROLL;
	scroll->base.clip_to_bounds = true;
	scroll->base.axis = AXIS_VERTICAL;
	scroll->base.sizing_rule_horizontal = scroll->base.sizing_rule_vertical = SIZING_RULE_GROW;
	scroll->base.update = scroll_view_update;
}

ScrollView *scroll_view_create(void) {
	ScrollView *scroll = calloc(1, sizeof(ScrollView));
	if (scroll) scroll_view_init(scroll);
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

SDL_FPoint scroll_view_get_offset(const ScrollView *scroll) {
	return scroll->shown;
}

static void jump_to(ScrollAxis *axis, float position) {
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

// MARK: ---Gesture---
static ScrollView *as_scroll_view(View *view) {
	return view->type == VIEW_TYPE_SCROLL ? TO_VIEW(view, ScrollView) : NULL;
}

static bool contains(const View *view, float x, float y) {
	return x >= view->x && x < view->x + view->width && y >= view->y && y < view->y + view->height;
}

typedef struct Target {
	bool vertical;
	float delta;
	ScrollView *movable;   // 最内层还能继续滚动的
	ScrollView *innermost; // 最内层内容超出的，都到头时由它回弹
} Target;

// (x, y) 为 view 所在的布局坐标。返回该位置是否落在 view 或它的子视图上。
static bool find_target(View *view, float x, float y, Target *target) {
	if (view->opacity <= 0) return false;
	bool inside = contains(view, x, y);
	if (!inside && view->clip_to_bounds) return false;
	ScrollView *scroll = as_scroll_view(view);
	SDL_FPoint offset = scroll ? scroll_view_get_offset(scroll) : (SDL_FPoint){0};
	// 后添加的子视图显示在上面，优先处理。
	bool hit = false;
	for (View *child = view->last_child; child && !hit; child = child->prev_sibling)
		hit = find_target(child, x + offset.x, y + offset.y, target);
	if (inside && scroll) {
		const ScrollAxis *axis = target->vertical ? &scroll->y : &scroll->x;
		bool enabled = target->vertical ? scroll->vertical : scroll->horizontal;
		if (enabled && get_max(axis) > 0) {
			if (!target->innermost) target->innermost = scroll;
			if (!target->movable && can_scroll(axis, enabled, target->delta)) target->movable = scroll;
		}
	}
	return hit || inside;
}

static ScrollView *find_tracking(View *view) {
	ScrollView *scroll = as_scroll_view(view);
	if (scroll && scroll->tracking) return scroll;
	ScrollView *found = NULL;
	for (View *child = view->first_child; child && !found; child = child->next_sibling) found = find_tracking(child);
	return found;
}

static void begin_gesture(ScrollView *scroll, double time) {
	// 显示的位置比实际稍早，从显示的位置停住，按住正在滚动的内容时不会跳动。
	ScrollAxis *axes[] = {&scroll->x, &scroll->y};
	const float shown[] = {scroll->shown.x, scroll->shown.y};
	for (int i = 0; i < 2; i++) {
		axes[i]->position = clamp_position(axes[i], shown[i]);
		axes[i]->stretch = shown[i] - axes[i]->position;
		stop_motion(axes[i]);
		axes[i]->force = axes[i]->stretch * STRETCH_RESISTANCE; // 从当前的拉伸继续拉动
	}
	scroll->x.velocity = scroll->y.velocity = 0;
	scroll->ignore_momentum = false;
	scroll->event_time = time;
	reset_samples(scroll);
	add_sample(scroll, time);
	show_bars(scroll, time);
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

static bool handle_wheel(View *root, const ScrollGesture *gesture, Target *target) {
	find_target(root, gesture->x, gesture->y, target);
	ScrollView *scroll = target->movable; // 普通滚轮不回弹
	if (!scroll) return false;
	ScrollAxis *axis = target->vertical ? &scroll->y : &scroll->x;
	float from = axis->animating ? axis->target : axis->position;
	jump_to(axis, axis->position);
	axis->target = clamp_position(axis, from + target->delta);
	axis->animating = true;
	reset_samples(scroll);
	show_bars(scroll, gesture->time);
	return true;
}

bool scroll_view_handle_gesture(View *root, const ScrollGesture *gesture) {
	Target target = {.vertical = SDL_fabsf(gesture->dy) >= SDL_fabsf(gesture->dx)};
	target.delta = target.vertical ? gesture->dy : gesture->dx;
	if (gesture->phase == SCROLL_PHASE_WHEEL) return target.delta != 0 && handle_wheel(root, gesture, &target);

	ScrollView *scroll = find_tracking(root);
	if (gesture->phase == SCROLL_PHASE_BEGAN) {
		// 手指放上时停住正在进行的惯性和回弹。滚动哪一个视图要等开始移动、知道方向后再决定。
		if (scroll) {
			begin_gesture(scroll, gesture->time);
			scroll->tracking = false;
			// 仍有拉伸时继续由它响应，否则会停在超出边缘的位置。
			if (scroll->x.force != 0 || scroll->y.force != 0) scroll->tracking = true;
			else scroll = NULL;
		}
	}
	if (!scroll && (gesture->phase == SCROLL_PHASE_BEGAN || gesture->phase == SCROLL_PHASE_CHANGED)) {
		find_target(root, gesture->x, gesture->y, &target);
		if (target.delta == 0) {
			// 只是把手指放上，先显示滚动条。
			if (target.innermost) show_bars(target.innermost, gesture->time);
			return target.innermost != NULL;
		}
		scroll = target.movable ? target.movable : target.innermost;
		if (!scroll) return false;
		begin_gesture(scroll, gesture->time);
		scroll->tracking = true;
		scroll->tracking_vertical = target.vertical;
	}
	if (!scroll) return false;

	if (gesture->phase == SCROLL_PHASE_ENDED) {
		scroll->event_time = gesture->time; // 惯性的速度从松手时算起
		add_sample(scroll, gesture->time);
		release(scroll, gesture->time);
		return true;
	}
	bool momentum = gesture->phase == SCROLL_PHASE_MOMENTUM || gesture->phase == SCROLL_PHASE_MOMENTUM_ENDED;
	if (!momentum || !scroll->ignore_momentum) {
		ScrollAxis *axis = scroll->tracking_vertical ? &scroll->y : &scroll->x;
		float delta = scroll->tracking_vertical ? gesture->dy : gesture->dx;
		double elapsed = gesture->time - scroll->event_time;
		if (delta != 0) axis->velocity = elapsed > 0 && elapsed < 0.1 ? delta / (float)elapsed : 0;
		scroll->event_time = gesture->time;
		if (move_axis(axis, delta, momentum, scroll->bounces, gesture->time)) scroll->ignore_momentum = true;
		add_sample(scroll, gesture->time);
		show_bars(scroll, gesture->time);
	}
	if (gesture->phase == SCROLL_PHASE_MOMENTUM_ENDED) scroll->tracking = false;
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
	float max = get_max(axis), track = get_track_length(scroll, vertical);
	*start = *length = 0;
	if (!enabled || max <= 0 || track < BAR_MIN_LENGTH) return;
	// 超出边缘时滑块随之变短。
	float shown = vertical ? scroll->shown.y : scroll->shown.x, position = clamp_position(axis, shown);
	*length = SDL_max(BAR_MIN_LENGTH, track * axis->viewport / (axis->content + SDL_fabsf(shown - position)));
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
		// 变宽时露出浅色的轨道。
		float box = BAR_EXPANDED_WIDTH + BAR_INSET;
		View track = {.opacity = scroll->bar_alpha * axis->expansion, .background_color = {250, 250, 250, 217}};
		track.x = vertical ? base->x + base->width - box : base->x;
		track.y = vertical ? base->y : base->y + base->height - box;
		track.width = vertical ? box : base->width;
		track.height = vertical ? base->height : box;
		if (!view_draw_background(&track, ctx)) return false;
	}
	float radius = width / 2;
	View bar = {
		.opacity = scroll->bar_alpha, .background_color = scroll->bar_color,
		.corner_radius = {radius, radius, radius, radius}
	};
	bar.x = vertical ? base->x + base->width - BAR_INSET - width : base->x + start;
	bar.y = vertical ? base->y + start : base->y + base->height - BAR_INSET - width;
	bar.width = vertical ? width : length;
	bar.height = vertical ? length : width;
	return view_draw_background(&bar, ctx);
}

bool scroll_view_draw_bars(const ScrollView *scroll, ViewDrawContext *ctx) {
	if (!scroll->shows_bars || scroll->bar_alpha <= 0) return true;
	return draw_bar(scroll, false, ctx) && draw_bar(scroll, true, ctx);
}

typedef struct Pointer {
	Uint32 type; // SDL 事件类型
	double time;
	bool consumed, changed;
} Pointer;

static void drag_bar(ScrollView *scroll, bool vertical, float point) {
	ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
	float start, length;
	scroll_view_get_bar(scroll, vertical, &start, &length);
	float range = get_track_length(scroll, vertical) - length;
	if (range > 0) jump_to(axis, (point - BAR_INSET - axis->grab) / range * get_max(axis));
	reset_samples(scroll);
}

// (x, y) 为 view 所在的布局坐标。滚动条显示在子视图上面，优先处理。
// visible 表示该位置没有被外层裁剪掉。
static void handle_pointer(View *view, float x, float y, bool visible, Pointer *pointer) {
	ScrollView *scroll = as_scroll_view(view);
	SDL_FPoint offset = {0};
	for (int i = 0; scroll && i < 2; i++) {
		bool vertical = i == 1;
		ScrollAxis *axis = vertical ? &scroll->y : &scroll->x;
		float point = vertical ? y - view->y : x - view->x;
		float distance = vertical ? view->x + view->width - x : view->y + view->height - y;
		float start, length;
		scroll_view_get_bar(scroll, vertical, &start, &length);
		bool over = visible && !pointer->consumed && contains(view, x, y) && distance <= BAR_LANE &&
			length > 0 && scroll->shows_bars && scroll->bar_alpha > 0;
		if (pointer->type == SDL_EVENT_MOUSE_BUTTON_UP && axis->dragging) {
			axis->dragging = false;
			pointer->changed = true;
		}
		if (pointer->type == SDL_EVENT_MOUSE_MOTION && axis->dragging) {
			drag_bar(scroll, vertical, point);
			pointer->changed = pointer->consumed = true;
		} else if (pointer->type == SDL_EVENT_MOUSE_BUTTON_DOWN && over) {
			pointer->changed = pointer->consumed = true;
			scroll->ignore_momentum = true;
			if (point >= start && point < start + length) {
				axis->dragging = true;
				axis->grab = point - start;
			} else if (scroll_get_preferences().click_jumps) {
				axis->dragging = true;
				axis->grab = length / 2;
				drag_bar(scroll, vertical, point);
			} else {
				float from = axis->animating ? axis->target : axis->position;
				jump_to(axis, axis->position);
				axis->target = clamp_position(axis, from + (point < start ? -axis->viewport : axis->viewport));
				axis->animating = true;
				reset_samples(scroll);
			}
		}
		pointer->changed |= axis->hovered != over;
		axis->hovered = over;
		if (over) {
			pointer->consumed = true;
			show_bars(scroll, pointer->time);
		}
	}
	if (scroll) offset = scroll_view_get_offset(scroll);
	if (view->clip_to_bounds && !contains(view, x, y)) visible = false;
	for (View *child = view->last_child; child; child = child->prev_sibling)
		handle_pointer(child, x + offset.x, y + offset.y, visible, pointer);
}

bool scroll_view_handle_event(View *root, const SDL_Event *event) {
	ScrollGesture gesture;
	if (scroll_gesture_from_event(event, &gesture)) return scroll_view_handle_gesture(root, &gesture);

	Pointer pointer = {.type = event->type, .time = (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND};
	float x, y;
	if (event->type == SDL_EVENT_MOUSE_MOTION) {
		x = event->motion.x;
		y = event->motion.y;
	} else if ((event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP) &&
			event->button.button == SDL_BUTTON_LEFT) {
		x = event->button.x;
		y = event->button.y;
	} else if (event->type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
		x = y = -1e6f; // 指针离开窗口，取消悬停
	} else {
		return false;
	}
	handle_pointer(root, x, y, true, &pointer);
	return pointer.changed;
}
