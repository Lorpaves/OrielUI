#include "Animation.h"
#include "View.h"
#include "Platform/SystemMotion.h"
#include "ViewInternal.h"
#include "Foundation/utils.h"

// MARK: ---Curve---
typedef struct Spring {
	double frequency, decay, damping; // damping 为阻尼比，1 时刚好不回弹
} Spring;

static Spring get_spring(const Animation *animation) {
	double duration = SDL_max(animation->duration, 0.01), bounce = SDL_clamp(animation->bounce, -0.95f, 0.95f);
	double damping = bounce >= 0 ? 1 - bounce : 1 / (1 + bounce), frequency = 2 * SDL_PI_D / duration;
	return (Spring){frequency, frequency * damping, damping};
}

// 到终点的距离随时间的变化。rest 从 1 开始静止释放，push 从 0 开始、初速度为 1。
static void solve_spring(Spring spring, double t, double *rest, double *push) {
	double a = spring.decay, w = spring.frequency * SDL_sqrt(SDL_fabs(1 - spring.damping * spring.damping));
	if (w < 1e-6) {
		*push = SDL_exp(-a * t) * t;
		*rest = SDL_exp(-a * t) + a * *push;
	} else if (spring.damping < 1) {
		*push = SDL_exp(-a * t) * SDL_sin(w * t) / w;
		*rest = SDL_exp(-a * t) * SDL_cos(w * t) + a * *push;
	} else {
		double slow = SDL_exp((w - a) * t), fast = SDL_exp((-w - a) * t);
		*push = (slow - fast) / 2 / w;
		*rest = (slow + fast) / 2 + a * *push;
	}
}

// 剩余的距离小到看不出来所需的时间。
static double get_settling_time(Spring spring) {
	double step = 0.1 / spring.frequency, t = 0;
	for (int i = 0; i < 10000; i++, t += step) {
		double left, push, at = spring.decay * t;
		if (spring.damping < 1) left = SDL_exp(-at) * SDL_min(1 / SDL_sqrt(1 - spring.damping * spring.damping), 1 + at);
		else solve_spring(spring, t, &left, &push);
		if (left < 5e-4) break;
	}
	return t;
}

static double get_bezier(double a, double b, double t) {
	return ((1 - 3 * b + 3 * a) * t + 3 * b - 6 * a) * t * t + 3 * a * t;
}

static double solve_curve(const SDL_FPoint control[2], double x) {
	if (x <= 0 || x >= 1) return x <= 0 ? 0 : 1;
	double x1 = SDL_clamp(control[0].x, 0, 1), x2 = SDL_clamp(control[1].x, 0, 1);
	double low = 0, high = 1; // 横坐标总是递增，二分足够准确
	for (int i = 0; i < 30; i++) {
		double middle = (low + high) / 2;
		if (get_bezier(x1, x2, middle) < x) low = middle;
		else high = middle;
	}
	return get_bezier(control[0].y, control[1].y, (low + high) / 2);
}

typedef struct Sample {
	double left;   // 剩余的比例，等于 1 - 完成的比例
	double push;   // 初速度的影响，只有弹簧才有
	bool waiting;  // 还没有开始
	bool finished;
} Sample;

static double get_length(const Animation *animation) {
	double length = animation->type == ANIMATION_TYPE_SPRING ? get_settling_time(get_spring(animation)) : animation->duration;
	return SDL_max(length, 1e-3);
}

static Sample sample_animation(const Animation *animation, double length, double elapsed) {
	double t = (elapsed - animation->delay) * (animation->speed > 0 ? animation->speed : 1);
	if (animation->type == ANIMATION_TYPE_NONE) return (Sample){.finished = true};
	if (t < 0) return (Sample){.left = 1, .waiting = true};
	double cycle = SDL_floor(t / length);
	if (animation->repeat_count != ANIMATION_FOREVER && cycle >= SDL_max(animation->repeat_count, 1)) return (Sample){.finished = true};
	t -= cycle * length;
	if (animation->autoreverses && SDL_fmod(cycle, 2) == 1) t = length - t;
	Sample sample = {0};
	if (animation->type == ANIMATION_TYPE_SPRING) solve_spring(get_spring(animation), t, &sample.left, &sample.push);
	else sample.left = 1 - solve_curve(animation->control, t / length);
	return sample;
}

float animation_get_progress(Animation animation, double seconds) {
	return (float)(1 - sample_animation(&animation, get_length(&animation), seconds).left);
}

// MARK: ---Field---
// 一个渐变占用的 float：先是每种类型的比例、每种类型的起点和终点、每个颜色的位置，再是每个颜色。
enum { GRADIENT_POINTS = GRADIENT_TYPE_COUNT, GRADIENT_GEOMETRY = GRADIENT_POINTS + GRADIENT_TYPE_COUNT * 4 + GRADIENT_MAX_STOPS, GRADIENT_FLOATS = GRADIENT_GEOMETRY + GRADIENT_MAX_STOPS * 4 };
enum { MAX_GRADIENTS = 4 }; // 背景和 mask_gradient，以及视图自己登记的 2 个
enum { FILTER_FLOATS = 14, EXTRA_FLOATS = GRADIENT_FLOATS + FILTER_FLOATS }; // 见 track_extras
enum { MAX_FIELDS = 55 + FILTER_FLOATS + MAX_GRADIENTS * (GRADIENT_GEOMETRY + GRADIENT_MAX_STOPS), MAX_FLOATS = 115 + FILTER_FLOATS + MAX_GRADIENTS * GRADIENT_FLOATS };

typedef struct AnimatableField {
	float *number;
	SDL_Color *color;
	bool positive; // 回弹时不能小于 0
	bool layout;   // 与布局有关，绘制时才比较，和位置、大小使用同一个动画
} AnimatableField;

// 整理后的渐变，AnimatableList 的 fields 指向其中的数值。
typedef struct GradientField {
	const Gradient **source; // 视图中的指针
	int start;               // 从第几个 float 开始
	bool exists;             // 为假时是纯色
	float weights[GRADIENT_TYPE_COUNT]; // 正在使用的类型为 1，其他为 0，途中各占一部分
	// 每种类型各自的起点和终点，没有使用的沿用之前的。角向的终点只有 x，为开始的方向，以圈为单位。
	SDL_FPoint points[GRADIENT_TYPE_COUNT][2];
	Gradient gradient;
} GradientField;

struct AnimatableList {
	AnimatableField fields[MAX_FIELDS];
	int count, size; // size 为占用的 float 个数，颜色占 4 个
	bool dark;       // 动态颜色使用深色的数值
	bool layout[MAX_FLOATS]; // 每个 float 是否与布局有关
	const ViewAnimator *animator;
	GradientField gradients[MAX_GRADIENTS]; // fields 指向其中的数值，所以 AnimatableList 不能复制
	int gradient_count;
	bool extras; // 包括 mask_gradient 和滤镜。mask_gradient 为最后一个渐变
	FilterEffect filter; // 全部滤镜合在一起的效果，变化时不需要知道有哪些滤镜
	// 视图的背景拆成颜色和渐变，变化之后再写回去。不是这种背景时，颜色为透明，渐变为 NULL。
	SDL_Color background_color;
	const Gradient *background_gradient;
	float closeness; // perspective 的倒数，没有透视时为 0，与 CALayer 的 m34 一样变化。直接改变距离会经过眼前
};

