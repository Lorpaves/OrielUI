#include "TextSelection.h"
#include "TextBoundary.h"

// offset 所在的段落从 offset 开始的文字，到这一段的末尾为止。
static const char *get_string(const TextLayoutManager *manager, size_t offset) {
	const TextSlice slice = text_content_storage_get_slice(text_layout_manager_get_storage(manager), offset);
	return slice.string + (offset - slice.origin);
}

static size_t get_length(const TextLayoutManager *manager) {
	return text_content_storage_get_length(text_layout_manager_get_storage(manager));
}

// MARK: ---移动---
static TextSelection move_to(TextSelection selection, size_t offset, bool upstream, bool extending) {
	return (TextSelection){.anchor = extending ? selection.anchor : offset, .caret = offset, .upstream = upstream};
}

static TextSelection keep_goal(TextSelection selection, float x) {
	selection.has_goal = true;
	selection.goal_x = x;
	return selection;
}

// 从 offset 所在的段落开始，依次在每一段中查找，可以越过换行符和折叠的段落。
static size_t step_unit(TextLayoutManager *manager, size_t offset, bool backward, TextWord (*find)(const char *, size_t, size_t, bool)) {
	TextLayoutFragment fragment = text_layout_manager_get_fragment_for(manager, offset);
	for (int i = fragment.index; i >= 0 && i < text_layout_manager_get_fragment_count(manager); i += backward ? -1 : 1) {
		fragment = text_layout_manager_get_fragment(manager, i);
		if (!fragment.state) continue;
		const size_t start = fragment.range.start, end = start + fragment.range.length;
		const TextWord word = find(get_string(manager, start), fragment.range.length, SDL_clamp(offset, start, end) - start, backward);
		if (word.found) return start + (backward ? word.start : word.end);
	}
	return backward ? 0 : get_length(manager);
}

static bool is_backward(TextLayoutManager *manager, TextDirection direction, size_t offset) {
	if (direction == TEXT_DIRECTION_BACKWARD || direction == TEXT_DIRECTION_UP) return true;
	if (direction == TEXT_DIRECTION_FORWARD || direction == TEXT_DIRECTION_DOWN) return false;
	return (direction == TEXT_DIRECTION_LEFT) != text_layout_manager_is_right_to_left(manager, offset);
}

static TextSelection stop_on_line(TextLayoutManager *manager, TextSelection selection, const TextLineFragment *line, float x, bool extending) {
	const size_t offset = text_layout_manager_get_offset(manager, line, x);
	return keep_goal(move_to(selection, offset, line->wraps && offset == line->end, extending), x);
}

// 在第一行向上到开头，在最后一行向下到末尾。
static TextSelection move_line(TextLayoutManager *manager, TextSelection selection, size_t from, bool upstream, bool backward, bool extending) {
	const TextLineFragment line = text_layout_manager_get_line_for(manager, from, upstream);
	const float x = selection.has_goal ? selection.goal_x : text_layout_manager_get_x(manager, &line, from);
	TextLineFragment next;
	if (!text_layout_manager_get_vertical_line(manager, &line, x, backward, &next)) return keep_goal(move_to(selection, backward ? 0 : get_length(manager), false, extending), x);
	return stop_on_line(manager, selection, &next, x, extending);
}

TextSelection text_selection_move_page(TextLayoutManager *manager, TextSelection selection, bool backward, float distance, bool extending) {
	const size_t from = extending || text_selection_is_empty(&selection) ? selection.caret : backward ? text_selection_get_start(&selection) : text_selection_get_end(&selection);
	const TextLineFragment line = text_layout_manager_get_line_for(manager, from, selection.upstream && from == selection.caret);
	const float x = selection.has_goal ? selection.goal_x : text_layout_manager_get_x(manager, &line, from), y = line.y + line.height / 2 + (backward ? -distance : distance);
	if (y < 0 || y >= text_layout_manager_get_usage_size(manager).y) return keep_goal(move_to(selection, y < 0 ? 0 : get_length(manager), false, extending), x);
	const TextLineFragment next = text_layout_manager_get_line_at(manager, (SDL_FPoint){x, y});
	return stop_on_line(manager, selection, &next, x, extending);
}

