#include "Foundation/math.h"
#include "Graphics/Renderer.h"
#include "ViewInternal.h"
#include <float.h>
#include <math.h>

// 与 NSStackView 相同，隐藏的和盖在上面的子视图不占位置。
static View *skip_hidden(View *view) {
	while (view && (view->hidden || view->floating)) view = view->next_sibling;
	return view;
}

static View *first_shown(const View *view) {
	return skip_hidden(view->first_child);
}

static View *next_shown(const View *view) {
	return skip_hidden(view->next_sibling);
}

EdgeInset view_get_content_insets(const View *view) {
	EdgeInset insets = view->padding;
	const ViewClass *view_class = view_get_class(view);
	if (!view_class->get_occupied_edges) return insets;
	const EdgeInset occupied = view_class->get_occupied_edges(view);
	return (EdgeInset){insets.top + occupied.top, insets.bottom + occupied.bottom, insets.left + occupied.left, insets.right + occupied.right};
}

// MARK: ---按 axis 排列---
// 每一轮至少有一个子视图达到下一个宽度或者自己的限制。数值过大、加减之后没有变化时，不会一直循环。
static int get_round_limit(int count) {
	return count * 4 + 16;
}

static void arrange_widths(View *view, bool overflows) {
	const EdgeInset insets = view_get_content_insets(view);
	switch (view->axis) {
		case AXIS_HORIZONTAL:
			{
				// 1. get current view's available width 
				float available_width = view->width - insets.left - insets.right;

				View *subview = first_shown(view);
				int subviews_count = 0;
				while (subview != NULL) {
					available_width -= subview->width;
					subviews_count += 1;
					subview = next_shown(subview);
				}
				available_width -= (view->spacing * maxf(0,(float)(subviews_count - 1)));

				// 2. find subview to grow width

				
				for (int round = 0; available_width > 0.01f && round < get_round_limit(subviews_count); round++) {
				
					View *current = first_shown(view);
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
						current = next_shown(current);
					}

					if (smallest_count == 0) { break; }
					float w_add = available_width / (float)smallest_count;
					if (sec_min_subview_width != FLT_MAX) {
						w_add = minf(w_add, sec_min_subview_width - min_subview_width);
					} 
					current = first_shown(view);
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
							current = next_shown(current);
						}
					}
				}

				// shrink subviews
				// why?
				// 	- if subview current width is geater than it's parent container, we need shrink it...
				for (int round = 0; !overflows && available_width < -0.01f && round < get_round_limit(subviews_count); round++) {
					View* subv = first_shown(view);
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
						subv = next_shown(subv);
					}
					// make overflow subview's width to second
					subv = first_shown(view);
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
						subv = next_shown(subv);
					}
				}

			}
			break;
		case AXIS_VERTICAL:
			{
				// 1. get avaliable width.

				float available_width = view->width - insets.left - insets.right;
				available_width = maxf(0, available_width);
				View* subv = first_shown(view);

				while (subv) {
					// 2. find subview which is growable and grow it's wdith;
					if (subv->sizing_rule_horizontal == SIZING_RULE_GROW) {
						if (subv->max_width != 0) {
							subv->width = maxf(subv->actual_min_width, minf(available_width, subv->max_width));
						} else {
							subv->width = maxf(subv->actual_min_width, available_width);
						}
					} else if (!overflows && subv->width > available_width) {
						subv->width = maxf(subv->actual_min_width, available_width);
					}
					subv = next_shown(subv);
				}
			}
			break;
	}
}

