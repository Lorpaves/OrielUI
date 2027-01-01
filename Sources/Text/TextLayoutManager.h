#pragma once
#include "TextContentStorage.h"
#include "TextLayout.h"
#include "TextTable.h"

// 排版 TextContentStorage 中的内容，用法与 NSTextLayoutManager 相同。每一段为一个 TextLayoutFragment，修改一段时只重新排版这一段。
// 内容很长时先估计每一段的高度，用到时才排版，所以总高度会逐渐变得准确。一般由 TextView 使用，也可以单独用来计算和绘制。
// 坐标相对于 TextContainer 的左上角，位置以字节为单位。
typedef struct TextLayoutManager TextLayoutManager;
typedef struct ViewDrawContext ViewDrawContext;

// 文字可以占据的范围，与 NSTextContainer 相同。
typedef struct TextContainer {
	float width;                 // 0 表示不限制，这时不换行
	float line_fragment_padding; // 左右各留出的距离
	int max_lines;               // 0 表示不限制，超出时最后一行以省略号结尾，之后的不显示。设置后会从头开始依次排版
	TextLineBreakMode line_break_mode;
	// 文字环绕这些区域，与 exclusionPaths 相同，如旁边的图片。会复制。
	const SDL_FRect *exclusion_rects;
	int exclusion_count;
} TextContainer;

typedef enum TextLayoutFragmentState {
	TEXT_FRAGMENT_NONE,       // 不显示，如折叠的段落
	TEXT_FRAGMENT_ESTIMATED,  // 高度只是估计
	TEXT_FRAGMENT_CALCULATED, // 高度准确，排版的结果已经释放，用到时会重新排版
	TEXT_FRAGMENT_AVAILABLE
} TextLayoutFragmentState;

// 一段文字的排版结果，与 NSTextLayoutFragment 相同。修改内容之后不再有效。
typedef struct TextLayoutFragment {
	int index;       // 第几段
	StringRange range; // 在全文中的位置，不包括换行符
	TextLayoutFragmentState state;
	SDL_FRect frame; // 包括上下的边距
	float top_margin, bottom_margin; // 段前距和段后距
	float leading_padding;           // 列表的缩进
	const TextTableCell *cell;       // 所在的格子，不在表格中时为 NULL。一行中的几格 frame.y 可能相同
	SDL_FRect cell_frame;            // 整个格子
	SDL_FRect outer_cell_frame;      // 格子在另一个表格里面时，为最外面的一格，否则与 cell_frame 相同
} TextLayoutFragment;

// 一段所在的某一层格子。
typedef struct TextCellBox {
	const TextTableCell *cell;
	SDL_FRect frame;
	bool is_first;                  // 这一段是这一格的第一段
	bool draws_right, draws_bottom; // 相邻两格共用边框时，右边和下边由旁边的画
} TextCellBox;

// 显示的一行，与 NSTextLineFragment 相同。文字环绕其他内容时，同一排可能有几个。
typedef struct TextLineFragment {
	int fragment, index; // 第几段的第几行
	size_t start, end;   // 在全文中的位置，包括行尾的空白，不包括换行符
	float x, y, width, height; // typographicBounds，width 不包括行尾的空白
	float ascent;        // 顶部到基线的距离
	float left, right;   // 这一行可以使用的范围，选中的底色铺满到这里
	bool wraps;          // 自动换行，下一行仍然是这一段
	bool right_to_left;  // 所在的段落从右向左
} TextLineFragment;

// 与 NSTextLayoutManagerSegmentType 相同。
typedef enum TextSegmentType {
	TEXT_SEGMENT_STANDARD,  // 文字占据的范围
	TEXT_SEGMENT_SELECTION, // 选中的底色，后面还有内容时一直到右边缘和下一行
	TEXT_SEGMENT_HIGHLIGHT  // 突出显示的底色，高度只有文字的高度
} TextSegmentType;

typedef enum TextEnumerationOptions { // 用 | 组合
	TEXT_ENUMERATION_REVERSE = 1 << 0,       // 从后向前
	TEXT_ENUMERATION_ENSURES_LAYOUT = 1 << 1 // 先排版，否则高度可能只是估计
} TextEnumerationOptions;

