#include "Path.h"
#include <float.h>

typedef enum PathCommand { PATH_MOVE, PATH_LINE, PATH_QUAD, PATH_CURVE, PATH_CLOSE } PathCommand;
static const int point_counts[] = {1, 1, 2, 3, 0};

struct Path {
	Uint8 *commands;
	SDL_FPoint *points;
	int command_count, command_capacity;
	int point_count, point_capacity;
	SDL_FPoint start, current; // 这一段的起点和现在的位置
	bool open;                 // 这一段已经开始，还没有闭合
	bool failed;               // 内存不足，内容不完整
	Uint32 version;
	int references; // path_retain 的次数
};

// MARK: ---Build---
static void *grow(void *array, int required, int *capacity, size_t size) {
	if (required <= *capacity) return array;
	int next = SDL_max(required, SDL_max(16, *capacity * 2));
	void *grown = SDL_realloc(array, (size_t)next * size);
	if (grown) *capacity = next;
	return grown;
}

static void touch(Path *path) {
	static Uint32 last_version;
	path->version = ++last_version;
}

Path *path_create(void) {
	Path *path = SDL_calloc(1, sizeof *path);
	if (path) touch(path);
	return path;
}

Path *path_retain(Path *path) {
	if (path) path->references++;
	return path;
}

void path_destroy(Path *path) {
	if (!path) return;
	if (path->references) {
		path->references--;
		return;
	}
	SDL_free(path->commands);
	SDL_free(path->points);
	SDL_free(path);
}

void path_clear(Path *path) {
	path->command_count = path->point_count = 0;
	path->start = path->current = (SDL_FPoint){0};
	path->open = path->failed = false;
	touch(path);
}

static void add_command(Path *path, PathCommand command, const SDL_FPoint *points) {
	int count = point_counts[command];
	Uint8 *commands = grow(path->commands, path->command_count + 1, &path->command_capacity, sizeof *commands);
	if (commands) path->commands = commands;
	SDL_FPoint *all = grow(path->points, path->point_count + count, &path->point_capacity, sizeof *all);
	if (all) path->points = all;
	touch(path);
	if (!commands || (count && !all)) {
		path->failed = true;
		return;
	}
	path->commands[path->command_count++] = (Uint8)command;
	for (int i = 0; i < count; i++) path->points[path->point_count++] = points[i];
	if (count) path->current = points[count - 1];
}

// 闭合之后继续画时，从同一个起点开始新的一段。
static void begin(Path *path) {
	if (!path->open) path_move_to(path, path->current.x, path->current.y);
}

void path_move_to(Path *path, float x, float y) {
	add_command(path, PATH_MOVE, &(SDL_FPoint){x, y});
	path->start = path->current;
	path->open = true;
}

void path_line_to(Path *path, float x, float y) {
	begin(path);
	add_command(path, PATH_LINE, &(SDL_FPoint){x, y});
}

void path_quad_to(Path *path, float control_x, float control_y, float x, float y) {
	begin(path);
	add_command(path, PATH_QUAD, (SDL_FPoint[]){{control_x, control_y}, {x, y}});
}

void path_curve_to(Path *path, float control1_x, float control1_y, float control2_x, float control2_y, float x, float y) {
	begin(path);
	add_command(path, PATH_CURVE, (SDL_FPoint[]){{control1_x, control1_y}, {control2_x, control2_y}, {x, y}});
}

void path_close(Path *path) {
	if (!path->open) return;
	add_command(path, PATH_CLOSE, NULL);
	path->current = path->start;
	path->open = false;
}

// 椭圆弧分成不超过 90 度的几段，每段用一条三次曲线。angle 和 sweep 为弧度，rotation 为椭圆旋转的弧度。
static void add_elliptical_arc(Path *path, SDL_FPoint center, float rx, float ry, float rotation, float angle, float sweep) {
	int count = SDL_max(1, (int)SDL_ceilf(SDL_fabsf(sweep) / (SDL_PI_F / 2) - 1e-3f));
	float step = sweep / (float)count, k = 4 / 3.0f * SDL_tanf(step / 4);
	float cosine = SDL_cosf(rotation), sine = SDL_sinf(rotation);
	for (int i = 0; i < count; i++, angle += step) {
		float c0 = SDL_cosf(angle), s0 = SDL_sinf(angle), c1 = SDL_cosf(angle + step), s1 = SDL_sinf(angle + step);
		const SDL_FPoint unit[3] = {{c0 - k * s0, s0 + k * c0}, {c1 + k * s1, s1 - k * c1}, {c1, s1}};
		SDL_FPoint p[3];
		for (int j = 0; j < 3; j++) {
			float x = unit[j].x * rx, y = unit[j].y * ry;
			p[j] = (SDL_FPoint){center.x + x * cosine - y * sine, center.y + x * sine + y * cosine};
		}
		add_command(path, PATH_CURVE, p);
	}
}

