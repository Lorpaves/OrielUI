#include "Gradient.h"
#include "SystemColor.h"

// 一块多边形，t 为每个顶点在渐变中的位置，内部线性变化。
typedef struct Polygon {
	struct { SDL_FPoint pos; float t; } points[12];
	int count;
} Polygon;

static void add_point(Polygon *polygon, SDL_FPoint pos, float t) {
	if (polygon->count == (int)SDL_arraysize(polygon->points)) return;
	polygon->points[polygon->count].pos = pos;
	polygon->points[polygon->count++].t = t;
}

// 实际使用的颜色。有广色域的颜色时，与系统相同，在 P3 中插值。这时每一段再分成许多小段，小段内近似为线性。
enum { WIDE_PARTS = 16, MAX_RAMP = (GRADIENT_MAX_STOPS - 1) * WIDE_PARTS + 1 };

typedef struct Ramp {
	int count;
	float positions[MAX_RAMP];
	SDL_FColor colors[MAX_RAMP];
} Ramp;

static SDL_FColor mix(SDL_FColor a, SDL_FColor b, float amount) {
	return (SDL_FColor){a.r + (b.r - a.r) * amount, a.g + (b.g - a.g) * amount, a.b + (b.b - a.b) * amount, a.a + (b.a - a.a) * amount};
}

static SDL_FColor mix_stops(const Gradient *gradient, int index, float amount, bool wide) {
	SDL_FColor a = color_get_components(gradient->stops[index].color, false), b = color_get_components(gradient->stops[index + 1].color, false);
	return wide ? color_from_p3(mix(color_to_p3(a), color_to_p3(b), amount)) : mix(a, b, amount);
}

static void init_ramp(Ramp *ramp, const Gradient *gradient) {
	bool wide = gradient_is_wide(gradient, false);
	ramp->count = 0;
	for (int i = 0; i < gradient->stop_count; i++) {
		float from = gradient_get_position(gradient, i), to = i + 1 < gradient->stop_count ? gradient_get_position(gradient, i + 1) : from;
		int parts = wide && i + 1 < gradient->stop_count ? WIDE_PARTS : 1;
		for (int k = 0; k < parts; k++) {
			float amount = (float)k / (float)parts;
			ramp->positions[ramp->count] = from + (to - from) * amount;
			ramp->colors[ramp->count++] = k ? mix_stops(gradient, i, amount, true) : color_get_components(gradient->stops[i].color, false);
		}
	}
}

// 第 band 段的颜色。第 0 段在第一个颜色之前，之后每段位于相邻的两个颜色之间，最后一段在末尾之后。
static SDL_FColor get_band_color(const Ramp *ramp, int band, float t) {
	if (band <= 0 || band >= ramp->count) return ramp->colors[band <= 0 ? 0 : ramp->count - 1];
	float from = ramp->positions[band - 1], to = ramp->positions[band];
	return mix(ramp->colors[band - 1], ramp->colors[band], to > from ? SDL_clamp((t - from) / (to - from), 0.0f, 1.0f) : 1);
}

static bool add_polygon(GradientMesh *mesh, const Ramp *ramp, const Polygon *polygon, int band) {
	if (polygon->count < 3) return true;
	int added = (polygon->count - 2) * 3;
	if (mesh->count + added > mesh->capacity) {
		int capacity = SDL_max(mesh->capacity * 2, mesh->count + added + 60);
		GradientVertex *vertices = SDL_realloc(mesh->vertices, (size_t)capacity * sizeof *vertices);
		if (!vertices) return false;
		mesh->vertices = vertices;
		mesh->capacity = capacity;
	}
	for (int i = 2; i < polygon->count; i++) {
		const int corners[] = {0, i - 1, i};
		for (int j = 0; j < 3; j++) {
			mesh->vertices[mesh->count++] = (GradientVertex){
				polygon->points[corners[j]].pos, get_band_color(ramp, band, polygon->points[corners[j]].t)
			};
		}
	}
	return true;
}

// MARK: ---Linear---
// 沿 t = position 切开，两边使用相同的顶点，中间不会有缝隙。
static void split(const Polygon *polygon, float position, Polygon *low, Polygon *high) {
	low->count = high->count = 0;
	for (int i = 0; i < polygon->count; i++) {
		int next = (i + 1) % polygon->count;
		SDL_FPoint a = polygon->points[i].pos, b = polygon->points[next].pos;
		float ta = polygon->points[i].t, tb = polygon->points[next].t;
		add_point(ta < position ? low : high, a, ta);
		if ((ta < position) == (tb < position)) continue;
		float amount = (position - ta) / (tb - ta);
		SDL_FPoint middle = {a.x + (b.x - a.x) * amount, a.y + (b.y - a.y) * amount};
		add_point(low, middle, position);
		add_point(high, middle, position);
	}
}