// 前几项的位置固定，其余按登记的顺序。
enum { FIELD_X, FIELD_Y, FIELD_WIDTH, FIELD_HEIGHT, GEOMETRY_SIZE, FIELD_ROTATION = GEOMETRY_SIZE, FIELD_SCALE_X, FIELD_SCALE_Y, FIELD_OPACITY,
	FIELD_ROTATION_X, FIELD_ROTATION_Y, FIELD_TRANSLATION_X, FIELD_TRANSLATION_Y, FIELD_ANCHOR_X, FIELD_ANCHOR_Y, FIELD_CLOSENESS };

static void add_field(AnimatableList *list, AnimatableField field) {
	int size = field.color ? 4 : 1;
	if (list->count == MAX_FIELDS || list->size + size > MAX_FLOATS) return;
	list->fields[list->count++] = field;
	for (int i = 0; i < size; i++) list->layout[list->size++] = field.layout;
}

void animatable_add_number(AnimatableList *list, float *value) {
	add_field(list, (AnimatableField){.number = value});
}

void animatable_add_layout_number(AnimatableList *list, float *value) {
	add_field(list, (AnimatableField){.number = value, .positive = true, .layout = true});
}

void animatable_add_color(AnimatableList *list, SDL_Color *color) {
	add_field(list, (AnimatableField){.color = color});
}

static void add_positive(AnimatableList *list, float *value) {
	add_field(list, (AnimatableField){.number = value, .positive = true});
}

static void load_last_gradient(const ViewAnimator *animator, int index, GradientField *field);
static bool uses_extras(const View *view); // 是否需要登记 mask_gradient 和滤镜

// 整理成固定的 GRADIENT_MAX_STOPS 个颜色，不够时重复最后一个，颜色个数不同的渐变也能互相变化。
// 纯色相当于每个颜色都相同的渐变，方向沿用之前的，变化时只有颜色改变。
void animatable_add_gradient(AnimatableList *list, const Gradient **slot, SDL_Color color) {
	if (list->gradient_count == MAX_GRADIENTS) return;
	GradientField *field = &list->gradients[list->gradient_count];
	const Gradient *source = *slot;
	Gradient *gradient = &field->gradient;
	int count = source ? source->stop_count : 0;
	field->source = slot;
	field->exists = count >= 2 && count <= GRADIENT_MAX_STOPS;
	load_last_gradient(list->animator, list->gradient_count++, field);
	if (field->exists) {
		*gradient = *source;
		SDL_FPoint *points = field->points[source->type];
		float last_turn = points[1].x;
		points[0] = source->start;
		points[1] = source->end;
		if (source->type == GRADIENT_RADIAL) { // 半径没有正负，统一为正，变化时不会经过 0
			points[1].x = source->start.x + SDL_fabsf(source->end.x - source->start.x);
			points[1].y = source->start.y + SDL_fabsf(source->end.y - source->start.y);
		} else if (source->type == GRADIENT_CONIC) { // 从较近的一边转过去
			float turn = SDL_atan2f(source->end.y - source->start.y, source->end.x - source->start.x) / (2 * SDL_PI_F);
			points[1] = (SDL_FPoint){.x = turn + SDL_roundf(last_turn - turn)};
		}
	}
	gradient->stop_count = GRADIENT_MAX_STOPS;
	for (int i = 0; i < GRADIENT_MAX_STOPS; i++) {
		GradientStop *stop = &gradient->stops[i];
		if (!field->exists) stop->color = color;
		else if (i >= count) *stop = gradient->stops[count - 1];
		else stop->position = gradient_get_position(source, i);
	}
	field->start = list->size;
	for (int i = 0; i < GRADIENT_TYPE_COUNT; i++) {
		field->weights[i] = (int)gradient->type == i;
		animatable_add_number(list, &field->weights[i]);
	}
	for (int i = 0; i < GRADIENT_TYPE_COUNT * 2; i++) {
		animatable_add_number(list, &field->points[i / 2][i % 2].x);
		animatable_add_number(list, &field->points[i / 2][i % 2].y);
	}
	for (int i = 0; i < GRADIENT_MAX_STOPS; i++) animatable_add_number(list, &gradient->stops[i].position);
	for (int i = 0; i < GRADIENT_MAX_STOPS; i++) animatable_add_color(list, &gradient->stops[i].color);
}

void animatable_add_glass(AnimatableList *list, GlassEffect *glass) {
	animatable_add_color(list, &glass->tint_color);
	animatable_add_number(list, &glass->tint_amount);
	animatable_add_number(list, &glass->press.scale);
	animatable_add_number(list, &glass->press.glow);
	animatable_add_number(list, &glass->press.shade);
}

// 把动画途中的颜色和渐变写回视图的背景。
static void apply_background(View *view, const AnimatableList *list) {
	if (view->background.type > BACKGROUND_GRADIENT) return;
	if (list->background_gradient) view->background = background_gradient(list->background_gradient);
	else if (view->background.type == BACKGROUND_COLOR) view->background.color = list->background_color;
}

static float get_inverse(float value) {
	return value > 0 ? 1 / value : 0;
}

static void list_fields(View *view, AnimatableList *list) {
	list->count = list->size = list->gradient_count = 0;
	list->animator = view->internal.animator;
	list->dark = view_is_dark(view);
	add_field(list, (AnimatableField){.number = &view->x, .layout = true});
	add_field(list, (AnimatableField){.number = &view->y, .layout = true});
	animatable_add_layout_number(list, &view->width);
	animatable_add_layout_number(list, &view->height);
	animatable_add_number(list, &view->transform.rotation);
	animatable_add_number(list, &view->transform.scale_x);
	animatable_add_number(list, &view->transform.scale_y);
	add_positive(list, &view->opacity);
	animatable_add_number(list, &view->transform.rotation_x);
	animatable_add_number(list, &view->transform.rotation_y);
	animatable_add_number(list, &view->transform.translation.x);
	animatable_add_number(list, &view->transform.translation.y);
	animatable_add_number(list, &view->anchor_point.x);
	animatable_add_number(list, &view->anchor_point.y);
	list->closeness = get_inverse(view->transform.perspective);
	add_positive(list, &list->closeness);
	add_positive(list, &view->corner_radius.top_left);
	add_positive(list, &view->corner_radius.top_right);
	add_positive(list, &view->corner_radius.bottom_left);
	add_positive(list, &view->corner_radius.bottom_right);
	list->background_color = view->background.type == BACKGROUND_COLOR ? view->background.color : (SDL_Color){0};
	list->background_gradient = view->background.type == BACKGROUND_GRADIENT ? view->background.gradient : NULL;
	animatable_add_color(list, &list->background_color);
	animatable_add_gradient(list, &list->background_gradient, list->background_color);
	add_positive(list, &view->border.width);
	animatable_add_color(list, &view->border.color);
	add_positive(list, &view->shadow.radius);
	add_positive(list, &view->shadow.opacity);
	animatable_add_number(list, &view->shadow.offset_x);
	animatable_add_number(list, &view->shadow.offset_y);
	animatable_add_color(list, &view->shadow.color);
	add_positive(list, &view->inner_shadow.radius);
	add_positive(list, &view->inner_shadow.opacity);
	animatable_add_number(list, &view->inner_shadow.offset_x);
	animatable_add_number(list, &view->inner_shadow.offset_y);
	animatable_add_color(list, &view->inner_shadow.color);
	const ViewClass *view_class = view_get_class(view);
	if (view_class->animatable) view_class->animatable(view, list);
	// 很少使用，所以放在最后，没有用过的视图不需要处理。没有遮罩时相当于全部不透明。
	list->extras = uses_extras(view);
	if (!list->extras) return;
	animatable_add_gradient(list, &view->mask_gradient, (SDL_Color){0, 0, 0, 255});
	list->filter = view_get_filter_effect(view, list->dark);
	add_positive(list, &list->filter.blur);
	for (int i = 0; i < 12; i++) animatable_add_number(list, &list->filter.matrix[i / 4][i % 4]);
	add_positive(list, &list->filter.opacity);
}

