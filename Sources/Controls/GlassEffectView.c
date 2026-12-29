#include "GlassEffectView.h"
#include <stdlib.h>

static void SDLCALL animatable(View *view, AnimatableList *list) {
	GlassEffectView *glass = TO_VIEW(view, GlassEffectView);
	animatable_add_color(list, &glass->effect.tint_color);
	animatable_add_number(list, &glass->effect.tint_amount);
}

void glass_effect_view_init(GlassEffectView *glass) {
	*glass = (GlassEffectView){0};
	view_init(&glass->base);
	glass->base.background_glass = &glass->effect;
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
