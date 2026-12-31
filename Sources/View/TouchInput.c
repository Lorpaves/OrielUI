// 屏幕上的手指。一根手指和鼠标左键一样由 ViewEvent.c 交给视图，移动之后改为滚动；两根手指滚动、缩放和旋转。
// 滚动和缩放转换成与触控板相同的手势，所以视图不需要区分，与 AppKit 的 _NSTouchScrollWheelEmulator 相同。
#include "Platform/ScrollGesture.h"
#include "ViewInternal.h"

// 以下从 NSPanGestureRecognizer、NSClickGestureRecognizer 和 NSControlGestureRecognizer 中读取。
#define PAN_DISTANCE 10.0f
#define TAP_DISTANCE 45.0f
#define TAP_TIME SDL_MS_TO_NS(750)
#define DOUBLE_TAP_TIME SDL_MS_TO_NS(350)  // 从松开到再次按下
#define COMMIT_TIME SDL_MS_TO_NS(300)      // 已经移动但是没有内容可以滚动，之后多久不再改为滚动
// 以下从 NSPressGestureRecognizer 中读取。
#define MENU_TIME SDL_MS_TO_NS(725)
#define MENU_DISTANCE 5.0f
// 以下从 NSMagnificationGestureRecognizer、NSRotationGestureRecognizer 和 _NSGestureRecognizerTransformAnalyzer 中读取。
#define PINCH_DISTANCE 8.0f
#define ROTATION_ANGLE 5.0f                // 度，两指的距离也在改变时最多加倍
#define DOMINANT_RATIO 1.4f                // 比其他两种动作明显多少倍，才开始缩放或旋转
#define SMOOTHING 0.6f
// 以下从 NSScrollingTouchMomentumMinimumSpeed 和 _NSScrollingMomentumBasCalculator 中读取。
#define MOMENTUM_SPEED 250.0f              // 离开时至少多快才有惯性，每秒
#define DECELERATION 0.998                 // 惯性的速度每毫秒变为多少倍
#define MOMENTUM_REST 0.5                  // 剩余的距离小于多少时停下

enum { FINGER_COUNT = 10 };

typedef enum FingerMode {
	FINGERS_NONE,
	FINGERS_TRACKING, // 只有一根，由视图和手势响应，移动后可能改为滚动
	FINGERS_DRAGGING, // 正在拖放
	FINGERS_FREE,     // 只用来滚动、缩放和旋转
	FINGERS_IGNORED   // 不再响应，直到全部离开
} FingerMode;

typedef struct Finger {
	SDL_TouchID device;
	SDL_FingerID id;
	SDL_FPoint start, location;
} Finger;

// 两指的缩放和旋转。
typedef struct Pinch {
	float distance, angle;        // 开始时的距离和角度，角度为度
	float turned;                 // 开始以来转了多少度
	SDL_FPoint move;              // 最近的平移、缩放和旋转各有多大，用来判断是哪一种
	float spread, turn;
	bool magnifying, rotating;
	float magnification, rotation; // 上一次发送的总和
} Pinch;

static struct {
	FingerMode mode;
	View *root;
	Finger fingers[FINGER_COUNT];
	int count;
	Uint64 start_time;   // 第一根手指按下的时间
	Uint64 hold_time;    // 开始计时的时间，0 表示还没有开始，见 view_update_fingers
	bool moved;          // 不再弹出菜单
	SDL_FPoint origin;   // 从哪里开始滚动
	SDL_FPoint location; // 全部手指的中心
	Uint64 crossed_time; // 移动得足够远的时间，0 表示还没有
	bool scrolling;
	Velocity x, y;
	bool paired;         // 可能是两指轻点，pair_center 为两指按下时的中心
	SDL_FPoint pair_center;
	Pinch pinch;
} input;

static struct { int count; SDL_FPoint location; Uint64 time; } last_tap;

// 手指离开后的惯性，没有时 root 为 NULL。
static struct {
	View *root;
	SDL_FPoint location, velocity; // 每毫秒
	SDL_FPoint offset;             // 已经移动的距离
	Uint64 end_time, start;        // 离开的时间，以及开始计时的时间，0 表示还没有
} momentum;

static const View *updating; // 正在更新的最外层的视图，回调中销毁后为 NULL

bool view_has_fingers(void) {
	return input.count > 0;
}

void view_forget_fingers(const View *view) {
	if (input.root == view) SDL_zero(input);
	if (momentum.root == view) momentum.root = NULL;
	if (updating == view) updating = NULL;
}

