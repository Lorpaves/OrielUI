#include "View.h"
#include "Button.h"
#include "Focus.h"
#include "Renderer.h"
#include "ScrollView.h"
#include "math.h"
#include "utils.h"
#include <float.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

// 普通 View 没有额外内容。背景、边框和阴影已经由 view_draw_tree 处理。
static bool SDLCALL view_draw_default_content(const View *view, ViewDrawContext *ctx) {
	(void)view;
	(void)ctx;
	return true;
}

static ScrollView *as_scroll_view(const View *view) {
	return view->type == VIEW_TYPE_SCROLL ? TO_VIEW(view, ScrollView) : NULL;
}

// 可滚动的方向上不压缩子视图，自身则可以被压缩到 min_width / min_height。
static bool scrolls_horizontally(const View *view) {
	return view->type == VIEW_TYPE_SCROLL && as_scroll_view(view)->horizontal;
}

static bool scrolls_vertically(const View *view) {
	return view->type == VIEW_TYPE_SCROLL && as_scroll_view(view)->vertical;
}

View *view_create(void) {
	View *view = calloc(1, sizeof(View));
	if (!view) { return NULL; }
	view_init(view);
	view->allocated = true;
	return view;
}

void view_init(View *view) {
	if (!view) { return; }
	*view = (View){
		.opacity = 1.0f,
		.scale_x = 1.0f, .scale_y = 1.0f,
		.shows_focus_ring = true,
		.transition = TRANSITION_OPACITY,
		.draw_content = view_draw_default_content
	};
}

// 0.  make sure it's parent must be `self`.
// 1. check the subview's position: head, tail or in the middle
// 2. head:  check if it's only child of it's parent.
// 		- if it is: clear parent first child and last child pointer
// 		- if not: which means it's first child,  make it's right sibling to first child.
// 3. tail: since we checked it's only child case, so we only need deal with the only case which it's last child.
//		- make it's left sibling to parent's last child. make sure the new last child's right sibling to be NULL;
// 4. middle:
// 		- update it's left sibling's right sibling to it's right sibling.
// 		- update it's right sibling's left to it's left sibling.
// 5. free up it's left, right sibling and parent.
static void unlink_view(View *subview) {
	View *self = subview->parent;
	if (!self) { return; }
	if (self->first_child == subview) {
		if (self->last_child == subview) {
			self->first_child = NULL;
			self->last_child = NULL;
		} else {
			self->first_child = subview->next_sibling;
			self->first_child->prev_sibling = NULL;
		}
	} else if (self->last_child == subview) {
		self->last_child = subview->prev_sibling;
		subview->prev_sibling->next_sibling = NULL;
	} else {
		subview->prev_sibling->next_sibling = subview->next_sibling;
		subview->next_sibling->prev_sibling = subview->prev_sibling;
	}
	subview->prev_sibling = NULL;
	subview->next_sibling = NULL;
	subview->parent = NULL;
}

void view_remove_subview(View *self, View *subview) {
	if (!self || !subview || subview->parent != self) { return; }
	unlink_view(subview);
	if (!animation_leave(self, subview, false)) { animation_reset(subview); }
}

// 准备添加到 parent，先离开原来的位置，保留正在进行的动画。
static void detach_view(View *subview, View *parent) {
	unlink_view(subview);
	animation_return(subview, parent);
}

// 1. if subview already has a parent, remove it first. It may be `self`, then it moves to the end.
// 2. get self's last child, last child if exists it will be  subview's  left sibling, point the left sib right to the current subview;
// 3. assign the subview to self's last child
// 4. the subview's left is old last child, right is null;
void view_add_subview(View *self, View *subview) {
  if (!self || !subview || self == subview) { return; }
  
	detach_view(subview, self);
	if (self->last_child) {
		self->last_child->next_sibling = subview;
	} else {
    self->first_child = subview;
	}
	subview->prev_sibling = self->last_child;
	self->last_child = subview;
	subview->parent = self;
	subview->next_sibling = NULL;  //  if subview from other view and may have a next_sibling that not clear;
}

void view_destroy(View *view) {
	if (!view) { return; }
	unlink_view(view);
	while (view->first_child) { view_destroy(view->first_child); }
	animation_deinit(view);
	if (view->deinit) { view->deinit(view); }
	if (view->allocated) { free(view); }
}

void view_destroy_animated(View *view) {
	if (!view) { return; }
	View *parent = view->parent;
	unlink_view(view);
	if (!parent || !animation_leave(parent, view, true)) { view_destroy(view); }
}

void view_insert_subview_left(View *self,  View *subview, View *target_view) {
  if  (!self || !subview || !target_view) { return; }
	
	if (subview == target_view || subview == self ||  target_view == self) { return; }

	if (target_view->parent != self) { return; }

	detach_view(subview, self);
	if (target_view == self->first_child) {
		self->first_child = subview;
	} else {
		target_view->prev_sibling->next_sibling = subview;
	}
	subview->prev_sibling = target_view->prev_sibling;
	target_view->prev_sibling = subview;
	subview->next_sibling = target_view;

	subview->parent = self;
}

void view_insert_subview_right(View *self, View *subview, View* target_view) {
 if (!self || !subview || !target_view) { return; }

 if (self == subview || self == target_view ||  subview == target_view) { return; }
 if (target_view->parent != self) { return; }
 
 detach_view(subview, self);

 // check if it's last child 
 if (self->last_child == target_view) {
	self->last_child = subview;
 } else {
	 target_view->next_sibling->prev_sibling = subview;
 }
 subview->prev_sibling = target_view;
 subview->next_sibling = target_view->next_sibling;
 target_view->next_sibling = subview;
 subview->parent = self;
}

static int get_subviews_count(View *view) {
	View *current = view->first_child;
	if (!current) { return 0; }
	int num_of_subviews = 1;
	while (current) {
		num_of_subviews += 1;
		current = current->next_sibling;
	}
	return num_of_subviews;
}

void view_fit_width(View *view) {
	View *current = view->first_child;
	while (current != NULL) {
		view_fit_width(current);
		current = current->next_sibling;
	}
	if (view->sizing_rule_horizontal == SIZING_RULE_FIXED) {
		view->actual_min_width = view->width;
		return;
	}


	float content_width = 0;
	float content_min_width = 0; 

	View *subview= view->first_child;
	int child_count;
	if (view->fitting_size) {
		Size view_size = view->fitting_size(view, FLT_MAX, FLT_MAX);
		content_width += view_size.width;
		content_min_width += view_size.width;
	} else if (subview) {
		switch (view->axis) {
			case AXIS_HORIZONTAL: 
				child_count = 0;
				while (subview) {
					content_width += subview->width;
					content_min_width += subview->actual_min_width;
					child_count += 1;
					subview = subview->next_sibling;
				}
				float spacing_width =  ((float)(child_count - 1) * view->spacing);
				content_width += spacing_width;
				content_min_width += spacing_width;
				break;
			case AXIS_VERTICAL:
				while (subview) {
					content_width = maxf(subview->width, content_width);
					content_min_width = maxf(subview->actual_min_width, content_min_width);
					subview = subview->next_sibling;
				}
				break;
		}
	} 
	
	// if it's a label, it needs to have a min width.
	// NEW: to expand view's capbility, I add this min width function to each view.
	if (view->get_min_width) {
		content_min_width = view->get_min_width(view);
	}
	if (scrolls_horizontally(view)) content_min_width = 0;
	float padding_horizontal = view->padding.left + view->padding.right;
	content_width += padding_horizontal;
	content_min_width += padding_horizontal;
	view->actual_min_width = maxf(view->min_width, content_min_width);
	view->width = maxf(view->actual_min_width, content_width);
	if (view->max_width> 0) {
		view->width = minf(view->width, view->max_width);
		view->actual_min_width = minf(view->max_width, view->actual_min_width);
	}
}

