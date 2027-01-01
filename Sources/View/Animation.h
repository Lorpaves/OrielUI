#pragma once
#include "Graphics/Filter.h"
#include "Graphics/Glass.h"
#include "Graphics/Gradient.h"
#include <SDL3/SDL.h>

// 动画，用法与 SwiftUI 相同：在 animation_begin 和 animation_end 之间直接修改视图，
// 画面会从当前的样子平滑地变成修改后的样子。可以在动画途中再次修改，会从当前位置接着变化。
//
//	animation_begin(&button->base, ANIMATION_BOUNCY); // 相当于 withAnimation(.bouncy) {
//	card->background = background_color(red);
//	card->width = 300;
//	view_add_subview(card, detail);                   // 按 transition 出现
//	animation_end();                                  // }
//
// 能变化的有位置、大小、背景的颜色和渐变、mask_gradient、滤镜、圆角、透明度、旋转、缩放、平移、透视、阴影、边框、文字颜色、字号、粗细和图片，
// 包括重新 view_layout 后其他视图随之改变的位置和大小。背景可以在渐变和纯色之间变化，图片切换时淡入淡出。视图中的值立即变为最终的值，变化的只是显示。
typedef struct View View;
typedef struct ViewAnimator ViewAnimator;

typedef enum AnimationType {
	ANIMATION_TYPE_NONE,
	ANIMATION_TYPE_SPRING, // 由 duration 和 bounce 决定，中途改变目标时保留速度
	ANIMATION_TYPE_CURVE   // 由 duration 和 control 决定
} AnimationType;

typedef struct Animation {
	AnimationType type;
	float duration;        // 秒。弹簧为看起来的时长，之后还有很小的收尾
	float bounce;          // 回弹的程度，0 为没有回弹，最大为 1，负数更平缓
	SDL_FPoint control[2]; // 贝塞尔曲线的两个控制点
	float delay;           // 等待多少秒后开始
	float speed;           // 播放速度，0 等于 1
	int repeat_count;      // 播放的次数，0 等于 1，ANIMATION_FOREVER 表示一直重复
	bool autoreverses;     // 重复时来回播放
} Animation;

#define ANIMATION_FOREVER -1

// 参数和默认值与 SwiftUI 中的同名动画一致。需要延迟或重复时，先存到变量再设置。
#define ANIMATION_NONE ((Animation){.type = ANIMATION_TYPE_NONE})
#define ANIMATION_SPRING(seconds, bounciness) \
	((Animation){.type = ANIMATION_TYPE_SPRING, .duration = (seconds), .bounce = (bounciness)})
#define ANIMATION_DEFAULT ANIMATION_SPRING(0.5f, 0)
#define ANIMATION_SMOOTH ANIMATION_SPRING(0.5f, 0)
#define ANIMATION_SNAPPY ANIMATION_SPRING(0.5f, 0.15f)
#define ANIMATION_BOUNCY ANIMATION_SPRING(0.5f, 0.3f)
#define ANIMATION_CURVE(seconds, x1, y1, x2, y2) \
	((Animation){.type = ANIMATION_TYPE_CURVE, .duration = (seconds), .control = {{(x1), (y1)}, {(x2), (y2)}}})
#define ANIMATION_LINEAR(seconds) ANIMATION_CURVE(seconds, 0, 0, 1, 1)
#define ANIMATION_EASE_IN(seconds) ANIMATION_CURVE(seconds, 0.42f, 0, 1, 1)
#define ANIMATION_EASE_OUT(seconds) ANIMATION_CURVE(seconds, 0, 0, 0.58f, 1)
#define ANIMATION_EASE_IN_OUT(seconds) ANIMATION_CURVE(seconds, 0.42f, 0, 0.58f, 1)

// 与以上几个宏相同，用于看不到宏的其他语言。
// 用户在系统设置中要求减少动画，与 SwiftUI 的 accessibilityReduceMotion 相同。与系统一样，animation_begin 不会自动改变，
// 大幅移动和缩放的动画由应用判断，改为淡入淡出或者不使用动画。控件已经按系统的做法处理，如弹出框只淡入淡出。
bool animation_prefers_reduced_motion(void);
static inline Animation animation_none(void) { return ANIMATION_NONE; }
static inline Animation animation_spring(float seconds, float bounce) { return ANIMATION_SPRING(seconds, bounce); }
static inline Animation animation_default(void) { return ANIMATION_DEFAULT; }
static inline Animation animation_smooth(void) { return ANIMATION_SMOOTH; }
static inline Animation animation_snappy(void) { return ANIMATION_SNAPPY; }
static inline Animation animation_bouncy(void) { return ANIMATION_BOUNCY; }
static inline Animation animation_curve(float seconds, float x1, float y1, float x2, float y2) { return ANIMATION_CURVE(seconds, x1, y1, x2, y2); }
static inline Animation animation_linear(float seconds) { return ANIMATION_LINEAR(seconds); }
static inline Animation animation_ease_in(float seconds) { return ANIMATION_EASE_IN(seconds); }
static inline Animation animation_ease_out(float seconds) { return ANIMATION_EASE_OUT(seconds); }
static inline Animation animation_ease_in_out(float seconds) { return ANIMATION_EASE_IN_OUT(seconds); }