void path_add_arc(Path *path, float center_x, float center_y, float radius, float start, float sweep) {
	float angle = start * SDL_PI_F / 180;
	SDL_FPoint first = {center_x + SDL_cosf(angle) * radius, center_y + SDL_sinf(angle) * radius};
	if (path->open) path_line_to(path, first.x, first.y);
	else path_move_to(path, first.x, first.y);
	add_elliptical_arc(path, (SDL_FPoint){center_x, center_y}, radius, radius, 0, angle, SDL_clamp(sweep, -360, 360) * SDL_PI_F / 180);
}

void path_add_rect(Path *path, SDL_FRect rect, float corner_radius) {
	float r = SDL_clamp(corner_radius, 0, SDL_min(rect.w, rect.h) / 2);
	float right = rect.x + rect.w, bottom = rect.y + rect.h;
	path_move_to(path, rect.x + r, rect.y);
	path_line_to(path, right - r, rect.y);
	if (r > 0) add_elliptical_arc(path, (SDL_FPoint){right - r, rect.y + r}, r, r, 0, -SDL_PI_F / 2, SDL_PI_F / 2);
	path_line_to(path, right, bottom - r);
	if (r > 0) add_elliptical_arc(path, (SDL_FPoint){right - r, bottom - r}, r, r, 0, 0, SDL_PI_F / 2);
	path_line_to(path, rect.x + r, bottom);
	if (r > 0) add_elliptical_arc(path, (SDL_FPoint){rect.x + r, bottom - r}, r, r, 0, SDL_PI_F / 2, SDL_PI_F / 2);
	path_line_to(path, rect.x, rect.y + r);
	if (r > 0) add_elliptical_arc(path, (SDL_FPoint){rect.x + r, rect.y + r}, r, r, 0, SDL_PI_F, SDL_PI_F / 2);
	path_close(path);
}

void path_add_ellipse(Path *path, SDL_FRect rect) {
	SDL_FPoint center = {rect.x + rect.w / 2, rect.y + rect.h / 2};
	path_move_to(path, rect.x + rect.w, center.y);
	add_elliptical_arc(path, center, rect.w / 2, rect.h / 2, 0, 0, SDL_PI_F * 2);
	path_close(path);
}

SDL_FRect path_get_bounds(const Path *path) {
	if (!path || !path->point_count) return (SDL_FRect){0};
	SDL_FPoint low = path->points[0], high = low;
	for (int i = 1; i < path->point_count; i++) {
		const SDL_FPoint *p = &path->points[i];
		low = (SDL_FPoint){SDL_min(low.x, p->x), SDL_min(low.y, p->y)};
		high = (SDL_FPoint){SDL_max(high.x, p->x), SDL_max(high.y, p->y)};
	}
	return (SDL_FRect){low.x, low.y, high.x - low.x, high.y - low.y};
}

Uint32 path_get_version(const Path *path) {
	return path->version;
}

// MARK: ---SVG---
static void skip_separators(const char **text) {
	while (**text == ' ' || **text == '\t' || **text == '\n' || **text == '\r' || **text == ',') ++*text;
}

// 数字之间可以没有分隔，如 1.5.5 表示 1.5 和 0.5，1-2 表示 1 和 -2。
static bool read_number(const char **text, float *value) {
	skip_separators(text);
	const char *p = *text;
	double sign = 1, number = 0, scale = 1;
	bool digits = false;
	if (*p == '+' || *p == '-') sign = *p++ == '-' ? -1 : 1;
	for (; *p >= '0' && *p <= '9'; p++, digits = true) number = number * 10 + (*p - '0');
	if (*p == '.') {
		for (p++; *p >= '0' && *p <= '9'; p++, digits = true) number += (*p - '0') * (scale /= 10);
	}
	if (!digits) return false;
	if (*p == 'e' || *p == 'E') {
		const char *q = p + 1;
		int exponent = 0, direction = 1;
		if (*q == '+' || *q == '-') direction = *q++ == '-' ? -1 : 1;
		if (*q >= '0' && *q <= '9') {
			for (; *q >= '0' && *q <= '9'; q++) exponent = SDL_min(exponent * 10 + (*q - '0'), 99);
			number *= SDL_pow(10, exponent * direction);
			p = q;
		}
	}
	*value = (float)(sign * number);
	*text = p;
	return true;
}

// 圆弧的标志只占一个字符，后面可以直接跟着数字。
static bool read_flag(const char **text, bool *value) {
	skip_separators(text);
	if (**text != '0' && **text != '1') return false;
	*value = *(*text)++ == '1';
	return true;
}

