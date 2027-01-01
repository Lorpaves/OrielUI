#include <stdio.h>
#include "control_demo.h"
#include "render_demo.h"
#include "window_demo.h"
#include "../tests/tests.h"

View *root_view;



int main(int argc, char **argv) {
	if (argc > 1 && SDL_strcmp(argv[1], "--render") == 0)
		return render_demo(argc > 2 ? DEMO_IMAGE : DEMO_CARD, argc > 2 ? argv[2] : NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--scroll") == 0) return render_demo(DEMO_LIST, NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--input") == 0) return render_demo(DEMO_FORM, NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--text") == 0) return render_demo(DEMO_TEXT, NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--animate") == 0) return render_demo(DEMO_ANIMATION, NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--table") == 0) return render_demo(DEMO_TABLE, NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--shape") == 0) return render_demo(DEMO_SHAPE, NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--effect") == 0) return render_demo(DEMO_EFFECT, NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--glass") == 0) return render_demo(DEMO_GLASS, NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--review") == 0) return render_demo(DEMO_REVIEW, argc > 2 ? argv[2] : NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--controls") == 0) return control_demo_run(argc > 2 ? argv[2] : NULL);
	if (argc > 1 && SDL_strcmp(argv[1], "--windows") == 0) return window_demo_run();
	setvbuf(stdout, NULL, _IONBF, 0); // 中途停止时也能看到进行到哪一项
	test();
	// root_view = init_root_view();
	// root_view = view_create();
	// root_view->axis = AXIS_HORIZONTAL;
	//
	// printf("Axis: %d\n", root_view->axis);
	//
	// View *window_submenu_open = view_create();
	// window_submenu_open->axis = AXIS_HORIZONTAL;
	//
	// Button *open_image = button_init("➕");
	// Label *open_title = label_create("Open Window...");
	// view_add_subview(window_submenu_open, image_as_view(open_image));
	// view_add_subview(window_submenu_open, label_as_view(open_title));
	//
	// view_add_subview(root_view, window_submenu_open);


	// View *file_menu = view_create();
	// View *file_submenu_add = view_create();
	// View *file_submenu_export = view_create();
	// view_add_subview(file_menu, file_submenu_add);
	// view_add_subview(file_menu, file_submenu_export);
	//
	// View *window_menu = view_create();
	// View *window_submenu_open = view_create();
	// Button *open_image = button_init("➕");
	// Label *open_title = label_create("Open Window...");
	// view_add_subview(window_submenu_open, image_as_view(open_image));
	// view_add_subview(window_submenu_open, label_as_view(open_title));
	// View *window_submenu_close = view_create();
	// view_add_subview(window_menu, window_submenu_open);
	// view_add_subview(window_menu, window_submenu_close);
	//
	//
	// view_add_subview(root_view, file_menu);
	// view_add_subview(root_view, window_menu);
	//
	//

	// view_layout(root_view);
	// print_subviews(root_view, 0);
	// printf("-------------------------------------\n");
	// print_subviews(root_view, 0);
	// printf("-------------------------------------\n");
	// view_remove_from_superview(window_submenu_open);
	// print_subviews(root_view, 0);
	// printf("-------------------------------------\n");
	// view_insert_subview_left(file_menu, window_submenu_open, file_submenu_export);
	// print_subviews(root_view, 0);
	// printf("-------------------------------------\n");
	// view_remove_from_superview(file_submenu_export);

	// root_view->axis = AXIS_VERTICAL;
	// window_submenu_open->axis = AXIS_VERTICAL;
	//
	// view_layout(root_view);
	// print_subviews(root_view, 0);
}

