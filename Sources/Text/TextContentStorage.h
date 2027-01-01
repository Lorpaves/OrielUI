#pragma once
#include "AttributedText.h"

// 可以编辑的富文本，用法与 NSTextContentStorage 相同。一份内容可以同时由几个 TextLayoutManager 排版，
// 如分成两栏对照显示，修改之后它们一起更新。位置都以字节为单位。
//
//	text_content_storage_begin_editing(storage); // 几次修改合并为一次通知
//	text_content_storage_replace_string(storage, (StringRange){0, 5}, "标题", 6, (TextStyle){0});
//	text_content_storage_add_style(storage, (StringRange){0, 6}, (TextStyle){TEXT_WEIGHT, .weight = FONT_WEIGHT_BOLD});
//	text_content_storage_end_editing(storage);
typedef struct TextContentStorage TextContentStorage;
typedef struct TextLayoutManager TextLayoutManager;

// 一段文字，与 NSTextParagraph 相同。
typedef struct TextElement {
	StringRange range;         // 包括末尾的换行符
	StringRange content_range; // 不包括换行符，与 paragraphContentRange 相同
} TextElement;

// 都可以省略。里面不能修改内容。
typedef struct TextContentStorageDelegate {
	// 显示 range 这一段时，用返回的内容代替，与 textContentStorage:textParagraphWithRange: 相同，如隐藏 Markdown 的标记。
	// 长度需要与 range 相同，不包括换行符。返回一份引用，返回 NULL 时使用原来的。
	AttributedText *(SDLCALL *paragraph_for_range)(TextContentStorage *storage, StringRange range);
	// 返回 false 时不显示这一段，用于折叠，与 textContentManager:shouldEnumerateTextElement:options: 相同。
	// 需要重新询问时调用 text_content_storage_invalidate。
	bool (SDLCALL *should_enumerate_paragraph)(TextContentStorage *storage, StringRange range);
	// 修改之后调用，old_range 在修改之后成为 new_range。全部 TextLayoutManager 已经更新。
	void (SDLCALL *did_edit)(TextContentStorage *storage, StringRange old_range, StringRange new_range);
} TextContentStorageDelegate;

// 自定义的内容来源，与 NSTextContentManager 的子类和 NSTextElementProvider 用途相同。内容不在 AttributedText 中时使用，
// 如日志、数据库或者自己的编辑模型。只在用到一段时才读取它，不需要拼成一整个字符串。全部在主线程调用。
typedef struct TextContentSource {
	size_t (SDLCALL *get_length)(void *context); // 一共多少字节
	// offset 所在的一段，包括末尾的换行符。段落首尾相连，只有最后一段没有换行符，它可以没有内容。需要足够快，载入时每一段都会调用。
	StringRange (SDLCALL *get_paragraph)(void *context, size_t offset);
	// 一整段的内容和样式，range 为 get_paragraph 返回的，长度需要相同。返回一份引用。可以有图片附件，不能有视图附件。
	AttributedText *(SDLCALL *copy_paragraph)(void *context, StringRange range);
	// 把 range 换成 replacement，它为 NULL 时删除，返回是否成功。没有设置时不能修改。
	bool (SDLCALL *replace)(void *context, StringRange range, const AttributedText *replacement);
} TextContentSource;

TextContentStorage *text_content_storage_create(void); // 返回一份引用
// source 会复制。context 传给它的每个函数，最后调用 destroy_context。
TextContentStorage *text_content_storage_create_with_source(const TextContentSource *source, void *context, void (SDLCALL *destroy_context)(void *context));
// 来源的内容不是通过 storage 改变的，如日志增加了几行，之后调用。old_range 在改变之后成为 new_range。
void text_content_storage_source_did_change(TextContentStorage *storage, StringRange old_range, StringRange new_range);
TextContentStorage *text_content_storage_retain(TextContentStorage *storage);
void text_content_storage_release(TextContentStorage *storage);
void text_content_storage_set_delegate(TextContentStorage *storage, const TextContentStorageDelegate *delegate); // 复制，NULL 为清除
void text_content_storage_set_context(TextContentStorage *storage, void *context, void (SDLCALL *destroy_context)(void *context));
void *text_content_storage_get_context(const TextContentStorage *storage);

// MARK: ---内容---
// 全部内容。借用，只能用下面的方法修改。使用自定义的来源时需要读取每一段，很慢，只读取一部分时用下面的几个函数。
const AttributedText *text_content_storage_get_text(const TextContentStorage *storage);
const char *text_content_storage_get_string(const TextContentStorage *storage);
size_t text_content_storage_get_length(const TextContentStorage *storage);
AttributedText *text_content_storage_copy(const TextContentStorage *storage, StringRange range); // 返回一份引用
TextStyle text_content_storage_get_style(const TextContentStorage *storage, size_t offset, StringRange *effective); // 与 attributed_text_get_style 相同
ParagraphStyle text_content_storage_get_paragraph_style(const TextContentStorage *storage, size_t offset);
const TextAttachment *text_content_storage_get_attachment(const TextContentStorage *storage, size_t offset);
bool text_content_storage_is_paragraph_start(const TextContentStorage *storage, size_t offset);
bool text_content_storage_set_text(TextContentStorage *storage, const AttributedText *text); // 复制，NULL 为清空
bool text_content_storage_replace(TextContentStorage *storage, StringRange range, const AttributedText *replacement);
bool text_content_storage_replace_string(TextContentStorage *storage, StringRange range, const char *string, size_t length, TextStyle style);
bool text_content_storage_add_style(TextContentStorage *storage, StringRange range, TextStyle style);
bool text_content_storage_set_style(TextContentStorage *storage, StringRange range, TextStyle style);
bool text_content_storage_remove_attributes(TextContentStorage *storage, StringRange range, Uint32 attributes);
bool text_content_storage_set_paragraph(TextContentStorage *storage, StringRange range, ParagraphStyle style);
// 与 performEditingTransactionUsingBlock: 相同，可以嵌套，最外层结束时通知一次。中间不能查询排版。
void text_content_storage_begin_editing(TextContentStorage *storage);
void text_content_storage_end_editing(TextContentStorage *storage);
// 代理的结果改变之后，重新排版 range 所在的段落，如折叠和展开。
void text_content_storage_invalidate(TextContentStorage *storage, StringRange range);

// MARK: ---段落---
TextElement text_content_storage_get_paragraph(const TextContentStorage *storage, size_t offset);
// 从 offset 所在的段落开始依次调用 body，返回 false 时停止。reverse 为真时从后向前。
void text_content_storage_enumerate_paragraphs(const TextContentStorage *storage, size_t offset, bool reverse,
	bool (SDLCALL *body)(void *context, const TextElement *paragraph), void *context);

// MARK: ---内部---
// 包含 offset 所在的一整段的内容。text 中的位置加上 origin 为在全文中的位置。借用，修改内容或者再读取几段之后不再有效。
typedef struct TextSlice {
	const AttributedText *text;
	const char *string;
	size_t origin;
} TextSlice;
TextSlice text_content_storage_get_slice(const TextContentStorage *storage, size_t offset);
bool text_content_storage_has_source(const TextContentStorage *storage);
bool text_content_storage_add_layout_manager(TextContentStorage *storage, TextLayoutManager *manager);
void text_content_storage_remove_layout_manager(TextContentStorage *storage, TextLayoutManager *manager);
const TextContentStorageDelegate *text_content_storage_get_delegate(const TextContentStorage *storage);
