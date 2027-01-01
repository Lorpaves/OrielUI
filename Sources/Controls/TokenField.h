#pragma once
#include "TextView.h"

typedef struct TokenField TokenField;

// 标签输入框，用法与 NSTokenField 相同，如收件人和标签。输入逗号或按回车之后，前面的文字变成一个标签。
//
//	static void SDLCALL save_tags(TokenField *field) { for (int i = 0; i < token_field_get_count(field); i++) ...token_field_get_token(field, i)...; }
//
//	TokenField *tags = token_field_create();
//	token_field_set_tokens(tags, (const char *const[]){"工作", "重要"}, 2);
//	tags->on_change = save_tags;
//
// 在 TextView 的基础上实现：光标可以停在标签之间，可以选中、删除、拖动和撤销，放不下时换行，高度跟随内容。
// 拷贝时为用逗号隔开的文字，粘贴这样的文字会变成几个标签。不再输入时，剩下的文字也变成标签。
struct TokenField {
	union {
		View base;
		TextView text; // on_change、on_selection_change 和 should_change 由 TokenField 使用
	};
	void (SDLCALL *on_change)(TokenField *field); // 用户增加或删除了标签之后调用，里面可以释放控件自己
	void (SDLCALL *on_submit)(TokenField *field); // 没有剩下的文字时按回车
	// 剩下的文字变成标签之前调用，返回 false 时不变，如不是有效的邮箱。与 tokenField:shouldAddObjects:atIndex: 相同。
	bool (SDLCALL *should_add)(TokenField *field, const char *token);

	// 以下由 TokenField 管理。
	char *separators; // 用 token_field_set_separators 修改
	struct Token **views; // 创建过的全部标签，撤销时还会用到
	int view_count;
	char **tokens;    // token_field_get_token 返回的内容
	int token_count;
	bool loaded;
};

TokenField *token_field_create(void);
static inline View *token_field_as_view(TokenField *field) { return field ? &field->base : NULL; }
void token_field_set_placeholder(TokenField *field, const char *placeholder);
bool token_field_set_separators(TokenField *field, const char *separators); // 哪些字结束一个标签，默认为半角和全角的逗号
bool token_field_set_tokens(TokenField *field, const char *const *tokens, int count); // 代替全部，不能撤销，不调用 on_change
int token_field_get_count(TokenField *field); // 包括还没有变成标签的文字
const char *token_field_get_token(TokenField *field, int index); // 下次修改之前有效，超出范围时为 NULL
void token_field_tokenize(TokenField *field); // 把剩下的文字变成标签