// 在动画中添加和移除视图时的效果，用 | 组合。
typedef enum ViewTransition {
	TRANSITION_NONE = 0,
	TRANSITION_OPACITY = 1 << 0, // 淡入淡出，view_init 默认使用
	TRANSITION_SCALE = 1 << 1,   // 从中心放大、缩小
	TRANSITION_SLIDE = 1 << 2,   // 从左侧进入，从右侧离开
	TRANSITION_MOVE_TOP = 1 << 3, // 从这一侧进入，从同一侧离开，距离为视图自己的大小
	TRANSITION_MOVE_BOTTOM = 1 << 4,
	TRANSITION_MOVE_LEFT = 1 << 5,
	TRANSITION_MOVE_RIGHT = 1 << 6
} ViewTransition;

// 从这里到 animation_end，对 view 所在的整棵树的修改都带动画。传入 ANIMATION_NONE 时都不带动画。
// 可以嵌套，里面的修改使用里面的动画。位置和大小的变化在接下来的 view_layout 和 view_draw 之后才能看到。
// view_remove_from_superview 会把堆上视图的引用保留到动画结束。栈上视图和借用的资源必须活到动画结束。
// view_destroy 总是立即结束，需要动画时用 view_destroy_animated。
void animation_begin(View *view, Animation animation);
void animation_end(void);
// 在 animation_begin 和 animation_end 之间调用。动画全部结束后，在 view_update 中调用 on_complete，
// 里面可以增删视图。动画途中有视图被 view_destroy 时可能不会调用。
// 转交一份 context，调用 on_complete 之后，或者确定不会调用时，都在 view_update 中调用 destroy_context（可以为 NULL）。
void animation_on_complete(void (SDLCALL *on_complete)(void *context), void *context, void (SDLCALL *destroy_context)(void *context));

// 开始 seconds 秒后完成的比例，0 为起点，1 为终点，回弹时会超过 1。
float animation_get_progress(Animation animation, double seconds);

// 自定义视图在 ViewClass 的 animatable 中登记自己的数值和颜色，它们就会和背景色一样带动画。
// 每次登记的个数和顺序需要相同。
typedef struct AnimatableList AnimatableList;
void animatable_add_number(AnimatableList *list, float *value);
void animatable_add_color(AnimatableList *list, SDL_Color *color);
// 渐变，*gradient 为 NULL 时显示 color。纯色和渐变、不同类型、颜色个数不同的渐变都能互相变化。
// 最多 2 个，途中用 animation_get_gradients 得到应该显示的渐变。color 自己的变化需要另外登记。
void animatable_add_gradient(AnimatableList *list, const Gradient **gradient, SDL_Color color);
// 作为背景的液态玻璃，包括染色、色调和按下时的变化。
void animatable_add_glass(AnimatableList *list, GlassEffect *glass);
// 改变后会影响自己大小的数值，如字号。始终与位置和大小同步变化，不能小于 0。
void animatable_add_layout_number(AnimatableList *list, float *value);

// 绘制时使用，gradient 为 view 中登记过的渐变现在的指针。一般返回 NULL，直接画 gradient。
// 从一种类型变为另一种的途中，返回每种类型各一个，按 GradientType 排列，weights 为各自占的比例，需要都画出来再相加。
const Gradient *animation_get_gradients(const View *view, const Gradient *gradient, float weights[GRADIENT_TYPE_COUNT]);

// MARK: ---Internal---
// 以下由 View 调用。
// 绘制时使用，正在使用动画的视图填写现在的滤镜并返回 true。个数和种类不同的滤镜也能互相变化。
bool animation_get_filter(const View *view, FilterEffect *effect);
bool animation_commit(View *root, bool animated); // 绘制前比较布局的变化，返回是否还有动画。animated 为树中是否有视图使用了动画
void animation_present(View *root, bool animated); // 换成当前显示的值，绘制后用 animation_restore 换回来。animated 与 animation_commit 相同
void animation_restore(View *root, bool animated);
bool animation_update(View *view, Uint64 now, Uint64 *next);
bool animation_run_completions(void);
// 动画途中 view 显示的样子，没有动画时返回 view。只包括位置、大小和变换，保存在 shown。
const View *animation_get_shown(const View *view, View *shown);
bool animation_has_state(const View *view); // 正在使用动画。没有时不会调用 animatable
bool animation_is_active(const View *view); // 自己正在变化，或者有子视图正在消失
bool animation_is_resizing(const View *view);
float animation_get_extra_width(const View *view); // 绘制时，现在的宽度比最终的宽度多出多少
SDL_FPoint animation_get_shift(const View *view); // 绘制时，子视图跟随 view 移动的距离
View *animation_first_leaving(const View *view);  // 已经移除、仍在播放动画的子视图，用 next_sibling 遍历
bool animation_leave(View *parent, View *view, bool destroys); // 从 parent 移除后继续显示，不需要动画时返回 false
bool animation_is_leaving(const View *view);
void animation_return(View *view, View *parent); // 还没有消失时又添加到 parent
void animation_deinit(View *view); // 立即结束，不包括子视图
void animation_reset(View *view);  // 立即结束，包括全部子视图
// 把 view 现在的样子作为动画的起点，用于还没有显示过的视图。之后在同一次动画中改变位置。
void animation_start_from(View *view);
// 把动画的起点移动 dy，用于父视图同时滚动的时候。
void animation_shift_start(View *view, float dy);