// 都可以省略。里面不能修改内容。
typedef struct TextLayoutManagerDelegate {
	// 能否在 offset 之前自动换行，与 shouldBreakLineBeforeLocation: 相同。
	bool (SDLCALL *should_break_line)(TextLayoutManager *manager, size_t offset);
	// 链接的样子，style 已经填写为默认的，与 renderingAttributesForLink: 相同。只有颜色、背景和线有效。
	void (SDLCALL *style_link)(TextLayoutManager *manager, const char *link, size_t offset, TextStyle *style);
	// 显示一段之前调用，在里面用 text_layout_manager_add_rendering 设置颜色，适合语法高亮。
	// 与 renderingAttributesValidator 相同，这一段修改之后，或者调用 text_layout_manager_invalidate_rendering 之后再次调用。
	void (SDLCALL *validate_rendering)(TextLayoutManager *manager, const TextLayoutFragment *fragment);
	// 自己绘制一段的背景或者上面的内容，与重写 NSTextLayoutFragment 的 drawAtPoint:inContext: 相同，如引用左边的竖线。
	// origin 为容器左上角的位置，before 为真时在文字之前调用。
	bool (SDLCALL *draw_fragment)(TextLayoutManager *manager, const TextLayoutFragment *fragment, SDL_FPoint origin, bool before, ViewDrawContext *ctx);
	// 与 NSTextViewportLayoutControllerDelegate 相同，显示的范围排版之前、其中每一段、以及之后调用。
	void (SDLCALL *viewport_will_layout)(TextLayoutManager *manager);
	void (SDLCALL *viewport_configure_fragment)(TextLayoutManager *manager, const TextLayoutFragment *fragment);
	void (SDLCALL *viewport_did_layout)(TextLayoutManager *manager);
	// 后台排版全部完成，高度都已经准确，与 layoutManager:didCompleteLayoutForTextContainer:atEnd: 相同。内容改变之后会再次调用。
	void (SDLCALL *layout_did_complete)(TextLayoutManager *manager);
} TextLayoutManagerDelegate;

// 返回一份引用，持有 storage。font 用于没有指定字体的部分。
TextLayoutManager *text_layout_manager_create(TextContentStorage *storage, TTF_Font *font);
TextLayoutManager *text_layout_manager_retain(TextLayoutManager *manager);
void text_layout_manager_release(TextLayoutManager *manager);
void text_layout_manager_set_delegate(TextLayoutManager *manager, const TextLayoutManagerDelegate *delegate); // 复制，NULL 为清除
void text_layout_manager_set_context(TextLayoutManager *manager, void *context, void (SDLCALL *destroy_context)(void *context));
void *text_layout_manager_get_context(const TextLayoutManager *manager);

TextContentStorage *text_layout_manager_get_storage(const TextLayoutManager *manager);
void text_layout_manager_set_storage(TextLayoutManager *manager, TextContentStorage *storage); // 与 replaceTextContentManager: 相同
TextContainer text_layout_manager_get_container(const TextLayoutManager *manager);
bool text_layout_manager_set_container(TextLayoutManager *manager, TextContainer container);
void text_layout_manager_set_font(TextLayoutManager *manager, TTF_Font *font);
TTF_Font *text_layout_manager_get_font(const TextLayoutManager *manager);
void text_layout_manager_set_line_spacing(TextLayoutManager *manager, float line_spacing); // 段落没有指定时使用
float text_layout_manager_get_line_spacing(const TextLayoutManager *manager);
void text_layout_manager_set_hyphenation_factor(TextLayoutManager *manager, float factor); // 段落没有指定时使用，见 ParagraphStyle，默认为 0，不断字
float text_layout_manager_get_hyphenation_factor(const TextLayoutManager *manager);
void text_layout_manager_set_alignment(TextLayoutManager *manager, float alignment);       // 段落没有指定时使用，0 靠左，1 靠右
float text_layout_manager_get_alignment(const TextLayoutManager *manager);
// 视图附件的大小，没有设置时不显示视图附件。
void text_layout_manager_set_attachment_measurer(TextLayoutManager *manager, TextAttachmentSize (*measure_view)(const View *view));