// 由两个端点求出圆心，见 SVG 规范附录 B.2.4。
static void add_svg_arc(Path *path, float rx, float ry, float degrees, bool large, bool clockwise, SDL_FPoint end) {
	SDL_FPoint from = path->current;
	rx = SDL_fabsf(rx);
	ry = SDL_fabsf(ry);
	if (from.x == end.x && from.y == end.y) return;
	if (rx <= 0 || ry <= 0) {
		path_line_to(path, end.x, end.y);
		return;
	}
	float rotation = degrees * SDL_PI_F / 180, cosine = SDL_cosf(rotation), sine = SDL_sinf(rotation);
	float dx = (from.x - end.x) / 2, dy = (from.y - end.y) / 2;
	float x = cosine * dx + sine * dy, y = -sine * dx + cosine * dy;
	float ratio = x * x / (rx * rx) + y * y / (ry * ry);
	if (ratio > 1) { // 半径太小时放大到刚好能连接
		rx *= SDL_sqrtf(ratio);
		ry *= SDL_sqrtf(ratio);
	}
	float a = rx * rx * y * y + ry * ry * x * x;
	float k = SDL_sqrtf(SDL_max(0, (rx * rx * ry * ry - a) / a)) * (large == clockwise ? -1 : 1);
	float cx = k * rx * y / ry, cy = -k * ry * x / rx;
	SDL_FPoint center = {cosine * cx - sine * cy + (from.x + end.x) / 2, sine * cx + cosine * cy + (from.y + end.y) / 2};
	float angle = SDL_atan2f((y - cy) / ry, (x - cx) / rx), last = SDL_atan2f((-y - cy) / ry, (-x - cx) / rx);
	float sweep = last - angle;
	if (clockwise && sweep < 0) sweep += SDL_PI_F * 2;
	if (!clockwise && sweep > 0) sweep -= SDL_PI_F * 2;
	add_elliptical_arc(path, center, rx, ry, rotation, angle, sweep);
	// 消除累计的误差，正好停在终点。
	if (!path->failed) path->points[path->point_count - 1] = path->current = end;
}

bool path_add_svg(Path *path, const char *text) {
	SDL_FPoint control = {0}; // 上一条曲线的第二个控制点，S 和 T 用它的对称点
	char command = 0, previous = 0;
	bool started = false;
	for (;;) {
		skip_separators(&text);
		if (!*text) return true;
		bool letter = (*text >= 'a' && *text <= 'z') || (*text >= 'A' && *text <= 'Z');
		if (letter) command = *text++;
		else if (!command || command == 'z' || command == 'Z') return SDL_SetError("Invalid SVG path");
		char kind = (char)SDL_toupper(command);
		if (!started && kind != 'M') return SDL_SetError("SVG path must start with M");
		bool relative = command >= 'a';
		SDL_FPoint base = relative ? path->current : (SDL_FPoint){0};
		float v[7] = {0};
		bool flags[2] = {0};
		static const struct { char kind; int count; } counts[] = {
			{'M', 2}, {'L', 2}, {'H', 1}, {'V', 1}, {'C', 6}, {'S', 4}, {'Q', 4}, {'T', 2}, {'A', 5}, {'Z', 0}
		};
		int count = -1;
		for (size_t i = 0; i < SDL_arraysize(counts); i++) if (counts[i].kind == kind) count = counts[i].count;
		for (int i = 0; i < count; i++) {
			// 圆弧的两个标志在半径和角度之后。
			if (kind == 'A' && i == 3 && !(read_flag(&text, &flags[0]) && read_flag(&text, &flags[1]))) return SDL_SetError("Invalid SVG arc");
			if (!read_number(&text, &v[i])) return SDL_SetError("Invalid number in SVG path");
		}
		if (!started && relative) base = (SDL_FPoint){0};
		started = true;
		SDL_FPoint now = path->current;
		bool smooth = kind == 'S' ? previous == 'C' || previous == 'S' : kind == 'T' && (previous == 'Q' || previous == 'T');
		SDL_FPoint mirrored = smooth ? (SDL_FPoint){now.x * 2 - control.x, now.y * 2 - control.y} : now;
		switch (kind) {
			case 'M':
				path_move_to(path, base.x + v[0], base.y + v[1]);
				command = relative ? 'l' : 'L'; // 后面还有坐标时画直线
				break;
			case 'L': path_line_to(path, base.x + v[0], base.y + v[1]); break;
			case 'H': path_line_to(path, base.x + v[0], now.y); break;
			case 'V': path_line_to(path, now.x, base.y + v[0]); break;
			case 'C':
				control = (SDL_FPoint){base.x + v[2], base.y + v[3]};
				path_curve_to(path, base.x + v[0], base.y + v[1], control.x, control.y, base.x + v[4], base.y + v[5]);
				break;
			case 'S':
				control = (SDL_FPoint){base.x + v[0], base.y + v[1]};
				path_curve_to(path, mirrored.x, mirrored.y, control.x, control.y, base.x + v[2], base.y + v[3]);
				break;
			case 'Q':
				control = (SDL_FPoint){base.x + v[0], base.y + v[1]};
				path_quad_to(path, control.x, control.y, base.x + v[2], base.y + v[3]);
				break;
			case 'T':
				control = mirrored;
				path_quad_to(path, control.x, control.y, base.x + v[0], base.y + v[1]);
				break;
			case 'A':
				begin(path);
				add_svg_arc(path, v[0], v[1], v[2], flags[0], flags[1], (SDL_FPoint){base.x + v[3], base.y + v[4]});
				break;
			case 'Z': path_close(path); break;
			default: return SDL_SetError("Unknown SVG path command: %c", command);
		}
		previous = kind;
	}
}

Path *path_create_svg(const char *data) {
	Path *path = path_create();
	if (path && path_add_svg(path, data) && !path->failed) return path;
	path_destroy(path);
	return NULL;
}