// 与 SwiftUI 相同，颜色在 Oklab 中混合，中间不会发灰。透明的颜色不影响色相。
static float to_linear(float value) {
	float c = value < 0 ? -value : value; // 广色域的颜色可以小于 0
	c = c <= 0.04045f ? c / 12.92f : SDL_powf((c + 0.055f) / 1.055f, 2.4f);
	return value < 0 ? -c : c;
}

// 绝大多数是普通的 8 位颜色，查表比每次计算快得多。
static const float *get_linear_table(void) {
	static float table[256];
	for (int i = 1; table[255] == 0 && i < 256; i++) table[i] = to_linear((float)i / 255.0f);
	return table;
}

static void encode_color(SDL_Color color, bool dark, float out[4]) {
	float linear[3], alpha = color.a / 255.0f;
	if (color_is_dynamic(color)) {
		const SDL_FColor components = color_get_components(color, dark);
		const float values[3] = {components.r, components.g, components.b};
		for (int i = 0; i < 3; i++) linear[i] = to_linear(values[i]);
		alpha = components.a;
	} else {
		const float *table = get_linear_table();
		linear[0] = table[color.r], linear[1] = table[color.g], linear[2] = table[color.b];
	}
	if (alpha <= 0) { // 完全透明，不需要计算
		out[0] = out[1] = out[2] = out[3] = 0;
		return;
	}
	static const float matrix[3][3] = {
		{0.4122214708f, 0.5363325363f, 0.0514459929f},
		{0.2119034982f, 0.6806995451f, 0.1073969566f},
		{0.0883024619f, 0.2817188376f, 0.6299787005f}
	};
	for (int i = 0; i < 3; i++) {
		float sum = matrix[i][0] * linear[0] + matrix[i][1] * linear[1] + matrix[i][2] * linear[2];
		out[i] = sum > 0 ? SDL_powf(sum, 1 / 3.0f) * alpha : 0;
	}
	out[3] = alpha;
}

static SDL_Color decode_color(const float in[4]) {
	float alpha = SDL_clamp(in[3], 0.0f, 1.0f), lms[3];
	if (alpha <= 0) return (SDL_Color){0};
	for (int i = 0; i < 3; i++) {
		float value = in[i] / alpha;
		lms[i] = value * value * value;
	}
	static const float matrix[3][3] = {
		{4.0767416621f, -3.3077115913f, 0.2309699292f},
		{-1.2684380046f, 2.6097574011f, -0.3413193965f},
		{-0.0041960863f, -0.7034186147f, 1.7076147010f}
	};
	float values[3];
	for (int i = 0; i < 3; i++) {
		float sum = matrix[i][0] * lms[0] + matrix[i][1] * lms[1] + matrix[i][2] * lms[2], c = SDL_fabsf(sum);
		values[i] = SDL_copysignf(c <= 0.0031308f ? c * 12.92f : 1.055f * SDL_powf(c, 1 / 2.4f) - 0.055f, sum);
	}
	const SDL_FColor components = {values[0], values[1], values[2], alpha};
	SDL_Color color = color_create_temporary(components);
	bool faint = color_is_dynamic(color) && !color_is_wide(components); // 几乎透明，正好与编号相同
	return faint ? (SDL_Color){0} : color;
}

static void encode_fields(const AnimatableList *list, float *out) {
	const SDL_Color *last = NULL;
	const float *last_out = NULL;
	for (int i = 0; i < list->count; i++) {
		const AnimatableField *field = &list->fields[i];
		if (!field->color) {
			*out = *field->number;
		} else {
			// 渐变中有很多重复的颜色，不必每次重新计算。
			if (last && SDL_memcmp(last, field->color, sizeof *last) == 0) SDL_memcpy(out, last_out, 4 * sizeof *out);
			else encode_color(*field->color, list->dark, out);
			last = field->color;
			last_out = out;
		}
		out += field->color ? 4 : 1;
	}
}

// MARK: ---Transaction---
// 一次 animation_begin 到 animation_end，其中的所有变化同时开始。
typedef struct Transaction {
	Animation animation;
	double length; // 播放一遍的时间
	Uint64 start;  // 第一次 view_update 的时间，0 表示还没有开始
	int references;
	View *root; // 正在进行时，修改的是哪一棵树
	void (SDLCALL *on_complete)(void *context); // 不需要调用时为 NULL
	void *context;
	void (SDLCALL *destroy_context)(void *context);
	struct Transaction *next; // 外层的，或下一个等待调用 on_complete 的
} Transaction;

static struct {
	Transaction *current; // 正在进行的，最里面的一个
	Transaction *completed;
	Uint64 now; // 最近一次 view_update 的时间
	bool implicit; // 正在绘制的树中，有视图设置了 animation
} state;

static Transaction *create_transaction(Animation animation) {
	Transaction *transaction = SDL_calloc(1, sizeof *transaction);
	if (transaction) *transaction = (Transaction){.animation = animation, .length = get_length(&animation), .references = 1};
	return transaction;
}

static void release(Transaction *transaction, bool finished) {
	if (!transaction || --transaction->references) return;
	if (!finished) transaction->on_complete = NULL;
	// 这时可能正在遍历视图，回到 view_update 再调用。
	if (transaction->on_complete || transaction->destroy_context) {
		transaction->next = state.completed;
		state.completed = transaction;
	} else {
		SDL_free(transaction);
	}
}

bool animation_run_completions(void) {
	Transaction *completed = state.completed;
	state.completed = NULL;
	bool any = completed;
	while (completed) {
		Transaction transaction = *completed;
		SDL_free(completed);
		completed = transaction.next;
		if (transaction.on_complete) transaction.on_complete(transaction.context);
		if (transaction.destroy_context) transaction.destroy_context(transaction.context);
	}
	return any;
}

// MARK: ---Animator---
// 正在变化的部分。显示的值 = 视图中的值 + 差距，差距逐渐变为 0。
typedef struct Layer {
	struct Layer *next; // 从旧到新
	Transaction *transaction;
	bool leaving; // 视图已经移除，差距从 0 变为 offset
	float values[]; // 先是每一项的 offset，再是初速度
} Layer;

