#pragma once
#include <stdio.h>
#include "View/View.h"
char *MIDDLE = "├";

char *HEAD   = "└";
char *V_BAR  = "│";
char *H_BAR  = "─";

void print_subviews(View *view, int indent) {
	if (view == NULL) { return; }
 	View *current = view;

	while (current != NULL) {
		for (int i = indent-4; i > 0; i--) {
			if (i % 4 == 0) {
				// check each parent view has a sibling, if has we need to add a vertical bar to the indent start and rest of output need to be a blankspace.
				int parent_depth = i / 4;
				View *parent = current;
				for (int j = 0; j < parent_depth; j++) {
					parent = parent->parent;
				}
				if (parent != NULL && parent->next_sibling != NULL) {
					printf("%s", V_BAR);
				} else {
					printf(" ");
				}
			}
			printf(" ");
		}

		if (indent > 0) {
			for (int i = 0; i < 4; i++) {
				if (i == 0) {
					if (current->next_sibling != NULL) {
						printf("%s", MIDDLE);
					} else {
						printf("%s", HEAD);
					}
				} else {
					printf("%s", H_BAR);
				}
			}
		}
		printf("View (x: %.2f, y: %.2f, width: %.2f, height: %.2f, min width: %.2f, actual min width: %.2f)\n",
		       current->x, current->y, current->width, current->height, current->min_width, current->actual_min_width);
		if (current->first_child != NULL) {
			print_subviews(current->first_child, indent + 4);
		}
		current = current->next_sibling;
	}

}

View *init_root_view() {
    View *root_view = view_create();

    // 1. 顶部菜单栏 (MenuBar)
    View *menu_bar = view_create();

        View *file_menu = view_create();
            View *file_new = view_create();
                View *file_new_proj = view_create();
                View *file_new_file = view_create();
                view_add_subview(file_new, file_new_proj);
                view_release(file_new_proj);
                view_add_subview(file_new, file_new_file);
                view_release(file_new_file);
            View *file_open = view_create();
            View *file_export = view_create();
                View *export_pdf = view_create();
                View *export_png = view_create();
                View *export_svg = view_create();
                view_add_subview(file_export, export_pdf);
                view_release(export_pdf);
                view_add_subview(file_export, export_png);
                view_release(export_png);
                view_add_subview(file_export, export_svg);
                view_release(export_svg);
            View *file_quit = view_create();
            view_add_subview(file_menu, file_new);
            view_release(file_new);
            view_add_subview(file_menu, file_open);
            view_release(file_open);
            view_add_subview(file_menu, file_export);
            view_release(file_export);
            view_add_subview(file_menu, file_quit);
            view_release(file_quit);

        View *edit_menu = view_create();
            View *edit_undo = view_create();
            View *edit_redo = view_create();
            View *edit_find = view_create();
                View *find_file = view_create();
                View *find_proj = view_create();
                view_add_subview(edit_find, find_file);
                view_release(find_file);
                view_add_subview(edit_find, find_proj);
                view_release(find_proj);
            view_add_subview(edit_menu, edit_undo);
            view_release(edit_undo);
            view_add_subview(edit_menu, edit_redo);
            view_release(edit_redo);
            view_add_subview(edit_menu, edit_find);
            view_release(edit_find);

        view_add_subview(menu_bar, file_menu);
        view_release(file_menu);
        view_add_subview(menu_bar, edit_menu);
        view_release(edit_menu);

    // 2. 中间主工作区 (Workspace)
    View *workspace = view_create();

        // 左侧边栏
        View *sidebar = view_create();
            View *explorer = view_create();
                View *dir_src = view_create();
                    View *f_main = view_create();
                    View *f_view_c = view_create();
                    View *f_view_h = view_create();
                    view_add_subview(dir_src, f_main);
                    view_release(f_main);
                    view_add_subview(dir_src, f_view_c);
                    view_release(f_view_c);
                    view_add_subview(dir_src, f_view_h);
                    view_release(f_view_h);
                View *dir_assets = view_create();
                    View *f_icon = view_create();
                    view_add_subview(dir_assets, f_icon);
                    view_release(f_icon);
                view_add_subview(explorer, dir_src);
                view_release(dir_src);
                view_add_subview(explorer, dir_assets);
                view_release(dir_assets);
            View *search_panel = view_create();
            view_add_subview(sidebar, explorer);
            view_release(explorer);
            view_add_subview(sidebar, search_panel);
            view_release(search_panel);

        // 中间编辑器 + 底部终端
        View *editor_area = view_create();
            View *tab_bar = view_create();
                View *tab_1 = view_create();
                View *tab_2 = view_create();
                view_add_subview(tab_bar, tab_1);
                view_release(tab_1);
                view_add_subview(tab_bar, tab_2);
                view_release(tab_2);

            View *code_editor = view_create();
                View *line_nums = view_create();
                View *text_buf = view_create();
                View *scrollbar = view_create();
                view_add_subview(code_editor, line_nums);
                view_release(line_nums);
                view_add_subview(code_editor, text_buf);
                view_release(text_buf);
                view_add_subview(code_editor, scrollbar);
                view_release(scrollbar);

            View *terminal = view_create();
                View *term_zsh = view_create();
                view_add_subview(terminal, term_zsh);
                view_release(term_zsh);

            view_add_subview(editor_area, tab_bar);
            view_release(tab_bar);
            view_add_subview(editor_area, code_editor);
            view_release(code_editor);
            view_add_subview(editor_area, terminal);
            view_release(terminal);

        // 右侧属性面板
        View *inspector = view_create();
            View *props = view_create();
                View *prop_pos = view_create();
                View *prop_size = view_create();
                View *prop_color = view_create();
                view_add_subview(props, prop_pos);
                view_release(prop_pos);
                view_add_subview(props, prop_size);
                view_release(prop_size);
                view_add_subview(props, prop_color);
                view_release(prop_color);
            view_add_subview(inspector, props);
            view_release(props);

        view_add_subview(workspace, sidebar);
        view_release(sidebar);
        view_add_subview(workspace, editor_area);
        view_release(editor_area);
        view_add_subview(workspace, inspector);
        view_release(inspector);

    // 3. 底部状态栏 (StatusBar)
    View *status_bar = view_create();
        View *sb_branch = view_create();
        View *sb_encoding = view_create();
        View *sb_cursor = view_create();
        view_add_subview(status_bar, sb_branch);
        view_release(sb_branch);
        view_add_subview(status_bar, sb_encoding);
        view_release(sb_encoding);
        view_add_subview(status_bar, sb_cursor);
        view_release(sb_cursor);

    // 挂到根节点
    view_add_subview(root_view, menu_bar);
    view_release(menu_bar);
    view_add_subview(root_view, workspace);
    view_release(workspace);
    view_add_subview(root_view, status_bar);
    view_release(status_bar);

		return root_view;
}