// MARK: ---Flatten---
// 曲线已经分成短直线的一段。
typedef struct Polyline {
	int start, count;
	bool closed;
} Polyline;

typedef struct Flattened {
	SDL_FPoint *points;
	bool *corners; // 是路径本身的顶点，而不是曲线中间的点
	int count, capacity, corner_capacity;
	Polyline *lines;
	int line_count, line_capacity;
	bool failed;
} Flattened;

static void free_flattened(Flattened *flat) {
	SDL_free(flat->points);
	SDL_free(flat->corners);
	SDL_free(flat->lines);
}

static void add_flat_line(Flattened *flat, bool closed) {
	Polyline *lines = grow(flat->lines, flat->line_count + 1, &flat->line_capacity, sizeof *lines);
	if (!lines) {
		flat->failed = true;
		return;
	}
	flat->lines = lines;
	lines[flat->line_count++] = (Polyline){.start = flat->count, .closed = closed};
}

static void add_flat_point(Flattened *flat, SDL_FPoint point, bool corner) {
	SDL_FPoint *points = grow(flat->points, flat->count + 1, &flat->capacity, sizeof *points);
	if (points) flat->points = points;
	bool *corners = grow(flat->corners, flat->count + 1, &flat->corner_capacity, sizeof *corners);
	if (corners) flat->corners = corners;
	if (!points || !corners || !flat->line_count) {
		flat->failed = true;
		return;
	}
	flat->points[flat->count] = point;
	flat->corners[flat->count++] = corner;
	flat->lines[flat->line_count - 1].count++;
}

static float get_second_difference(SDL_FPoint a, SDL_FPoint b, SDL_FPoint c) {
	float x = a.x - 2 * b.x + c.x, y = a.y - 2 * b.y + c.y;
	return SDL_sqrtf(x * x + y * y);
}

#define FLATNESS 0.02f // 短直线与曲线最多相差多少像素

static bool flatten(const Path *path, float scale, SDL_FPoint offset, Flattened *flat) {
	const SDL_FPoint *source = path->points;
	SDL_FPoint now = {0}, start = {0};
	bool open = false;
	for (int i = 0; i < path->command_count && !flat->failed; i++) {
		PathCommand command = path->commands[i];
		SDL_FPoint p[4] = {now};
		for (int k = 0; k < point_counts[command]; k++, source++)
			p[k + 1] = (SDL_FPoint){source->x * scale + offset.x, source->y * scale + offset.y};
		if (command == PATH_CLOSE) {
			if (open && flat->line_count) flat->lines[flat->line_count - 1].closed = true;
			open = false;
			now = start;
			continue;
		}
		if (command == PATH_MOVE) {
			add_flat_line(flat, false);
			add_flat_point(flat, p[1], true);
			now = start = p[1];
			open = true;
			continue;
		}
		int count = 1;
		if (command == PATH_QUAD) count = (int)SDL_ceilf(SDL_sqrtf(get_second_difference(p[0], p[1], p[2]) / 4 / FLATNESS));
		if (command == PATH_CURVE) {
			float curve = SDL_max(get_second_difference(p[0], p[1], p[2]), get_second_difference(p[1], p[2], p[3]));
			count = (int)SDL_ceilf(SDL_sqrtf(curve * 0.75f / FLATNESS));
		}
		count = SDL_clamp(count, 1, 1000);
		for (int k = 1; k <= count; k++) {
			float t = (float)k / (float)count, s = 1 - t;
			SDL_FPoint q = p[point_counts[command]];
			if (k < count && command == PATH_QUAD) {
				q.x = s * s * p[0].x + 2 * s * t * p[1].x + t * t * p[2].x;
				q.y = s * s * p[0].y + 2 * s * t * p[1].y + t * t * p[2].y;
			} else if (k < count) {
				q.x = s * s * s * p[0].x + 3 * s * s * t * p[1].x + 3 * s * t * t * p[2].x + t * t * t * p[3].x;
				q.y = s * s * s * p[0].y + 3 * s * s * t * p[1].y + 3 * s * t * t * p[2].y + t * t * t * p[3].y;
			}
			add_flat_point(flat, q, k == count);
		}
		now = p[point_counts[command]];
	}
	return !flat->failed && !path->failed;
}

// MARK: ---Raster---
// 每个像素累计边的有向面积，从左到右求和就是被盖住的比例，不需要多次采样。
typedef struct Raster {
	SDL_Rect rect;
	float *area; // 每行多两个，留给最右边的像素
} Raster;

static bool raster_init(Raster *raster, SDL_FPoint low, SDL_FPoint high, const SDL_Rect *region) {
	int x0 = (int)SDL_floorf(low.x), y0 = (int)SDL_floorf(low.y);
	raster->rect = (SDL_Rect){x0, y0, (int)SDL_ceilf(high.x) - x0, (int)SDL_ceilf(high.y) - y0};
	raster->area = NULL;
	if (region && !SDL_GetRectIntersection(&raster->rect, region, &raster->rect)) raster->rect = (SDL_Rect){0};
	if (raster->rect.w <= 0 || raster->rect.h <= 0) return true; // 没有内容
	raster->area = SDL_calloc((size_t)(raster->rect.w + 2) * (size_t)raster->rect.h, sizeof *raster->area);
	return raster->area != NULL;
}