static float get_length(SDL_FPoint vector) {
	return SDL_sqrtf(vector.x * vector.x + vector.y * vector.y);
}

static float get_farthest(SDL_FPoint from, SDL_FPoint to) {
	return SDL_max(SDL_fabsf(to.x - from.x), SDL_fabsf(to.y - from.y));
}

// MARK: ---滚动---
static bool send_scroll(ScrollPhase phase, SDL_FPoint moved, Uint64 time, const View *barrier) {
	ScrollGesture gesture = {
		.phase = phase, .x = input.origin.x, .y = input.origin.y, .dx = -moved.x, .dy = -moved.y,
		.time = (double)time / SDL_NS_PER_SECOND, .direct = true
	};
	bool scrolls = view_send_scroll_until(input.root, &gesture, barrier);
	if (scrolls) view_set_needs_display(input.root);
	return scrolls;
}

static bool begin_scrolling(Uint64 time) {
	SDL_FPoint moved = {input.location.x - input.origin.x, input.location.y - input.origin.y};
	if (get_farthest(input.origin, input.location) < PAN_DISTANCE || view_touch_is_recognized()) return false;
	if (!input.crossed_time) input.crossed_time = time;
	if (time > input.crossed_time + COMMIT_TIME) return false;
	bool vertical = SDL_fabsf(moved.y) >= SDL_fabsf(moved.x);
	const View *barrier = input.mode == FINGERS_TRACKING ? view_find_scroll_barrier(vertical, time) : view_find_pinch_barrier();
	input.scrolling = send_scroll(SCROLL_PHASE_BEGAN, moved, time, barrier);
	return input.scrolling;
}

static void end_scrolling(Uint64 time, bool cancelled) {
	if (!input.scrolling) return;
	input.scrolling = false;
	SDL_FPoint velocity = {input.x.known ? input.x.value : 0, input.y.known ? input.y.value : 0};
	bool rested = time > input.x.time + FINGER_REST_TIME;
	bool responds = send_scroll(SCROLL_PHASE_ENDED, (SDL_FPoint){0}, time, NULL);
	if (!responds || !input.root) return;
	if (cancelled || rested || get_length(velocity) < MOMENTUM_SPEED) {
		send_scroll(SCROLL_PHASE_MOMENTUM_ENDED, (SDL_FPoint){0}, time, NULL);
		return;
	}
	SDL_zero(momentum);
	momentum.root = input.root;
	momentum.location = input.origin;
	momentum.velocity = (SDL_FPoint){velocity.x / 1000, velocity.y / 1000};
	momentum.end_time = time;
	view_set_needs_display(input.root);
}

bool view_update_momentum(View *root, Uint64 now, Uint64 *next) {
	if (momentum.root != root) return true;
	bool recent = now >= momentum.end_time && now - momentum.end_time < SDL_MS_TO_NS(100);
	if (!momentum.start) momentum.start = recent ? momentum.end_time : now;
	double passed = (double)(now - momentum.start) / SDL_NS_PER_MS, rest = SDL_pow(DECELERATION, passed), distance = DECELERATION / (1 - DECELERATION);
	SDL_FPoint offset = {(float)((double)momentum.velocity.x * distance * (1 - rest)), (float)((double)momentum.velocity.y * distance * (1 - rest))};
	bool ended = (double)get_length(momentum.velocity) * distance * rest < MOMENTUM_REST;
	ScrollGesture gesture = {
		.phase = ended ? SCROLL_PHASE_MOMENTUM_ENDED : SCROLL_PHASE_MOMENTUM, .x = momentum.location.x, .y = momentum.location.y,
		.dx = momentum.offset.x - offset.x, .dy = momentum.offset.y - offset.y, .time = (double)now / SDL_NS_PER_SECOND, .direct = true
	};
	momentum.offset = offset;
	updating = root;
	bool responds = view_send_scroll(root, &gesture); // 撞到边缘之后不再响应
	if (ended || !responds) momentum.root = NULL;
	else view_request_update(next, now);
	bool alive = updating == root;
	updating = NULL;
	return alive;
}

// MARK: ---缩放和旋转---
static float get_angle(SDL_FPoint from, SDL_FPoint to) {
	return SDL_atan2f(to.y - from.y, to.x - from.x) * 180 / SDL_PI_F;
}

static float wrap_angle(float angle) {
	return angle > 180 ? angle - 360 : angle <= -180 ? angle + 360 : angle;
}

