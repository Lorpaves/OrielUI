#pragma once

typedef enum DemoMode {
	DEMO_CARD,  // 卡片和按钮
	DEMO_IMAGE, // 用整个窗口显示 image_path，支持动图和 HDR
	DEMO_LIST,  // 可滚动的列表
	DEMO_FORM,  // 输入框
	DEMO_TEXT,  // 富文本
	DEMO_ANIMATION, // 动画
	DEMO_TABLE, // 重复使用行的列表，共 10 万行
	DEMO_SHAPE  // 矢量图形和图片着色
} DemoMode;

int render_demo(DemoMode mode, const char *image_path);