// x 已经在范围以内。
static void add_edge(Raster *raster, float x0, float y0, float x1, float y1, float direction) {
	float slope = (x1 - x0) / (y1 - y0), x = x0;
	int last = SDL_min(raster->rect.h, (int)SDL_ceilf(y1));
	float width = (float)raster->rect.w;
	for (int row = (int)y0; row < last; row++) {
		float *line = raster->area + (size_t)row * (size_t)(raster->rect.w + 2);
		float dy = SDL_min((float)(row + 1), y1) - SDL_max((float)row, y0);
		float next = SDL_clamp(x + slope * dy, 0, width), d = dy * direction;
		float left = SDL_min(x, next), right = SDL_max(x, next), left_floor = SDL_floorf(left), right_ceil = SDL_ceilf(right);
		int first = (int)left_floor, end = (int)right_ceil;
		if (end <= first + 1) {
			float middle = (x + next) / 2 - left_floor;
			line[first] += d - d * middle;
			line[first + 1] += d * middle;
		} else {
			float s = 1 / (right - left), begin = left - left_floor, tail = right - right_ceil + 1;
			float a0 = 0.5f * s * (1 - begin) * (1 - begin), am = 0.5f * s * tail * tail;
			line[first] += d * a0;
			if (end == first + 2) {
				line[first + 1] += d * (1 - a0 - am);
			} else {
				float a1 = s * (1.5f - begin);
				line[first + 1] += d * (a1 - a0);
				for (int i = first + 2; i < end - 1; i++) line[i] += d * s;
				line[end - 1] += d * (1 - (a1 + (float)(end - first - 3) * s) - am);
			}
			line[end] += d * am;
		}
		x = next;
	}
}

// 超出左右两侧的部分贴在边缘上，仍然影响右边的像素。
static void add_segment(Raster *raster, SDL_FPoint a, SDL_FPoint b) {
	a = (SDL_FPoint){a.x - (float)raster->rect.x, a.y - (float)raster->rect.y};
	b = (SDL_FPoint){b.x - (float)raster->rect.x, b.y - (float)raster->rect.y};
	if (a.y == b.y) return;
	float direction = a.y < b.y ? 1 : -1, width = (float)raster->rect.w, height = (float)raster->rect.h;
	if (direction < 0) {
		SDL_FPoint swapped = a;
		a = b;
		b = swapped;
	}
	if (b.y <= 0 || a.y >= height) return;
	float slope = (b.x - a.x) / (b.y - a.y);
	if (a.y < 0) a = (SDL_FPoint){a.x - a.y * slope, 0};
	if (b.y > height) b = (SDL_FPoint){b.x - (b.y - height) * slope, height};
	float cuts[4] = {a.y, a.y, b.y, b.y};
	if (slope != 0) {
		float at_left = a.y - a.x / slope, at_right = a.y + (width - a.x) / slope;
		cuts[1] = SDL_clamp(SDL_min(at_left, at_right), a.y, b.y);
		cuts[2] = SDL_clamp(SDL_max(at_left, at_right), a.y, b.y);
	}
	for (int i = 0; i < 3; i++) {
		if (cuts[i + 1] <= cuts[i]) continue;
		float x0 = SDL_clamp(a.x + (cuts[i] - a.y) * slope, 0, width), x1 = SDL_clamp(a.x + (cuts[i + 1] - a.y) * slope, 0, width);
		add_edge(raster, x0, cuts[i], x1, cuts[i + 1], direction);
	}
}

static bool raster_finish(Raster *raster, bool even_odd, PathMask *mask) {
	*mask = (PathMask){.rect = raster->rect};
	if (!raster->area) return true;
	mask->surface = SDL_CreateSurface(raster->rect.w, raster->rect.h, SDL_PIXELFORMAT_RGBA32);
	for (int y = 0; mask->surface && y < raster->rect.h; y++) {
		const float *line = raster->area + (size_t)y * (size_t)(raster->rect.w + 2);
		Uint8 *pixel = (Uint8 *)mask->surface->pixels + (size_t)y * (size_t)mask->surface->pitch;
		float sum = 0;
		for (int x = 0; x < raster->rect.w; x++, pixel += 4) {
			sum += line[x];
			float cover = SDL_fabsf(sum);
			if (even_odd) {
				cover = SDL_fmodf(cover, 2);
				if (cover > 1) cover = 2 - cover;
			}
			pixel[0] = pixel[1] = pixel[2] = 255;
			pixel[3] = (Uint8)(SDL_min(cover, 1) * 255 + 0.5f);
		}
	}
	SDL_free(raster->area);
	raster->area = NULL;
	return mask->surface != NULL;
}