TextSelection text_selection_move(TextLayoutManager *manager, TextSelection selection, TextDirection direction, TextDestination destination, bool extending) {
	const bool vertical = direction == TEXT_DIRECTION_UP || direction == TEXT_DIRECTION_DOWN, collapses = !extending && !text_selection_is_empty(&selection);
	const bool backward = is_backward(manager, direction, selection.caret);
	const size_t from = collapses ? (backward ? text_selection_get_start(&selection) : text_selection_get_end(&selection)) : selection.caret;
	const bool upstream = selection.upstream && from == selection.caret;
	switch (destination) {
		case TEXT_DESTINATION_WORD: return move_to(selection, step_unit(manager, from, backward, text_find_word), false, extending);
		case TEXT_DESTINATION_SENTENCE: return move_to(selection, step_unit(manager, from, backward, text_find_sentence), false, extending);
		case TEXT_DESTINATION_LINE: {
			const TextLineFragment line = text_layout_manager_get_line_for(manager, from, upstream);
			return move_to(selection, backward ? line.start : line.end, !backward && line.wraps, extending);
		}
		case TEXT_DESTINATION_PARAGRAPH: { // 上下移动时，已经在开头或末尾的到旁边一段
			const TextLayoutFragment fragment = text_layout_manager_get_fragment_for(manager, vertical ? text_layout_manager_step(manager, from, backward) : from);
			return move_to(selection, fragment.range.start + (backward ? 0 : fragment.range.length), false, extending);
		}
		case TEXT_DESTINATION_DOCUMENT: return move_to(selection, backward ? 0 : get_length(manager), false, extending);
		default: break;
	}
	if (vertical) return move_line(manager, selection, from, upstream, backward, extending);
	return move_to(selection, collapses ? from : text_layout_manager_step(manager, from, backward), false, extending);
}

// MARK: ---指针---
static size_t get_offset_at(TextLayoutManager *manager, SDL_FPoint point, bool *upstream, TextLineFragment *line) {
	*upstream = false;
	*line = text_layout_manager_get_line_at(manager, (SDL_FPoint){point.x, SDL_max(point.y, 0)});
	if (point.y < 0) return 0;
	if (point.y >= text_layout_manager_get_usage_size(manager).y) return get_length(manager); // 最后一行下面，与 NSTextView 相同
	const size_t offset = text_layout_manager_get_offset(manager, line, point.x);
	*upstream = line->wraps && offset == line->end;
	return offset;
}

size_t text_selection_get_character_at(TextLayoutManager *manager, SDL_FPoint point) {
	bool upstream;
	TextLineFragment line;
	const size_t offset = get_offset_at(manager, point, &upstream, &line);
	if (offset <= line.start || offset > line.end) return offset;
	const size_t previous = text_layout_manager_step(manager, offset, true);
	TextSpan span;
	return text_layout_manager_get_spans(manager, &line, previous, offset, &span, 1) && point.x < span.right && point.x >= span.left ? previous : offset;
}

// offset 处的词，不在词上时为一个字。
static StringRange get_word(TextLayoutManager *manager, size_t offset) {
	const TextLayoutFragment fragment = text_layout_manager_get_fragment_for(manager, offset);
	const char *string = get_string(manager, fragment.range.start);
	const size_t length = fragment.range.length, inside = offset - fragment.range.start;
	if (!length) return (StringRange){offset, 0};
	TextWord word = text_find_word(string, length, inside, false);
	if (word.found && word.start <= inside) return (StringRange){fragment.range.start + word.start, word.end - word.start};
	if (inside < length) return (StringRange){offset, text_layout_manager_step(manager, offset, false) - offset};
	// 点击在末尾之后，选中最后一个词。
	word = text_find_word(string, length, inside, true);
	const size_t start = word.found && word.end == inside ? fragment.range.start + word.start : text_layout_manager_step(manager, offset, true);
	return (StringRange){start, offset - start};
}