void view_grow_shrink_width(View *view) {
	if (view == NULL) { return; }

	switch (view->axis) {
		case AXIS_HORIZONTAL:
			{
				// 1. get current view's available width 
				float available_width = view->width - view->padding.left - view->padding.right;

				View *subview = view->first_child;
				int subviews_count = 0;
				while (subview != NULL) {
					available_width -= subview->width;
					subviews_count += 1;
					subview = subview->next_sibling;
				}
				available_width -= (view->spacing * maxf(0,(float)(subviews_count - 1)));

				// 2. find subview to grow width

				
				while (available_width > 0.01f) {
				
					View *current = view->first_child;
					float min_subview_width = FLT_MAX;
					float sec_min_subview_width = FLT_MAX;
					int smallest_count = 0;
					while (current) {
						float w = current->width;
						if (current->sizing_rule_horizontal == SIZING_RULE_GROW && (current->max_width == 0 || w < current->max_width - 0.01f)) {
							if (w < min_subview_width - 0.01f) {
								sec_min_subview_width = min_subview_width;
								min_subview_width = w;
								smallest_count = 1;
							} else if (w > min_subview_width + 0.01f && w < sec_min_subview_width) {
								sec_min_subview_width = w;
							} else if (fabsf(w - min_subview_width) <= 0.01f) {
								smallest_count += 1;
							}
						}
						current = current->next_sibling;
					}

					if (smallest_count == 0) { break; }
					float w_add = available_width / (float)smallest_count;
					if (sec_min_subview_width != FLT_MAX) {
						w_add = minf(w_add, sec_min_subview_width - min_subview_width);
					} 
					current = view->first_child;
					if (smallest_count > 0) {
						while (current) {
							float w = current->width;
							if (current->sizing_rule_horizontal == SIZING_RULE_GROW && (current->max_width == 0 || w < current->max_width - 0.01f)) {
								// find smalletst view and make it to the second smalletst
								// if we don't find the second smallets, wo just add to the avaliable space which is diveded to smallest_count
								if (fabsf(w - min_subview_width) <= 0.01f) {
									float actual_add = w_add;
									if (current->max_width > 0) {
										// make sure the grow view can't be larger than it's max width if it has.
										actual_add = minf(actual_add, current->max_width - w);
									}
									current->width += actual_add;
									available_width -= actual_add;
								}
							}
							current = current->next_sibling;
						}
					}
				}

				// shrink subviews
				// why?
				// 	- if subview current width is geater than it's parent container, we need shrink it...
				while (!scrolls_horizontally(view) && available_width < -0.01f) {
					View* subv = view->first_child;
					// find max width and second max width 
					float max_subv_width = 0;
					float sec_max_subv_width = 0;
					int max_count = 0;
					while (subv) {
						if (subv->width > subv->actual_min_width + 0.01f) { 
							if (subv->width > max_subv_width + 0.01f) {
								sec_max_subv_width = max_subv_width;
								max_subv_width = subv->width;
								max_count = 1;
							} else if (subv->width < max_subv_width - 0.01f) {
								sec_max_subv_width = maxf(subv->width, sec_max_subv_width);
							} else if (fabsf(subv->width - max_subv_width) <= 0.01f) {
								max_count += 1;
							}
						}
						subv = subv->next_sibling;
					}
					// make overflow subview's width to second
					subv = view->first_child;
					float w_sub = available_width;
					if (max_count >= 1) {
						w_sub = available_width / (float)max_count;
					} else {
						break;
					}
					while (subv) {
						if (subv->width > subv->actual_min_width + 0.01f && fabsf(subv->width - max_subv_width) <= 0.01f) {
							float actual_sub = w_sub;
							actual_sub = maxf(actual_sub, sec_max_subv_width - max_subv_width);
							actual_sub = maxf(actual_sub, subv->actual_min_width - subv->width);
							// TODO: maybe need call fitting size tu recalculate actual size? 
							// No. don't, since shrinkable width is not desided by it's fitting size, we need call it when it grows or shrinks height..
							subv->width += actual_sub;
							available_width -= actual_sub;
						}
						subv = subv->next_sibling;
					}
				}

			}
			break;
		case AXIS_VERTICAL:
			{
				// 1. get avaliable width.

				float available_width = view->width - view->padding.left - view->padding.right;
				available_width = maxf(0, available_width);
				View* subv = view->first_child;

				while (subv) {
					// 2. find subview which is growable and grow it's wdith;
					if (subv->sizing_rule_horizontal == SIZING_RULE_GROW) {
						if (subv->max_width != 0) {
							subv->width = maxf(subv->actual_min_width, minf(available_width, subv->max_width));
						} else {
							subv->width = maxf(subv->actual_min_width, available_width);
						}
					} else if (!scrolls_horizontally(view) && subv->width > available_width) {
						subv->width = maxf(subv->actual_min_width, available_width);
					}
					subv = subv->next_sibling;
				}
			}
			break;
	}

	View *subv = view->first_child;
	while (subv) {
		view_grow_shrink_width(subv);
		subv = subv->next_sibling;
	}
}

void view_fit_height(View *view) {
	
	if (view == NULL) { return; }
	// from bottom to top;
	View *subv =  view->first_child;
	while (subv) {
		view_fit_height(subv);
		subv = subv->next_sibling;
	}
	
	if (view->sizing_rule_vertical == SIZING_RULE_FIXED) {
		// 固定高度跳过测量，但嵌套的 Label 仍需按内容宽度分行。
		if (view->type == VIEW_TYPE_LABEL && view->fitting_size)
			view->fitting_size(view, maxf(0, view->width - view->padding.left - view->padding.right), view->height);
		view->actual_min_height = view->height;
		return;
	} 
	// calculate view's content height and min content height
	float content_height = 0;
	float content_min_height = 0;
	if (view->fitting_size) {
			// this is the only view and we need call fit size;
			Size fitting_size = view->fitting_size(
					view, 
					maxf(0, view->width - view->padding.left - view->padding.right), 
					FLT_MAX
			);
			content_height = fitting_size.height;
			content_min_height = fitting_size.height;
	} else {
		switch (view->axis) {
			case AXIS_HORIZONTAL:
				// horizontal layout 
				{
					View *current = view->first_child;
					while (current) {
						content_height = maxf(current->height, content_height);
						content_min_height = maxf(current->actual_min_height, content_min_height);
						current = current->next_sibling;
					}
					break;
				}
			case AXIS_VERTICAL:
				// vertical layout
				{
					View *current = view->first_child;
					int child_count = 0;
					while (current) {
						content_height += current->height;
						content_min_height += current->actual_min_height;
						current = current->next_sibling;
						child_count += 1;
					}
					if (child_count > 0) {
						float extra_height = (float)(child_count - 1) * view->spacing;
						content_height += extra_height;
						content_min_height += extra_height;
					}
					break;
				}
		}
	}
	if (view->get_min_height) {
		content_min_height = view->get_min_height(view);
	}
	if (scrolls_vertically(view)) content_min_height = 0;
	content_height += (view->padding.top + view->padding.bottom);
	content_min_height += (view->padding.top + view->padding.bottom);

	view->actual_min_height= maxf(content_min_height, view->min_height);
	view->height = maxf(content_height, view->actual_min_height);

	if (view->max_height > 0) {
		view->height = minf(view->height, view->max_height);
		view->actual_min_height = minf(view->max_height, view->actual_min_height);
	}
}