static void get_flat_bounds(const Flattened *flat, float outset, SDL_FPoint *low, SDL_FPoint *high) {
	*low = *high = flat->count ? flat->points[0] : (SDL_FPoint){0};
	for (int i = 1; i < flat->count; i++) {
		const SDL_FPoint *p = &flat->points[i];
		*low = (SDL_FPoint){SDL_min(low->x, p->x), SDL_min(low->y, p->y)};
		*high = (SDL_FPoint){SDL_max(high->x, p->x), SDL_max(high->y, p->y)};
	}
	*low = (SDL_FPoint){low->x - outset, low->y - outset};
	*high = (SDL_FPoint){high->x + outset, high->y + outset};
}

bool path_fill_mask(const Path *path, float scale, SDL_FPoint offset, bool even_odd, const SDL_Rect *region, PathMask *mask) {
	*mask = (PathMask){0};
	Flattened flat = {0};
	Raster raster = {0};
	SDL_FPoint low, high;
	bool ok = flatten(path, scale, offset, &flat);
	if (ok) get_flat_bounds(&flat, 0, &low, &high);
	ok = ok && raster_init(&raster, low, high, region);
	for (int i = 0; ok && raster.area && i < flat.line_count; i++) {
		const SDL_FPoint *points = flat.points + flat.lines[i].start;
		int count = flat.lines[i].count;
		for (int k = 0; k < count; k++) add_segment(&raster, points[k], points[(k + 1) % count]);
	}
	free_flattened(&flat);
	return (ok && raster_finish(&raster, even_odd, mask)) || SDL_OutOfMemory();
}

bool path_contains(const Path *path, SDL_FPoint point, bool even_odd) {
	Flattened flat = {0};
	int winding = 0;
	// 放大后展开，曲线很小的时候也足够准确。
	const float scale = 8;
	bool ok = flatten(path, scale, (SDL_FPoint){0}, &flat);
	point = (SDL_FPoint){point.x * scale, point.y * scale};
	for (int i = 0; ok && i < flat.line_count; i++) {
		const SDL_FPoint *points = flat.points + flat.lines[i].start;
		int count = flat.lines[i].count;
		for (int k = 0; k < count; k++) {
			SDL_FPoint a = points[k], b = points[(k + 1) % count];
			if ((a.y <= point.y) == (b.y <= point.y)) continue;
			if (a.x + (b.x - a.x) * (point.y - a.y) / (b.y - a.y) > point.x) winding += a.y < b.y ? 1 : -1;
		}
	}
	free_flattened(&flat);
	return even_odd ? winding % 2 : winding != 0;
}

// MARK: ---Stroke---
// 描边由许多小块组成：每段直线一块，拐角和端点各补一块。相邻的小块共用一条边，既没有缝隙，也不会重叠。
#define MITER_LIMIT 4.0f

typedef struct Stroker {
	Raster *raster;
	const StrokeStyle *style;
	float half;
} Stroker;

// 统一为同一个方向，重叠的部分才不会互相抵消。
static void add_piece(Raster *raster, const SDL_FPoint *points, int count) {
	float area = 0;
	for (int i = 0; i < count; i++) {
		SDL_FPoint a = points[i], b = points[(i + 1) % count];
		area += (a.x - points[0].x) * (b.y - points[0].y) - (b.x - points[0].x) * (a.y - points[0].y);
	}
	for (int i = 0; i < count; i++) {
		SDL_FPoint a = points[i], b = points[(i + 1) % count];
		if (area >= 0) add_segment(raster, a, b);
		else add_segment(raster, b, a);
	}
}

// 以 center 为圆心，从 center + from 开始转过 sweep 弧度的扇形。
static void add_fan(const Stroker *stroker, SDL_FPoint center, SDL_FPoint from, float sweep) {
	float step = 2 * SDL_acosf(SDL_clamp(1 - FLATNESS / SDL_max(stroker->half, FLATNESS), -1, 1));
	int count = SDL_clamp((int)SDL_ceilf(SDL_fabsf(sweep) / SDL_max(step, 0.02f)), 1, 400);
	SDL_FPoint previous = {center.x + from.x, center.y + from.y};
	for (int i = 1; i <= count; i++) {
		float angle = sweep * (float)i / (float)count, cosine = SDL_cosf(angle), sine = SDL_sinf(angle);
		SDL_FPoint next = {center.x + from.x * cosine - from.y * sine, center.y + from.x * sine + from.y * cosine};
		add_piece(stroker->raster, (SDL_FPoint[]){center, previous, next}, 3);
		previous = next;
	}
}

// 去掉重复点之后的一个顶点，direction 和 length 为它到下一个顶点的一段。
typedef struct StrokeVertex {
	SDL_FPoint point, direction;
	float length;
	bool corner;
	SDL_FPoint before[2], after[2]; // 前一段的终点和后一段的起点，左右两侧各一个
} StrokeVertex;

