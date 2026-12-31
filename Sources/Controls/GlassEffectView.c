#include "GlassEffectView.h"
#include <stdlib.h>

static void resolve_effect(GlassEffectView *glass) {
	GlassPress press = glass->shown.press;
	glass->shown = glass_resolve(glass->effect);
	glass->shown.press = press;
	glass->shown.dark |= view_is_dark(&glass->base);
	glass->shown.tint_color = color_resolve(glass->effect.tint_color, glass->shown.dark);
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	GlassEffectView *glass = TO_VIEW(view, GlassEffectView);
	resolve_effect(glass);
	animatable_add_glass(list, &glass->shown);
}

static void SDLCALL prepare_draw(View *view) {
	resolve_effect(TO_VIEW(view, GlassEffectView));
}

static void set_tracking(GlassEffectView *glass, const Touch *touch, bool tracking) {
	if (tracking == glass->tracking) return;
	glass->tracking = tracking;
	view_press_glass(&glass->base, &glass->shown, tracking, touch_get_location(touch, &glass->base), 0);
	view_set_needs_display(&glass->base);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	GlassEffectView *glass = TO_VIEW(view, GlassEffectView);
	set_tracking(glass, touch, glass->effect_is_interactive);
	return glass->effect_is_interactive;
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	set_tracking(TO_VIEW(view, GlassEffectView), touch, false);
}

static const ViewResponder responder = {.touch_began = touch_began, .touch_ended = touch_ended, .touch_cancelled = touch_ended};

static const ViewClass glass_class = {.prepare_draw = prepare_draw, .animatable = animatable};

void glass_effect_view_init(GlassEffectView *glass) {
	*glass = (GlassEffectView){0};
	view_init(&glass->base);
	glass->effect.tint_amount = GLASS_TINT_SYSTEM;
	glass->base.background = background_glass(&glass->shown);
	glass->base.view_class = &glass_class;
	glass->base.responder = &responder;
}

GlassEffectView *glass_effect_view_create(void) {
	GlassEffectView *glass = calloc(1, sizeof *glass);
	if (!glass) return NULL;
	glass_effect_view_init(glass);
	view_manage_allocation(&glass->base);
	return glass;
}

void glass_effect_container_view_init(GlassEffectContainerView *container) {
	*container = (GlassEffectContainerView){0};
	view_init(&container->base);
	container->base.background.type = BACKGROUND_GLASS_GROUP;
}

GlassEffectContainerView *glass_effect_container_view_create(void) {
	GlassEffectContainerView *container = calloc(1, sizeof *container);
	if (!container) return NULL;
	glass_effect_container_view_init(container);
	view_manage_allocation(&container->base);
	return container;
}

void glass_effect_container_view_set_spacing(GlassEffectContainerView *container, float spacing) {
	container->base.background.glass_spacing = SDL_max(0, spacing);
	view_set_needs_display(&container->base);
}

void glass_effect_view_set_effect(GlassEffectView *glass, GlassEffect effect) {
	effect.press = glass->effect.press;
	glass->effect = effect;
	view_set_needs_display(&glass->base);
}