void view_grow_shrink_height(View *view) {

	// 1. find subview to grow 
	
	switch (view->axis) {
		case AXIS_HORIZONTAL:
			{
				View *subv = view->first_child;
				if (subv == NULL) { return; }
				// ::GROW::
				float available_height = maxf(0, view->height - view->padding.top - view->padding.bottom);

				while (subv) {
					if (subv->sizing_rule_vertical == SIZING_RULE_GROW) {
						subv->height = available_height;
						subv->height = maxf(subv->height, subv->actual_min_height);
						if (subv->max_height > 0) {
							subv->height = minf(subv->height, subv->max_height);
						}
					}
					subv = subv->next_sibling;
				}

				// ::SHRINK::

				subv = view->first_child;
				while (subv) {
					if (!scrolls_vertically(view) && subv->height > available_height) {
						subv->height = maxf(available_height, subv->actual_min_height);
						if (subv->max_height > 0) {
							subv->height = minf(subv->max_height, subv->height);
						}
					}
					subv = subv->next_sibling;
				}
				
				break; 
			}
		case AXIS_VERTICAL:
			{

				View *subv = view->first_child;
				if (subv == NULL) {
					return;
				}
				float available_height = maxf(0, view->height - view->padding.top - view->padding.bottom);
				// ::GROW::
				int subv_count = 0;
				while (subv) {
					available_height -= subv->height;
					subv_count += 1;
					subv = subv->next_sibling;
				}

				available_height -= (float)(subv_count - 1) * view->spacing;
				while (available_height > 0.01f) {
					// find min height and second min height 
					float min_height = FLT_MAX;
					float sec_height = FLT_MAX;
					int min_count = 0;
					subv = view->first_child;
					while (subv) {
						if (subv->sizing_rule_vertical == SIZING_RULE_GROW && (subv->max_height <= 0 || (subv->height < subv->max_height - 0.01f))) {
							if (subv->height < min_height - 0.01f) {
								sec_height = min_height;
								min_height = subv->height;
								min_count = 1;
							} else if (subv->height > (min_height + 0.01f)) {
								sec_height = minf(subv->height, sec_height);
							} else if (fabsf(subv->height - min_height) <= 0.01f) {
								min_count += 1;
							}
						} 
						
						subv = subv->next_sibling;
					}

					if (min_count == 0) {
						break;
					}

					// add to the min height subview
					subv = view->first_child;
					float height_add = minf(sec_height - min_height, available_height / (float)min_count);
					while (subv) {
						if (subv->sizing_rule_vertical == SIZING_RULE_GROW) {
							if (fabsf(subv->height - min_height) <= 0.01f) {
								float prev_height = subv->height;
								subv->height += height_add;
								subv->height = maxf(subv->actual_min_height, subv->height);
								if (subv->max_height > 0) {
									subv->height = minf(subv->max_height, subv->height);
								}
								available_height -= (subv->height - prev_height);
							}
						}

						subv = subv->next_sibling;
					}
				}
				// ::SHRINK::

				while (!scrolls_vertically(view) && available_height < -0.01f) {
					// 2. find max height and second max height to shrink
					subv = view->first_child;
					int max_count = 0;
					float max_height = 0;
					float sec_max_height = 0;
					while (subv) {
						if (subv->height > subv->actual_min_height + 0.01f) {
							if (subv->height > max_height + 0.01f) {
								sec_max_height = max_height;
								max_height = subv->height;
								max_count = 1;
							} else if (fabsf(subv->height - max_height) <= 0.01f) {
								max_count += 1;
							} else {
								sec_max_height = maxf(sec_max_height, subv->height);
							}
						}
						subv = subv->next_sibling;
					}
					if (max_count == 0) { break; }
					
					float w_sub = (max_height - sec_max_height);
					w_sub = minf(w_sub, -available_height / (float)max_count);
					subv = view->first_child;
					while (subv) {
						if (fabsf(subv->height - max_height) <= 0.01f) {
							float prev_height = subv->height;
							subv->height -= w_sub;
							subv->height = maxf(subv->actual_min_height, subv->height);
							available_height -= (subv->height - prev_height);
						}
						subv = subv->next_sibling;
					}
				}
				break;
			}
	}
	View *subv = view->first_child;
	while (subv) {
		view_grow_shrink_height(subv);
		subv = subv->next_sibling;
	}
}

// 对齐时可以分配的空间。可滚动的方向上内容超出时从起点开始排列，否则开头的部分无法滚动到。
static float get_free_space(float available, float used, bool scrollable) {
	return scrollable ? maxf(0, available - used) : available - used;
}

void view_align_view(View *view) {
	if (view == NULL) { return; }
	if (view->parent == NULL) {
		view->x = 0; 
		view->y = 0;
	}
	float total_width = view->padding.left + view->padding.right;
	float total_height = view->padding.top + view->padding.bottom;
	if (view->first_child) {
		float padding_left = view->padding.left;
		float padding_top = view->padding.top;
		float x = view->x + padding_left;
		float y = view->y + padding_top;
		switch (view->axis) {
			case AXIS_HORIZONTAL:
				{
					View *subv = view->first_child;
					float content_width = view->width - view->padding.left - view->padding.right;
					float content_height = view->height - view->padding.top - view->padding.bottom;
					float subvs_width = 0;
					float subv_x = 0;
					int child_count = 0;
					while (subv) {
						subvs_width += subv->width;
						subv->x = subv_x;
						subv->y = y;
						subv_x += subv->width + view->spacing;
						child_count += 1;
						subv = subv->next_sibling;
					}
					
					subvs_width += (float)maxf(child_count - 1, 0) * view->spacing;
					x += get_free_space(content_width, subvs_width, scrolls_horizontally(view)) * view->alignment_x;
					
					subv = view->first_child;
					float max_height = 0;
					while (subv) {
						subv->x += x;
						subv->y += get_free_space(content_height, subv->height, scrolls_vertically(view)) * view->alignment_y;
						max_height = maxf(max_height, subv->height);
						subv = subv->next_sibling;
					}
					total_width += subvs_width;
					total_height += max_height;
					break; 
				}
			case AXIS_VERTICAL:
				{
					View *subv = view->first_child;
					float content_height = view->height - view->padding.top - view->padding.bottom;
					float content_width = view->width - view->padding.left - view->padding.right;
					float subvs_height = 0;
					float subv_y = 0;
					int child_count = 0;
					while (subv) {
						subvs_height += subv->height;
						subv->x = x;
						subv->y = subv_y;
						subv_y += subv->height + view->spacing;
						child_count += 1;
						subv = subv->next_sibling;
					}
					subvs_height += (float)maxf(0, child_count - 1) * view->spacing;
					y += get_free_space(content_height, subvs_height, scrolls_vertically(view)) * view->alignment_y;
					subv = view->first_child;
					float max_width = 0;
					while (subv) {
						subv->x += get_free_space(content_width, subv->width, scrolls_horizontally(view)) * view->alignment_x;
						subv->y += y;
						max_width = maxf(max_width, subv->width);
						subv = subv->next_sibling;
					}
					total_width += max_width;
					total_height += subvs_height;
					break; 
				}
		}
	} 
	ScrollView *scroll = as_scroll_view(view);
	if (scroll) scroll_view_set_content(scroll, total_width, total_height);
	View *subv = view->first_child;
	while (subv) {
		view_align_view(subv);
		subv = subv->next_sibling;
	}

}

