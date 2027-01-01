#pragma once
#include "Control.h"
#include "View/View.h"

typedef struct SegmentedControl SegmentedControl;

// 与 NSSegmentedControl.SwitchTracking 相同。
typedef enum SegmentSwitchTracking {
	SEGMENT_SWITCH_TRACKING_SELECT_ONE, // 只能选一个，如切换显示的方式
	SEGMENT_SWITCH_TRACKING_SELECT_ANY, // 可以选几个，点击时切换，如粗体和斜体
	SEGMENT_SWITCH_TRACKING_MOMENTARY   // 点击后恢复，如后退和前进
} SegmentSwitchTracking;

// 分段选择，用法与 NSSegmentedControl 相同，外观和操作与 macOS 27 一致，三个平台都一样。
//
//	static void SDLCALL change_view(SegmentedControl *control, int segment) { shows_grid = segment == 1; }
//
//	SegmentedControl *views = segmented_control_create(SEGMENT_SWITCH_TRACKING_SELECT_ONE);
//	segmented_control_add_segment(views, "列表", NULL);
//	segmented_control_add_segment(views, "网格", NULL);
//	segmented_control_set_selected(views, 0, true);
//	views->on_change = change_view;
//
// 按住时可以移到别的段，松开才选中。比内容宽时，多出的宽度平均分给每一段。
// 为第一响应者时，只能选一个的用左右键直接切换，其他两种用左右键移动，空格选择。
struct SegmentedControl {
	View base;
	SegmentSwitchTracking tracking_mode;
	int segment_count;    // 只读
	int selected_segment; // 只读，选中的一段，选了几个时为最近选中的，没有时为 -1
	// 用户点击一段之后调用，segment 为它的编号，从 0 开始。再次点击已经选中的一段时也会调用，与 NSSegmentedControl 相同。
	// 里面可以增删视图，也可以释放控件自己。
	void (SDLCALL *on_change)(SegmentedControl *control, int segment);
	void *userdata;           // 供 on_change 使用
	bool enabled;             // 默认开启。关闭后变淡，不再响应点击和按键
	ControlSize control_size; // 用 segmented_control_set_control_size 修改

	// 以下由 SegmentedControl 管理。
	bool tracking;        // 从控件上按下，还没有松开
	int pressed_segment;  // 按住的一段，没有时为 -1
	int focused_segment;  // 接收键盘的一段
};

SegmentedControl *segmented_control_create(SegmentSwitchTracking tracking_mode);
static inline View *segmented_control_as_view(SegmentedControl *control) { return control ? &control->base : NULL; }
void segmented_control_init(SegmentedControl *control, SegmentSwitchTracking tracking_mode);

// 在末尾添加一段，返回它的编号。复制 label 的 UTF-8 字符串，image 为图标，两者可以只有一个。
// image 可以是 Shape 或 Image，由控件持有，大小改为图标的大小。颜色为 COLOR_LABEL 或 COLOR_TEXT 时，选中后与文字一起变成白色。
int segmented_control_add_segment(SegmentedControl *control, const char *label, View *image);
void segmented_control_remove_all_segments(SegmentedControl *control);
// 不调用 on_change。只能选一个时，选中一段会取消其他的。
void segmented_control_set_selected(SegmentedControl *control, int segment, bool selected);
bool segmented_control_is_selected(const SegmentedControl *control, int segment);
void segmented_control_set_enabled(SegmentedControl *control, bool enabled);
void segmented_control_set_segment_enabled(SegmentedControl *control, int segment, bool enabled); // 单独关闭一段
bool segmented_control_set_tool_tip(SegmentedControl *control, int segment, const char *tool_tip); // 与 setToolTip:forSegment: 相同，也是只有图标的一段供读屏软件使用的名称
void segmented_control_set_control_size(SegmentedControl *control, ControlSize size);
