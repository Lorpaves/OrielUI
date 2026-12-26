#pragma once

#include <stdio.h>
#include <SDL3/SDL.h>

typedef struct View View ;

typedef enum ViewType {
	VIEW_TYPE_VIEW,
	VIEW_TYPE_BUTTON,
	VIEW_TYPE_LABEL,
	VIEW_TYPE_IMAGE,
	VIEW_TYPE_CUSTOM
} ViewType;
typedef enum SizingRule {
	SIZING_RULE_FIT,
	SIZING_RULE_FIXED,
	SIZING_RULE_GROW
} SizingRule;

typedef struct EdgeInset {
	float top, bottom, left, right;
} EdgeInset;

typedef enum Axis {
	AXIS_VERTICAL,
	AXIS_HORIZONTAL
} Direction ;

typedef struct Size {
	float width, height;
} Size ;

typedef struct Shadow {
	SDL_Color color;
	float radius;
	float offset_x, offset_y;
	float opacity;
} Shadow;

typedef struct View {
  View *parent;
	View *first_child;
	View *last_child;
	View *prev_sibling;
	View *next_sibling;

	char *name;
	ViewType type;

	float x, y;
	float width, height;
	float min_width, max_width;
	float min_height, max_height;
	float actual_min_width, actual_min_height;
	float spacing;
	EdgeInset padding;
	float alignment_x;
	float alignment_y;
	SizingRule sizing_rule_horizontal, sizing_rule_vertical;
	enum Axis axis;

	Shadow shadow;

	Size SDLCALL (*fitting_size)(View* view, float width, float height);
	float SDLCALL (*get_min_width)(View *view);
	float SDLCALL (*get_min_height)(View *view);
	void SDLCALL (* deinit)(View *view);

} View;

// MARK: ---LifeCycle---
View *view_create(char *name);
void view_init(View* view, char *name);
void view_remove_subview(View *self, View *subview);
void view_add_subview(View *self, View *subview);
void view_insert_subview_left(View *self,  View *subview, View *target_view);
void view_insert_subview_right(View *self, View *subview, View* target_view);

// MARK: ---Layout---
void view_fit_width(View *view);
void view_grow_shrink_width(View *view);
void view_fit_height(View *view);
void view_grow_shrink_height(View *view);
void view_align_view(View *view);
void view_layout(View *view);


// MARK: ---Render----
void view_draw(View *view);