void view_layout(View *view) {
	// 1. calculate each view's fitting size and add to the parent.
	view_fit_width(view);
	
	// 2. grow and shrink subview's width
	view_grow_shrink_width(view);

	// 3–4. 递归分行并自底向上计算高度。
	view_fit_height(view);

	// 5. grow and shrink subview's height
	view_grow_shrink_height(view);

	// 6. align views from top to bottom
	view_align_view(view);
}

// MARK: ---Transform---
static bool has_transform(const View *v) {
	return SDL_fmodf(v->rotation, 360) != 0 || v->scale_x != 1 || v->scale_y != 1;
}

// 直角使用精确值，避免微小的误差让画面变模糊。
static void get_rotation(const View *v, float *cosine, float *sine) {
	float quarter = SDL_fmodf(v->rotation, 360) / 90;
	if (quarter == SDL_floorf(quarter)) {
		static const float cosines[4] = {1, 0, -1, 0}, sines[4] = {0, 1, 0, -1};
		int index = ((int)quarter % 4 + 4) % 4;
		*cosine = cosines[index];
		*sine = sines[index];
		return;
	}
	float radians = v->rotation * SDL_PI_F / 180;
	*cosine = SDL_cosf(radians);
	*sine = SDL_sinf(radians);
}

static SDL_FPoint to_parent_delta(const View *v, SDL_FPoint delta) {
	float cosine, sine;
	get_rotation(v, &cosine, &sine);
	float x = delta.x * v->scale_x, y = delta.y * v->scale_y;
	return (SDL_FPoint){x * cosine - y * sine, x * sine + y * cosine};
}

SDL_FPoint view_to_local_delta(const View *view, SDL_FPoint delta) {
	View shown;
	const View *v = animation_get_shown(view, &shown);
	if (!has_transform(v) || v->scale_x == 0 || v->scale_y == 0) return delta;
	float cosine, sine;
	get_rotation(v, &cosine, &sine);
	return (SDL_FPoint){
		(delta.x * cosine + delta.y * sine) / v->scale_x,
		(delta.y * cosine - delta.x * sine) / v->scale_y
	};
}

SDL_FPoint view_to_local(const View *view, SDL_FPoint point) {
	// 动画途中以看到的位置为准，再换算成视图中的坐标。
	View shown;
	const View *v = animation_get_shown(view, &shown);
	SDL_FPoint center = {v->x + v->width / 2, v->y + v->height / 2};
	SDL_FPoint delta = view_to_local_delta(view, (SDL_FPoint){point.x - center.x, point.y - center.y});
	return (SDL_FPoint){center.x + delta.x + view->x - v->x, center.y + delta.y + view->y - v->y};
}

// 四个点的外接矩形。
static SDL_FRect get_bounds(const SDL_FPoint points[4]) {
	float x0 = points[0].x, y0 = points[0].y, x1 = x0, y1 = y0;
	for (int i = 1; i < 4; i++) {
		x0 = minf(x0, points[i].x);
		y0 = minf(y0, points[i].y);
		x1 = maxf(x1, points[i].x);
		y1 = maxf(y1, points[i].y);
	}
	return (SDL_FRect){x0, y0, x1 - x0, y1 - y0};
}

// MARK: ---Window---
float view_get_window_unit(SDL_Window *window) {
	float scale = window ? SDL_GetWindowDisplayScale(window) : 0, density = window ? SDL_GetWindowPixelDensity(window) : 0;
	return scale > 0 && density > 0 ? scale / density : 1;
}

bool view_fit_window(View *root, SDL_Window *window) {
	int width, height;
	if (!root || !SDL_GetWindowSize(window, &width, &height)) return false;
	float unit = view_get_window_unit(window);
	root->width = (float)width / unit;
	root->height = (float)height / unit;
	return true;
}

// MARK: ---Event---
bool view_contains(const View *view, SDL_FPoint point) {
	View shown;
	const View *v = animation_get_shown(view, &shown);
	return point.x >= view->x && point.x < view->x + v->width &&
		point.y >= view->y && point.y < view->y + v->height;
}

bool view_is_hidden(const View *view) {
	return view->opacity <= 0 || view->scale_x == 0 || view->scale_y == 0;
}

// point 使用父视图的坐标，reachable 表示这个位置没有被裁剪，也没有被前面的视图挡住。
// 返回是否落在 view 或它的子视图上。
static bool send_pointer(View *view, SDL_FPoint point, bool reachable, PointerEvent *event) {
	point = view_to_local(view, point);
	reachable = reachable && !view_is_hidden(view);
	bool over = reachable && view_contains(view, point);
	if (view->clip_to_bounds) reachable = over;

	SDL_FPoint inner = point;
	const ScrollView *scroll = as_scroll_view(view);
	if (scroll) {
		SDL_FPoint offset = scroll_view_get_offset(scroll);
		inner = (SDL_FPoint){point.x + offset.x, point.y + offset.y};
		if (over && scroll_view_has_bar_at(scroll, point)) reachable = false; // 滚动条显示在子视图上面
	}
	// 后添加的子视图显示在上面，优先处理。
	for (View *child = view->last_child; child; child = child->prev_sibling) {
		if (!send_pointer(child, inner, reachable, event)) continue;
		reachable = false;
		over = true;
	}
	if (view->handle_pointer) {
		event->x = point.x;
		event->y = point.y;
		event->over = over && !event->handled;
		view->handle_pointer(view, event);
	}
	return over;
}

// 只在需要改变时设置，不影响应用自己设置的指针。
static void set_cursor(SDL_SystemCursor shape) {
	static SDL_SystemCursor current = SDL_SYSTEM_CURSOR_DEFAULT;
	static SDL_Cursor *cursor;
	if (shape == current || !SDL_WasInit(SDL_INIT_VIDEO)) return;
	SDL_Cursor *created = SDL_CreateSystemCursor(shape);
	if (!created) return;
	SDL_SetCursor(created);
	SDL_DestroyCursor(cursor);
	cursor = created;
	current = shape;
}