// 记录 target 时的一个渐变，已经整理过。
typedef struct GradientState {
	Gradient gradient;
	SDL_FPoint points[GRADIENT_TYPE_COUNT][2];
	bool exists;
	Gradient shown[GRADIENT_TYPE_COUNT]; // 途中显示的渐变，每种类型各一个
	float shown_weights[GRADIENT_TYPE_COUNT];
	const Gradient *saved; // 显示期间保存视图中的指针
} GradientState;

struct ViewAnimator {
	int size;
	Layer *layers;
	Transaction *pending; // 布局的变化使用的动画，绘制时才能知道位置和大小
	bool tracked;         // target 有效，与现在的值比较就能知道哪些改变了
	bool inserted;        // 刚刚添加
	bool presented;       // 视图中的值暂时换成了显示的值
	bool extras;          // 使用过 mask_gradient 或滤镜，见 track_extras
	const View *parent;   // 记录 target 时的父视图
	float origin_x, origin_y; // 记录 target 时在窗口中的位置
	float leaving_x, leaving_y; // 移除时父视图的位置

	View *first_leaving;  // 播放移除动画的子视图
	View *leaving_from;   // 自己正在播放移除动画
	bool destroys;        // 播放完毕后释放

	GradientState gradients[MAX_GRADIENTS];

	SDL_FPoint shift;
	Background background; // 显示期间保存视图中的值
	float perspective;     // 同上
	FilterEffect filter;   // 显示期间，现在的滤镜
	float *residual; // 当前的差距
	float *target;   // 上次的值，位置相对于父视图
	float saved[];   // 显示期间保存视图中的值
};

static ViewAnimator *create_animator(const AnimatableList *list) {
	size_t size = (size_t)list->size;
	ViewAnimator *animator = SDL_calloc(1, sizeof *animator + size * 3 * sizeof(float));
	if (!animator) return NULL;
	animator->size = list->size;
	animator->extras = list->extras;
	animator->residual = animator->saved + size;
	animator->target = animator->residual + size;
	return animator;
}

static ViewAnimator *get_animator(View *view, const AnimatableList *list) {
	ViewAnimator *animator = view->internal.animator;
	if (animator && animator->size == list->size) return animator;
	if (animator) animation_deinit(view); // 登记的内容变了，无法对应
	return view->internal.animator = create_animator(list);
}

static bool uses_extras(const View *view) {
	return view->internal.animator ? view->internal.animator->extras : view->mask_gradient || view_has_filters(view);
}

static void load_last_gradient(const ViewAnimator *animator, int index, GradientField *field) {
	field->gradient = animator ? animator->gradients[index].gradient : (Gradient){0};
	if (animator) SDL_memcpy(field->points, animator->gradients[index].points, sizeof field->points);
	else SDL_memset(field->points, 0, sizeof field->points);
}

static bool is_moving(const Layer *layer, int size, int index) {
	return layer->values[index] != 0 || layer->values[size + index] != 0;
}

static void remove_layer(ViewAnimator *animator, Layer *layer, bool finished) {
	Layer **link = &animator->layers;
	while (*link != layer) link = &(*link)->next;
	*link = layer->next;
	release(layer->transaction, finished);
	SDL_free(layer);
}

static double get_elapsed(const Transaction *transaction) {
	return transaction->start && state.now > transaction->start ? (double)(state.now - transaction->start) / SDL_NS_PER_SECOND : 0;
}

// 计算此刻的差距。后面的动画从前面的动画仍在变化的位置，过渡到新的目标。
static void evaluate(ViewAnimator *animator) {
	int size = animator->size;
	float *residual = animator->residual;
	SDL_memset(residual, 0, (size_t)size * sizeof *residual);
	for (Layer *layer = animator->layers, *next; layer; layer = next) {
		next = layer->next;
		Sample sample = sample_animation(&layer->transaction->animation, layer->transaction->length, get_elapsed(layer->transaction));
		if (layer->leaving) {
			// 移除时不回弹，否则会重新出现一下。
			float done = (float)SDL_clamp(1 - sample.left, 0.0, 1.0);
			for (int i = 0; i < size; i++) {
				if (layer->values[i] != 0) residual[i] = residual[i] * (1 - done) + layer->values[i] * done;
			}
			continue;
		}
		for (int i = 0; i < size; i++) {
			if (!is_moving(layer, size, i)) continue;
			residual[i] = (float)((residual[i] + layer->values[i]) * sample.left + layer->values[size + i] * sample.push);
			if (!sample.finished) continue;
			residual[i] = 0;
			for (Layer *old = animator->layers; old != layer; old = old->next) old->values[i] = old->values[size + i] = 0;
		}
		if (sample.finished) remove_layer(animator, layer, true);
	}
	// 完全被后面的动画取代的不再需要。
	for (Layer *layer = animator->layers, *next; layer; layer = next) {
		next = layer->next;
		bool used = layer->leaving;
		for (int i = 0; i < size && !used; i++) used = is_moving(layer, size, i);
		if (!used) remove_layer(animator, layer, true);
	}
}

static bool is_spring(const Animation *animation) {
	return animation->type == ANIMATION_TYPE_SPRING && animation->repeat_count >= 0 && animation->repeat_count <= 1;
}

// 同一次修改中的多处变化合在一起。
static Layer *find_layer(const ViewAnimator *animator, const Transaction *transaction) {
	for (Layer *layer = animator->layers; layer; layer = layer->next) {
		if (layer->transaction == transaction && !layer->leaving && get_elapsed(transaction) == 0) return layer;
	}
	return NULL;
}

// 弹簧接着弹簧时，把当前的差距和速度交给新的弹簧，运动不会停顿。
static void take_over(ViewAnimator *animator, Layer *layer, int index) {
	int size = animator->size;
	const Transaction *last = NULL;
	Layer *source = NULL;
	for (Layer *old = animator->layers; old; old = old->next) {
		if (old == layer || !is_moving(old, size, index)) continue;
		if (source || old->leaving || !is_spring(&old->transaction->animation)) return;
		source = old;
		last = old->transaction;
	}
	if (!source) return;
	double speed = last->animation.speed > 0 ? last->animation.speed : 1;
	double t = (get_elapsed(last) - last->animation.delay) * speed, rest, push;
	float offset = source->values[index], velocity = source->values[size + index];
	if (t > 0) {
		Spring spring = get_spring(&last->animation);
		solve_spring(spring, t, &rest, &push);
		double rest_speed = -spring.frequency * spring.frequency * push, push_speed = rest - 2 * spring.decay * push;
		double new_speed = layer->transaction->animation.speed > 0 ? layer->transaction->animation.speed : 1;
		velocity = (float)((offset * rest_speed + velocity * push_speed) * speed / new_speed);
		offset = (float)(offset * rest + source->values[size + index] * push);
	}
	layer->values[index] += offset;
	layer->values[size + index] = velocity;
	source->values[index] = source->values[size + index] = 0;
}