static void send_pinch(TouchpadGestureType type, TouchpadPhase phase, float change, float total) {
	if (!input.root) return; // 回调中已经销毁
	view_send_touchpad(input.root, &(TouchpadGesture){.type = type, .phase = phase, .x = input.location.x, .y = input.location.y, .change = change, .total = total});
}

static void reset_pinch(void) {
	SDL_zero(input.pinch);
	if (input.count < 2) return;
	SDL_FPoint a = input.fingers[0].location, b = input.fingers[1].location;
	input.pinch.distance = get_length((SDL_FPoint){b.x - a.x, b.y - a.y});
	input.pinch.angle = get_angle(a, b);
}

static void end_pinch(bool cancelled) {
	Pinch pinch = input.pinch;
	input.pinch.magnifying = input.pinch.rotating = false;
	TouchpadPhase phase = cancelled ? TOUCHPAD_PHASE_CANCELLED : TOUCHPAD_PHASE_ENDED;
	if (pinch.magnifying) send_pinch(TOUCHPAD_MAGNIFY, phase, 0, pinch.magnification);
	if (pinch.rotating) send_pinch(TOUCHPAD_ROTATE, phase, 0, pinch.rotation);
}

// 第 index 根手指移动了 moved。平移时两指的 spread 和 turn 互相抵消，缩放和旋转时 move 互相抵消。
static void analyze_move(int index, SDL_FPoint moved) {
	Pinch *pinch = &input.pinch;
	SDL_FPoint from = input.fingers[1 - index].location, to = input.fingers[index].location;
	SDL_FPoint line = {to.x - from.x, to.y - from.y};
	float length = SDL_max(get_length(line), 1);
	const float keep = SMOOTHING, add = 1 - SMOOTHING;
	pinch->move = (SDL_FPoint){pinch->move.x * keep + moved.x * add, pinch->move.y * keep + moved.y * add};
	pinch->spread = pinch->spread * keep + (moved.x * line.x + moved.y * line.y) / length * add;
	pinch->turn = pinch->turn * keep + (moved.y * line.x - moved.x * line.y) / length * add;
}

static bool dominates(float value, float a, float b) {
	return value > a * DOMINANT_RATIO && value > b * DOMINANT_RATIO;
}

static void update_pinch(int index, SDL_FPoint moved) {
	Pinch *pinch = &input.pinch;
	if (input.count < 2 || index > 1) return;
	analyze_move(index, moved);
	SDL_FPoint a = input.fingers[0].location, b = input.fingers[1].location;
	float distance = get_length((SDL_FPoint){b.x - a.x, b.y - a.y}), angle = get_angle(a, b);
	pinch->turned += wrap_angle(angle - pinch->angle);
	pinch->angle = angle;
	float move = get_length(pinch->move), spread = SDL_fabsf(pinch->spread), turn = SDL_fabsf(pinch->turn);
	// 开始时减去已经移动的距离，不会跳一下。已经在滚动时，只能缩放正在滚动的内容。
	float grown = distance - pinch->distance;
	bool can_magnify = !input.scrolling || view_can_magnify_scrolled(input.root, input.location);
	if (!pinch->magnifying && can_magnify && pinch->distance > PINCH_DISTANCE && SDL_fabsf(grown) > PINCH_DISTANCE && dominates(spread, move, turn)) {
		pinch->distance += grown > 0 ? PINCH_DISTANCE : -PINCH_DISTANCE;
		pinch->magnifying = true;
		send_pinch(TOUCHPAD_MAGNIFY, TOUCHPAD_PHASE_BEGAN, 0, 0);
	}
	if (pinch->magnifying) {
		float total = SDL_max(distance, 1) / pinch->distance - 1, change = (1 + total) / (1 + pinch->magnification) - 1;
		pinch->magnification = total;
		if (change != 0) send_pinch(TOUCHPAD_MAGNIFY, TOUCHPAD_PHASE_CHANGED, change, total);
	}
	float slack = ROTATION_ANGLE * (1 + SDL_sqrtf(SDL_min(SDL_fabsf(grown) / SDL_max(pinch->distance, 1), 1)));
	if (!pinch->rotating && !input.scrolling && SDL_fabsf(pinch->turned) > slack && dominates(turn, move, spread)) {
		pinch->turned -= pinch->turned > 0 ? slack : -slack;
		pinch->rotating = true;
		send_pinch(TOUCHPAD_ROTATE, TOUCHPAD_PHASE_BEGAN, 0, 0);
	}
	if (pinch->rotating && pinch->turned != pinch->rotation) {
		float change = pinch->turned - pinch->rotation;
		pinch->rotation = pinch->turned;
		send_pinch(TOUCHPAD_ROTATE, TOUCHPAD_PHASE_CHANGED, change, pinch->turned);
	}
}

