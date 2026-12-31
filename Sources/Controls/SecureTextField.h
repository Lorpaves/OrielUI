#pragma once
#include "TextField.h"

// 密码框，用法与 NSSecureTextField 相同，每个字显示为一个圆点。内容、回调和大小都使用其中的 field：
//
//	SecureTextField *password = secure_text_field_create();
//	text_field_set_placeholder(&password->field, "密码");
//	password->field.on_submit = sign_in; // 其中读取 field->text
//	view_add_subview(form, secure_text_field_as_view(password));
//	view_release(secure_text_field_as_view(password));
//
// 不能拷贝和剪切，可以粘贴。双击时全选，按词移动时每次移动一个字，看不出内容。
// 正在输入时，其他应用读不到按键（只有 macOS），输入法不提供候选。
typedef struct SecureTextField {
	union {
		View base;
		TextField field;
	};
} SecureTextField;

SecureTextField *secure_text_field_create(void);
static inline View *secure_text_field_as_view(SecureTextField *control) { return control ? &control->base : NULL; }
bool secure_text_field_init(SecureTextField *secure);
void secure_text_field_deinit(SecureTextField *secure);