static bool add_linear(GradientMesh *mesh, const Gradient *gradient, const Ramp *ramp, SDL_FRect rect, SDL_FRect area) {
	SDL_FPoint axis = {gradient->end.x - gradient->start.x, gradient->end.y - gradient->start.y};
	float length = SDL_max(axis.x * axis.x + axis.y * axis.y, 0.0001f); // 与着色器相同
	Polygon rest = {0}, low, high;
	for (int i = 0; i < 4; i++) {
		SDL_FPoint pos = {i == 1 || i == 2 ? rect.x + rect.w : rect.x, i >= 2 ? rect.y + rect.h : rect.y};
		float x = (pos.x - area.x) / area.w - gradient->start.x, y = (pos.y - area.y) / area.h - gradient->start.y;
		add_point(&rest, pos, (x * axis.x + y * axis.y) / length);
	}
	for (int i = 0; i < ramp->count; i++) {
		split(&rest, ramp->positions[i], &low, &high);
		if (!add_polygon(mesh, ramp, &low, i)) return false;
		rest = high;
	}
	return add_polygon(mesh, ramp, &rest, ramp->count);
}

// MARK: ---Round---
// 只保留一条边以内的部分。同一条线段无论从哪一端开始，得到的交点都相同，相邻的两块之间不会有缝隙。
static void clip(Polygon *polygon, bool vertical, float limit, bool keeps_above) {
	Polygon result = {0};
	for (int i = 0; i < polygon->count; i++) {
		int next = (i + 1) % polygon->count;
		SDL_FPoint a = polygon->points[i].pos, b = polygon->points[next].pos;
		float ta = polygon->points[i].t, tb = polygon->points[next].t;
		float da = (vertical ? a.y : a.x) - limit, db = (vertical ? b.y : b.x) - limit;
		bool inside = keeps_above ? da >= 0 : da <= 0, next_inside = keeps_above ? db >= 0 : db <= 0;
		if (inside) add_point(&result, a, ta);
		if (inside == next_inside) continue;
		if (a.x > b.x || (a.x == b.x && a.y > b.y)) {
			SDL_FPoint pos = a;
			float t = ta, d = da;
			a = b, ta = tb, da = db;
			b = pos, tb = t, db = d;
		}
		float amount = da / (da - db);
		SDL_FPoint middle = {a.x + (b.x - a.x) * amount, a.y + (b.y - a.y) * amount};
		if (vertical) middle.y = limit;
		else middle.x = limit;
		add_point(&result, middle, ta + (tb - ta) * amount);
	}
	*polygon = result;
}

static void clip_to_rect(Polygon *polygon, SDL_FRect rect) {
	clip(polygon, false, rect.x, true);
	clip(polygon, false, rect.x + rect.w, false);
	clip(polygon, true, rect.y, true);
	clip(polygon, true, rect.y + rect.h, false);
}

// 从 center 看 rect 所占的角度，返回中间的方向，half 为两边各多少。width 和 height 为椭圆的半径，圆形时为 1。
// 用来跳过碰不到 rect 的部分，如一个字只需要整圈中很小的一段。
static float get_angle_range(SDL_FRect rect, SDL_FPoint center, float width, float height, float *half) {
	*half = SDL_PI_F;
	if (center.x >= rect.x && center.x <= rect.x + rect.w && center.y >= rect.y && center.y <= rect.y + rect.h) return 0;
	float middle = SDL_atan2f((rect.y + rect.h / 2 - center.y) / height, (rect.x + rect.w / 2 - center.x) / width);
	*half = 0;
	for (int i = 0; i < 4; i++) {
		float x = (rect.x + (i & 1 ? rect.w : 0) - center.x) / width, y = (rect.y + (i & 2 ? rect.h : 0) - center.y) / height;
		float angle = SDL_fabsf(SDL_atan2f(y, x) - middle);
		*half = SDL_max(*half, SDL_min(angle, 2 * SDL_PI_F - angle));
	}
	return middle;
}

// rect 中离 center 最近和最远的距离。
static void get_distances(SDL_FRect rect, SDL_FPoint center, float width, float height, float *nearest, float *farthest) {
	float x0 = (rect.x - center.x) / width, x1 = x0 + rect.w / width, y0 = (rect.y - center.y) / height, y1 = y0 + rect.h / height;
	float x = SDL_max(SDL_fabsf(x0), SDL_fabsf(x1)), y = SDL_max(SDL_fabsf(y0), SDL_fabsf(y1));
	*farthest = SDL_sqrtf(x * x + y * y);
	x = SDL_max(0, SDL_max(x0, -x1));
	y = SDL_max(0, SDL_max(y0, -y1));
	*nearest = SDL_sqrtf(x * x + y * y);
}

