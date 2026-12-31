#pragma once
#include <SDL3/SDL.h>

// 旋转、缩放、平移和透视，用于 View 的 transform。都以锚点为原点，y 轴向下。
// 顺序与 CALayer 的 transform.scale、transform.rotation 和 transform.translation 相同：先缩放，再依次绕 x、y、z 轴旋转，最后平移。
typedef struct Transform {
	float scale_x, scale_y;       // 1 为原来的大小，负数为镜像
	float rotation;               // 顺时针角度，即绕 z 轴
	float rotation_x, rotation_y; // 绕横轴和竖轴的角度。为正时分别为下边和左边靠近观看者
	SDL_FPoint translation;       // 只有平移时，与直接改变位置一样清晰，不需要多画
	// 观看者到平面的距离，近大远小，越小越明显，一般为 300–1000。相当于 m34 为 -1 / perspective。
	// 为 0 时没有透视，绕 x、y 轴旋转时只是变窄。
	float perspective;
} Transform;

#define TRANSFORM_IDENTITY ((Transform){.scale_x = 1, .scale_y = 1}) // 没有变换，view_init 默认使用
static inline Transform transform_identity(void) { return TRANSFORM_IDENTITY; }

// MARK: ---矩阵---
// 以下由 View 使用，相当于 CATransform3D 作用于 z 为 0 的内容，只有计算。坐标都相对于锚点。
//
//	position = (point.x * x + point.y * y + translation) / (1 + point.x * tilt_x + point.y * tilt_y)
typedef struct TransformMatrix {
	SDL_FPoint x, y;       // 沿 x 和 y 各移动 1 时，位置的变化
	SDL_FPoint translation;
	float tilt_x, tilt_y;  // 沿 x 和 y 各移动 1 时，离观看者远了多少，没有透视时为 0
} TransformMatrix;

TransformMatrix transform_get_matrix(const Transform *transform);
// 是否背对着观看者。镜像不算。
bool transform_faces_away(const Transform *transform);

// 位于观看者身后时返回 false。
bool transform_apply(const TransformMatrix *transform, SDL_FPoint point, SDL_FPoint *position);
// 反过来，由看到的位置得到原来的点。正好侧对着观看者，或者没有对应的点时返回 false。
bool transform_invert(const TransformMatrix *transform, SDL_FPoint position, SDL_FPoint *point);
// 离观看者的远近，1 为没有变化，越小越近，看起来越大。
float transform_get_depth(const TransformMatrix *transform, SDL_FPoint point);

// 先以 anchor 为锚点经过 inner，再经过 outer。结果和 outer 都以坐标原点为锚点。
TransformMatrix transform_concat(const TransformMatrix *outer, const TransformMatrix *inner, SDL_FPoint anchor);