bool view_handle_event(View *root, const SDL_Event *event) {
	if (!root) return false;
	float unit = view_get_window_unit(SDL_GetWindowFromEvent(event));
	ScrollGesture gesture;
	if (scroll_gesture_from_event(event, &gesture)) {
		gesture.x /= unit;
		gesture.y /= unit;
		return scroll_view_handle_gesture(root, &gesture);
	}
	if (event->type == SDL_EVENT_KEY_DOWN) return focus_handle_key(root, &event->key);
	if (event->type == SDL_EVENT_TEXT_INPUT) return focus_handle_text(root, &(TextEvent){.text = event->text.text});
	if (event->type == SDL_EVENT_TEXT_EDITING) {
		return focus_handle_text(root, &(TextEvent){
			.text = event->edit.text, .composing = true, .start = event->edit.start, .length = event->edit.length
		});
	}
	// 焦点框随窗口激活显示，失去激活后隐藏。
	if (event->type == SDL_EVENT_WINDOW_FOCUS_GAINED || event->type == SDL_EVENT_WINDOW_FOCUS_LOST)
		return focus_get(root) != NULL;

	PointerEvent pointer = {.time = SDL_GetTicksNS(), .mod = SDL_GetModState()};
	SDL_FPoint point;
	if (event->type == SDL_EVENT_MOUSE_MOTION) {
		point = (SDL_FPoint){event->motion.x / unit, event->motion.y / unit};
		pointer.held = event->motion.state & SDL_BUTTON_LMASK;
	} else if ((event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP) &&
			event->button.button == SDL_BUTTON_LEFT) {
		point = (SDL_FPoint){event->button.x / unit, event->button.y / unit};
		pointer.held = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
		pointer.phase = pointer.held ? POINTER_DOWN : POINTER_UP;
		pointer.clicks = event->button.clicks;
	} else if (event->type == SDL_EVENT_WINDOW_MOUSE_LEAVE && !(SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK)) {
		point = (SDL_FPoint){-1e6f, -1e6f}; // 离开窗口，取消悬停。按住时仍由原来的视图响应
	} else {
		return false;
	}
	send_pointer(root, point, true, &pointer);
	set_cursor(pointer.cursor);
	if (pointer.focus) pointer.changed |= focus_set_clicked(root, pointer.target);
	if (pointer.action) pointer.action(pointer.target);
	return pointer.changed;
}

// MARK: ---Draw---
static void color_to_float(float out[4], SDL_Color color) {
	out[0] = color.r / 255.0f;
	out[1] = color.g / 255.0f;
	out[2] = color.b / 255.0f;
	out[3] = color.a / 255.0f;
}

// 将后续绘制限制在 v 的边框以内。完全不可见时 ctx->clip 为空。
bool view_clip_to_bounds(const View *v, ViewDrawContext *ctx) {
	float inset = v->border.color.a ? SDL_max(0.0f, v->border.width) : 0.0f;
	const CornerRadii *radii = &v->corner_radius;
	bool rounded = radii->top_left > 0 || radii->top_right > 0 ||
		radii->bottom_left > 0 || radii->bottom_right > 0;

	float x = v->x + ctx->offset_x, y = v->y + ctx->offset_y;
	float left = (x + inset) * ctx->scale, right = (x + v->width - inset) * ctx->scale;
	float top = (y + inset) * ctx->scale, bottom = (y + v->height - inset) * ctx->scale;
	// 直角只用裁剪矩形，对齐到最近的像素。圆角的边缘由遮罩处理，矩形只需包住它。
	int x0 = (int)(rounded ? SDL_floorf(left) : SDL_roundf(left));
	int y0 = (int)(rounded ? SDL_floorf(top) : SDL_roundf(top));
	int x1 = (int)(rounded ? SDL_ceilf(right) : SDL_roundf(right));
	int y1 = (int)(rounded ? SDL_ceilf(bottom) : SDL_roundf(bottom));
	SDL_Rect bounds = {x0, y0, x1 - x0, y1 - y0}, clip;
	if (!SDL_GetRectIntersection(&ctx->clip, &bounds, &clip)) {
		ctx->clip = (SDL_Rect){0};
		return true;
	}
	ctx->clip = clip;
	if (!rounded) return true;

	ClipMask mask = {
		.rect = {x, y, v->width, v->height},
		.corner_radius = {radii->top_left, radii->top_right, radii->bottom_right, radii->bottom_left},
		.inset = inset
	};
	return render_list_add_mask(&ctx->renderer->list, mask, &ctx->mask);
}

bool view_is_visible(const ViewDrawContext *ctx, SDL_FRect bounds) {
	const SDL_Rect *clip = &ctx->clip;
	return bounds.x < (float)(clip->x + clip->w) && bounds.x + bounds.w > (float)clip->x &&
		bounds.y < (float)(clip->y + clip->h) && bounds.y + bounds.h > (float)clip->y;
}

static bool append_shadow(const View *v, const ViewDrawContext *ctx, float opacity) {
	RenderList *list = &ctx->renderer->list;
	float x = v->x + ctx->offset_x, y = v->y + ctx->offset_y;
	float blur = SDL_max(0.0f, v->shadow.radius);
	SDL_FRect bounds = {
		(x + v->shadow.offset_x - blur) * ctx->scale, (y + v->shadow.offset_y - blur) * ctx->scale,
		(v->width + blur * 2) * ctx->scale, (v->height + blur * 2) * ctx->scale
	};
	if (!view_is_visible(ctx, bounds)) return true;
	ShadowInstance *items = render_list_reserve(list->shadows, list->shadow_count + 1,
		&list->shadow_capacity, sizeof(ShadowInstance));
	if (!items) return false;
	list->shadows = items;
	Uint32 index = list->shadow_count++;
	ShadowInstance *shadow = &items[index];
	*shadow = (ShadowInstance){
		.rect = {x, y, v->width, v->height},
		.corner_radius = {
			v->corner_radius.top_left,
			v->corner_radius.top_right,
			v->corner_radius.bottom_right,
			v->corner_radius.bottom_left
		},
		.blur_radius = blur,
		.offset = {v->shadow.offset_x, v->shadow.offset_y},
		.opacity = opacity * SDL_clamp(v->shadow.opacity, 0.0f, 1.0f)
	};
	color_to_float(shadow->color, v->shadow.color);
	return render_list_append(list, (DrawCommand){
		.kind = DRAW_SHADOW, .first = index, .count = 1, .clip = ctx->clip, .mask = ctx->mask
	}, bounds);
}

_Static_assert((int)GRADIENT_MAX_STOPS == (int)GRADIENT_DATA_STOPS, "gradient stops");

// 返回渐变编号，失败时返回 0。
static Uint32 append_gradient(RenderList *list, const Gradient *gradient) {
	int count = gradient->stop_count;
	if (count < 2 || count > GRADIENT_MAX_STOPS) {
		SDL_SetError("Gradient needs 2 to %d stops", GRADIENT_MAX_STOPS);
		return 0;
	}
	GradientData data = {
		.start = {gradient->start.x, gradient->start.y}, .end = {gradient->end.x, gradient->end.y},
		.radial = gradient->type == GRADIENT_RADIAL, .count = (Uint32)count
	};
	bool even = gradient->stops[count - 1].position <= 0; // 没有填写位置
	for (int i = 0; i < count; i++) {
		data.positions[i] = even ? (float)i / (float)(count - 1) : gradient->stops[i].position;
		color_to_float(data.colors[i], gradient->stops[i].color);
	}
	return render_list_add_gradient(list, &data, gradient);
}

