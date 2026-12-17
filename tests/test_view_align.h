
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../View.h"

static void assert_float_eq(float actual, float expected, const char *label) {
    if (fabsf(actual - expected) > 0.01f) {
        fprintf(stderr, "FAIL [%s]: actual = %.3f, expected = %.3f\n",
                label, actual, expected);
        assert(0);
    }
}


// ============================================================
// Test 1: 水平轴基础布局（左上对齐 + padding + spacing）
// ============================================================
static void test_align_horizontal_basic(void) {
    View root = {0};
    root.axis = AXIS_HORIZONTAL;
    root.width = 300;
    root.height = 100;
    root.padding.left = 10;
    root.padding.right = 20;
    root.padding.top = 15;
    root.padding.bottom = 5;
    root.spacing = 10;
    root.alignment_x = 0.0f;
    root.alignment_y = 0.0f;

    View c1 = {0};
    c1.width = 50;
    c1.height = 30;

    View c2 = {0};
    c2.width = 80;
    c2.height = 60;

    view_add_subview(&root, &c1);
    view_add_subview(&root, &c2);

    view_align_view(&root);

    assert_float_eq(root.x, 0.0f, "h_basic root.x");
    assert_float_eq(root.y, 0.0f, "h_basic root.y");
    assert_float_eq(c1.x, 10.0f, "h_basic c1.x");
    assert_float_eq(c1.y, 15.0f, "h_basic c1.y");
    assert_float_eq(c2.x, 70.0f, "h_basic c2.x");
    assert_float_eq(c2.y, 15.0f, "h_basic c2.y");

    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 2: 水平轴居中 (0.5) 与右下对齐 (1.0)
// ============================================================
static void test_align_horizontal_center_and_end(void) {
    View root = {0};
    root.axis = AXIS_HORIZONTAL;
    root.width = 300;
    root.height = 100;
    root.padding.left = 10;
    root.padding.right = 10;
    root.padding.top = 10;
    root.padding.bottom = 10; // content: 280 x 80
    root.spacing = 20;

    View c1 = {0};
    c1.width = 60;
    c1.height = 20;

    View c2 = {0};
    c2.width = 80;
    c2.height = 40; // subvs_width = 60 + 80 + 20 = 160

    view_add_subview(&root, &c1);
    view_add_subview(&root, &c2);

    // 居中对齐
    root.alignment_x = 0.5f;
    root.alignment_y = 0.5f;
    view_align_view(&root);

    assert_float_eq(c1.x, 70.0f, "h_center c1.x");
    assert_float_eq(c1.y, 40.0f, "h_center c1.y");
    assert_float_eq(c2.x, 150.0f, "h_center c2.x");
    assert_float_eq(c2.y, 30.0f, "h_center c2.y");

    // 右下对齐（验证不穿出 padding）
    root.alignment_x = 1.0f;
    root.alignment_y = 1.0f;
    view_align_view(&root);

    assert_float_eq(c1.x, 130.0f, "h_end c1.x");
    assert_float_eq(c1.y, 70.0f, "h_end c1.y");
    assert_float_eq(c2.x, 210.0f, "h_end c2.x");
    assert_float_eq(c2.y, 50.0f, "h_end c2.y");

    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 3: 垂直轴对齐（水平居中 + 垂直底对齐）
// ============================================================
static void test_align_vertical(void) {
    View root = {0};
    root.axis = AXIS_VERTICAL;
    root.width = 200;
    root.height = 300;
    root.padding.left = 10;
    root.padding.right = 10;
    root.padding.top = 20;
    root.padding.bottom = 20; // content: 180 x 260
    root.spacing = 10;
    root.alignment_x = 0.5f;
    root.alignment_y = 1.0f;

    View c1 = {0};
    c1.width = 80;
    c1.height = 50;

    View c2 = {0};
    c2.width = 120;
    c2.height = 100; // subvs_height = 50 + 100 + 10 = 160

    view_add_subview(&root, &c1);
    view_add_subview(&root, &c2);

    view_align_view(&root);

    assert_float_eq(c1.x, 60.0f, "v_align c1.x");
    assert_float_eq(c1.y, 120.0f, "v_align c1.y");
    assert_float_eq(c2.x, 40.0f, "v_align c2.x");
    assert_float_eq(c2.y, 180.0f, "v_align c2.y");

    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 4: 多层嵌套绝对坐标累加
// ============================================================
static void test_align_nested_absolute(void) {
    View root = {0};
    root.axis = AXIS_VERTICAL;
    root.width = 400;
    root.height = 300;
    root.padding.left = 10;
    root.padding.right = 10;
    root.padding.top = 10;
    root.padding.bottom = 10;
    root.spacing = 10;

    View header = {0};
    header.width = 380;
    header.height = 40;

    View body = {0};
    body.axis = AXIS_HORIZONTAL;
    body.width = 380;
    body.height = 230;
    body.padding.left = 20;
    body.padding.right = 20;
    body.padding.top = 15;
    body.padding.bottom = 15; // content: 340 x 200
    body.spacing = 10;
    body.alignment_x = 0.5f;
    body.alignment_y = 0.5f;

    View left = {0};
    left.width = 100;
    left.height = 100;

    View right = {0};
    right.width = 130;
    right.height = 60; // subvs_width = 240

    view_add_subview(&body, &left);
    view_add_subview(&body, &right);
    view_add_subview(&root, &header);
    view_add_subview(&root, &body);

    view_align_view(&root);

    assert_float_eq(header.x, 10.0f, "nested header.x");
    assert_float_eq(header.y, 10.0f, "nested header.y");
    assert_float_eq(body.x, 10.0f, "nested body.x");
    assert_float_eq(body.y, 60.0f, "nested body.y");
    assert_float_eq(left.x, 80.0f, "nested left.x");
    assert_float_eq(left.y, 125.0f, "nested left.y");
    assert_float_eq(right.x, 190.0f, "nested right.x");
    assert_float_eq(right.y, 145.0f, "nested right.y");

    printf("PASS: %s\n", __func__);
}

// ============================================================
// Test 5: 边界情况（NULL、空容器、单子节点不加 spacing）
// ============================================================
static void test_align_edge_cases(void) {
    view_align_view(NULL);

    View empty = {0};
    empty.x = 99.0f;
    empty.y = 99.0f;
    view_align_view(&empty);
    assert_float_eq(empty.x, 0.0f, "edge empty.x");
    assert_float_eq(empty.y, 0.0f, "edge empty.y");

    View single_parent = {0};
    single_parent.axis = AXIS_HORIZONTAL;
    single_parent.width = 100;
    single_parent.height = 100;
    single_parent.spacing = 50; // 只有 1 个子节点，不应计入 spacing
    single_parent.alignment_x = 0.5f;
    single_parent.alignment_y = 0.5f;

    View only_child = {0};
    only_child.width = 40;
    only_child.height = 20;

    view_add_subview(&single_parent, &only_child);
    view_align_view(&single_parent);

    assert_float_eq(only_child.x, 30.0f, "edge only_child.x");
    assert_float_eq(only_child.y, 40.0f, "edge only_child.y");

    printf("PASS: %s\n", __func__);
}

void test_view_align(void) {
    test_align_horizontal_basic();
    test_align_horizontal_center_and_end();
    test_align_vertical();
    test_align_nested_absolute();
    test_align_edge_cases();
    printf("ALL 5 ALIGN TESTS PASSED!\n");
}
