#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "View/View.h"
#include "Controls/Label.h"
#include "Text/Font.h"

// ============================================================
// 通用辅助函数（不用宏）
// ============================================================
static void assert_float_eq(float actual, float expected, const char *label) {
    if (fabsf(actual - expected) > 0.02f) {
        fprintf(stderr, "FAIL [%s]: actual = %.3f, expected = %.3f\n",
                label, actual, expected);
        assert(0);
    }
}


static void set_padding_all(View *v, float p) {
    v->padding.left = p;
    v->padding.right = p;
    v->padding.top = p;
    v->padding.bottom = p;
}


// ============================================================
// Test 1: 经典 App 壳布局（Header + Sidebar + Main + Footer）
// ============================================================
static void test_e2e_app_shell(void) {
    View root = {0};
    root.axis = AXIS_VERTICAL;
    root.sizing_rule_horizontal = SIZING_RULE_FIXED;
    root.sizing_rule_vertical = SIZING_RULE_FIXED;
    root.width = 800;
    root.height = 600;
    set_padding_all(&root, 10);
    root.spacing = 10;

    // --- Header (780 x 50) ---
    View header = {0};
    header.axis = AXIS_HORIZONTAL;
    header.sizing_rule_horizontal = SIZING_RULE_GROW;
    header.sizing_rule_vertical = SIZING_RULE_FIXED;
    header.height = 50;
    header.padding.left = 10;
    header.padding.right = 10;
    header.padding.top = 5;
    header.padding.bottom = 5;
    header.spacing = 10;
    header.alignment_y = 0.5f;

    View logo = {0};
    logo.sizing_rule_horizontal = SIZING_RULE_FIXED;
    logo.sizing_rule_vertical = SIZING_RULE_FIXED;
    logo.width = 100;
    logo.height = 30;

    View spacer = {0};
    spacer.sizing_rule_horizontal = SIZING_RULE_GROW;
    spacer.sizing_rule_vertical = SIZING_RULE_FIXED;
    spacer.height = 10;

    View btn = {0};
    btn.sizing_rule_horizontal = SIZING_RULE_FIXED;
    btn.sizing_rule_vertical = SIZING_RULE_FIXED;
    btn.width = 80;
    btn.height = 30;

    view_add_subview(&header, &logo);
    view_add_subview(&header, &spacer);
    view_add_subview(&header, &btn);

    // --- Body (780 x 470) ---
    View body = {0};
    body.axis = AXIS_HORIZONTAL;
    body.sizing_rule_horizontal = SIZING_RULE_GROW;
    body.sizing_rule_vertical = SIZING_RULE_GROW;
    body.spacing = 10;

    View sidebar = {0};
    sidebar.axis = AXIS_VERTICAL;
    sidebar.sizing_rule_horizontal = SIZING_RULE_FIXED;
    sidebar.sizing_rule_vertical = SIZING_RULE_GROW;
    sidebar.width = 200;
    set_padding_all(&sidebar, 10);
    sidebar.spacing = 10;
    sidebar.alignment_x = 0.5f;

    View item1 = {0};
    item1.sizing_rule_horizontal = SIZING_RULE_FIXED;
    item1.sizing_rule_vertical = SIZING_RULE_FIXED;
    item1.width = 120;
    item1.height = 40;

    View item2 = {0};
    item2.sizing_rule_horizontal = SIZING_RULE_GROW;
    item2.sizing_rule_vertical = SIZING_RULE_FIXED;
    item2.height = 40;

    view_add_subview(&sidebar, &item1);
    view_add_subview(&sidebar, &item2);

    View main_area = {0};
    main_area.axis = AXIS_VERTICAL;
    main_area.sizing_rule_horizontal = SIZING_RULE_GROW;
    main_area.sizing_rule_vertical = SIZING_RULE_GROW;
    set_padding_all(&main_area, 20);
    main_area.spacing = 15;
    main_area.alignment_x = 0.5f;
    main_area.alignment_y = 0.5f;

    View card = {0};
    card.sizing_rule_horizontal = SIZING_RULE_FIXED;
    card.sizing_rule_vertical = SIZING_RULE_FIXED;
    card.width = 300;
    card.height = 200;

    view_add_subview(&main_area, &card);
    view_add_subview(&body, &sidebar);
    view_add_subview(&body, &main_area);

    // --- Footer (780 x 40) ---
    View footer = {0};
    footer.axis = AXIS_HORIZONTAL;
    footer.sizing_rule_horizontal = SIZING_RULE_GROW;
    footer.sizing_rule_vertical = SIZING_RULE_FIXED;
    footer.height = 40;
    set_padding_all(&footer, 10);
    footer.alignment_x = 1.0f;
    footer.alignment_y = 0.5f;

    View status = {0};
    status.sizing_rule_horizontal = SIZING_RULE_FIXED;
    status.sizing_rule_vertical = SIZING_RULE_FIXED;
    status.width = 150;
    status.height = 20;

    view_add_subview(&footer, &status);

    view_add_subview(&root, &header);
    view_add_subview(&root, &body);
    view_add_subview(&root, &footer);

    view_layout(&root);

    assert_float_eq(header.width, 780.0f, "shell header.w");
    assert_float_eq(header.height, 50.0f, "shell header.h");
    assert_float_eq(header.x, 10.0f, "shell header.x");
    assert_float_eq(header.y, 10.0f, "shell header.y");

    assert_float_eq(logo.x, 20.0f, "shell logo.x");
    assert_float_eq(logo.y, 20.0f, "shell logo.y");
    assert_float_eq(spacer.width, 560.0f, "shell spacer.w");
    assert_float_eq(spacer.x, 130.0f, "shell spacer.x");
    assert_float_eq(spacer.y, 30.0f, "shell spacer.y");
    assert_float_eq(btn.x, 700.0f, "shell btn.x");
    assert_float_eq(btn.y, 20.0f, "shell btn.y");

    assert_float_eq(body.width, 780.0f, "shell body.w");
    assert_float_eq(body.height, 470.0f, "shell body.h");
    assert_float_eq(body.x, 10.0f, "shell body.x");
    assert_float_eq(body.y, 70.0f, "shell body.y");

    assert_float_eq(sidebar.width, 200.0f, "shell sidebar.w");
    assert_float_eq(sidebar.height, 470.0f, "shell sidebar.h");
    assert_float_eq(item1.x, 50.0f, "shell item1.x");
    assert_float_eq(item1.y, 80.0f, "shell item1.y");
    assert_float_eq(item2.width, 180.0f, "shell item2.w");
    assert_float_eq(item2.x, 20.0f, "shell item2.x");
    assert_float_eq(item2.y, 130.0f, "shell item2.y");

    assert_float_eq(main_area.width, 570.0f, "shell main.w");
    assert_float_eq(main_area.height, 470.0f, "shell main.h");
    assert_float_eq(main_area.x, 220.0f, "shell main.x");
    assert_float_eq(card.x, 355.0f, "shell card.x");
    assert_float_eq(card.y, 205.0f, "shell card.y");

    assert_float_eq(footer.x, 10.0f, "shell footer.x");
    assert_float_eq(footer.y, 550.0f, "shell footer.y");
    assert_float_eq(status.x, 630.0f, "shell status.x");
    assert_float_eq(status.y, 560.0f, "shell status.y");

    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 2: 右键菜单（纯 FIT 自底向上包裹 + 较窄行反向 GROW 齐平）
// ============================================================
static void test_e2e_context_menu_fit_and_grow(void) {
    View menu = {0};
    menu.axis = AXIS_VERTICAL;
    menu.sizing_rule_horizontal = SIZING_RULE_FIT;
    menu.sizing_rule_vertical = SIZING_RULE_FIT;
    set_padding_all(&menu, 8);
    menu.spacing = 4;

    View row1 = {0};
    row1.axis = AXIS_HORIZONTAL;
    row1.sizing_rule_horizontal = SIZING_RULE_GROW;
    row1.sizing_rule_vertical = SIZING_RULE_FIT;
    set_padding_all(&row1, 4);
    row1.spacing = 8;
    row1.alignment_y = 0.5f;

    View icon1 = {0};
    icon1.sizing_rule_horizontal = SIZING_RULE_FIXED;
    icon1.sizing_rule_vertical = SIZING_RULE_FIXED;
    icon1.width = 16;
    icon1.height = 16;

    View label1 = {0};
    label1.sizing_rule_horizontal = SIZING_RULE_FIXED;
    label1.sizing_rule_vertical = SIZING_RULE_FIXED;
    label1.width = 60;
    label1.height = 20;

    view_add_subview(&row1, &icon1);
    view_add_subview(&row1, &label1);

    View row2 = {0};
    row2.axis = AXIS_HORIZONTAL;
    row2.sizing_rule_horizontal = SIZING_RULE_GROW;
    row2.sizing_rule_vertical = SIZING_RULE_FIT;
    set_padding_all(&row2, 4);
    row2.spacing = 8;
    row2.alignment_y = 0.5f;

    View icon2 = {0};
    icon2.sizing_rule_horizontal = SIZING_RULE_FIXED;
    icon2.sizing_rule_vertical = SIZING_RULE_FIXED;
    icon2.width = 16;
    icon2.height = 16;

    View label2 = {0};
    label2.sizing_rule_horizontal = SIZING_RULE_FIXED;
    label2.sizing_rule_vertical = SIZING_RULE_FIXED;
    label2.width = 100;
    label2.height = 20;

    view_add_subview(&row2, &icon2);
    view_add_subview(&row2, &label2);

    view_add_subview(&menu, &row1);
    view_add_subview(&menu, &row2);

    view_layout(&menu);

    assert_float_eq(menu.width, 148.0f, "menu.w");
    assert_float_eq(menu.height, 76.0f, "menu.h");

    assert_float_eq(row1.width, 132.0f, "menu row1.w (grown)");
    assert_float_eq(row1.height, 28.0f, "menu row1.h");
    assert_float_eq(row1.x, 8.0f, "menu row1.x");
    assert_float_eq(row1.y, 8.0f, "menu row1.y");
    assert_float_eq(icon1.x, 12.0f, "menu icon1.x");
    assert_float_eq(icon1.y, 14.0f, "menu icon1.y");
    assert_float_eq(label1.x, 36.0f, "menu label1.x");
    assert_float_eq(label1.y, 12.0f, "menu label1.y");

    assert_float_eq(row2.width, 132.0f, "menu row2.w");
    assert_float_eq(row2.height, 28.0f, "menu row2.h");
    assert_float_eq(row2.x, 8.0f, "menu row2.x");
    assert_float_eq(row2.y, 40.0f, "menu row2.y");
    assert_float_eq(icon2.x, 12.0f, "menu icon2.x");
    assert_float_eq(icon2.y, 46.0f, "menu icon2.y");
    assert_float_eq(label2.x, 36.0f, "menu label2.x");
    assert_float_eq(label2.y, 44.0f, "menu label2.y");

    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 3: 多节点 GROW 阶梯补齐 + max_width / max_height 封顶
// ============================================================
static void test_e2e_multi_grow_and_caps(void) {
    View root = {0};
    root.axis = AXIS_HORIZONTAL;
    root.sizing_rule_horizontal = SIZING_RULE_FIXED;
    root.sizing_rule_vertical = SIZING_RULE_FIXED;
    root.width = 400;
    root.height = 200;
    set_padding_all(&root, 10);
    root.spacing = 10;
    root.alignment_y = 0.5f;

    View c1 = {0};
    c1.sizing_rule_horizontal = SIZING_RULE_GROW;
    c1.sizing_rule_vertical = SIZING_RULE_GROW;
    c1.min_width = 40;
    c1.max_width = 80;
    c1.max_height = 100;

    View c2 = {0};
    c2.sizing_rule_horizontal = SIZING_RULE_GROW;
    c2.sizing_rule_vertical = SIZING_RULE_GROW;
    c2.min_width = 60;

    View c3 = {0};
    c3.sizing_rule_horizontal = SIZING_RULE_GROW;
    c3.sizing_rule_vertical = SIZING_RULE_FIXED;
    c3.min_width = 100;
    c3.height = 50;

    view_add_subview(&root, &c1);
    view_add_subview(&root, &c2);
    view_add_subview(&root, &c3);

    view_layout(&root);

    assert_float_eq(c1.width, 80.0f, "caps c1.w");
    assert_float_eq(c1.height, 100.0f, "caps c1.h");
    assert_float_eq(c1.x, 10.0f, "caps c1.x");
    assert_float_eq(c1.y, 50.0f, "caps c1.y");

    assert_float_eq(c2.width, 140.0f, "caps c2.w");
    assert_float_eq(c2.height, 180.0f, "caps c2.h");
    assert_float_eq(c2.x, 100.0f, "caps c2.x");
    assert_float_eq(c2.y, 10.0f, "caps c2.y");

    assert_float_eq(c3.width, 140.0f, "caps c3.w");
    assert_float_eq(c3.height, 50.0f, "caps c3.h");
    assert_float_eq(c3.x, 250.0f, "caps c3.x");
    assert_float_eq(c3.y, 75.0f, "caps c3.y");

    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 4: 极端溢出保护（max 优先于 min + FIXED 保护 + 防死循环）
// ============================================================
static void test_e2e_overflow_and_priority(void) {
    View root = {0};
    root.axis = AXIS_HORIZONTAL;
    root.sizing_rule_horizontal = SIZING_RULE_FIXED;
    root.sizing_rule_vertical = SIZING_RULE_FIXED;
    root.width = 200;
    root.height = 60;
    set_padding_all(&root, 10);
    root.spacing = 10;

    View c1 = {0};
    c1.sizing_rule_horizontal = SIZING_RULE_GROW;
    c1.sizing_rule_vertical = SIZING_RULE_GROW;
    c1.min_width = 50;
    c1.min_height = 80;
    c1.max_height = 50;

    View c2 = {0};
    c2.sizing_rule_horizontal = SIZING_RULE_FIXED;
    c2.sizing_rule_vertical = SIZING_RULE_FIXED;
    c2.width = 100;
    c2.height = 80;

    View c3 = {0};
    c3.sizing_rule_horizontal = SIZING_RULE_GROW;
    c3.sizing_rule_vertical = SIZING_RULE_GROW;
    c3.min_width = 100;
    c3.min_height = 60;

    view_add_subview(&root, &c1);
    view_add_subview(&root, &c2);
    view_add_subview(&root, &c3);

    view_layout(&root);

    assert_float_eq(c1.width, 50.0f, "overflow c1.w");
    assert_float_eq(c1.height, 50.0f, "overflow c1.h (max beats min)");
    assert_float_eq(c2.width, 100.0f, "overflow c2.w");
    assert_float_eq(c2.height, 80.0f, "overflow c2.h");
    assert_float_eq(c3.width, 100.0f, "overflow c3.w");
    assert_float_eq(c3.height, 60.0f, "overflow c3.h");

    assert_float_eq(c1.x, 10.0f, "overflow c1.x");
    assert_float_eq(c2.x, 70.0f, "overflow c2.x");
    assert_float_eq(c3.x, 180.0f, "overflow c3.x");

    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 5: Label 完整 6 步联动（Shrink -> Wrap -> Fit Height -> 兄弟 GROW）
// ============================================================
static void test_label_wrap_full_pipeline(void) {
    char *long_text =
        "Clay layout engine wraps long text after width shrinking and propagates height up";

    // 先测一次单行基准宽高
    View wide_ref = {0};
    wide_ref.axis = AXIS_HORIZONTAL;
    wide_ref.sizing_rule_horizontal = SIZING_RULE_FIXED;
    wide_ref.sizing_rule_vertical = SIZING_RULE_FIT;
    wide_ref.width = 2000;

    Label ref_lbl = {0};
    label_init(&ref_lbl, long_text);
    view_add_subview(&wide_ref, (View *)&ref_lbl);
    view_layout(&wide_ref);

    float single_line_w = ref_lbl.base.width;
    float single_line_h = ref_lbl.base.height;
    assert(single_line_w > 0.0f && single_line_h > 0.0f);

    // 窄容器场景：逼迫 Label 收缩换行，并拉高左侧 GROW badge
    View root = {0};
    root.axis = AXIS_HORIZONTAL;
    root.sizing_rule_horizontal = SIZING_RULE_FIXED;
    root.sizing_rule_vertical = SIZING_RULE_FIT;
    root.width = 200; // 可用宽 = 200 - 20 - 10 - 20 = 150
    set_padding_all(&root, 10);
    root.spacing = 10;

    View badge = {0};
    badge.sizing_rule_horizontal = SIZING_RULE_FIXED;
    badge.sizing_rule_vertical = SIZING_RULE_GROW;
    badge.width = 20;

    Label lbl = {0};
    label_init(&lbl, long_text);

    view_add_subview(&root, &badge);
    view_add_subview(&root, (View *)&lbl);

    view_layout(&root);

    assert_float_eq(badge.width, 20.0f, "wrap badge.w");
    assert(lbl.base.width <= 150.02f);
    assert(lbl.base.width < single_line_w);
    assert(lbl.base.height > single_line_h * 1.5f);
    assert_float_eq(root.height, lbl.base.height + 20.0f, "wrap root.h");
    assert_float_eq(badge.height, lbl.base.height, "wrap badge.h");
    assert_float_eq(badge.x, 10.0f, "wrap badge.x");
    assert_float_eq(badge.y, 10.0f, "wrap badge.y");
    assert_float_eq(lbl.base.x, 40.0f, "wrap lbl.x");
    assert_float_eq(lbl.base.y, 10.0f, "wrap lbl.y");

    assert(ref_lbl.line_nums == 1 && lbl.line_nums > 1);
    label_deinit(&lbl);
    label_deinit(&ref_lbl);
    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 6: 多文本共同 Shrink + 保护中间 FIXED 节点 + 嵌套传播
// ============================================================
static void test_label_multi_shrink_with_fixed(void) {
    View root = {0};
    root.axis = AXIS_HORIZONTAL;
    root.sizing_rule_horizontal = SIZING_RULE_FIXED;
    root.sizing_rule_vertical = SIZING_RULE_FIT;
    root.width = 300;
    set_padding_all(&root, 10);
    root.spacing = 10;

    Label left_lbl = {0};
    label_init(&left_lbl, "Left column has a fairly long paragraph that needs wrapping");

    View mid_fixed = {0};
    mid_fixed.sizing_rule_horizontal = SIZING_RULE_FIXED;
    mid_fixed.sizing_rule_vertical = SIZING_RULE_FIXED;
    mid_fixed.width = 60;
    mid_fixed.height = 30;

    View right_box = {0};
    right_box.axis = AXIS_VERTICAL;
    right_box.sizing_rule_horizontal = SIZING_RULE_FIT;
    right_box.sizing_rule_vertical = SIZING_RULE_FIT;
    set_padding_all(&right_box, 5);

    Label right_lbl = {0};
    label_init(&right_lbl, "Right nested box also contains long text that should wrap nicely");
    view_add_subview(&right_box, (View *)&right_lbl);

    view_add_subview(&root, (View *)&left_lbl);
    view_add_subview(&root, &mid_fixed);
    view_add_subview(&root, &right_box);

    view_layout(&root);

    assert_float_eq(mid_fixed.width, 60.0f, "multi_shrink mid.w");
    assert_float_eq(left_lbl.base.width + mid_fixed.width + right_box.width,
                    260.0f, "multi_shrink total.w");
    assert_float_eq(right_lbl.base.width, right_box.width - 10.0f, "multi_shrink nested lbl.w");
    assert_float_eq(right_box.height, right_lbl.base.height + 10.0f, "multi_shrink right_box.h");
    assert_float_eq(mid_fixed.x, left_lbl.base.x + left_lbl.base.width + 10.0f, "multi_shrink mid.x");
    assert_float_eq(right_box.x, mid_fixed.x + mid_fixed.width + 10.0f, "multi_shrink right_box.x");

    label_deinit(&left_lbl);
    label_deinit(&right_lbl);
    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 7: 极端窄容器（小于最长单词宽度）：不缩破 min_width、不死循环
// ============================================================
static void test_label_extreme_narrow_min_width(void) {
    View root = {0};
    root.axis = AXIS_HORIZONTAL;
    root.sizing_rule_horizontal = SIZING_RULE_FIXED;
    root.sizing_rule_vertical = SIZING_RULE_FIT;
    root.width = 20;

    Label lbl = {0};
    label_init(&lbl, "Supercalifragilisticexpialidocious word");

    view_add_subview(&root, (View *)&lbl);
    view_layout(&root);

    assert(lbl.base.width >= lbl.base.min_width - 0.01f);
    assert(lbl.base.height > 0.0f);

    label_deinit(&lbl);
    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 8: 回归测试（NULL 文本、空字符串、普通 View 与 Label 混排不崩溃）
// ============================================================
static void test_label_null_and_empty_text(void) {
    View root = {0};
    root.axis = AXIS_VERTICAL;
    root.sizing_rule_horizontal = SIZING_RULE_FIXED;
    root.sizing_rule_vertical = SIZING_RULE_FIT;
    root.width = 200;
    root.spacing = 8;

    View plain_box = {0};
    plain_box.sizing_rule_horizontal = SIZING_RULE_FIXED;
    plain_box.sizing_rule_vertical = SIZING_RULE_FIXED;
    plain_box.width = 100;
    plain_box.height = 20;

    Label null_lbl = {0};
    label_init(&null_lbl, NULL);

    Label empty_lbl = {0};
    label_init(&empty_lbl, "");

    view_add_subview(&root, &plain_box);
    view_add_subview(&root, (View *)&null_lbl);
    view_add_subview(&root, (View *)&empty_lbl);

    view_layout(&root);

    assert_float_eq(plain_box.width, 100.0f, "null_empty box.w");
    assert_float_eq(plain_box.height, 20.0f, "null_empty box.h");
    label_deinit(&empty_lbl);
    label_deinit(&null_lbl);
    printf("PASS: %s\n", __func__);
}

static void test_label_draw_layout(void) {
    View root, panel;
    view_init(&root);
    view_init(&panel);
    root.sizing_rule_horizontal = SIZING_RULE_FIXED;
    root.width = 260;
    Label label;
    label_init(&label, "你好，Metal\n\nHello");
    label.base.padding = (EdgeInset){.left = 6, .top = 3, .right = 6, .bottom = 4};
    label.line_spacing = 2;
    view_add_subview(&root, &panel);
    view_add_subview(&panel, &label.base);
    view_layout(&root);

    assert(label.line_nums == 3 && label.lines[1].draw_length == 0);
    assert(label.lines[0].draw_length == SDL_strlen("你好，Metal"));
    assert(label.lines[2].start_index == SDL_strlen("你好，Metal\n\n"));
    // 中文字体标称的高度大于实际笔画，与系统一致，不因此增加行高，只要放得下笔画。
    SDL_Surface *rendered = TTF_RenderText_Blended(label.font, "你好，Metal", 0, (SDL_Color){0, 0, 0, 255});
    assert(rendered);
    int ink_top = rendered->h, ink_bottom = 0;
    for (int y = 0; y < rendered->h; y++) {
        for (int x = 0; x < rendered->w; x++) {
            Uint8 r, g, b, a;
            SDL_ReadSurfacePixel(rendered, x, y, &r, &g, &b, &a);
            if (!a) continue;
            ink_top = SDL_min(ink_top, y);
            ink_bottom = y + 1;
        }
    }
    SDL_DestroySurface(rendered);
    assert(ink_bottom > ink_top && label.lines[1].y >= (float)(ink_bottom - ink_top) + label.line_spacing);
    assert_float_eq(label.base.height, label.text_height + 7, "padding + measured text height");
    assert_float_eq(panel.height, label.base.height, "parent contains label");

    // 固定高度仍要重新分行，极窄列不可切开 UTF-8 字符。
    label.base.sizing_rule_vertical = SIZING_RULE_FIXED;
    label.base.sizing_rule_horizontal = SIZING_RULE_FIXED;
    label.base.width = 13;
    label.base.height = 40;
    label.max_lines = 2;
    label_set_text(&label, "你好世界");
    view_layout(&root);
    assert(label.base.height == 40 && label.line_nums == 2);
    assert(label.lines[0].length == 3 && label.lines[1].start_index == 3);
    label_set_text(&label, "");
    view_layout(&root);
    assert(!label.lines && !label.line_nums && !label.text_height);
    label_deinit(&label);
    printf("PASS: %s\n", __func__);
}

// ============================================================
// 统一入口：跑完全部 9 组全流程测试
// ============================================================
void test_view_layout(void) {
		font_manager_init();
    test_e2e_app_shell();
    test_e2e_context_menu_fit_and_grow();
    test_e2e_multi_grow_and_caps();
    test_e2e_overflow_and_priority();
    test_label_wrap_full_pipeline();
    test_label_multi_shrink_with_fixed();
    test_label_extreme_narrow_min_width();
    test_label_null_and_empty_text();
    test_label_draw_layout();
    printf("ALL 9 E2E LAYOUT TESTS PASSED!\n");
		font_manager_deinit();
}