// 确定 v 前后两段在这里的边界，并补上外侧的空隙。
static void add_join(const Stroker *stroker, const StrokeVertex *previous, StrokeVertex *vertex) {
	SDL_FPoint a = previous->direction, b = vertex->direction, v = vertex->point;
	float cross = a.x * b.y - a.y * b.x, dot = a.x * b.x + a.y * b.y, half = stroker->half;
	const SDL_FPoint na = {-a.y * half, a.x * half}, nb = {-b.y * half, b.x * half};
	for (int i = 0; i < 2; i++) {
		float sign = i ? -1 : 1;
		vertex->before[i] = (SDL_FPoint){v.x + na.x * sign, v.y + na.y * sign};
		vertex->after[i] = (SDL_FPoint){v.x + nb.x * sign, v.y + nb.y * sign};
	}
	if (SDL_fabsf(cross) < 1e-6f && dot > 0) return;
	int outer = cross > 0, inner = !outer;
	float sign = outer ? -1 : 1;
	SDL_FPoint first = vertex->before[outer], second = vertex->after[outer];
	SDL_FPoint middle = dot > -0.999f ? (SDL_FPoint){(na.x + nb.x) / (1 + dot), (na.y + nb.y) / (1 + dot)} : (SDL_FPoint){0};
	// 内侧两条边线的交点，两段都在这里结束。拐得太急、线段太短时不能这样，只能重叠。
	float reach = dot > -0.999f ? half * SDL_sqrtf((1 - dot) / (1 + dot)) : FLT_MAX;
	if (reach <= SDL_min(previous->length, vertex->length) / 2)
		vertex->before[inner] = vertex->after[inner] = (SDL_FPoint){v.x - middle.x * sign, v.y - middle.y * sign};

	// 曲线中间的点转弯很小时直接延长到相交，看不出折线。急转弯时画成圆弧。
	SDL_FPoint tip = {v.x + middle.x * sign, v.y + middle.y * sign};
	LineJoin join = vertex->corner ? stroker->style->join : dot > 0.9f ? LINE_JOIN_MITER : LINE_JOIN_ROUND;
	if (join == LINE_JOIN_ROUND) {
		add_fan(stroker, v, (SDL_FPoint){na.x * sign, na.y * sign}, SDL_atan2f(cross, dot));
	} else if (join == LINE_JOIN_MITER && 2 <= MITER_LIMIT * MITER_LIMIT * (1 + dot)) {
		add_piece(stroker->raster, (SDL_FPoint[]){v, first, tip, second}, 4);
	} else {
		add_piece(stroker->raster, (SDL_FPoint[]){v, first, second}, 3);
	}
}

// direction 指向线条以外。
static void add_cap(const Stroker *stroker, SDL_FPoint v, SDL_FPoint direction) {
	float half = stroker->half;
	SDL_FPoint normal = {-direction.y * half, direction.x * half};
	if (stroker->style->cap == LINE_CAP_ROUND) add_fan(stroker, v, normal, -SDL_PI_F);
	if (stroker->style->cap != LINE_CAP_SQUARE) return;
	SDL_FPoint far = {v.x + direction.x * half, v.y + direction.y * half};
	add_piece(stroker->raster, (SDL_FPoint[]){
		{v.x + normal.x, v.y + normal.y}, {far.x + normal.x, far.y + normal.y},
		{far.x - normal.x, far.y - normal.y}, {v.x - normal.x, v.y - normal.y}
	}, 4);
}

static bool get_direction(SDL_FPoint from, SDL_FPoint to, SDL_FPoint *direction) {
	float x = to.x - from.x, y = to.y - from.y, length = SDL_sqrtf(x * x + y * y);
	if (length < 1e-4f) return false;
	*direction = (SDL_FPoint){x / length, y / length};
	return true;
}

static bool stroke_polyline(const Stroker *stroker, const SDL_FPoint *points, const bool *corners, int count, bool closed) {
	StrokeVertex *vertices = SDL_calloc((size_t)count + 1, sizeof *vertices);
	if (!vertices) return false;
	int used = 0;
	for (int i = 0; i < count; i++) {
		SDL_FPoint direction;
		if (used && !get_direction(vertices[used - 1].point, points[i], &direction)) {
			vertices[used - 1].corner |= corners[i];
			continue;
		}
		vertices[used++] = (StrokeVertex){.point = points[i], .corner = corners[i]};
	}
	SDL_FPoint unused;
	while (closed && used > 1 && !get_direction(vertices[used - 1].point, vertices[0].point, &unused)) vertices[0].corner |= vertices[--used].corner;
	if (used < 2) { // 只有一个点，圆头和方头仍然显示
		if (stroker->style->cap != LINE_CAP_BUTT) {
			add_cap(stroker, vertices[0].point, (SDL_FPoint){1, 0});
			add_cap(stroker, vertices[0].point, (SDL_FPoint){-1, 0});
		}
		SDL_free(vertices);
		return true;
	}
	int segments = closed ? used : used - 1;
	for (int i = 0; i < segments; i++) {
		StrokeVertex *vertex = &vertices[i];
		SDL_FPoint next = vertices[(i + 1) % used].point;
		get_direction(vertex->point, next, &vertex->direction);
		vertex->length = SDL_sqrtf((next.x - vertex->point.x) * (next.x - vertex->point.x) + (next.y - vertex->point.y) * (next.y - vertex->point.y));
	}
	for (int i = 0; i < used; i++) {
		StrokeVertex *vertex = &vertices[i];
		if (closed || (i > 0 && i < used - 1)) {
			add_join(stroker, &vertices[(i + used - 1) % used], vertex);
			continue;
		}
		SDL_FPoint direction = i ? vertices[i - 1].direction : vertex->direction, v = vertex->point;
		SDL_FPoint n = {-direction.y * stroker->half, direction.x * stroker->half};
		vertex->before[0] = vertex->after[0] = (SDL_FPoint){v.x + n.x, v.y + n.y};
		vertex->before[1] = vertex->after[1] = (SDL_FPoint){v.x - n.x, v.y - n.y};
		add_cap(stroker, v, i ? direction : (SDL_FPoint){-direction.x, -direction.y});
	}
	for (int i = 0; i < segments; i++) {
		const StrokeVertex *from = &vertices[i], *to = &vertices[(i + 1) % used];
		add_piece(stroker->raster, (SDL_FPoint[]){from->after[0], to->before[0], to->point, to->before[1], from->after[1], from->point}, 6);
	}
	SDL_free(vertices);
	return true;
}

