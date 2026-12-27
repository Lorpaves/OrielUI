#pragma once
#include "test_label_min_width.h"
#include "test_view_fit_height.h"
#include "test_view_grow_shrink_width.h"
#include "test_view_grow_shrink_height.h"
#include "test_view_align.h"
#include "test_view_layout.h"
#include "test_view_draw.h"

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
	test_view_draw();
	test_view_draw_content();
	test_view_clip_to_bounds();
	test_view_opacity();
	test_scroll_layout();
	test_scroll_bounce();
	test_scroll_smoothness();
	test_scroll_nested();
	test_scroll_bar();
	test_image_layout();
	test_font_sizes();
	test_image_formats();
	test_image_orientation();
	test_image_animation();
	test_emoji_sequences();
}