static void arrange_heights(View *view, bool overflows) {
	const EdgeInset insets = view_get_content_insets(view);
	switch (view->axis) {
		case AXIS_HORIZONTAL:
			{
				View *subv = first_shown(view);
				if (subv == NULL) { return; }
				// ::GROW::
				float available_height = maxf(0, view->height - insets.top - insets.bottom);

				while (subv) {
					if (subv->sizing_rule_vertical == SIZING_RULE_GROW) {
						subv->height = available_height;
						subv->height = maxf(subv->height, subv->actual_min_height);
						if (subv->max_height > 0) {
							subv->height = minf(subv->height, subv->max_height);
						}
					}
					subv = next_shown(subv);
				}

				// ::SHRINK::

				subv = first_shown(view);
				while (subv) {
					if (!overflows && subv->height > available_height) {
						subv->height = maxf(available_height, subv->actual_min_height);
						if (subv->max_height > 0) {
							subv->height = minf(subv->max_height, subv->height);
						}
					}
					subv = next_shown(subv);
				}
				
				break; 
			}
		case AXIS_VERTICAL:
			{

				View *subv = first_shown(view);
				if (subv == NULL) {
					return;
				}
				float available_height = maxf(0, view->height - insets.top - insets.bottom);
				// ::GROW::
				int subv_count = 0;
				while (subv) {
					available_height -= subv->height;
					subv_count += 1;
					subv = next_shown(subv);
				}

				available_height -= (float)(subv_count - 1) * view->spacing;
				for (int round = 0; available_height > 0.01f && round < get_round_limit((int)subv_count); round++) {
					// find min height and second min height 
					float min_height = FLT_MAX;
					float sec_height = FLT_MAX;
					int min_count = 0;
					subv = first_shown(view);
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
						
						subv = next_shown(subv);
					}

					if (min_count == 0) {
						break;
					}

					// add to the min height subview
					subv = first_shown(view);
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

						subv = next_shown(subv);
					}
				}
				// ::SHRINK::

				for (int round = 0; !overflows && available_height < -0.01f && round < get_round_limit((int)subv_count); round++) {
					// 2. find max height and second max height to shrink
					subv = first_shown(view);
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
						subv = next_shown(subv);
					}
					if (max_count == 0) { break; }
					
					float w_sub = (max_height - sec_max_height);
					w_sub = minf(w_sub, -available_height / (float)max_count);
					subv = first_shown(view);
					while (subv) {
						if (fabsf(subv->height - max_height) <= 0.01f) {
							float prev_height = subv->height;
							subv->height -= w_sub;
							subv->height = maxf(subv->actual_min_height, subv->height);
							available_height -= (subv->height - prev_height);
						}
						subv = next_shown(subv);
					}
				}
				break;
			}
	}
}

// 对齐时可以分配的空间。内容可以超出时从起点开始排列，否则开头的部分无法滚动到。
static float get_free_space(float available, float used, bool overflows) {
	return overflows ? maxf(0, available - used) : available - used;
}

static Size arrange_positions(View *view, bool overflows_x, bool overflows_y) {
	const EdgeInset insets = view_get_content_insets(view);
	float total_width = view->padding.left + view->padding.right; // 不包括自己占用的边，它不能滚动
	float total_height = view->padding.top + view->padding.bottom;
	if (first_shown(view)) {
		float x = view->x + insets.left;
		float y = view->y + insets.top;
		switch (view->axis) {
			case AXIS_HORIZONTAL:
				{
					View *subv = first_shown(view);
					float content_width = view->width - insets.left - insets.right;
					float content_height = view->height - insets.top - insets.bottom;
					float subvs_width = 0;
					float subv_x = 0;
					int child_count = 0;
					while (subv) {
						subvs_width += subv->width;
						subv->x = subv_x;
						subv->y = y;
						subv_x += subv->width + view->spacing;
						child_count += 1;
						subv = next_shown(subv);
					}
					
					subvs_width += (float)maxf(child_count - 1, 0) * view->spacing;
					x += get_free_space(content_width, subvs_width, overflows_x) * view->alignment_x;
					
					subv = first_shown(view);
					float max_height = 0;
					while (subv) {
						subv->x += x;
						subv->y += get_free_space(content_height, subv->height, overflows_y) * view->alignment_y;
						max_height = maxf(max_height, subv->height);
						subv = next_shown(subv);
					}
					total_width += subvs_width;
					total_height += max_height;
					break; 
				}
			case AXIS_VERTICAL:
				{
					View *subv = first_shown(view);
					float content_height = view->height - insets.top - insets.bottom;
					float content_width = view->width - insets.left - insets.right;
					float subvs_height = 0;
					float subv_y = 0;
					int child_count = 0;
					while (subv) {
						subvs_height += subv->height;
						subv->x = x;
						subv->y = subv_y;
						subv_y += subv->height + view->spacing;
						child_count += 1;
						subv = next_shown(subv);
					}
					subvs_height += (float)maxf(0, child_count - 1) * view->spacing;
					y += get_free_space(content_height, subvs_height, overflows_y) * view->alignment_y;
					subv = first_shown(view);
					float max_width = 0;
					while (subv) {
						subv->x += get_free_space(content_width, subv->width, overflows_x) * view->alignment_x;
						subv->y += y;
						max_width = maxf(max_width, subv->width);
						subv = next_shown(subv);
					}
					total_width += max_width;
					total_height += subvs_height;
					break; 
				}
		}
	}
	return (Size){total_width, total_height};
}