static StringRange get_unit(TextLayoutManager *manager, size_t offset, TextGranularity granularity) {
	const TextLayoutFragment fragment = text_layout_manager_get_fragment_for(manager, offset);
	switch (granularity) {
		case TEXT_GRANULARITY_WORD: return get_word(manager, offset);
		case TEXT_GRANULARITY_PARAGRAPH: return (StringRange){fragment.range.start, SDL_min(fragment.range.length + 1, get_length(manager) - fragment.range.start)};
		case TEXT_GRANULARITY_LINE: {
			const TextLineFragment line = text_layout_manager_get_line_for(manager, offset, false);
			return (StringRange){line.start, line.end - line.start};
		}
		case TEXT_GRANULARITY_SENTENCE: {
			const TextWord sentence = text_find_sentence(get_string(manager, fragment.range.start), fragment.range.length, offset - fragment.range.start, false);
			if (sentence.found) return (StringRange){fragment.range.start + sentence.start, sentence.end - sentence.start};
			return fragment.range;
		}
		default: return (StringRange){offset, 0};
	}
}

TextSelection text_selection_at_point(TextLayoutManager *manager, SDL_FPoint point, TextGranularity granularity) {
	TextSelection selection = {.granularity = granularity};
	if (granularity == TEXT_GRANULARITY_CHARACTER) {
		TextLineFragment line;
		selection.anchor = selection.caret = get_offset_at(manager, point, &selection.upstream, &line);
		return selection;
	}
	const StringRange unit = get_unit(manager, text_selection_get_character_at(manager, point), granularity);
	selection.anchor = unit.start;
	selection.caret = unit.start + unit.length;
	return selection;
}

TextSelection text_selection_extend_to_point(TextLayoutManager *manager, TextSelection initial, SDL_FPoint point) {
	TextSelection selection = {.anchor = initial.anchor, .granularity = initial.granularity};
	if (initial.granularity == TEXT_GRANULARITY_CHARACTER) {
		TextLineFragment line;
		selection.caret = get_offset_at(manager, point, &selection.upstream, &line);
		return selection;
	}
	const size_t offset = text_selection_get_character_at(manager, point), start = text_selection_get_start(&initial), end = text_selection_get_end(&initial);
	const StringRange unit = get_unit(manager, offset, initial.granularity);
	const bool backward = offset < start;
	selection.anchor = backward ? end : start;
	selection.caret = backward ? unit.start : offset >= end ? SDL_max(unit.start + unit.length, end) : end;
	return selection;
}

TextSelection text_selection_enclosing(TextLayoutManager *manager, TextSelection selection, TextGranularity granularity) {
	const size_t start = text_selection_get_start(&selection), end = text_selection_get_end(&selection);
	const StringRange first = get_unit(manager, start, granularity), last = get_unit(manager, end > start ? text_layout_manager_step(manager, end, true) : end, granularity);
	return (TextSelection){.anchor = first.start, .caret = SDL_max(last.start + last.length, end), .granularity = granularity};
}

int text_selection_get_columns(TextLayoutManager *manager, SDL_FPoint from, SDL_FPoint to, TextSelection *selections, int max) {
	const float top = SDL_min(from.y, to.y), bottom = SDL_max(from.y, to.y);
	TextLineFragment line = text_layout_manager_get_line_at(manager, (SDL_FPoint){from.x, SDL_max(top, 0)});
	int count = 0;
	do {
		const size_t start = text_layout_manager_get_offset(manager, &line, from.x), end = text_layout_manager_get_offset(manager, &line, to.x);
		if (count < max && (start != end || !count)) selections[count++] = (TextSelection){.anchor = start, .caret = end};
	} while (text_layout_manager_get_adjacent_line(manager, &line, false, &line) && line.y < bottom);
	return count;
}

// MARK: ---删除---
StringRange text_selection_get_deletion_range(TextLayoutManager *manager, TextSelection selection, TextDirection direction, TextDestination destination, bool decomposes) {
	if (!text_selection_is_empty(&selection)) return text_selection_get_range(&selection);
	TextSelection moved = text_selection_move(manager, selection, direction, destination, true);
	if (decomposes && moved.caret < selection.caret) { // 只退回一个码位
		moved.caret = selection.caret - 1;
		while (moved.caret && ((Uint8)*get_string(manager, moved.caret) & 0xC0) == 0x80) moved.caret--;
	}
	return text_selection_get_range(&moved);
}
