#include "Cursor.h"
#include "ViewInternal.h"

// 自己的图片，编号从 SDL_SYSTEM_CURSOR_COUNT 开始。释放之后 image 为 NULL，编号可以重复使用。
typedef struct CustomCursor {
	SDL_Surface *image; // 1 倍的图片，其中附带原来的
	int x, y;
} CustomCursor;
static CustomCursor *customs;
static int custom_count;

static SDL_SystemCursor shown_shape = SDL_SYSTEM_CURSOR_DEFAULT;
static bool shows_drag;   // 正在显示拖动时的指针
static bool hides_cursor; // 由 cursor_set_hidden_until_mouse_moves 隐藏

// MARK: ---自己的图片---
static CustomCursor *find_custom(SDL_SystemCursor cursor) {
	int index = (int)cursor - (int)SDL_SYSTEM_CURSOR_COUNT;
	return index >= 0 && index < custom_count && customs[index].image ? &customs[index] : NULL;
}

// 与 SDL 相同，先是 1 倍的图片，再加上高分屏使用的。
static SDL_Surface *copy_image(SDL_Surface *image, float scale) {
	if (scale == 1) return SDL_DuplicateSurface(image);
	int width = SDL_max(1, (int)SDL_lroundf((float)image->w / scale)), height = SDL_max(1, (int)SDL_lroundf((float)image->h / scale));
	SDL_Surface *result = SDL_ScaleSurface(image, width, height, SDL_SCALEMODE_LINEAR), *original = result ? SDL_DuplicateSurface(image) : NULL;
	if (original) SDL_AddSurfaceAlternateImage(result, original); // 由 result 持有
	SDL_DestroySurface(original);
	return result;
}

SDL_SystemCursor cursor_create(SDL_Surface *image, float scale, SDL_FPoint hot_spot) {
	SDL_Surface *copy = image && scale > 0 ? copy_image(image, scale) : NULL;
	if (!copy) return SDL_SYSTEM_CURSOR_DEFAULT;
	int index = 0;
	while (index < custom_count && customs[index].image) index++;
	if (index == custom_count) {
		CustomCursor *larger = SDL_realloc(customs, (size_t)(custom_count + 1) * sizeof *customs);
		if (!larger) {
			SDL_DestroySurface(copy);
			return SDL_SYSTEM_CURSOR_DEFAULT;
		}
		customs = larger;
		custom_count++;
	}
	customs[index] = (CustomCursor){copy, SDL_clamp((int)SDL_lroundf(hot_spot.x), 0, copy->w - 1), SDL_clamp((int)SDL_lroundf(hot_spot.y), 0, copy->h - 1)};
	return (SDL_SystemCursor)((int)SDL_SYSTEM_CURSOR_COUNT + index);
}

void cursor_destroy(SDL_SystemCursor cursor) {
	CustomCursor *custom = find_custom(cursor);
	if (!custom) return;
	if (shown_shape == cursor) cursor_show(SDL_SYSTEM_CURSOR_DEFAULT);
	SDL_DestroySurface(custom->image);
	custom->image = NULL;
	while (custom_count > 0 && !customs[custom_count - 1].image) custom_count--;
	if (custom_count) return;
	SDL_free(customs);
	customs = NULL;
}

// MARK: ---显示---
bool cursor_is_shown(SDL_SystemCursor shape) {
	return !SDL_WasInit(SDL_INIT_VIDEO) || (shape == shown_shape && !shows_drag);
}

void cursor_show(SDL_SystemCursor shape) {
	static SDL_Cursor *current;
	if (cursor_is_shown(shape)) return;
	shown_shape = shape;
	shows_drag = false;
	const CustomCursor *custom = find_custom(shape);
	if (!custom && (int)shape >= (int)SDL_SYSTEM_CURSOR_COUNT) shape = SDL_SYSTEM_CURSOR_DEFAULT; // 已经释放
	SDL_Cursor *created = custom ? SDL_CreateColorCursor(custom->image, custom->x, custom->y) : SDL_CreateSystemCursor(shape);
	if (!created) return; // 系统没有这种形状，保持不变
	SDL_SetCursor(created);
	SDL_DestroyCursor(current);
	current = created;
}

void cursor_show_drag(DragOperation operation) {
	static SDL_Cursor *cursors[3]; // 与程序同生命周期
	if (!SDL_WasInit(SDL_INIT_VIDEO)) return;
	int index = operation & DRAG_OPERATION_COPY ? 1 : operation & DRAG_OPERATION_LINK ? 2 : 0;
	if (index && !cursors[index]) cursors[index] = system_drag_create_cursor(operation);
	shows_drag = index && cursors[index];
	if (shows_drag) {
		SDL_SetCursor(cursors[index]);
		return;
	}
#ifdef SDL_PLATFORM_APPLE
	cursor_show(SDL_SYSTEM_CURSOR_DEFAULT);
#else
	cursor_show(operation ? SDL_SYSTEM_CURSOR_DEFAULT : SDL_SYSTEM_CURSOR_NOT_ALLOWED);
#endif
}

void cursor_set_hidden_until_mouse_moves(bool hidden) {
	if (hidden == hides_cursor || !SDL_WasInit(SDL_INIT_VIDEO)) return;
	if (hidden && !SDL_CursorVisible()) return; // 应用自己已经隐藏，由它决定什么时候显示
	hides_cursor = hidden;
	if (hidden) SDL_HideCursor();
	else SDL_ShowCursor();
}