// 让差距从 offset 开始变为 0。offset 中没有变化的项为 0。
static bool add_layer(ViewAnimator *animator, Transaction *transaction, const float *offset, bool leaving) {
	int size = animator->size;
	bool any = leaving;
	for (int i = 0; i < size && !any; i++) any = offset[i] != 0;
	if (!any) return true;
	Layer *layer = leaving ? NULL : find_layer(animator, transaction);
	if (!layer) {
		layer = SDL_calloc(1, sizeof *layer + (size_t)size * 2 * sizeof(float));
		if (!layer) return false;
		layer->leaving = leaving;
		layer->transaction = transaction;
		transaction->references++;
		Layer **link = &animator->layers;
		while (*link) link = &(*link)->next;
		*link = layer;
	}
	// 需要等待时，让之前的动画继续，到时间再接上。
	bool merges = !leaving && is_spring(&transaction->animation) && transaction->animation.delay <= 0;
	for (int i = 0; i < size; i++) {
		if (offset[i] == 0) continue;
		layer->values[i] += offset[i];
		if (merges) take_over(animator, layer, i);
	}
	evaluate(animator);
	return true;
}

static void clear_layers(ViewAnimator *animator, bool finished) {
	while (animator->layers) remove_layer(animator, animator->layers, finished);
	SDL_memset(animator->residual, 0, (size_t)animator->size * sizeof *animator->residual);
}

static void clear_pending(ViewAnimator *animator, bool finished) {
	release(animator->pending, finished);
	animator->pending = NULL;
	animator->inserted = false;
}

// MARK: ---Change---
static bool is_gradient_moving(const ViewAnimator *animator, const GradientField *field) {
	const float *residual = animator->residual + field->start;
	for (int i = 0; i < GRADIENT_FLOATS; i++) {
		if (residual[i] != 0) return true;
	}
	return false;
}

// 去掉渐变中不需要变化的部分，在 record_gradients 之前调用。
static void adjust_gradients(const ViewAnimator *animator, const AnimatableList *list, float *offsets) {
	for (int i = 0; i < list->gradient_count; i++) {
		const GradientField *field = &list->gradients[i];
		const GradientState *state = &animator->gradients[i];
		float *offset = offsets + field->start;
		if (!state->exists && !is_gradient_moving(animator, field)) {
			// 从纯色变为渐变时，方向直接到位。两边都是纯色时由颜色自己变化。
			SDL_memset(offset, 0, (field->exists ? GRADIENT_GEOMETRY : GRADIENT_FLOATS) * sizeof *offset);
			continue;
		}
		// 不同类型的形状不同，互相变化时各自保持不变，还没有显示的直接到位。
		for (int j = 0; j < GRADIENT_TYPE_COUNT; j++) {
			float weight = (float)((int)state->gradient.type == j) + animator->residual[field->start + j];
			if (weight <= 1e-4f) SDL_memset(offset + GRADIENT_POINTS + j * 4, 0, 4 * sizeof *offset);
		}
	}
}

static void record_gradient(GradientState *state, const GradientField *field) {
	state->gradient = field->gradient;
	state->exists = field->exists;
	SDL_memcpy(state->points, field->points, sizeof state->points);
}

static void record_gradients(ViewAnimator *animator, const AnimatableList *list) {
	for (int i = 0; i < list->gradient_count; i++) record_gradient(&animator->gradients[i], &list->gradients[i]);
}

// 第一次设置 mask_gradient 或滤镜时，在末尾加上它们占用的部分，这样才能从没有开始变化。正在进行的动画不受影响。
static void track_extras(View *view) {
	ViewAnimator *old = view->internal.animator;
	const Gradient *mask = view->mask_gradient;
	const FilterList filters = view->content_filters;
	float radius = view->blur_radius;
	if (!old || old->extras || (!mask && !view_has_filters(view))) return;
	AnimatableList list;
	float before[MAX_FLOATS];
	old->extras = true;
	view->mask_gradient = NULL;
	view->content_filters = (FilterList){0};
	view->blur_radius = 0;
	list_fields(view, &list);
	encode_fields(&list, before);
	view->mask_gradient = mask;
	view->content_filters = filters;
	view->blur_radius = radius;
	size_t size = (size_t)old->size, added = (size_t)list.size - size;
	if (list.size != old->size + EXTRA_FLOATS) return; // 其他登记的内容也变了，会重新创建
	ViewAnimator *animator = create_animator(&list);
	if (!animator) {
		old->extras = false;
		return;
	}
	float *residual = animator->residual, *target = animator->target;
	*animator = *old;
	animator->size = list.size;
	animator->residual = SDL_memcpy(residual, old->residual, size * sizeof *residual);
	animator->target = SDL_memcpy(target, old->target, size * sizeof *target);
	SDL_memcpy(target + size, before + size, added * sizeof *target);
	record_gradient(&animator->gradients[list.gradient_count - 1], &list.gradients[list.gradient_count - 1]);
	for (Layer **link = &animator->layers; *link; link = &(*link)->next) {
		Layer *layer = *link, *grown = SDL_calloc(1, sizeof *grown + (size_t)list.size * 2 * sizeof(float));
		if (!grown) { // 内存不足，立即到位
			while (*link) {
				layer = *link;
				*link = layer->next;
				release(layer->transaction, false);
				SDL_free(layer);
			}
			break;
		}
		*grown = *layer;
		SDL_memcpy(grown->values, layer->values, size * sizeof(float));
		SDL_memcpy(grown->values + list.size, layer->values + size, size * sizeof(float));
		*link = grown;
		SDL_free(layer);
	}
	view->internal.animator = animator;
	SDL_free(old);
}

static void record(View *view, ViewAnimator *animator, const AnimatableList *list) {
	encode_fields(list, animator->target);
	record_gradients(animator, list);
	animator->tracked = true;
	animator->parent = view->parent;
	animator->origin_x = view->x;
	animator->origin_y = view->y;
	if (!view->parent) return;
	animator->target[FIELD_X] -= view->parent->x;
	animator->target[FIELD_Y] -= view->parent->y;
}

// 与布局无关的变化。transaction 为 NULL 时只处理设置了 animation 的视图。
static void compare_fields(View *view, Animation inherited, Transaction *transaction, bool visible) {
	if (view->animation.type) inherited = view->animation;
	track_extras(view);
	AnimatableList list;
	list_fields(view, &list);
	ViewAnimator *animator = view->internal.animator && view->internal.animator->size == list.size ? view->internal.animator : NULL;
	bool tracked = animator && animator->tracked;
	if (!tracked && transaction) {
		// 开始之后才添加的视图，由最外层的一个播放出现的动画。
		animator = get_animator(view, &list);
		if (animator && visible) {
			clear_pending(animator, false);
			animator->inserted = true;
			animator->pending = transaction;
			transaction->references++;
		}
		visible = false;
	} else if (tracked) {
		bool disabled = transaction && transaction->animation.type == ANIMATION_TYPE_NONE;
		float current[MAX_FLOATS], offset[MAX_FLOATS] = {0};
		encode_fields(&list, current);
		bool changed = false;
		for (int i = 0; i < list.size; i++) {
			if (list.layout[i]) continue;
			float difference = animator->target[i] - current[i];
			if (SDL_fabsf(difference) > 1e-4f) offset[i] = difference, changed = true;
			animator->target[i] = current[i];
		}
		adjust_gradients(animator, &list, offset);
		record_gradients(animator, &list);
		Transaction *own = changed && !disabled && inherited.type ? create_transaction(inherited) : NULL;
		if (own) add_layer(animator, own, offset, false);
		else if (changed && !disabled && transaction) add_layer(animator, transaction, offset, false);
		release(own, false);
		if (transaction && !animator->inserted) {
			clear_pending(animator, true);
			animator->pending = transaction;
			transaction->references++;
		}
	}
	for (View *child = view->first_child; child; child = child->next_sibling) compare_fields(child, inherited, transaction, visible);
}

