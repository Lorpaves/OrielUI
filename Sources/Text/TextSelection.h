#pragma once
#include "TextLayoutManager.h"

// 选择和移动光标，用法与 NSTextSelection 和 NSTextSelectionNavigation 相同，由 TextView 使用，也可以用来实现自己的编辑器。
// 都只是计算，返回新的选择，不修改内容。

// 与 NSTextSelectionGranularity 相同。
typedef enum TextGranularity {
	TEXT_GRANULARITY_CHARACTER,
	TEXT_GRANULARITY_WORD,
	TEXT_GRANULARITY_PARAGRAPH, // 包括换行符
	TEXT_GRANULARITY_LINE,
	TEXT_GRANULARITY_SENTENCE
} TextGranularity;

// 一处选中的范围或者光标。
typedef struct TextSelection {
	size_t anchor, caret; // 开始选择的位置和光标，两者相同时没有选中
	bool upstream;        // 光标在自动换行的位置时，显示在上一行的末尾，相当于 affinity
	TextGranularity granularity;
	bool has_goal;        // 连续上下移动时保持 goal_x，相当于 anchorPositionOffset
	float goal_x;
} TextSelection;

static inline size_t text_selection_get_start(const TextSelection *selection) { return SDL_min(selection->anchor, selection->caret); }
static inline size_t text_selection_get_end(const TextSelection *selection) { return SDL_max(selection->anchor, selection->caret); }
static inline bool text_selection_is_empty(const TextSelection *selection) { return selection->anchor == selection->caret; }
static inline StringRange text_selection_get_range(const TextSelection *selection) {
	return (StringRange){text_selection_get_start(selection), text_selection_get_end(selection) - text_selection_get_start(selection)};
}

// 与 NSTextSelectionNavigationDirection 相同。LEFT 和 RIGHT 按看到的方向，从右向左的文字中 LEFT 为向后。
typedef enum TextDirection {
	TEXT_DIRECTION_FORWARD,
	TEXT_DIRECTION_BACKWARD,
	TEXT_DIRECTION_RIGHT,
	TEXT_DIRECTION_LEFT,
	TEXT_DIRECTION_UP,
	TEXT_DIRECTION_DOWN
} TextDirection;

// 与 NSTextSelectionNavigationDestination 相同。向上和向下移动一个字为移动一行。
typedef enum TextDestination {
	TEXT_DESTINATION_CHARACTER,
	TEXT_DESTINATION_WORD,
	TEXT_DESTINATION_LINE, // 行首或行尾
	TEXT_DESTINATION_SENTENCE,
	TEXT_DESTINATION_PARAGRAPH,
	TEXT_DESTINATION_DOCUMENT
} TextDestination;

// extending 为真时只移动光标，扩大选中的范围。没有按住 Shift 并且有选中时，从选中范围的那一端开始。
TextSelection text_selection_move(TextLayoutManager *manager, TextSelection selection, TextDirection direction, TextDestination destination, bool extending);
TextSelection text_selection_move_page(TextLayoutManager *manager, TextSelection selection, bool backward, float distance, bool extending);

// 在 point 处按下得到的选择，按 granularity 选中一个词、一段等。在最后一行下面时为末尾。
TextSelection text_selection_at_point(TextLayoutManager *manager, SDL_FPoint point, TextGranularity granularity);
// 按下之后拖动到 point，按 initial 的 granularity 扩大，始终包括 initial。
TextSelection text_selection_extend_to_point(TextLayoutManager *manager, TextSelection initial, SDL_FPoint point);
// 扩大到完整的词、段落等，与 textSelectionForSelectionGranularity:enclosingTextSelection: 相同。
TextSelection text_selection_enclosing(TextLayoutManager *manager, TextSelection selection, TextGranularity granularity);
// 从 from 到 to 的矩形中，每一行选中的部分，返回个数。
int text_selection_get_columns(TextLayoutManager *manager, SDL_FPoint from, SDL_FPoint to, TextSelection *selections, int max);

// 删除时应该删除的范围，有选中时为选中的。decomposes 为真时，只删除带音符的字母的音符。
StringRange text_selection_get_deletion_range(TextLayoutManager *manager, TextSelection selection, TextDirection direction, TextDestination destination, bool decomposes);
// point 处的字从哪里开始，与光标的位置不同：点在字的右半边时仍然是这个字。
size_t text_selection_get_character_at(TextLayoutManager *manager, SDL_FPoint point);