// 画成一圈圈的多边形，每一圈的边数足够多，看不出与圆的差别。
static bool add_radial(GradientMesh *mesh, const Gradient *gradient, const Ramp *ramp, SDL_FRect rect, SDL_FRect area, float scale) {
	SDL_FPoint center = {area.x + gradient->start.x * area.w, area.y + gradient->start.y * area.h};
	float width = SDL_max(SDL_fabsf(gradient->end.x - gradient->start.x), 0.0001f) * area.w; // 与着色器相同
	float height = SDL_max(SDL_fabsf(gradient->end.y - gradient->start.y), 0.0001f) * area.h;
	float nearest, farthest, half;
	get_distances(rect, center, width, height, &nearest, &farthest);
	// 每条边的中间与圆的距离不超过 0.1 个像素。
	int last = ramp->count - 1;
	float radius = SDL_max(width, height) * scale * SDL_min(farthest, ramp->positions[last]);
	enum { MIN_SIDES = 48, MAX_SIDES = 256 };
	int sides = SDL_clamp((int)(SDL_PI_F / SDL_sqrtf(0.2f / SDL_max(radius, 1.0f))), MIN_SIDES, MAX_SIDES);
	float step = 2 * SDL_PI_F / (float)sides, middle = get_angle_range(rect, center, width, height, &half);
	int first = 0, count = sides;
	if (half < SDL_PI_F - step) {
		first = (int)SDL_floorf((middle - half) / step);
		count = SDL_min(sides, (int)SDL_ceilf((middle + half) / step) - first);
	}
	SDL_FPoint directions[MAX_SIDES + 1];
	for (int i = 0; i <= count; i++) {
		float angle = step * (float)((first + i + sides) % sides); // 同一个方向总是得到相同的数值
		directions[i] = (SDL_FPoint){SDL_cosf(angle) * width, SDL_sinf(angle) * height};
	}
	farthest *= 1.01f; // 边的中间比顶点离中心近

	float inner = 0;
	for (int band = 0; band <= ramp->count && inner < farthest; band++) {
		float outer = band <= last ? SDL_max(ramp->positions[band], inner) : farthest;
		for (int i = 0; i < count && outer > inner && outer >= nearest; i++) {
			SDL_FPoint a = directions[i], b = directions[i + 1];
			Polygon ring = {0};
			add_point(&ring, (SDL_FPoint){center.x + a.x * inner, center.y + a.y * inner}, inner);
			add_point(&ring, (SDL_FPoint){center.x + a.x * outer, center.y + a.y * outer}, outer);
			add_point(&ring, (SDL_FPoint){center.x + b.x * outer, center.y + b.y * outer}, outer);
			if (inner > 0) add_point(&ring, (SDL_FPoint){center.x + b.x * inner, center.y + b.y * inner}, inner);
			clip_to_rect(&ring, rect);
			if (!add_polygon(mesh, ramp, &ring, band)) return false;
		}
		inner = outer;
	}
	return true;
}

// 两个颜色最多相差多少，决定需要分成几份才看不出边界。
static int get_color_steps(const Ramp *ramp, int band) {
	if (band == 0 || band == ramp->count) return 1;
	SDL_FColor a = ramp->colors[band - 1], b = ramp->colors[band];
	float most = SDL_max(SDL_max(SDL_fabsf(a.r - b.r), SDL_fabsf(a.g - b.g)), SDL_max(SDL_fabsf(a.b - b.b), SDL_fabsf(a.a - b.a)));
	return (int)SDL_lroundf(most * 255);
}

static float get_conic_start(const Gradient *gradient) {
	return SDL_atan2f(gradient->end.y - gradient->start.y, gradient->end.x - gradient->start.x);
}

