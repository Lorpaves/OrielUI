#pragma once

typedef enum DemoMode {
	DEMO_CARD,  // 卡片和按钮
	DEMO_IMAGE, // 用整个窗口显示 image_path，支持动图和 HDR
	DEMO_LIST,  // 可滚动的列表
	DEMO_FORM,  // 输入框
	DEMO_TEXT,  // 富文本
	DEMO_ANIMATION, // 动画
	DEMO_TABLE, // 重复使用行的列表，共 10 万行
	DEMO_SHAPE, // 矢量图形和图片着色
	DEMO_EFFECT, // 按内容形状的阴影、任意形状裁剪、角向渐变、渐变文字
	DEMO_GLASS, // 毛玻璃的标题栏、控制面板和弹出菜单
	DEMO_REVIEW // 逐项验收，见 review_demo.c
} DemoMode;

// argument 为 DEMO_IMAGE 的图片路径，或 DEMO_REVIEW 从哪一页开始，其他的不使用。
int render_demo(DemoMode mode, const char *argument);