Size view_default_layout_subviews(View *view, LayoutStep step, bool overflows_x, bool overflows_y) {
	if (step == LAYOUT_WIDTH) arrange_widths(view, overflows_x);
	if (step == LAYOUT_HEIGHT) arrange_heights(view, overflows_y);
	return step == LAYOUT_POSITION ? arrange_positions(view, overflows_x, overflows_y) : (Size){0};
}

// MARK: ---布局---
static void layout_subviews(View *view, LayoutStep step) {
	const ViewClass *view_class = view_get_class(view);
	if (!view_class->layout_subviews || !view_class->layout_subviews(view, step)) view_default_layout_subviews(view, step, false, false);
}

// 正在进行 view_layout_if_needed，没有标记的视图沿用上次的结果。
static bool reuses_layout;

void view_set_needs_layout(View *view) {
	renderer_wake();
	for (; view; view = view->parent) view->internal.layout.valid = false;
}

static bool is_clean(const View *view) {
	return reuses_layout && view->internal.layout.valid;
}

// 宽度与上次相同，子视图的宽度和换行都不会改变。
static bool keeps_width(const View *view) {
	return is_clean(view) && view->width == view->internal.layout.width;
}

static bool keeps_size(const View *view) {
	return keeps_width(view) && view->height == view->internal.layout.height;
}

// 恢复为适合内容的大小，由父视图重新分配。固定的大小以视图中的值为准。
static void restore_fit_width(View *view) {
	if (view->sizing_rule_horizontal == SIZING_RULE_FIXED) view->actual_min_width = view->width;
	else view->width = view->internal.layout.fit_width;
}

static void restore_fit_height(View *view) {
	if (view->sizing_rule_vertical == SIZING_RULE_FIXED) view->actual_min_height = view->internal.layout.fit_height = view->height;
	else view->height = view->internal.layout.fit_height;
}

void view_fit_width(View *view) {
	if (is_clean(view)) {
		restore_fit_width(view);
		return;
	}
	view->internal.layout.valid = false;
	layout_subviews(view, LAYOUT_PREPARE);
	View *current = first_shown(view);
	while (current != NULL) {
		view_fit_width(current);
		current = next_shown(current);
	}
	if (view->sizing_rule_horizontal == SIZING_RULE_FIXED) {
		view->actual_min_width = view->width;
		return;
	}


	float content_width = 0;
	float content_min_width = 0; 

	View *subview= first_shown(view);
	int child_count;
	const ViewClass *view_class = view_get_class(view);
	Size view_size = view_class->fitting_size ? view_class->fitting_size(view, FLT_MAX, FLT_MAX) : (Size){-1, -1};
	if (view_size.width >= 0) {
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
					subview = next_shown(subview);
				}
				float spacing_width =  ((float)(child_count - 1) * view->spacing);
				content_width += spacing_width;
				content_min_width += spacing_width;
				break;
			case AXIS_VERTICAL:
				while (subview) {
					content_width = maxf(subview->width, content_width);
					content_min_width = maxf(subview->actual_min_width, content_min_width);
					subview = next_shown(subview);
				}
				break;
		}
	} 
	
	// if it's a label, it needs to have a min width.
	// NEW: to expand view's capbility, I add this min width function to each view.
	if (view_class->get_min_width) {
		float own = view_class->get_min_width(view);
		if (own >= 0) content_min_width = own;
	}
	const EdgeInset insets = view_get_content_insets(view);
	float padding_horizontal = insets.left + insets.right;
	content_width += padding_horizontal;
	content_min_width += padding_horizontal;
	view->actual_min_width = maxf(view->min_width, content_min_width);
	view->width = maxf(view->actual_min_width, content_width);
	if (view->max_width> 0) {
		view->width = minf(view->width, view->max_width);
		view->actual_min_width = minf(view->max_width, view->actual_min_width);
	}
	view->internal.layout.fit_width = view->width;
}