// MARK: ---手指---
static SDL_FPoint get_center(void) {
	SDL_FPoint sum = {0};
	for (int i = 0; i < input.count; i++) sum = (SDL_FPoint){sum.x + input.fingers[i].location.x, sum.y + input.fingers[i].location.y};
	return (SDL_FPoint){sum.x / (float)input.count, sum.y / (float)input.count};
}

// 手指增加或减少之后，从新的中心继续，内容不会跳动。
static void recenter(Uint64 time) {
	input.location = get_center();
	if (!input.scrolling) {
		input.origin = input.location;
		input.crossed_time = 0;
	}
	input.x = input.y = (Velocity){.time = time};
}

static int find_finger(const SDL_TouchFingerEvent *event) {
	for (int i = 0; i < input.count; i++) {
		if (input.fingers[i].device == event->touchID && input.fingers[i].id == event->fingerID) return i;
	}
	return -1;
}

static void remove_finger(int index) {
	input.count--;
	SDL_memmove(input.fingers + index, input.fingers + index + 1, (size_t)(input.count - index) * sizeof input.fingers[0]);
}

static Touch create_touch(SDL_FPoint location, Uint64 time) {
	return (Touch){
		.type = TOUCH_DIRECT, .location = location, .previous_location = location, .tap_count = SDL_max(1, last_tap.count), .button = SDL_BUTTON_LEFT,
		.modifiers = SDL_GetModState(), .timestamp = time
	};
}

static void press_first(View *root, SDL_FPoint location, Uint64 time) {
	bool again = last_tap.count && time <= last_tap.time + DOUBLE_TAP_TIME && get_farthest(last_tap.location, location) <= TAP_DISTANCE;
	last_tap.count = again ? last_tap.count + 1 : 1;
	input.mode = FINGERS_TRACKING;
	input.start_time = time;
	view_abort_tool_tip();
	if (momentum.root == root && view_is_scrolled_at(root, location)) { // 按住正在滚动的内容，只停下它，不算点击
		momentum.root = NULL;
		last_tap.count = 0;
		input.mode = FINGERS_FREE;
		input.scrolling = true;
		send_scroll(SCROLL_PHASE_BEGAN, (SDL_FPoint){0}, time, NULL);
		return;
	}
	Touch touch = create_touch(location, time);
	if (!view_monitor_touch(root, &touch, EVENT_MASK_LEFT_MOUSE_DOWN)) {
		if (input.root) input.mode = FINGERS_IGNORED;
		return;
	}
	view_begin_touch(root, &touch); // 回调中销毁 root 时，input 已经清空
}

static void add_finger(View *root, const SDL_TouchFingerEvent *event, SDL_FPoint location) {
	if (view_is_dragging() || input.count == FINGER_COUNT || (input.count && input.root != root)) return;
	bool tracking = input.mode == FINGERS_TRACKING;
	// 手势已经开始，或者正在拖动滑块时，不响应其他手指。
	if (tracking && (view_touch_is_recognized() || (view_touch_keeps_tracking(true, event->timestamp) && view_touch_keeps_tracking(false, event->timestamp)))) return;
	if (!input.count) {
		SDL_zero(input);
		input.root = root;
	}
	input.fingers[input.count++] = (Finger){.device = event->touchID, .id = event->fingerID, .start = location, .location = location};
	recenter(event->timestamp);
	if (input.count == 1) {
		press_first(root, location, event->timestamp);
		return;
	}
	if (input.count == 2) reset_pinch();
	input.paired = tracking && input.count == 2;
	input.pair_center = input.location;
	if (!tracking) return;
	input.mode = FINGERS_FREE;
	last_tap.count = 0;
	view_abort_touch();
}