// MARK: ---排版---
SDL_FPoint text_layout_manager_get_usage_size(TextLayoutManager *manager); // 已经占据的宽和高，与 usageBoundsForTextContainer 相同
void text_layout_manager_ensure_layout(TextLayoutManager *manager, StringRange range);
void text_layout_manager_ensure_layout_for_bounds(TextLayoutManager *manager, SDL_FRect bounds);
void text_layout_manager_ensure_short_layout(TextLayoutManager *manager); // 内容不多时排版全部，得到准确的高度
void text_layout_manager_invalidate_layout(TextLayoutManager *manager, StringRange range); // 如视图附件的大小改变之后

// 在另一条线程依次测量看不见的段落，总高度逐渐变得准确，主线程只排版看得见的。与 backgroundLayoutEnabled 和 layoutQueue 的用途相同。
// 默认关闭，TextView 中默认开启。需要读取全部内容，所以 TextView 使用自定义的来源时默认关闭。设置了 should_break_line 或 max_lines，或者字体不是由 FontManager 提供时，不在后台进行。
// 代理的函数仍然在主线程调用。没有用在 TextView 中时，需要主线程在处理事件，或者调用 text_layout_manager_finish_background_layout。
void text_layout_manager_set_background_layout(TextLayoutManager *manager, bool enabled);
bool text_layout_manager_get_background_layout(const TextLayoutManager *manager);
bool text_layout_manager_is_complete(const TextLayoutManager *manager); // 全部段落的高度是否都准确
void text_layout_manager_finish_background_layout(TextLayoutManager *manager); // 等待全部完成，如打印之前

// 显示 [top, bottom) 之前调用，与 layoutViewport 相同。返回是否有高度改变，*shift 为原来看得见的内容移动了多少，
// 滚动的位置加上它之后，看到的内容不动，与 adjustViewportByVerticalOffset: 的用途相同。
bool text_layout_manager_layout_viewport(TextLayoutManager *manager, double top, double bottom, double *shift);
StringRange text_layout_manager_get_viewport_range(const TextLayoutManager *manager);
// 排版 offset 附近，返回它的纵坐标，滚动到那里就可以显示，与 relocateViewportToTextLocation: 相同。
float text_layout_manager_relocate_viewport(TextLayoutManager *manager, size_t offset);

// MARK: ---段落和行---
int text_layout_manager_get_fragment_count(const TextLayoutManager *manager);
TextLayoutFragment text_layout_manager_get_fragment(TextLayoutManager *manager, int index);
TextLayoutFragment text_layout_manager_get_fragment_for(TextLayoutManager *manager, size_t offset);
TextLayoutFragment text_layout_manager_get_fragment_at(TextLayoutManager *manager, float y);
// 从 offset 所在的一段开始依次调用 body，返回 false 时停止。options 为 TextEnumerationOptions 的组合。不包括折叠的。
void text_layout_manager_enumerate_fragments(TextLayoutManager *manager, size_t offset, Uint32 options,
	bool (SDLCALL *body)(void *context, const TextLayoutFragment *fragment), void *context);

int text_layout_manager_get_line_count(TextLayoutManager *manager, int fragment);
TextLineFragment text_layout_manager_get_line(TextLayoutManager *manager, int fragment, int index);
// offset 正好在自动换行的位置时，upstream 为真表示上一行的末尾。
TextLineFragment text_layout_manager_get_line_for(TextLayoutManager *manager, size_t offset, bool upstream);
TextLineFragment text_layout_manager_get_line_at(TextLayoutManager *manager, SDL_FPoint point); // 离 point 最近的
bool text_layout_manager_get_adjacent_line(TextLayoutManager *manager, const TextLineFragment *line, bool backward, TextLineFragment *result);
// 看上去在上面或下面的一行，x 为希望的横坐标。在表格中时为同一列的上下两格。
bool text_layout_manager_get_vertical_line(TextLayoutManager *manager, const TextLineFragment *line, float x, bool backward, TextLineFragment *result);

