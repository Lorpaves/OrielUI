#include "ColorDrag.h"

enum { SWATCH_SIZE = 12, SWATCH_SCALE = 2 };

static SDL_Surface *create_swatch(SDL_Color color) {
	const int size = SWATCH_SIZE * SWATCH_SCALE;
	SDL_Surface *surface = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
	if (!surface) return NULL;
	SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 128, 128, 128, 255));
	SDL_FillSurfaceRect(surface, &(SDL_Rect){1, 1, size - 2, size - 2}, SDL_MapSurfaceRGBA(surface, color.r, color.g, color.b, color.a));
	return surface;
}

bool color_drag_begin(View *view, SDL_Color color, SDL_FPoint location, const DraggingSource *source) {
	const DraggingItem item = {.color = &color, .image = create_swatch(color), .frame = {location.x - SWATCH_SIZE / 2.0f, location.y - SWATCH_SIZE / 2.0f, SWATCH_SIZE, SWATCH_SIZE}};
	const bool began = view_begin_dragging_session(view, &item, 1, source);
	SDL_DestroySurface(item.image);
	return began;
}

bool color_drag_read(const DraggingInfo *info, SDL_Color *color) {
	for (int i = 0; i < info->item_count; i++) {
		if (!info->items[i].color) continue;
		*color = *info->items[i].color;
		return true;
	}
	return false;
}

DragOperation color_drag_get_operation(const DraggingInfo *info) {
	return info->source_operations & DRAG_OPERATION_GENERIC ? DRAG_OPERATION_GENERIC : info->source_operations & DRAG_OPERATION_COPY;
}