static void record_tree(View *view) {
	track_extras(view);
	AnimatableList list;
	list_fields(view, &list);
	ViewAnimator *animator = get_animator(view, &list);
	if (animator && !animator->pending) record(view, animator, &list);
	else if (animator) { // 布局仍与上次绘制时比较
		float current[MAX_FLOATS];
		encode_fields(&list, current);
		for (int i = 0; i < list.size; i++) {
			if (!list.layout[i]) animator->target[i] = current[i];
		}
		record_gradients(animator, &list);
		animator->tracked = true;
	}
	for (View *child = view->first_child; child; child = child->next_sibling) record_tree(child);
}

static void mark_displayed(View *view) {
	view->internal.displayed = true;
	for (View *child = view->first_child; child; child = child->next_sibling) mark_displayed(child);
}

void animation_start_from(View *view) {
	mark_displayed(view);
	record_tree(view);
}

void animation_shift_start(View *view, float dy) {
	ViewAnimator *animator = view->internal.animator;
	if (!animator || !animator->tracked) return;
	animator->target[FIELD_Y] += dy;
	animator->origin_y += dy;
}

bool animation_prefers_reduced_motion(void) {
	return system_prefers_reduced_motion();
}

void animation_begin(View *view, Animation animation) {
	Transaction *outer = state.current, *transaction = create_transaction(animation);
	if (!transaction) return;
	while (view && view->parent) view = view->parent;
	// 之前的修改属于外层，或者不带动画。
	if (outer && outer->root) compare_fields(outer->root, ANIMATION_NONE, outer, true);
	if (view && (!outer || outer->root != view)) compare_fields(view, ANIMATION_NONE, NULL, false);
	if (view) record_tree(view);
	transaction->root = view;
	transaction->next = outer;
	state.current = transaction;
}

void animation_end(void) {
	Transaction *transaction = state.current;
	if (!transaction) return;
	if (transaction->root) {
		compare_fields(transaction->root, ANIMATION_NONE, transaction, true);
		if (transaction->next) record_tree(transaction->root);
	}
	state.current = transaction->next;
	transaction->next = NULL;
	transaction->root = NULL;
	release(transaction, true);
}

void animation_on_complete(void (SDLCALL *on_complete)(void *context), void *context, void (SDLCALL *destroy_context)(void *context)) {
	Transaction *transaction = state.current;
	if (!transaction) {
		if (destroy_context) destroy_context(context);
		return;
	}
	void *old = transaction->context;
	void (SDLCALL *destroy_old)(void *) = transaction->destroy_context;
	transaction->on_complete = on_complete;
	transaction->context = context;
	transaction->destroy_context = destroy_context;
	if (destroy_old) destroy_old(old);
}

// MARK: ---Transition---
// 完全隐藏时与正常显示的差距。
static void get_hidden_offset(const View *view, bool leaving, float *offset) {
	Uint32 transition = view->transition;
	if (transition & TRANSITION_OPACITY) offset[FIELD_OPACITY] = -view->opacity;
	if (transition & TRANSITION_SCALE) {
		offset[FIELD_SCALE_X] = -view->transform.scale_x;
		offset[FIELD_SCALE_Y] = -view->transform.scale_y;
	}
	if (transition & TRANSITION_SLIDE) offset[FIELD_X] += leaving ? view->width : -view->width;
	if (transition & TRANSITION_MOVE_LEFT) offset[FIELD_X] -= view->width;
	if (transition & TRANSITION_MOVE_RIGHT) offset[FIELD_X] += view->width;
	if (transition & TRANSITION_MOVE_TOP) offset[FIELD_Y] -= view->height;
	if (transition & TRANSITION_MOVE_BOTTOM) offset[FIELD_Y] += view->height;
}

View *animation_first_leaving(const View *view) {
	return view->internal.animator ? view->internal.animator->first_leaving : NULL;
}

bool animation_is_leaving(const View *view) {
	return view->internal.animator && view->internal.animator->leaving_from;
}

static void untrack(View *view) {
	if (view->internal.animator) {
		clear_pending(view->internal.animator, true);
		view->internal.animator->tracked = false;
	}
	for (View *child = view->first_child; child; child = child->next_sibling) untrack(child);
}

// 对 parent 的子视图生效的动画，返回后需要 release。
static Transaction *get_transaction(const View *parent) {
	const View *root = parent;
	Animation animation = ANIMATION_NONE;
	for (const View *view = parent; view; view = view->parent) {
		if (!animation.type) animation = view->animation;
		root = view;
	}
	Transaction *current = state.current && state.current->root == root ? state.current : NULL;
	if (current && !current->animation.type) return NULL;
	if (animation.type) return create_transaction(animation);
	if (current) current->references++;
	return current;
}

bool animation_leave(View *parent, View *view, bool destroys) {
	ViewAnimator *animator = view->internal.animator, *owner = parent->internal.animator;
	// 没有显示过的视图直接移除。
	if (!animator || !owner || !animator->tracked || !view->internal.displayed || !view->transition || view->width <= 0 || view->height <= 0) return false;
	Transaction *transaction = get_transaction(parent);
	if (!transaction) return false;
	float offset[MAX_FLOATS] = {0};
	get_hidden_offset(view, true, offset);
	bool ok = add_layer(animator, transaction, offset, true);
	release(transaction, false);
	if (!ok) return false;
	untrack(view);
	view_end_editing(view);
	animator->leaving_from = parent;
	animator->leaving_x = parent->x;
	animator->leaving_y = parent->y;
	animator->destroys = destroys;
	view->prev_sibling = NULL;
	view->next_sibling = owner->first_leaving;
	if (view->next_sibling) view->next_sibling->prev_sibling = view;
	owner->first_leaving = view;
	return true;
}

static void stop_leaving(View *view) {
	ViewAnimator *animator = view->internal.animator;
	if (view->prev_sibling) view->prev_sibling->next_sibling = view->next_sibling;
	else animator->leaving_from->internal.animator->first_leaving = view->next_sibling;
	if (view->next_sibling) view->next_sibling->prev_sibling = view->prev_sibling;
	view->prev_sibling = view->next_sibling = NULL;
	animator->leaving_from = NULL;
	animator->destroys = false;
}

void animation_return(View *view, View *parent) {
	if (!animation_is_leaving(view)) return;
	ViewAnimator *animator = view->internal.animator;
	stop_leaving(view);
	float offset[MAX_FLOATS];
	SDL_memcpy(offset, animator->residual, (size_t)animator->size * sizeof *offset);
	clear_layers(animator, true);
	Transaction *transaction = get_transaction(parent);
	if (!transaction) return;
	// 还没有完全消失时又添加回来，从当前的样子恢复。
	add_layer(animator, transaction, offset, false);
	release(transaction, false);
	animator->tracked = true;
	for (View *child = view->first_child; child; child = child->next_sibling) record_tree(child);
}