static bool append_view(const View *v, const ViewDrawContext *ctx, float opacity, DrawKind kind) {
	RenderList *list = &ctx->renderer->list;
	float x = v->x + ctx->offset_x, y = v->y + ctx->offset_y;
	SDL_FRect bounds = {x * ctx->scale, y * ctx->scale, v->width * ctx->scale, v->height * ctx->scale};
	if (!view_is_visible(ctx, bounds)) return true;
	Uint32 gradient = 0;
	if (v->background_gradient) {
		gradient = append_gradient(list, v->background_gradient);
		if (!gradient) return false;
	}
	ViewInstance *items = render_list_reserve(list->views, list->view_count + 1,
		&list->view_capacity, sizeof(ViewInstance));
	if (!items) return false;
	list->views = items;
	Uint32 index = list->view_count++;
	ViewInstance *view = &items[index];
	*view = (ViewInstance){
		.rect = {x, y, v->width, v->height},
		.corner_radius = {
			v->corner_radius.top_left,
			v->corner_radius.top_right,
			v->corner_radius.bottom_right,
			v->corner_radius.bottom_left
		},
		.border_width = SDL_max(0.0f, v->border.width),
		.opacity = opacity, .gradient = gradient
	};
	color_to_float(view->color, v->background_color);
	color_to_float(view->border_color, v->border.color);
	return render_list_append(list, (DrawCommand){
		.kind = kind, .first = index, .count = 1, .clip = ctx->clip, .mask = ctx->mask
	}, bounds);
}

static bool append_background(const View *v, const ViewDrawContext *ctx, float opacity) {
	float radial;
	const Gradient *gradients = animation_get_gradients(v, &radial);
	if (!gradients || radial <= 0 || radial >= 1) return append_view(v, ctx, opacity, DRAW_VIEW);

	// 线性和径向互相变化的途中，两种都画出来，乘以各自的比例后相加。
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	ViewDrawContext inner = *ctx;
	inner.mask = 0;
	for (int i = 0; i < 2; i++) {
		View part = *v;
		part.background_gradient = &gradients[i];
		if (!append_view(&part, &inner, i ? radial : 1 - radial, DRAW_VIEW_ADD)) return false;
	}
	render_list_end_group(list, NULL);
	return true;
}

bool view_draw_shadow(const View *v, ViewDrawContext *ctx) {
	return append_shadow(v, ctx, ctx->opacity * SDL_clamp(v->opacity, 0.0f, 1.0f));
}

bool view_draw_background(const View *v, ViewDrawContext *ctx) {
	return append_background(v, ctx, ctx->opacity * SDL_clamp(v->opacity, 0.0f, 1.0f));
}

static bool has_shadow(const View *v) {
	return v->width > 0 && v->height > 0 && v->shadow.opacity > 0 && v->shadow.color.a > 0;
}

static bool has_background(const View *v) {
	return v->width > 0 && v->height > 0 &&
		(v->background_color.a || v->background_gradient || (v->border.width > 0 && v->border.color.a));
}

// 子树会画出几层内容。达到 2 层就可能互相重叠，不必继续数。
static int count_layers(const View *v) {
	if (v->opacity <= 0) return 0;
	int layers = has_shadow(v) + has_background(v) + (v->focused && v->shows_focus_ring) + (v->type == VIEW_TYPE_SCROLL); // 滚动条会盖住内容
	if (v->width > 0 && v->height > 0 && v->draw_content && v->draw_content != view_draw_default_content) {
		// 普通文字和图片只有一层，富文本有背景和下划线，自定义内容可能自行叠加多层。
		bool plain = v->type == VIEW_TYPE_IMAGE || (v->type == VIEW_TYPE_LABEL && !TO_VIEW(v, Label)->attributed);
		layers += plain ? 1 : 2;
	}
	for (const View *child = v->first_child; child && layers < 2; child = child->next_sibling)
		layers += count_layers(child);
	for (const View *child = animation_first_leaving(v); child && layers < 2; child = child->next_sibling)
		layers += count_layers(child);
	return layers;
}

// 依次绘制阴影、背景、自己的内容和子视图。ctx->opacity 已包含当前节点。
static bool draw_below_ring(const View *view, ViewDrawContext ctx) {
	if (has_shadow(view) && !append_shadow(view, &ctx, ctx.opacity)) return false;
	if (has_background(view) && !append_background(view, &ctx, ctx.opacity)) return false;

	// 阴影和背景不受自身裁剪影响，只裁剪内容和子视图。
	if (view->clip_to_bounds) {
		if (!view_clip_to_bounds(view, &ctx)) return false;
		if (SDL_RectEmpty(&ctx.clip)) return true;
	}
	if (view->width > 0 && view->height > 0 && view->draw_content &&
	    !view->draw_content(view, &ctx)) return false;

	// 滚动只移动子视图。对齐到物理像素，避免滚动时文字和背景错开。
	ViewDrawContext own = ctx;
	const ScrollView *scroll = as_scroll_view(view);
	if (scroll) {
		SDL_FPoint offset = scroll_view_get_offset(scroll);
		ctx.offset_x -= SDL_roundf(offset.x * ctx.scale) / ctx.scale;
		ctx.offset_y -= SDL_roundf(offset.y * ctx.scale) / ctx.scale;
	}
	SDL_FPoint shift = animation_get_shift(view);
	ctx.offset_x += shift.x;
	ctx.offset_y += shift.y;
	// 没有背景或尺寸为零的布局容器也可能有可见的子视图。
	for (const View *child = view->first_child; child; child = child->next_sibling) {
		if (!view_draw_tree(child, &ctx)) return false;
	}
	for (const View *child = animation_first_leaving(view); child; child = child->next_sibling) {
		if (!view_draw_tree(child, &ctx)) return false;
	}
	return !scroll || scroll_view_draw_bars(scroll, &own); // 滚动条固定不动，显示在内容上面
}

// 焦点框在最上面，不受自身裁剪影响。
static bool draw_layers(const View *view, ViewDrawContext ctx) {
	return draw_below_ring(view, ctx) && focus_draw_ring(view, &ctx);
}

// Metal 纹理最大为 16384，四周还要各留一个像素。
#define MAX_LAYER_SIZE 16382

// 离屏绘制的精细程度。放大时提高，文字和边缘保持清晰，缩小时降低以节省内存。
// 只取 2 的整数次幂，动画过程中不必每帧重新生成字体。略微放大时仍用原尺寸，避免画面突然变化。
static float get_raster_scale(const View *view, float pixel_scale) {
	float scale = maxf(SDL_fabsf(view->scale_x), SDL_fabsf(view->scale_y)) / 1.2f;
	float raster = 1;
	while (raster < scale && raster < 4) raster *= 2;
	while (raster / 2 >= scale && raster > 1 / 16.0f) raster /= 2;
	// 只压扁一个方向时，另一个方向可能超出纹理的最大尺寸。
	float longest = maxf(view->width, view->height) * pixel_scale;
	while (longest * raster > MAX_LAYER_SIZE && raster > 1 / 16.0f) raster /= 2;
	return raster;
}

