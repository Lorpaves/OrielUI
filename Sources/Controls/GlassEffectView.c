#include "GlassEffectView.h"
#include <stdlib.h>

static void resolve_effect(GlassEffectView *glass) {
	glass->shown = glass_resolve(glass->effect);
	glass->shown.dark |= view_is_dark(&glass->base);
	glass->shown.tint_color = color_resolve(glass->effect.tint_color, glass->shown.dark);
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	GlassEffectView *glass = TO_VIEW(view, GlassEffectView);
	resolve_effect(glass);
	animatable_add_color(list, &glass->shown.tint_color);
	animatable_add_number(list, &glass->shown.tint_amount);
}

static void SDLCALL prepare_draw(View *view) {
	resolve_effect(TO_VIEW(view, GlassEffectView));
}

static void SDLCALL handle_pointer(View *view, PointerEvent *event) {
	GlassEffectView *glass = TO_VIEW(view, GlassEffectView);
	bool tracking = glass->tracking;
	if (event->phase == POINTER_DOWN) tracking = glass->effect_is_interactive && event->over && !event->handled;
	if (!event->held) tracking = false;
	if (tracking == glass->tracking) return;
	glass->tracking = tracking;
	view_press_glass(view, tracking, (SDL_FPoint){event->x, event->y}, 0);
	event->changed = true;
}

void glass_effect_view_init(GlassEffectView *glass) {
	*glass = (GlassEffectView){0};
	view_init(&glass->base);
	glass->effect.tint_amount = GLASS_TINT_SYSTEM;
	glass->base.background_glass = &glass->shown;
	glass->base.prepare_draw = prepare_draw;
	glass->base.handle_pointer = handle_pointer;
	glass->base.animatable = animatable;
}

GlassEffectView *glass_effect_view_create(void) {
	GlassEffectView *glass = calloc(1, sizeof *glass);
	if (!glass) return NULL;
	glass_effect_view_init(glass);
	glass->base.allocated = true;
	return glass;
}

void glass_effect_container_view_init(GlassEffectContainerView *container) {
	*container = (GlassEffectContainerView){0};
	view_init(&container->base);
	container->base.merges_glass = true;
}

GlassEffectContainerView *glass_effect_container_view_create(void) {
	GlassEffectContainerView *container = calloc(1, sizeof *container);
	if (!container) return NULL;
	glass_effect_container_view_init(container);
	container->base.allocated = true;
	return container;
}

void glass_effect_container_view_set_spacing(GlassEffectContainerView *container, float spacing) {
	container->base.glass_spacing = SDL_max(0, spacing);
}