static void move_fingers(int index, SDL_FPoint location, Uint64 time) {
	Finger *finger = &input.fingers[index];
	SDL_FPoint moved = {location.x - finger->location.x, location.y - finger->location.y}, before = input.location;
	finger->location = location;
	input.location = get_center();
	SDL_FPoint shift = {input.location.x - before.x, input.location.y - before.y};
	view_track_velocity(&input.x, shift.x, time);
	view_track_velocity(&input.y, shift.y, time);
	float distance = get_farthest(finger->start, location);
	input.moved |= distance > MENU_DISTANCE;
	input.paired &= distance <= TAP_DISTANCE;
	if (input.mode == FINGERS_TRACKING && view_is_dragging()) input.mode = FINGERS_DRAGGING;
	if (input.mode == FINGERS_DRAGGING) {
		view_move_dragging(location);
	} else if (input.mode == FINGERS_TRACKING) {
		if (begin_scrolling(time)) {
			if (input.root) input.mode = FINGERS_FREE;
			last_tap.count = 0;
			view_abort_touch();
			return;
		}
		Touch touch = create_touch(location, time);
		if (input.root && view_monitor_touch(input.root, &touch, EVENT_MASK_MOUSE_DRAGGED)) view_move_touch(location, time);
	} else if (input.mode == FINGERS_FREE) {
		if (input.scrolling) send_scroll(SCROLL_PHASE_CHANGED, shift, time, NULL);
		else begin_scrolling(time);
		update_pinch(index, moved);
		input.paired &= !input.scrolling && !input.pinch.magnifying && !input.pinch.rotating;
	}
}

static void lift_first(SDL_FPoint location, Uint64 time, bool cancelled) {
	Touch touch = create_touch(location, time);
	if (get_farthest(input.fingers[0].start, location) > TAP_DISTANCE || cancelled) last_tap.count = 0;
	last_tap.location = location;
	last_tap.time = time;
	if (cancelled) view_abort_touch();
	else if (view_monitor_touch(input.root, &touch, EVENT_MASK_LEFT_MOUSE_UP)) view_finish_touch(location, time);
}

static void lift_finger(int index, SDL_FPoint location, Uint64 time, bool cancelled) {
	FingerMode mode = input.mode;
	bool last = input.count == 1;
	if (mode == FINGERS_TRACKING && view_is_dragging()) mode = FINGERS_DRAGGING;
	if (mode == FINGERS_DRAGGING) {
		view_move_dragging(location);
		view_end_dragging(cancelled);
		last_tap.count = 0;
	} else if (mode == FINGERS_TRACKING) {
		lift_first(location, time, cancelled);
	} else if (mode == FINGERS_FREE) {
		View *root = input.root;
		bool tapped = last && input.paired && !cancelled && time <= input.start_time + TAP_TIME;
		input.paired &= !cancelled;
		if (index < 2) end_pinch(cancelled);
		if (last) end_scrolling(time, cancelled);
		if (tapped && input.root == root && !view_find_modal(root)) view_open_touch_menu(root, input.pair_center);
	}
	if (!input.count) return; // 回调中已经销毁
	remove_finger(index);
	if (!input.count) {
		SDL_zero(input);
		return;
	}
	recenter(time);
	if (index < 2) reset_pinch();
}

bool view_send_finger(View *root, const SDL_TouchFingerEvent *event, SDL_FPoint location) {
	int index = find_finger(event);
	bool cancelled = event->type == SDL_EVENT_FINGER_CANCELED;
	if (event->type == SDL_EVENT_FINGER_DOWN) {
		if (index >= 0) lift_finger(index, input.fingers[index].location, event->timestamp, true); // 上一次没有收到离开
		add_finger(root, event, location);
	} else if (index >= 0 && input.root == root) {
		if (event->type == SDL_EVENT_FINGER_MOTION) move_fingers(index, location, event->timestamp);
		else lift_finger(index, cancelled ? input.fingers[index].location : location, event->timestamp, cancelled);
	}
	return false; // 画面有变化时由 view_set_needs_display 记录
}

void view_cancel_fingers(void) {
	while (input.count) lift_finger(input.count - 1, input.fingers[input.count - 1].location, SDL_GetTicksNS(), true);
}

// MARK: ---按住---
void view_update_fingers(View *root, Uint64 now, Uint64 *next) {
	if (input.root != root || input.mode != FINGERS_TRACKING || input.moved || input.hold_time == VIEW_UPDATE_NEVER) return;
	if (view_is_dragging() || view_touch_has_press() || view_find_modal(root)) return;
	if (!input.hold_time) input.hold_time = now;
	if (now < input.hold_time + MENU_TIME) {
		view_request_update(next, input.hold_time + MENU_TIME);
		return;
	}
	input.hold_time = VIEW_UPDATE_NEVER;
	SDL_FPoint location = input.location;
	input.mode = FINGERS_IGNORED; // 系统的菜单关闭之后才返回
	bool opened = view_open_touch_menu(root, location);
	if (opened) last_tap.count = 0;
	else if (input.root == root && input.count) input.mode = FINGERS_TRACKING;
}
