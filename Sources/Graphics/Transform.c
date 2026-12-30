#include "Transform.h"

#define NEAREST 0.02f // 再近就在观看者的眼前，不显示

// 直角使用精确值，避免微小的误差让画面变模糊。
static void get_rotation(float degrees, float *cosine, float *sine) {
	float quarter = SDL_fmodf(degrees, 360) / 90;
	if (quarter == SDL_floorf(quarter)) {
		static const float cosines[4] = {1, 0, -1, 0}, sines[4] = {0, 1, 0, -1};
		int index = ((int)quarter % 4 + 4) % 4;
		*cosine = cosines[index];
		*sine = sines[index];
		return;
	}
	float radians = degrees * SDL_PI_F / 180;
	*cosine = SDL_cosf(radians);
	*sine = SDL_sinf(radians);
}

// rows 依次为 x、y、z 轴旋转之后的方向。
static void get_axes(const Transform *transform, float rows[3][3]) {
	float cx, sx, cy, sy, cz, sz;
	get_rotation(transform->rotation_x, &cx, &sx);
	get_rotation(transform->rotation_y, &cy, &sy);
	get_rotation(transform->rotation, &cz, &sz);
	const float result[3][3] = {
		{cy * cz, cy * sz, -sy},
		{sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy},
		{cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy}
	};
	SDL_memcpy(rows, result, sizeof result);
}

TransformMatrix transform_get_matrix(const Transform *transform) {
	float axes[3][3], closeness = transform->perspective > 0 ? 1 / transform->perspective : 0;
	get_axes(transform, axes);
	return (TransformMatrix){
		.x = {axes[0][0] * transform->scale_x, axes[0][1] * transform->scale_x}, .y = {axes[1][0] * transform->scale_y, axes[1][1] * transform->scale_y},
		.translation = transform->translation, .tilt_x = -axes[0][2] * transform->scale_x * closeness, .tilt_y = -axes[1][2] * transform->scale_y * closeness
	};
}

bool transform_faces_away(const Transform *transform) {
	float axes[3][3];
	get_axes(transform, axes);
	const float *normal = axes[2];
	if (transform->perspective <= 0) return normal[2] < 0;
	// 观看者位于锚点的正前方，不随平移移动。
	return normal[2] * transform->perspective - normal[0] * transform->translation.x - normal[1] * transform->translation.y < 0;
}

float transform_get_depth(const TransformMatrix *t, SDL_FPoint point) {
	return 1 + point.x * t->tilt_x + point.y * t->tilt_y;
}

bool transform_apply(const TransformMatrix *t, SDL_FPoint point, SDL_FPoint *position) {
	float depth = transform_get_depth(t, point);
	*position = (SDL_FPoint){
		(point.x * t->x.x + point.y * t->y.x + t->translation.x) / depth, (point.x * t->x.y + point.y * t->y.y + t->translation.y) / depth
	};
	return depth >= NEAREST;
}

bool transform_invert(const TransformMatrix *t, SDL_FPoint position, SDL_FPoint *point) {
	// 两边都乘以远近之后，仍然是 point 的一次方程。
	SDL_FPoint x = {t->x.x - position.x * t->tilt_x, t->x.y - position.y * t->tilt_x}, y = {t->y.x - position.x * t->tilt_y, t->y.y - position.y * t->tilt_y};
	SDL_FPoint rest = {position.x - t->translation.x, position.y - t->translation.y};
	float area = x.x * y.y - x.y * y.x;
	if (SDL_fabsf(area) < 1e-6f) return false;
	*point = (SDL_FPoint){(rest.x * y.y - rest.y * y.x) / area, (rest.y * x.x - rest.x * x.y) / area};
	return transform_get_depth(t, *point) >= NEAREST;
}

TransformMatrix transform_concat(const TransformMatrix *outer, const TransformMatrix *inner, SDL_FPoint anchor) {
	// 每一列为 x、y 和远近，与 3×3 的矩阵相乘相同。
	const float left[3][3] = {
		{outer->x.x, outer->x.y, outer->tilt_x}, {outer->y.x, outer->y.y, outer->tilt_y}, {outer->translation.x, outer->translation.y, 1}
	};
	const float right[3][3] = {
		{inner->x.x + anchor.x * inner->tilt_x, inner->x.y + anchor.y * inner->tilt_x, inner->tilt_x},
		{inner->y.x + anchor.x * inner->tilt_y, inner->y.y + anchor.y * inner->tilt_y, inner->tilt_y},
		{anchor.x + inner->translation.x, anchor.y + inner->translation.y, 1} // 锚点所在的位置
	};
	float result[3][3];
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) result[i][j] = right[i][0] * left[0][j] + right[i][1] * left[1][j] + right[i][2] * left[2][j];
	}
	for (int j = 0; j < 3; j++) result[2][j] -= anchor.x * result[0][j] + anchor.y * result[1][j]; // 从锚点换到原点
	float depth = SDL_fabsf(result[2][2]) < 1e-6f ? 1e-6f : result[2][2];
	return (TransformMatrix){
		.x = {result[0][0] / depth, result[0][1] / depth}, .y = {result[1][0] / depth, result[1][1] / depth},
		.translation = {result[2][0] / depth, result[2][1] / depth}, .tilt_x = result[0][2] / depth, .tilt_y = result[1][2] / depth
	};
}