void animation_deinit(View *view) {
	for (Transaction *transaction = state.current; transaction; transaction = transaction->next) {
		if (transaction->root == view) transaction->root = NULL;
	}
	ViewAnimator *animator = view->internal.animator;
	if (!animator) return;
	if (animator->leaving_from) stop_leaving(view);
	while (animator->first_leaving) {
		View *child = animator->first_leaving;
		bool destroys = child->internal.animator->destroys;
		stop_leaving(child);
		if (destroys) view_destroy(child);
		else animation_reset(child);
	}
	clear_layers(animator, false);
	clear_pending(animator, false);
	SDL_free(animator);
	view->internal.animator = NULL;
}

void animation_reset(View *view) {
	animation_deinit(view);
	view->internal.displayed = false;
	for (View *child = view->first_child; child; child = child->next_sibling) animation_reset(child);
}

// MARK: ---Commit---
// 比较布局的变化，更新记录。parent_displayed 表示父视图之前已经显示过。
static bool commit_tree(View *view, Animation inherited, bool resized, bool parent_displayed) {
	Animation outer = inherited;
	if (view->animation.type) {
		inherited = view->animation;
		state.implicit = true;
	}
	track_extras(view);
	AnimatableList list;
	list_fields(view, &list);
	ViewAnimator *animator = view->internal.animator && view->internal.animator->size == list.size ? view->internal.animator : NULL;
	if (!animator && inherited.type) animator = get_animator(view, &list);
	bool active = false, displayed = view->internal.displayed;
	view_update_displayed(view);
	if (animator) {
		float offset[MAX_FLOATS] = {0};
		Animation animation = inherited.type && !resized ? inherited : ANIMATION_NONE;
		if (!displayed) {
			animation = animator->inserted ? ANIMATION_NONE : outer;
			if (parent_displayed && view->internal.displayed) get_hidden_offset(view, false, offset);
		} else if (animator->tracked) {
			float x = view->x, y = view->y;
			bool moved = animator->parent != view->parent; // 换了父视图，从窗口中的同一位置开始
			if (moved) {
				offset[FIELD_X] = animator->origin_x - x;
				offset[FIELD_Y] = animator->origin_y - y;
			} else if (!view->follows_parent) {
				offset[FIELD_X] = animator->target[FIELD_X] - (x - (view->parent ? view->parent->x : 0));
				offset[FIELD_Y] = animator->target[FIELD_Y] - (y - (view->parent ? view->parent->y : 0));
			}
			float current[MAX_FLOATS];
			encode_fields(&list, current);
			for (int i = 0; i < list.size; i++) {
				if (list.layout[i] && i >= FIELD_WIDTH) offset[i] = animator->target[i] - current[i];
				if (SDL_fabsf(offset[i]) < 1e-3f) offset[i] = 0;
			}
		}
		Transaction *pending = animator->pending;
		if (pending && !pending->animation.type) pending = NULL, animation = ANIMATION_NONE;
		Transaction *own = animation.type ? create_transaction(animation) : NULL;
		if (own) add_layer(animator, own, offset, false);
		else if (pending) add_layer(animator, pending, offset, false);
		release(own, false);
		clear_pending(animator, true);
		record(view, animator, &list);
		animator->tracked = inherited.type != ANIMATION_TYPE_NONE;
		active = animator->layers != NULL;
	}
	for (View *child = view->first_child; child; child = child->next_sibling)
		active |= commit_tree(child, inherited, resized, displayed);
	active |= animation_first_leaving(view) != NULL;
	// 没有动画的视图不占用内存。
	if (animator && !animator->layers && !animator->tracked && !animator->first_leaving) {
		SDL_free(animator);
		view->internal.animator = NULL;
	}
	return active;
}

bool animation_commit(View *root, bool animated) {
	if (!animated) return state.completed != NULL; // displayed 由 view_prepare_draw 设置
	const ViewAnimator *animator = root->internal.animator;
	// 调整窗口大小时，设置了 animation 的视图直接跟随。
	bool resized = animator && animator->tracked &&
		(animator->target[FIELD_WIDTH] != root->width || animator->target[FIELD_HEIGHT] != root->height);
	compare_fields(root, ANIMATION_NONE, NULL, false);
	state.implicit = false;
	bool active = commit_tree(root, ANIMATION_NONE, resized, false);
	if (state.implicit) { // 记录窗口的大小，用于下次比较
		AnimatableList list;
		list_fields(root, &list);
		ViewAnimator *recorded = get_animator(root, &list);
		if (recorded) record(root, recorded, &list);
	}
	return active || state.completed;
}

// MARK: ---Present---
static float get_shown_value(const ViewAnimator *animator, int index, float value) {
	return animator && !animator->presented ? value + animator->residual[index] : value;
}

static SDL_FPoint get_leaving_shift(const View *view, float parent_x, float parent_y) {
	const ViewAnimator *animator = view->internal.animator;
	// 父视图移动后，跟随它一起移动。
	return (SDL_FPoint){parent_x - animator->leaving_x, parent_y - animator->leaving_y};
}

static void present_view(View *view, SDL_FPoint shift) {
	ViewAnimator *animator = view->internal.animator;
	SDL_FPoint origin = {view->x, view->y};
	if (animator) {
		AnimatableList list;
		list_fields(view, &list);
		if (list.size == animator->size) {
			float *residual = animator->residual, *saved = animator->saved;
			for (int i = 0; i < list.count; i++) {
				const AnimatableField *field = &list.fields[i];
				if (field->color) {
					SDL_memcpy(saved, field->color, sizeof *field->color);
					if (residual[0] != 0 || residual[1] != 0 || residual[2] != 0 || residual[3] != 0) {
						float value[4];
						encode_color(*field->color, list.dark, value);
						for (int j = 0; j < 4; j++) value[j] += residual[j];
						*field->color = decode_color(value);
					}
				} else {
					*saved = *field->number;
					*field->number += *residual;
					if (field->positive && *saved >= 0) *field->number = SDL_max(*field->number, 0);
				}
				residual += field->color ? 4 : 1;
				saved += field->color ? 4 : 1;
			}
			for (int i = 0; i < list.gradient_count; i++) {
				GradientField *field = &list.gradients[i];
				GradientState *state = &animator->gradients[i];
				state->saved = *field->source;
				if (!is_gradient_moving(animator, field)) continue;
				float low = 0; // 回弹时位置仍要从小到大
				for (int j = 0; j < GRADIENT_MAX_STOPS; j++) {
					GradientStop *stop = &field->gradient.stops[j];
					stop->position = low = SDL_clamp(stop->position, low, 1.0f);
				}
				// 回弹时比例会超出范围，整理后合计为 1。
				float total = 0;
				int largest = 0;
				for (int j = 0; j < GRADIENT_TYPE_COUNT; j++) {
					total += state->shown_weights[j] = SDL_clamp(field->weights[j], 0.0f, 1.0f);
					if (state->shown_weights[j] > state->shown_weights[largest]) largest = j;
				}
				for (int j = 0; j < GRADIENT_TYPE_COUNT; j++) {
					state->shown_weights[j] = total > 0 ? state->shown_weights[j] / total : j == largest;
					field->gradient.type = (GradientType)j;
					field->gradient.start = field->points[j][0];
					field->gradient.end = field->points[j][1];
					if (j == GRADIENT_CONIC) {
						float angle = field->points[j][1].x * 2 * SDL_PI_F;
						field->gradient.end = (SDL_FPoint){field->gradient.start.x + SDL_cosf(angle), field->gradient.start.y + SDL_sinf(angle)};
					}
					state->shown[j] = field->gradient;
				}
				*field->source = &state->shown[largest];
			}
			animator->background = view->background;
			apply_background(view, &list);
			animator->perspective = view->transform.perspective;
			view->transform.perspective = get_inverse(list.closeness);
			if (list.extras) animator->filter = list.filter;
			view->x += shift.x;
			view->y += shift.y;
			animator->presented = true;
			animator->shift = (SDL_FPoint){view->x - origin.x, view->y - origin.y};
		}
		for (View *child = animator->first_leaving; child; child = child->next_sibling)
			present_view(child, get_leaving_shift(child, origin.x, origin.y));
	}
	for (View *child = view->first_child; child; child = child->next_sibling) present_view(child, (SDL_FPoint){0});
}