// MARK: ---位置---
float text_layout_manager_get_x(TextLayoutManager *manager, const TextLineFragment *line, size_t offset); // locationForCharacterAtIndex:
size_t text_layout_manager_get_offset(TextLayoutManager *manager, const TextLineFragment *line, float x); // 离 x 最近的光标位置
int text_layout_manager_get_spans(TextLayoutManager *manager, const TextLineFragment *line, size_t start, size_t end, TextSpan *spans, int max);
// range 占据的每一块，body 返回 false 时停止，与 enumerateTextSegmentsInRange: 相同。range 为空时为光标的位置，宽度为 0。
void text_layout_manager_enumerate_segments(TextLayoutManager *manager, StringRange range, TextSegmentType type,
	bool (SDLCALL *body)(void *context, StringRange range, SDL_FRect rect, float baseline), void *context);
bool text_layout_manager_get_attachment_rect(TextLayoutManager *manager, size_t offset, SDL_FRect *rect); // frameForTextAttachmentAtLocation:
// 向前或向后移动一个字，可以越过换行符和折叠的段落。
size_t text_layout_manager_step(TextLayoutManager *manager, size_t offset, bool backward);
bool text_layout_manager_is_right_to_left(TextLayoutManager *manager, size_t offset);

// MARK: ---渲染属性---
// 只影响显示，不影响排版，也不属于内容，适合语法高亮、查找结果和拼写错误。只有颜色、背景、下划线和删除线有效。
// 内容改变之后，改变的部分会清除。
bool text_layout_manager_set_rendering(TextLayoutManager *manager, StringRange range, TextStyle style); // 代替之前的
bool text_layout_manager_add_rendering(TextLayoutManager *manager, StringRange range, TextStyle style);
bool text_layout_manager_remove_rendering(TextLayoutManager *manager, StringRange range, Uint32 attributes);
void text_layout_manager_invalidate_rendering(TextLayoutManager *manager, StringRange range); // 清除并重新调用 validate_rendering
TextStyle text_layout_manager_get_rendering(const TextLayoutManager *manager, size_t offset, StringRange *effective);

// MARK: ---内部---
// 以下由 TextContentStorage、TextView 和 TextLayoutDraw 使用。
void text_layout_manager_process_edit(TextLayoutManager *manager, StringRange old_range, StringRange new_range);
// did_edit 在内容改变并更新段落之后调用，不论是谁修改的。did_layout 在后台测量了一部分之后调用，之后需要调用 text_layout_manager_layout_viewport。owner 为借用。
void text_layout_manager_set_observer(TextLayoutManager *manager, void (*did_edit)(void *owner, StringRange old_range, StringRange new_range), void (*did_layout)(void *owner), void *owner);
bool text_layout_manager_has_tables(const TextLayoutManager *manager);
bool text_layout_manager_is_row_start(const TextLayoutManager *manager, int fragment); // 不在表格中时总为真。表格中一行的几格按顺序排列，看得见的范围从它开始
// table 每一列的左边和最后一列的右边，相对于容器，edges 需要 TEXT_TABLE_COLUMN_LIMIT + 1 个。fragment 为 table 中的一段，不是时返回 false。
bool text_layout_manager_get_column_edges(TextLayoutManager *manager, int fragment, const TextTable *table, float *edges);
int text_layout_manager_get_cells(const TextLayoutManager *manager, int fragment, TextCellBox *boxes); // 由外到内的每一层格子，最多 TEXT_TABLE_DEPTH_LIMIT 个，返回有几层
TextLayout *text_layout_manager_get_layout(TextLayoutManager *manager, int fragment, const TextLine **lines, int *count);
const TextLayoutManagerDelegate *text_layout_manager_get_delegate(const TextLayoutManager *manager);
void text_layout_manager_validate_rendering(TextLayoutManager *manager, int fragment);
bool text_layout_manager_has_rendering(const TextLayoutManager *manager);
ParagraphStyle text_layout_manager_get_paragraph_style(const TextLayoutManager *manager, int fragment);
int text_layout_manager_get_list_number(const TextLayoutManager *manager, int fragment); // 列表中的第几项
#define TEXT_LIST_INDENT 36.0f // 列表每一级缩进的距离，与系统相同
#define TEXT_LIST_MARKER 11.0f // 标记到这一级左边的距离