// 画成许多从中心出发的三角形。靠近中心时一个像素就跨过许多颜色，取中间的颜色。
static bool add_conic(GradientMesh *mesh, const Gradient *gradient, const Ramp *ramp, SDL_FRect rect, SDL_FRect area) {
	SDL_FPoint center = {area.x + gradient->start.x * area.w, area.y + gradient->start.y * area.h};
	float start = get_conic_start(gradient), nearest, farthest, half, middle = get_angle_range(rect, center, 1, 1, &half);
	get_distances(rect, center, 1, 1, &nearest, &farthest);
	farthest *= 1.01f; // 三角形的边比顶点离中心近
	float from = 0;
	for (int band = 0; band <= ramp->count; band++) {
		float to = band < ramp->count ? SDL_clamp(ramp->positions[band], from, 1.0f) : 1;
		int count = SDL_max(get_color_steps(ramp, band), (int)SDL_ceilf((to - from) * 64));
		for (int i = 0; i < count && to > from; i++) {
			// 相邻的两个使用同一个数值，中间不会有缝隙。
			float ends[2] = {from + (to - from) * (float)i / (float)count, i + 1 == count ? to : from + (to - from) * (float)(i + 1) / (float)count};
			float t = (ends[0] + ends[1]) / 2, distance = SDL_fabsf(SDL_fmodf(start + 2 * SDL_PI_F * t - middle, 2 * SDL_PI_F));
			if (SDL_min(distance, 2 * SDL_PI_F - distance) > half + SDL_PI_F * (ends[1] - ends[0]) + 0.001f) continue;
			Polygon wedge = {0};
			add_point(&wedge, center, t);
			for (int k = 0; k < 2; k++) {
				float angle = start + (ends[k] < 1 ? 2 * SDL_PI_F * ends[k] : 0);
				add_point(&wedge, (SDL_FPoint){center.x + SDL_cosf(angle) * farthest, center.y + SDL_sinf(angle) * farthest}, ends[k]);
			}
			clip_to_rect(&wedge, rect);
			if (!add_polygon(mesh, ramp, &wedge, band)) return false;
		}
		from = to;
	}
	return true;
}

bool gradient_add_mesh(GradientMesh *mesh, const Gradient *gradient, SDL_FRect rect, SDL_FRect area, float scale) {
	if (!gradient_validate(gradient)) return false;
	if (rect.w <= 0 || rect.h <= 0 || area.w <= 0 || area.h <= 0) return true;
	Ramp ramp;
	init_ramp(&ramp, gradient);
	if (gradient->type == GRADIENT_RADIAL) return add_radial(mesh, gradient, &ramp, rect, area, scale);
	if (gradient->type == GRADIENT_CONIC) return add_conic(mesh, gradient, &ramp, rect, area);
	return add_linear(mesh, gradient, &ramp, rect, area);
}

SDL_FColor gradient_get_color(const Gradient *gradient, SDL_FRect area, SDL_FPoint pos) {
	float x = (pos.x - area.x) / area.w - gradient->start.x, y = (pos.y - area.y) / area.h - gradient->start.y;
	float dx = gradient->end.x - gradient->start.x, dy = gradient->end.y - gradient->start.y, t;
	if (gradient->type == GRADIENT_CONIC) {
		t = (SDL_atan2f(y * area.h, x * area.w) - get_conic_start(gradient)) / (2 * SDL_PI_F);
		t -= SDL_floorf(t);
	} else if (gradient->type == GRADIENT_RADIAL) {
		x /= SDL_max(SDL_fabsf(dx), 0.0001f);
		y /= SDL_max(SDL_fabsf(dy), 0.0001f);
		t = SDL_sqrtf(x * x + y * y);
	} else {
		t = (x * dx + y * dy) / SDL_max(dx * dx + dy * dy, 0.0001f);
	}
	int last = gradient->stop_count - 1, band = 0;
	while (band <= last && t >= gradient_get_position(gradient, band)) band++;
	if (band == 0 || band > last) return color_get_components(gradient->stops[band ? last : 0].color, false);
	float from = gradient_get_position(gradient, band - 1), to = gradient_get_position(gradient, band);
	return mix_stops(gradient, band - 1, to > from ? SDL_clamp((t - from) / (to - from), 0.0f, 1.0f) : 1, gradient_is_wide(gradient, false));
}

const Gradient *gradient_resolve(const Gradient *gradient, bool dark, Gradient *copy) {
	bool dynamic = false;
	for (int i = 0; i < gradient->stop_count && i < GRADIENT_MAX_STOPS; i++) dynamic |= color_is_dynamic(gradient->stops[i].color);
	if (!dynamic) return gradient;
	*copy = *gradient;
	for (int i = 0; i < gradient->stop_count && i < GRADIENT_MAX_STOPS; i++) copy->stops[i].color = color_get_fixed(copy->stops[i].color, dark);
	return copy;
}

bool gradient_validate(const Gradient *gradient) {
	if (gradient->stop_count >= 2 && gradient->stop_count <= GRADIENT_MAX_STOPS) return true;
	return SDL_SetError("Gradient needs 2 to %d stops", GRADIENT_MAX_STOPS);
}

bool gradient_is_wide(const Gradient *gradient, bool dark) {
	bool wide = false;
	for (int i = 0; i < gradient->stop_count && i < GRADIENT_MAX_STOPS; i++) wide |= color_is_wide(color_get_components(gradient->stops[i].color, dark));
	return wide;
}