// 先按没有旋转和缩放的样子画到离屏纹理，再把纹理贴到变换后的位置。
static bool draw_transformed(const View *view, const ViewDrawContext *ctx, float opacity) {
	SDL_Rect visible;
	if (view->scale_x == 0 || view->scale_y == 0 || !SDL_GetRectIntersection(&ctx->clip, &ctx->limit, &visible)) return true;
	ViewDrawContext inner = *ctx;
	inner.scale *= get_raster_scale(view, ctx->scale);
	inner.opacity = 1;
	inner.mask = 0;
	inner.transformed = true;

	// 可见区域反向换算到变换之前，只绘制这个范围。
	SDL_FPoint center = {
		view->x + ctx->offset_x + view->width / 2, view->y + ctx->offset_y + view->height / 2
	};
	SDL_FPoint corners[4];
	for (int i = 0; i < 4; i++) {
		SDL_FPoint delta = view_to_local_delta(view, (SDL_FPoint){
			(float)(visible.x + (i & 1 ? visible.w : 0)) / ctx->scale - center.x,
			(float)(visible.y + (i & 2 ? visible.h : 0)) / ctx->scale - center.y
		});
		corners[i] = (SDL_FPoint){(center.x + delta.x) * inner.scale, (center.y + delta.y) * inner.scale};
	}
	SDL_FRect area = get_bounds(corners);
	const float half = MAX_LAYER_SIZE / 2;
	SDL_FPoint middle = {SDL_roundf(center.x * inner.scale), SDL_roundf(center.y * inner.scale)};
	int x0 = (int)SDL_floorf(maxf(area.x, middle.x - half)), y0 = (int)SDL_floorf(maxf(area.y, middle.y - half));
	int x1 = (int)SDL_ceilf(minf(area.x + area.w, middle.x + half));
	int y1 = (int)SDL_ceilf(minf(area.y + area.h, middle.y + half));
	inner.clip = inner.limit = (SDL_Rect){x0, y0, SDL_max(0, x1 - x0), SDL_max(0, y1 - y0)};
	if (SDL_RectEmpty(&inner.clip)) return true;

	RenderList *list = &ctx->renderer->list;
	RenderGroup info = {.opacity = opacity, .scale = inner.scale, .transformed = true, .in_transform = true};
	if (!render_list_begin_group(list, info, ctx->clip, ctx->mask)) return false;
	if (!draw_layers(view, inner)) return false; // 出错后整个列表都会清空

	Uint32 first = list->vertex_count;
	TextVertex *vertices = render_list_add_vertices(list, 6);
	if (!vertices) return false;
	RenderGroup *group = &list->groups[list->current_group - 1];
	group->first_vertex = first;
	if (!SDL_RectEmpty(&group->bounds)) {
		// 四周留出一圈透明像素，旋转后的边缘才是平滑的。
		group->bounds.x--;
		group->bounds.y--;
		group->bounds.w += 2;
		group->bounds.h += 2;
	}
	const int order[6] = {0, 1, 2, 2, 1, 3};
	for (int i = 0; i < 4; i++) {
		SDL_FPoint delta = to_parent_delta(view, (SDL_FPoint){
			(float)(group->bounds.x + (i & 1 ? group->bounds.w : 0)) / inner.scale - center.x,
			(float)(group->bounds.y + (i & 2 ? group->bounds.h : 0)) / inner.scale - center.y
		});
		corners[i] = (SDL_FPoint){center.x + delta.x, center.y + delta.y};
	}
	// 直角旋转和镜像时每个像素一一对应，对齐后与没有变换时一样清晰。
	float cosine, sine;
	get_rotation(view, &cosine, &sine);
	if ((cosine == 0 || sine == 0) && SDL_fabsf(view->scale_x) * ctx->scale == inner.scale &&
	    SDL_fabsf(view->scale_y) * ctx->scale == inner.scale) {
		float dx = SDL_roundf(corners[0].x * ctx->scale) / ctx->scale - corners[0].x;
		float dy = SDL_roundf(corners[0].y * ctx->scale) / ctx->scale - corners[0].y;
		for (int i = 0; i < 4; i++) {
			corners[i].x += dx;
			corners[i].y += dy;
		}
	}
	for (int i = 0; i < 6; i++) {
		vertices[i] = (TextVertex){
			.pos = corners[order[i]], .uv = {(float)(order[i] & 1), (float)(order[i] >> 1)}, .color = {1, 1, 1, opacity}
		};
	}
	SDL_FRect covered = get_bounds(corners);
	covered = (SDL_FRect){covered.x * ctx->scale, covered.y * ctx->scale, covered.w * ctx->scale, covered.h * ctx->scale};
	render_list_end_group(list, &covered);
	return true;
}

bool view_draw_tree(const View *view, ViewDrawContext *ctx) {
	float own = SDL_clamp(view->opacity, 0.0f, 1.0f);
	if (view->type == VIEW_TYPE_BUTTON) own *= button_get_opacity(TO_VIEW(view, Button));
	float opacity = ctx->opacity * own;
	if (opacity <= 0) return true;
	if (has_transform(view)) return draw_transformed(view, ctx, opacity);

	ViewDrawContext inner = *ctx;
	inner.opacity = opacity;
	if (own >= 1 || count_layers(view) < 2) return draw_layers(view, inner);

	// 有重叠的半透明子树先按不透明画好，再整体叠加。外层的圆角裁剪在叠加时处理。
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	inner.opacity = 1;
	inner.mask = 0;
	if (!draw_layers(view, inner)) return false; // 出错后整个列表都会清空
	render_list_end_group(list, NULL);
	return true;
}

static bool update_tree(View *view, Uint64 now, Uint64 *next) {
	bool changed = view->update && view->update(view, now, next);
	changed |= animation_update(view, now, next);
	for (View *child = view->first_child; child; child = child->next_sibling)
		changed |= update_tree(child, now, next);
	for (View *child = animation_first_leaving(view); child; child = child->next_sibling)
		changed |= update_tree(child, now, next);
	return changed;
}

bool view_update(View *root, Uint64 now, Uint64 *next) {
	*next = VIEW_UPDATE_NEVER;
	if (!root) return false;
	bool changed = update_tree(root, now, next);
	return animation_run_completions() || changed;
}

// 输入法只在有输入框等待输入时打开，否则按键会被它拦截。
static void update_text_input(Renderer *renderer) {
	if (!renderer->window) return;
	bool wanted = renderer->text_input.wanted;
	if (wanted) {
		SDL_FRect area = renderer->text_input.area;
		float unit = view_get_window_unit(renderer->window);
		SDL_Rect rect = {
			(int)(area.x * unit), (int)(area.y * unit), (int)SDL_ceilf(area.w * unit), (int)SDL_ceilf(area.h * unit)
		};
		SDL_SetTextInputArea(renderer->window, &rect, 0);
	}
	if (wanted == renderer->text_input.started) return;
	renderer->text_input.started = wanted;
	if (wanted) SDL_StartTextInput(renderer->window);
	else SDL_StopTextInput(renderer->window);
}

