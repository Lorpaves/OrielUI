#include "Gradient.h"

// 一块多边形，t 为每个顶点在渐变中的位置，内部线性变化。
typedef struct Polygon {
	struct { SDL_FPoint pos; float t; } points[12];
	int count;
} Polygon;

typedef struct Mesh {
	const Gradient *gradient;
	GradientVertex *vertices;
	int count, capacity;
} Mesh;

static void add_point(Polygon *polygon, SDL_FPoint pos, float t) {
	if (polygon->count == (int)SDL_arraysize(polygon->points)) return;
	polygon->points[polygon->count].pos = pos;
	polygon->points[polygon->count++].t = t;
}

// 第 band 段的颜色。第 0 段在第一个颜色之前，之后每段位于相邻的两个颜色之间，最后一段在末尾之后。
static SDL_FColor get_color(const Gradient *gradient, int band, float t) {
	SDL_Color a = gradient->stops[SDL_max(band - 1, 0)].color, b = gradient->stops[SDL_min(band, gradient->stop_count - 1)].color;
	float amount = 0;
	if (band > 0 && band < gradient->stop_count) {
		float from = gradient_get_position(gradient, band - 1), to = gradient_get_position(gradient, band);
		amount = to > from ? SDL_clamp((t - from) / (to - from), 0.0f, 1.0f) : 1;
	}
	return (SDL_FColor){
		((float)a.r + (float)(b.r - a.r) * amount) / 255, ((float)a.g + (float)(b.g - a.g) * amount) / 255,
		((float)a.b + (float)(b.b - a.b) * amount) / 255, ((float)a.a + (float)(b.a - a.a) * amount) / 255
	};
}

static bool add_polygon(Mesh *mesh, const Polygon *polygon, int band) {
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
				polygon->points[corners[j]].pos, get_color(mesh->gradient, band, polygon->points[corners[j]].t)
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

static bool add_linear(Mesh *mesh, SDL_FRect rect, SDL_FRect area) {
	const Gradient *gradient = mesh->gradient;
	SDL_FPoint axis = {gradient->end.x - gradient->start.x, gradient->end.y - gradient->start.y};
	float length = SDL_max(axis.x * axis.x + axis.y * axis.y, 0.0001f); // 与着色器相同
	Polygon rest = {0}, low, high;
	for (int i = 0; i < 4; i++) {
		SDL_FPoint pos = {i == 1 || i == 2 ? rect.x + rect.w : rect.x, i >= 2 ? rect.y + rect.h : rect.y};
		float x = (pos.x - area.x) / area.w - gradient->start.x, y = (pos.y - area.y) / area.h - gradient->start.y;
		add_point(&rest, pos, (x * axis.x + y * axis.y) / length);
	}
	for (int i = 0; i < gradient->stop_count; i++) {
		split(&rest, gradient_get_position(gradient, i), &low, &high);
		if (!add_polygon(mesh, &low, i)) return false;
		rest = high;
	}
	return add_polygon(mesh, &rest, gradient->stop_count);
}

// MARK: ---Radial---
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

// 画成一圈圈的多边形，每一圈的边数足够多，看不出与圆的差别。
static bool add_radial(Mesh *mesh, SDL_FRect rect, SDL_FRect area, float scale) {
	const Gradient *gradient = mesh->gradient;
	SDL_FPoint center = {area.x + gradient->start.x * area.w, area.y + gradient->start.y * area.h};
	float width = SDL_max(SDL_fabsf(gradient->end.x - gradient->start.x), 0.0001f) * area.w; // 与着色器相同
	float height = SDL_max(SDL_fabsf(gradient->end.y - gradient->start.y), 0.0001f) * area.h;
	float farthest = 0;
	for (int i = 0; i < 4; i++) {
		float x = (rect.x + (i & 1 ? rect.w : 0) - center.x) / width, y = (rect.y + (i & 2 ? rect.h : 0) - center.y) / height;
		farthest = SDL_max(farthest, SDL_sqrtf(x * x + y * y));
	}
	// 每条边的中间与圆的距离不超过 0.1 个像素。
	int last = gradient->stop_count - 1;
	float radius = SDL_max(width, height) * scale * SDL_min(farthest, gradient_get_position(gradient, last));
	enum { MIN_SIDES = 48, MAX_SIDES = 256 };
	int sides = SDL_clamp((int)(SDL_PI_F / SDL_sqrtf(0.2f / SDL_max(radius, 1.0f))), MIN_SIDES, MAX_SIDES);
	SDL_FPoint directions[MAX_SIDES + 1];
	for (int i = 0; i < sides; i++) {
		float angle = 2 * SDL_PI_F * (float)i / (float)sides;
		directions[i] = (SDL_FPoint){SDL_cosf(angle) * width, SDL_sinf(angle) * height};
	}
	directions[sides] = directions[0];
	farthest *= 1.01f; // 边的中间比顶点离中心近

	float inner = 0;
	for (int band = 0; band <= gradient->stop_count && inner < farthest; band++) {
		float outer = band <= last ? SDL_max(gradient_get_position(gradient, band), inner) : farthest;
		for (int i = 0; i < sides && outer > inner; i++) {
			SDL_FPoint a = directions[i], b = directions[i + 1];
			Polygon ring = {0};
			add_point(&ring, (SDL_FPoint){center.x + a.x * inner, center.y + a.y * inner}, inner);
			add_point(&ring, (SDL_FPoint){center.x + a.x * outer, center.y + a.y * outer}, outer);
			add_point(&ring, (SDL_FPoint){center.x + b.x * outer, center.y + b.y * outer}, outer);
			if (inner > 0) add_point(&ring, (SDL_FPoint){center.x + b.x * inner, center.y + b.y * inner}, inner);
			clip(&ring, false, rect.x, true);
			clip(&ring, false, rect.x + rect.w, false);
			clip(&ring, true, rect.y, true);
			clip(&ring, true, rect.y + rect.h, false);
			if (!add_polygon(mesh, &ring, band)) return false;
		}
		inner = outer;
	}
	return true;
}

GradientVertex *gradient_create_mesh(const Gradient *gradient, SDL_FRect rect, SDL_FRect area, float scale, int *count) {
	*count = 0;
	if (!gradient_validate(gradient)) return NULL;
	Mesh mesh = {.gradient = gradient, .capacity = 60};
	mesh.vertices = SDL_malloc((size_t)mesh.capacity * sizeof *mesh.vertices);
	if (!mesh.vertices) return NULL;
	bool ok = rect.w <= 0 || rect.h <= 0 || area.w <= 0 || area.h <= 0 ||
		(gradient->type == GRADIENT_RADIAL ? add_radial(&mesh, rect, area, scale) : add_linear(&mesh, rect, area));
	if (!ok) {
		SDL_free(mesh.vertices);
		return NULL;
	}
	*count = mesh.count;
	return mesh.vertices;
}

bool gradient_validate(const Gradient *gradient) {
	if (gradient->stop_count >= 2 && gradient->stop_count <= GRADIENT_MAX_STOPS) return true;
	return SDL_SetError("Gradient needs 2 to %d stops", GRADIENT_MAX_STOPS);
}