void view_grow_shrink_width(View *view) {
	if (view == NULL || keeps_width(view)) { return; }
	// 自己没有标记，但是宽度改变了，从适合内容的宽度重新分配。
	for (View *child = is_clean(view) ? first_shown(view) : NULL; child; child = next_shown(child))
		restore_fit_width(child);

	layout_subviews(view, LAYOUT_WIDTH);
	View *subv = first_shown(view);
	while (subv) {
		view_grow_shrink_width(subv);
		subv = next_shown(subv);
	}
}

static void measure_height(View *view);

void view_fit_height(View *view) {
	if (view == NULL) { return; }
	if (keeps_width(view)) {
		restore_fit_height(view);
		return;
	}
	measure_height(view);
	view->internal.layout.fit_height = view->height;
}

static void measure_height(View *view) {
	// from bottom to top;
	View *subv =  first_shown(view);
	while (subv) {
		view_fit_height(subv);
		subv = next_shown(subv);
	}
	
	if (view->sizing_rule_vertical == SIZING_RULE_FIXED) {
		view->actual_min_height = view->height; // 固定高度跳过测量，需要按宽度换行的内容在 LAYOUT_HEIGHT 中处理
		return;
	} 
	// calculate view's content height and min content height
	float content_height = 0;
	float content_min_height = 0;
	const ViewClass *view_class = view_get_class(view);
	const EdgeInset insets = view_get_content_insets(view);
	Size fitting_size = {-1, -1};
	if (view_class->fitting_size) fitting_size = view_class->fitting_size(view, maxf(0, view->width - insets.left - insets.right), FLT_MAX);
	if (fitting_size.height >= 0) {
			content_height = fitting_size.height;
			content_min_height = fitting_size.height;
	} else {
		switch (view->axis) {
			case AXIS_HORIZONTAL:
				// horizontal layout 
				{
					View *current = first_shown(view);
					while (current) {
						content_height = maxf(current->height, content_height);
						content_min_height = maxf(current->actual_min_height, content_min_height);
						current = next_shown(current);
					}
					break;
				}
			case AXIS_VERTICAL:
				// vertical layout
				{
					View *current = first_shown(view);
					int child_count = 0;
					while (current) {
						content_height += current->height;
						content_min_height += current->actual_min_height;
						current = next_shown(current);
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
	if (view_class->get_min_height) {
		float own = view_class->get_min_height(view);
		if (own >= 0) content_min_height = own;
	}
	content_height += insets.top + insets.bottom;
	content_min_height += insets.top + insets.bottom;

	view->actual_min_height= maxf(content_min_height, view->min_height);
	view->height = maxf(content_height, view->actual_min_height);

	if (view->max_height > 0) {
		view->height = minf(view->height, view->max_height);
		view->actual_min_height = minf(view->max_height, view->actual_min_height);
	}
}

void view_grow_shrink_height(View *view) {
	if (keeps_size(view)) { return; }
	// 只有高度改变时，子视图还没有恢复为适合内容的高度。
	for (View *child = keeps_width(view) ? first_shown(view) : NULL; child; child = next_shown(child))
		restore_fit_height(child);

	layout_subviews(view, LAYOUT_HEIGHT);
	View *subv = first_shown(view);
	while (subv) {
		view_grow_shrink_height(subv);
		subv = next_shown(subv);
	}
}

void view_align_view(View *view) {
	if (view == NULL) { return; }
	if (view->parent == NULL) {
		view->x = 0; 
		view->y = 0;
	}
	if (keeps_size(view) && view->x == view->internal.layout.x && view->y == view->internal.layout.y) { return; }
	layout_subviews(view, LAYOUT_POSITION);
	LayoutCache *layout = &view->internal.layout;
	layout->x = view->x;
	layout->y = view->y;
	layout->width = view->width;
	layout->height = view->height;
	layout->valid = true;
	// 固定的高度也会被 max_height 压缩，父视图下次需要按压缩后的高度重新计算。
	if (view->sizing_rule_vertical == SIZING_RULE_FIXED && view->height != layout->fit_height) view_set_needs_layout(view->parent);
	View *subv = first_shown(view);
	while (subv) {
		view_align_view(subv);
		subv = next_shown(subv);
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

	// 7. 盖在上面的内容占满整个视图
	for (View *child = view->first_child; child; child = child->next_sibling) {
		if (child->floating && !child->hidden) view_layout_in(child, (SDL_FRect){view->x, view->y, view->width, view->height});
	}
}

void view_layout_in(View *view, SDL_FRect frame) {
	view_fit_width(view);
	view->width = frame.w;
	view_grow_shrink_width(view);
	view_fit_height(view);
	if (frame.h >= 0) view->height = frame.h;
	view_grow_shrink_height(view);
	view->x = frame.x;
	view->y = frame.y;
	view_align_view(view);
}

bool view_layout_if_needed(View *root) {
	if (!root) return false;
	// 最外层的大小一般跟随窗口，直接修改时也能发现。
	const LayoutCache *layout = &root->internal.layout;
	if (layout->valid && root->width == layout->width && root->height == layout->height) return false;
	root->internal.layout.valid = false;
	reuses_layout = true;
	view_layout(root);
	reuses_layout = false;
	return true;
}

// 依次保存每个视图的位置和大小。count 为已经保存的个数。
static bool save_frames(const View *view, SDL_FRect **frames, int *count, int *capacity) {
	if (*count == *capacity) {
		int next = SDL_max(64, *capacity * 2);
		SDL_FRect *grown = SDL_realloc(*frames, (size_t)next * sizeof **frames);
		if (!grown) return false;
		*frames = grown;
		*capacity = next;
	}
	(*frames)[(*count)++] = (SDL_FRect){view->x, view->y, view->width, view->height};
	for (const View *child = view->first_child; child; child = child->next_sibling) {
		if (!save_frames(child, frames, count, capacity)) return false;
	}
	return true;
}

// 先找最里面的大小不同的视图，它最可能是漏掉的那一个。moves 为真时只要位置不同也算。
static View *find_changed(View *view, const SDL_FRect *frames, int count, int *index, bool moves) {
	const SDL_FRect *frame = *index < count ? &frames[*index] : NULL;
	++*index;
	for (View *child = view->first_child; child; child = child->next_sibling) {
		View *found = find_changed(child, frames, count, index, moves);
		if (found) return found;
	}
	if (!frame || frame->w != view->width || frame->h != view->height) return view;
	return moves && (frame->x != view->x || frame->y != view->y) ? view : NULL;
}

View *view_find_stale_layout(View *root) {
	SDL_FRect *frames = NULL;
	int count = 0, capacity = 0, index = 0;
	View *found = NULL;
	if (root && save_frames(root, &frames, &count, &capacity)) {
		view_layout(root);
		found = find_changed(root, frames, count, &index, false);
		index = 0;
		if (!found) found = find_changed(root, frames, count, &index, true);
	}
	SDL_free(frames);
	return found;
}
