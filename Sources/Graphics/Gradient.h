#pragma once
#include <SDL3/SDL.h>

// 渐变，用于视图的背景和遮罩、文字，以及 Shape 的填充和描边。

typedef enum GradientType {
	GRADIENT_LINEAR, // 从 start 到 end
	GRADIENT_RADIAL, // 以 start 为中心，end 决定横向和纵向的半径，视图不是正方形时为椭圆
	// 角向：以 start 为中心，颜色沿顺时针变化一圈。从 start 指向 end 的方向开始，按两者的差计算，
	// 不受视图宽高比例的影响，如 end 比 start 小 {0, 1} 时从正上方开始。
	GRADIENT_CONIC,
	GRADIENT_TYPE_COUNT
} GradientType;

enum { GRADIENT_MAX_STOPS = 8 };

typedef struct GradientStop {
	SDL_Color color;
	float position; // 0–1，从小到大。全部省略时均匀分布
} GradientStop;

// start 和 end 相对于视图大小，(0, 0) 为左上角，(1, 1) 为右下角。混色方式与 CAGradientLayer 一致。
typedef struct Gradient {
	GradientType type;
	SDL_FPoint start, end;
	int stop_count; // 至少 2 个
	GradientStop stops[GRADIENT_MAX_STOPS];
} Gradient;

// 第 index 个颜色的位置，没有填写时均匀分布。
static inline float gradient_get_position(const Gradient *gradient, int index) {
	int last = gradient->stop_count - 1;
	return gradient->stops[last].position <= 0 ? (float)index / (float)last : gradient->stops[index].position;
}

// 其中有动态颜色时，把实际的颜色写入 copy 并返回它，否则返回 gradient。以下两个函数使用之前需要先调用它。
const Gradient *gradient_resolve(const Gradient *gradient, bool dark, Gradient *copy);

// 有广色域的颜色。这时在 P3 中插值，与系统相同，否则在 sRGB 中。
bool gradient_is_wide(const Gradient *gradient, bool dark);

// 颜色的个数是否正确。
bool gradient_validate(const Gradient *gradient);

// 把 rect 切成许多三角形，颜色写在顶点上，三角形内线性变化，结果与视图的背景渐变相同。
// 用来给蒙版和文字着色，改变颜色时不需要重新生成图片。start 和 end 相对于 area 的大小，scale 为每个单位的像素数。
// 每 3 个顶点为一个三角形，添加到 mesh 的末尾。mesh 全部为 0 时为空，用完后用 SDL_free 释放 vertices。
typedef struct GradientVertex {
	SDL_FPoint pos;
	SDL_FColor color;
} GradientVertex;

typedef struct GradientMesh {
	GradientVertex *vertices;
	int count, capacity;
} GradientMesh;

bool gradient_add_mesh(GradientMesh *mesh, const Gradient *gradient, SDL_FRect rect, SDL_FRect area, float scale);
// pos 处的颜色，坐标与 area 相同。
SDL_FColor gradient_get_color(const Gradient *gradient, SDL_FRect area, SDL_FPoint pos);
