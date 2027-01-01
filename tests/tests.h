#pragma once
#include "test_label_min_width.h"
#include "test_view_fit_height.h"
#include "test_view_grow_shrink_width.h"
#include "test_view_grow_shrink_height.h"
#include "test_view_align.h"
#include "test_view_layout.h"
#include "test_view_draw.h"
#include "test_animation.h"
#include "test_view_incremental.h"
#include "test_table_view.h"
#include "test_shape.h"
#include "test_effect.h"
#include "test_menu.h"
#include "test_pointer.h"
#include "test_grid_view.h"
#include "test_view_class.h"
#include "test_math.h"
#include "test_mask.h"
#include "test_filter.h"
#include "test_transform.h"
#include "test_wide_color.h"
#include "test_capture.h"
#include "test_window_backdrop.h"
#include "test_dragging.h"
#include "test_reorder.h"
#include "test_gestures.h"
#include "test_magnification.h"
#include "test_shortcut.h"
#include "test_system_menu.h"
#include "test_tool_tip.h"
#include "test_touch_screen.h"
#include "test_windows.h"
#include "test_toggles.h"
#include "test_slider.h"
#include "test_buttons.h"
#include "test_fields.h"
#include "test_ownership.h"
#include "test_containers.h"
#include "test_popover.h"
#include "test_dates.h"
#include "test_colors.h"
#include "test_tables.h"
#include "test_text_view.h"
#include "Platform/Hyphenation.h"
#include "test_rich_text.h"
#include "test_scroll_keys.h"
#include "test_text_formats.h"
#include "test_text_justify.h"
#include "test_text_drag.h"
#include "test_nested_tables.h"
#include "test_column_resize.h"
#include "test_find_bar.h"
#include "test_spelling.h"
#include "test_text_menu.h"
#include "test_text_rtl.h"
#include "test_substitutions.h"
#include "test_clock_view.h"
#include "test_color_pages.h"
#include "test_dialogs.h"
#include "test_toolbar.h"
#include "test_accessibility.h"
#include "test_small_controls.h"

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
	test_view_references();
	test_view_properties();
	test_incremental_layout();
	test_incremental_layout_random();
	test_draw_culling();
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
	test_legacy_scroll_bar();
	test_button_click();
	test_table_reuse();
	test_table_matches_scroll_view();
	test_table_reload();
	test_table_select();
	test_table_focus();
	test_table_animation();
	test_table_automatic_height();
	test_table_change_rows();
	test_table_expand_row();
	test_table_change_random();
	test_table_headers();
	test_table_multiple_selection();
	test_path_fill();
	test_path_stroke();
	test_path_svg();
	test_shape();
	test_shape_animation();
	test_gradient_mesh();
	test_shape_gradient_animation();
	test_shadow_blur();
	test_content_shadow();
	test_path_contains();
	test_clip_path_events();
	test_conic_animation();
	test_glass();
	test_overlay_events();
	test_hidden();
	test_glass_values();
	test_glass_tint();
	test_glass_content_color();
	test_glass_button();
	test_dynamic_color();
	test_menu_pointer();
	test_menu_keyboard();
	test_menu_submenu();
	test_menu_scroll();
	test_menu_blocks_scroll();
	test_menu_lookup();
	test_menu_controls();
	test_view_click();
	test_view_click_in_table();
	test_view_hover();
	test_view_hover_scroll();
	test_responder_touches();
	test_responder_keys();
	test_grid_layout();
	test_grid_layout_estimated();
	test_grid_reuse();
	test_grid_sections();
	test_grid_self_sizing();
	test_grid_orthogonal();
	test_grid_select();
	test_grid_animation();
	test_grid_random();
	test_appearance();
	test_image_slices();
	test_image_bubble();
	test_inner_shadow();
	test_blend_mode();
	test_glass_effect_view();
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
	test_chinese_weights();
	test_image_formats();
	test_image_orientation();
	test_image_animation();
	test_emoji_sequences();
	test_line_break();
	test_label_wrapping();
	test_attributed_text();
	test_markdown();
	test_attributed_label();
	test_text_attachment();
	test_attachment_layout();
	test_attachment_sizing();
	test_attachment_click();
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
	test_animation_attachment();
	test_bidi();
	test_languages();
	test_view_class();
	test_fixed_height_wraps();
	test_bounds_origin();
	test_scroll_wheel();
	test_scroll_two_lists();
	test_half_float();
	test_edge_fade();
	test_edge_fade_headers();
	test_mask_animation();
	test_mask_bounds();
	test_filter_matrix();
	test_filter_draw();
	test_filter_animation();
	test_transform_matrix();
	test_view_translation();
	test_view_anchor();
	test_view_perspective();
	test_transform_animation();
	test_display_p3();
	test_wide_drawing();
	test_wide_image();
	test_capture_pixels();
	test_capture_state();
	test_capture_table();
	test_capture_effects();
	test_capture_glass();
	test_capture_glass_rim();
	test_window_backdrop();
	test_window_backdrop_pixels();
	test_drag_local();
	test_drag_preview();
	test_drag_destroy();
	test_drag_external();
	test_drag_autoscroll();
	test_reorder_paths();
	test_table_sort();
	test_table_sort_rows();
	test_table_drop();
	test_grid_sort();
	test_grid_sort_sizes();
	test_press_gesture();
	test_press_in_table();
	test_touchpad_gestures();
	test_magnify_gesture();
	test_magnify_position();
	test_magnify_drawing();
	test_huge_text();
	test_shortcut_matching();
	test_shortcut_order();
	test_standard_menus();
	test_system_menu();
	test_command_routing();
	test_edit_menu();
	test_key_release();
	test_scroll_keys();
	test_pan_velocity();
	test_tap_failure();
	test_other_buttons();
	test_first_mouse();
	test_cursor_update();
	test_view_state();
	test_tool_tip();
	test_event_monitor();
	test_context_menu_key();
	test_custom_cursor();
	test_finger_tap();
	test_finger_scroll();
	test_finger_bounce();
	test_finger_priority();
	test_finger_menu();
	test_finger_pinch();
	test_finger_controls();
	test_text_field_return();
	test_window_roots();
	test_drag_between_windows();
	test_window_objects();
	test_window_end_editing();
	test_utility_panel();
	test_application_run();
	test_control_colors();
	test_control_text();
	test_button_action();
	test_check_box();
	test_check_box_draw();
	test_toggle_pixels();
	test_radio_groups();
	test_switch();
	test_switch_draw();
	test_control_accessibility();
	test_window_state_redraw();
	test_slider_drag();
	test_slider_values();
	test_slider_draw();
	test_progress_bar();
	test_progress_circle();
	test_range_accessibility();
	test_button_sizes();
	test_button_colors();
	test_label_color();
	test_pop_up_button();
	test_pull_down_button();
	test_segmented_control();
	test_segmented_draw();
	test_button_accessibility();
	test_stepper();
	test_stepper_destroy();
	test_stepper_draw();
	test_owned_control_strings();
	test_field_symbols();
	test_text_field_sizes();
	test_secure_text_field();
	test_search_field();
	test_search_recents();
	test_combo_box();
	test_combo_box_list();
	test_combo_box_typing();
	test_combo_box_window();
	test_menu_context();
	test_menu_ownership();
	test_gesture_context();
	test_monitor_context();
	test_animation_context();
	test_owned_values();
	test_associated_objects();
	test_copied_identifiers();
	test_copied_layout();
	test_perform_on_main_thread();
	test_setters_mark_changes();
	test_color_capacity();
	test_box();
	test_disclosure();
	test_split_view_sizes();
	test_split_view_drag();
	test_split_view_collapse();
	test_tab_view();
	test_tab_view_layout();
	test_split_view_draw();
	test_container_pixels();
	test_container_focus();
	test_container_accessibility();
	test_popover_position();
	test_popover_closing();
	test_popover_interruption();
	test_popover_reduced_motion();
	test_popover_focus();
	test_popover_window();
	test_date_math();
	test_date_formats();
	test_date_typing();
	test_calendar();
	test_date_calendar();
	test_color_grid();
	test_color_picker();
	test_color_well();
	test_color_panel();
	test_column_table_layout();
	test_column_table_bars();
	test_column_table_header();
	test_outline_view();
	test_outline_random();
	test_text_storage();
	test_text_view_editing();
	test_text_view_keys();
	test_text_view_pointer();
	test_text_view_composition();
	test_text_view_scrolling();
	test_attributed_editing();
	test_layout_manager();
	test_hyphenation();
	test_justified_text();
	test_content_source();
	test_background_layout();
	test_table_layout();
	test_table_editing();
	test_table_random();
	test_html_import();
	test_rtf_import();
	test_format_round_trip();
	test_format_random();
	test_rich_paste();
	test_text_drag();
	test_nested_table_layout();
	test_nested_table_editing();
	test_nested_table_formats();
	test_nested_table_paste();
	test_column_resize();
	test_text_search();
	test_text_search_tokens();
	test_find_bar_tokens();
	test_find_bar();
	test_spelling();
	test_spelling_random();
	test_text_menu();
	test_right_to_left();
	test_substitutions();
	test_clock_view();
	test_date_first_mouse();
	test_color_pencils();
	test_color_palettes();
	test_color_image();
	test_color_favorites();
	test_color_picker_modes();
	test_dialogs();
	test_file_panel();
	test_toolbar();
	test_toolbar_window();
	test_accessibility();
	test_level_indicator();
	test_path_control();
	test_browser_view();
	test_token_field();
	test_text_view_styles();
	test_text_view_lists();
	test_text_view_multiple();
	test_text_view_attachments();
}