static float get_length(const SDL_FPoint *points, int count, bool closed) {
	float length = 0;
	for (int i = 1; i < count + closed; i++) {
		SDL_FPoint a = points[i - 1], b = points[i % count];
		length += SDL_sqrtf((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
	}
	return length;
}

// 取出从 from 到 to 的一段，长度从起点算起。
static void add_part(Flattened *result, const SDL_FPoint *points, const bool *corners, int count, bool closed, float from, float to) {
	add_flat_line(result, false);
	float position = 0;
	bool started = false;
	for (int i = 1; i < count + closed && !result->failed; i++) {
		SDL_FPoint a = points[i - 1], b = points[i % count];
		float length = SDL_sqrtf((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y)), end = position + length;
		if (length > 0 && end >= from) {
			float t0 = SDL_clamp((from - position) / length, 0, 1), t1 = SDL_clamp((to - position) / length, 0, 1);
			if (!started) add_flat_point(result, (SDL_FPoint){a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0}, true);
			started = true;
			add_flat_point(result, (SDL_FPoint){a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1}, t1 < 1 || corners[i % count]);
			if (end >= to) return;
		}
		position = end;
	}
}

// 只保留 trim 范围以内的部分，再分成虚线。
static bool split_lines(const Flattened *flat, const StrokeStyle *style, Flattened *result) {
	float total = 0;
	for (int i = 0; i < flat->line_count; i++) total += get_length(flat->points + flat->lines[i].start, flat->lines[i].count, flat->lines[i].closed);
	float from = SDL_clamp(style->trim_start, 0, 1) * total, to = SDL_clamp(style->trim_end, 0, 1) * total;
	float dash = SDL_max(0, style->dash), period = dash + SDL_max(0, style->gap);
	bool dashed = dash > 0 && style->gap > 0 && total / period < 20000;
	float position = 0;
	for (int i = 0; i < flat->line_count && !result->failed; i++) {
		const Polyline *line = &flat->lines[i];
		const SDL_FPoint *points = flat->points + line->start;
		const bool *corners = flat->corners + line->start;
		float length = get_length(points, line->count, line->closed), start = SDL_max(0, from - position), end = SDL_min(length, to - position);
		position += length;
		if (end <= start) continue;
		if (!dashed) {
			add_part(result, points, corners, line->count, line->closed, start, end);
			continue;
		}
		float phase = SDL_fmodf(style->dash_phase, period);
		for (float at = -(phase < 0 ? phase + period : phase); at < end && !result->failed; at += period) {
			float low = SDL_max(at, start), high = SDL_min(at + dash, end);
			if (high > low) add_part(result, points, corners, line->count, line->closed, low, high);
		}
	}
	return !result->failed;
}

bool path_stroke_mask(const Path *path, float scale, SDL_FPoint offset, const StrokeStyle *style, const SDL_Rect *region, PathMask *mask) {
	*mask = (PathMask){0};
	if (!(style->width > 0) || style->trim_end <= style->trim_start) return true;
	Flattened flat = {0}, parts = {0};
	Raster raster = {0};
	SDL_FPoint low, high;
	bool ok = flatten(path, scale, offset, &flat);
	bool whole = style->trim_start <= 0 && style->trim_end >= 1 && !(style->dash > 0 && style->gap > 0);
	if (!whole) ok = ok && split_lines(&flat, style, &parts);
	const Flattened *lines = whole ? &flat : &parts;
	float half = style->width / 2;
	bool pointed = style->join == LINE_JOIN_MITER;
	if (ok) get_flat_bounds(lines, half * (pointed ? MITER_LIMIT : 1.5f), &low, &high);
	ok = ok && (!lines->count || raster_init(&raster, low, high, region));
	Stroker stroker = {.raster = &raster, .style = style, .half = half};
	for (int i = 0; ok && raster.area && i < lines->line_count; i++) {
		const Polyline *line = &lines->lines[i];
		if (line->count) ok = stroke_polyline(&stroker, lines->points + line->start, lines->corners + line->start, line->count, line->closed);
	}
	free_flattened(&flat);
	free_flattened(&parts);
	if (ok) return raster_finish(&raster, false, mask) || SDL_OutOfMemory();
	SDL_free(raster.area);
	return SDL_OutOfMemory();
}