bool view_prepare_draw(View *root, Renderer *renderer) {
	if (!root || !renderer) return SDL_SetError("Missing root view or renderer");
	ViewDrawContext ctx = {
		.renderer = renderer,
		.scale = renderer->window ? renderer_get_scale(renderer) : 1.0f,
		.opacity = 1.0f,
		.clip = {0, 0, 1 << 24, 1 << 24} // 提交时再与实际窗口求交
	};
	ctx.limit = ctx.clip;
	if (renderer->window) SDL_GetWindowSizeInPixels(renderer->window, &ctx.limit.w, &ctx.limit.h);
	renderer_reset_list(renderer);
	renderer->text_input.wanted = false;
	renderer->animating = animation_commit(root);
	animation_present(root);
	bool ok = ctx.scale > 0 && view_draw_tree(root, &ctx);
	animation_restore(root);
	renderer_finish_list(renderer, ok);
	update_text_input(renderer);
	return ok;
}

typedef struct {
	float origin[2], size[2]; // 当前渲染目标在窗口中的位置和大小，逻辑坐标
	Uint32 first_instance, _pad;
} ScreenUniform;

// 对应 Metal 中的 FrameUniform。
typedef struct {
	float scale[2];        // 物理像素到逻辑坐标
	float origin[2];       // 当前渲染目标在窗口中的位置
	Uint32 mask;
	float opacity;
	float group_origin[2]; // 离屏组在窗口中的位置
	float content_headroom, display_headroom;
	float _pad[2];
} FrameUniform;
_Static_assert(sizeof(FrameUniform) == 48, "FrameUniform layout");

static void view_draw_batch(Renderer *r, const RenderFrame *frame, DrawCommand batch) {
	SDL_GPUCommandBuffer *cmd = frame->cmd;
	SDL_GPURenderPass *pass = frame->pass;
	const RenderGroup *group = batch.kind == DRAW_GROUP ? &r->list.groups[batch.first] : NULL;
	if (!batch.count) return;

	// 裁剪矩形使用窗口坐标，换算到当前渲染目标。
	SDL_Rect clip;
	if (!SDL_GetRectIntersection(&batch.clip, &frame->region, &clip)) return;
	if (group && !group->texture) return;
	if (group && !group->transformed && !SDL_GetRectIntersection(&clip, &group->region, &clip)) return;
	clip.x -= frame->region.x;
	clip.y -= frame->region.y;
	SDL_SetGPUScissor(pass, &clip);

	const SDL_Rect *region = &frame->region;
	float scale_x = frame->unit.x, scale_y = frame->unit.y;
	ScreenUniform screen = {
		.origin = {(float)region->x * scale_x, (float)region->y * scale_y},
		.size = {(float)region->w * scale_x, (float)region->h * scale_y},
		.first_instance = group ? group->first_vertex : batch.first
	};
	SDL_PushGPUVertexUniformData(cmd, 0, &screen, sizeof screen);
	FrameUniform uniform = {
		.scale = {scale_x, scale_y},
		.origin = {(float)region->x, (float)region->y},
		.mask = batch.mask,
		.content_headroom = batch.headroom, .display_headroom = r->headroom
	};
	if (group) {
		uniform.opacity = group->opacity;
		uniform.group_origin[0] = (float)group->region.x;
		uniform.group_origin[1] = (float)group->region.y;
	}
	SDL_PushGPUFragmentUniformData(cmd, 0, &uniform, sizeof uniform);

	SDL_GPUBuffer *buffer = r->text_buffer;
	SDL_GPUTextureSamplerBinding texture = {batch.texture, r->text_sampler};
	Uint32 vertices = batch.count, instances = 1;
	if (batch.kind == DRAW_VIEW || batch.kind == DRAW_VIEW_ADD || batch.kind == DRAW_SHADOW) {
		// 每个批次的 instance_id 从 0 开始，Metal 通过 first_instance 定位到对应数组。
		buffer = batch.kind == DRAW_SHADOW ? r->shadow_buffer : r->view_buffer;
		vertices = 6;
		instances = batch.count;
	} else if (batch.kind == DRAW_IMAGE || batch.kind == DRAW_IMAGE_ADD) {
		texture.sampler = r->image_sampler;
	} else if (group) {
		texture.texture = group->texture;
		vertices = group->transformed ? 6 : 3;
	}
	DrawKind kind = batch.kind;
	if (group && group->transformed) {
		kind = DRAW_IMAGE; // 旋转和缩放后需要过滤，与普通图片相同
		texture.sampler = r->image_sampler;
	}
	SDL_BindGPUGraphicsPipeline(pass, r->pipelines[r->deep_color][kind]);
	SDL_BindGPUVertexStorageBuffers(pass, 0, &buffer, 1);
	SDL_BindGPUFragmentStorageBuffers(pass, 0, (SDL_GPUBuffer *[]){r->clip_buffer, r->gradient_buffer}, 2);
	if (texture.texture) SDL_BindGPUFragmentSamplers(pass, 0, &texture, 1);
	SDL_DrawGPUPrimitives(pass, vertices, instances, 0, 0);
}

// 组内的命令已经画到离屏纹理，遇到组时只叠加结果，跳过其中的命令。
static void view_draw_range(Renderer *r, const RenderFrame *frame, Uint32 begin, Uint32 end) {
	for (Uint32 i = begin; i < end;) {
		DrawCommand batch = r->list.commands[i];
		view_draw_batch(r, frame, batch);
		i = batch.kind == DRAW_GROUP ? r->list.groups[batch.first].end : i + 1;
	}
}

static bool view_draw_groups(Renderer *r, RenderFrame *frame) {
	if (!renderer_prepare_groups(r, frame)) return false;
	if (!r->groups_dirty) return true;
	// 内层组的下标总是大于外层，倒序绘制可以保证内层先完成。
	for (Uint32 i = r->list.group_count; i-- > 0;) {
		const RenderGroup *group = &r->list.groups[i];
		if (!group->texture) continue;
		if (!renderer_begin_pass(frame, group->texture, group->region, group->scale, (SDL_FColor){0})) return false;
		view_draw_range(r, frame, group->begin, group->end);
		renderer_end_pass(frame);
	}
	return true;
}

static bool view_draw_frame(Renderer *r, RenderFrame *frame) {
	bool from_list = r->views == r->list.views && r->shadows == r->list.shadows &&
		r->view_count == r->list.view_count && r->shadow_count == r->list.shadow_count;
	if (from_list && !view_draw_groups(r, frame)) return false;

	const SDL_FColor clear = {0.78f, 0.84f, 0.92f, 1.0f};
	SDL_GPUTexture *canvas = renderer_get_canvas(r, frame);
	if (!canvas || !renderer_begin_pass(frame, canvas, frame->viewport, 0, clear)) return false;
	if (from_list) {
		view_draw_range(r, frame, 0, r->list.command_count);
	} else {
		// 手动传入的外部数组没有树的层级信息，保留原有绘制方式。
		view_draw_batch(r, frame, (DrawCommand){
			.kind = DRAW_SHADOW, .count = r->shadow_count, .clip = frame->viewport
		});
		view_draw_batch(r, frame, (DrawCommand){
			.kind = DRAW_VIEW, .count = r->view_count, .clip = frame->viewport
		});
	}
	renderer_end_pass(frame);
	return renderer_present(r, frame);
}

bool view_redraw(Renderer *r) {
	RenderFrame frame;
	if (!renderer_begin_frame(r, &frame)) return false;
	if (!frame.cmd) return true;
	bool ok = view_draw_frame(r, &frame);
	return renderer_end_frame(r, &frame, ok);
}
