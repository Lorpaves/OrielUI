#pragma once
#include "test_label_min_width.h"
#include "test_view_fit_height.h"
#include "test_view_grow_shrink_width.h"
#include "test_view_grow_shrink_height.h"
#include "test_view_align.h"
#include "test_view_layout.h"
#include "test_view_draw.h"
#include "test_animation.h"

void test(){
	test_horizontal_grow_width();
	test_shrink_basic();
	test_shrink_hit_min_limit();
	test_shrink_padding_and_spacing();
	test_shrink_vertical_container();
	test_shrink_all_locked();
	run_wrap_text_tests();

	test_label_min_width();
	test_view_fit_height();
	run_grow_shrink_height_tests();
	test_view_align();
	test_view_layout();
	test_view_tree();
	test_view_draw();
	test_view_draw_content();
	test_view_clip_to_bounds();
	test_view_gradient();
	test_view_transform();
	test_view_opacity();
	test_scroll_layout();
	test_scroll_bounce();
	test_scroll_smoothness();
	test_scroll_nested();
	test_scroll_transform();
	test_scroll_bar();
	test_button_click();
	test_button_in_scroll();
	test_button_draw();
	test_focus_order();
	test_button_keys();
	test_focus_ring();
	test_focus_scroll();
	test_text_field_keys();
	test_text_field_edit();
	test_text_field_composition();
	test_text_field_pointer();
	test_text_field_caret();
	test_image_layout();
	test_font_sizes();
	test_image_formats();
	test_image_orientation();
	test_image_animation();
	test_emoji_sequences();
	test_line_break();
	test_label_wrapping();
	test_attributed_text();
	test_markdown();
	test_attributed_label();
	test_animation_curves();
	test_animation_values();
	test_animation_layout();
	test_animation_retarget();
	test_animation_transition();
	test_animation_first_display();
	test_implicit_animation();
	test_animation_gradient();
	test_animation_font_size();
	test_animation_image();
	test_bidi();
	test_languages();
}