void animation_present(View *root, bool animated) {
	color_clear_temporary();
	if (animated) present_view(root, (SDL_FPoint){0});
}

static void restore_view(View *view) {
	ViewAnimator *animator = view->internal.animator;
	if (animator) {
		if (animator->presented) {
			AnimatableList list;
			list_fields(view, &list);
			for (int i = 0; i < list.gradient_count; i++) *list.gradients[i].source = animator->gradients[i].saved;
			const float *saved = animator->saved;
			for (int i = 0; i < list.count; i++) {
				const AnimatableField *field = &list.fields[i];
				if (field->color) SDL_memcpy(field->color, saved, sizeof *field->color);
				else *field->number = *saved;
				saved += field->color ? 4 : 1;
			}
			view->background = animator->background;
			view->transform.perspective = animator->perspective;
			animator->presented = false;
		}
		for (View *child = animator->first_leaving; child; child = child->next_sibling) restore_view(child);
	}
	for (View *child = view->first_child; child; child = child->next_sibling) restore_view(child);
}

void animation_restore(View *root, bool animated) {
	if (animated) restore_view(root);
}

SDL_FPoint animation_get_shift(const View *view) {
	return view->internal.animator && view->internal.animator->presented ? view->internal.animator->shift : (SDL_FPoint){0};
}

const Gradient *animation_get_gradients(const View *view, const Gradient *gradient, float weights[GRADIENT_TYPE_COUNT]) {
	const ViewAnimator *animator = view->internal.animator;
	for (int i = 0; i < GRADIENT_TYPE_COUNT; i++) weights[i] = gradient && (int)gradient->type == i;
	for (int i = 0; animator && gradient && i < MAX_GRADIENTS; i++) {
		const GradientState *state = &animator->gradients[i];
		if (gradient < state->shown || gradient >= state->shown + GRADIENT_TYPE_COUNT) continue;
		SDL_memcpy(weights, state->shown_weights, sizeof state->shown_weights);
		return weights[gradient->type] < 0.999f ? state->shown : NULL;
	}
	return NULL;
}

bool animation_get_filter(const View *view, FilterEffect *effect) {
	const ViewAnimator *animator = view->internal.animator;
	if (!animator || !animator->presented || !animator->extras) return false;
	*effect = animator->filter;
	return true;
}

bool animation_has_state(const View *view) {
	return view->internal.animator != NULL;
}

bool animation_is_active(const View *view) {
	return view->internal.animator && (view->internal.animator->layers || view->internal.animator->first_leaving);
}

float animation_get_extra_width(const View *view) {
	const ViewAnimator *animator = view->internal.animator;
	return animator && animator->presented ? view->width - animator->saved[FIELD_WIDTH] : 0;
}

bool animation_is_resizing(const View *view) {
	const ViewAnimator *animator = view->internal.animator;
	return animator && (animator->residual[FIELD_WIDTH] != 0 || animator->residual[FIELD_HEIGHT] != 0);
}

const View *animation_get_shown(const View *view, View *shown) {
	const ViewAnimator *animator = view->internal.animator;
	if (!animator || !animator->layers || animator->presented) return view;
	*shown = *view;
	shown->x = get_shown_value(animator, FIELD_X, view->x);
	shown->y = get_shown_value(animator, FIELD_Y, view->y);
	shown->width = SDL_max(0, get_shown_value(animator, FIELD_WIDTH, view->width));
	shown->height = SDL_max(0, get_shown_value(animator, FIELD_HEIGHT, view->height));
	shown->transform.rotation = get_shown_value(animator, FIELD_ROTATION, view->transform.rotation);
	shown->transform.scale_x = get_shown_value(animator, FIELD_SCALE_X, view->transform.scale_x);
	shown->transform.scale_y = get_shown_value(animator, FIELD_SCALE_Y, view->transform.scale_y);
	shown->transform.rotation_x = get_shown_value(animator, FIELD_ROTATION_X, view->transform.rotation_x);
	shown->transform.rotation_y = get_shown_value(animator, FIELD_ROTATION_Y, view->transform.rotation_y);
	shown->transform.translation.x = get_shown_value(animator, FIELD_TRANSLATION_X, view->transform.translation.x);
	shown->transform.translation.y = get_shown_value(animator, FIELD_TRANSLATION_Y, view->transform.translation.y);
	shown->anchor_point.x = get_shown_value(animator, FIELD_ANCHOR_X, view->anchor_point.x);
	shown->anchor_point.y = get_shown_value(animator, FIELD_ANCHOR_Y, view->anchor_point.y);
	shown->transform.perspective = get_inverse(get_shown_value(animator, FIELD_CLOSENESS, get_inverse(view->transform.perspective)));
	return shown;
}

// MARK: ---Update---
bool animation_update(View *view, Uint64 now, Uint64 *next) {
	state.now = now;
	ViewAnimator *animator = view->internal.animator;
	if (!animator) return false;
	bool changed = false;
	for (Layer *layer = animator->layers; layer; layer = layer->next) {
		Transaction *transaction = layer->transaction;
		if (!transaction->start) transaction->start = now;
		if (get_elapsed(transaction) >= transaction->animation.delay) changed = true;
	}
	if (animator->layers) evaluate(animator);
	for (const Layer *layer = animator->layers; layer; layer = layer->next) {
		const Transaction *transaction = layer->transaction;
		Uint64 begin = transaction->start + (Uint64)(SDL_max(transaction->animation.delay, 0) * SDL_NS_PER_SECOND);
		view_request_update(next, SDL_max(begin, now));
	}
	// 移除动画播放完毕。
	for (View *child = animator->first_leaving, *following; child; child = following) {
		following = child->next_sibling;
		Layer *layer = child->internal.animator->layers;
		while (layer && !layer->leaving) layer = layer->next;
		const Transaction *transaction = layer ? layer->transaction : NULL;
		if (transaction && (!transaction->start ||
		    !sample_animation(&transaction->animation, transaction->length, get_elapsed(transaction)).finished)) continue;
		bool destroys = child->internal.animator->destroys;
		stop_leaving(child);
		clear_layers(child->internal.animator, true);
		if (destroys) view_destroy(child);
		else animation_reset(child);
		changed = true;
	}
	return changed;
}
