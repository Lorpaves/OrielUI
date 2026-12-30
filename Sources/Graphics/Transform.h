#pragma once
#include <SDL3/SDL.h>

// 平面在三维空间中旋转之后，看起来在什么位置，相当于 CATransform3D 作用于 z 为 0 的内容。只有计算，坐标都相对于锚点。
//
//	position = (point.x * x + point.y * y + translation) / (1 + point.x * tilt_x + point.y * tilt_y)
typedef struct Transform {
	SDL_FPoint x, y;       // 沿 x 和 y 各移动 1 时，位置的变化
	SDL_FPoint translation;
	float tilt_x, tilt_y;  // 沿 x 和 y 各移动 1 时，离观看者远了多少，没有透视时为 0
} Transform;

// 顺序与 CALayer 的 transform.scale、transform.rotation 和 transform.translation 相同：先缩放，再依次绕 x、y、z 轴旋转，最后平移。
typedef struct TransformParts {
	float scale_x, scale_y;
	float rotation_x, rotation_y, rotation; // 角度，y 轴向下。rotation 为绕 z 轴顺时针旋转
	SDL_FPoint translation;
	float perspective; // 观看者到平面的距离，相当于 m34 为 -1 / perspective，0 表示没有透视
} TransformParts;

Transform transform_make(const TransformParts *parts);
// 是否背对着观看者。镜像不算。
bool transform_faces_away(const TransformParts *parts);

// 位于观看者身后时返回 false。
bool transform_apply(const Transform *transform, SDL_FPoint point, SDL_FPoint *position);
// 反过来，由看到的位置得到原来的点。正好侧对着观看者，或者没有对应的点时返回 false。
bool transform_invert(const Transform *transform, SDL_FPoint position, SDL_FPoint *point);
// 离观看者的远近，1 为没有变化，越小越近，看起来越大。
float transform_get_depth(const Transform *transform, SDL_FPoint point);

// 先以 anchor 为锚点经过 inner，再经过 outer。结果和 outer 都以坐标原点为锚点。
Transform transform_concat(const Transform *outer, const Transform *inner, SDL_FPoint anchor);
