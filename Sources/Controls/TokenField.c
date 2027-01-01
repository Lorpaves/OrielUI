#include "TokenField.h"
#include "Label.h"
#include "TextEditing.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSTokenAttachmentCell 中读取。
#define TOKEN_HEIGHT 16.0f
#define TOKEN_PADDING 13.0f // 底色的边缘到文字
#define TOKEN_MARGIN 3.0f   // 两个标签之间各留一半
#define TOKEN_RADIUS 3.0f
#define FIELD_HEIGHT 24.0f
#define FIELD_PADDING 4.0f
#define FIELD_RADIUS 6.0f
#define ATTACHMENT "\xEF\xBF\xBC" // 附件在文字中的字符

typedef struct Token {
	View base; // 左右的空白
	View body;
	Label label;
} Token;

static const ViewClass *text_class;
static const ViewResponder *text_responder;

static TokenField *to_field(const View *view) {
	return TO_VIEW(view, TokenField);
}

// MARK: ---标签---
static void SDLCALL deinit_token(View *view) {
	label_deinit(&TO_VIEW(view, Token)->label);
}

static const ViewClass token_class = {.deinit = deinit_token};

// 由 field 持有，直到它销毁。
static Token *create_token(TokenField *field, const char *string) {
	Token **grown = SDL_realloc(field->views, (size_t)(field->view_count + 1) * sizeof *grown), *token = calloc(1, sizeof *token);
	if (grown) field->views = grown;
	if (!grown || !token) {
		free(token);
		return NULL;
	}
	view_init(&token->base);
	view_manage_allocation(&token->base);
	token->base.view_class = &token_class;
	token->base.padding = (EdgeInset){.left = TOKEN_MARGIN, .right = TOKEN_MARGIN};
	token->base.user_interaction_enabled = false; // 点击由输入框处理，与文字相同
	view_init(&token->body);
	token->body.sizing_rule_vertical = SIZING_RULE_FIXED;
	token->body.height = TOKEN_HEIGHT;
	token->body.padding = (EdgeInset){.left = TOKEN_PADDING, .right = TOKEN_PADDING};
	token->body.alignment_y = 0.5f;
	token->body.corner_radius = (CornerRadii){TOKEN_RADIUS, TOKEN_RADIUS, TOKEN_RADIUS, TOKEN_RADIUS};
	token->body.background = background_color(color_create_dynamic((SDL_Color){208, 218, 251, 255}, (SDL_Color){79, 91, 123, 255})); // 系统用图片资源画，代码中没有数值，由截图得到。不随强调色变化
	label_init(&token->label, string);
	label_set_font(&token->label, 13, FONT_WEIGHT_REGULAR);
	label_set_text_color(&token->label, COLOR_LABEL);
	token->label.max_lines = 1;
	view_add_subview(&token->body, &token->label.base);
	view_add_subview(&token->base, &token->body);
	field->views[field->view_count++] = token;
	return token;
}

// MARK: ---文字---
static AttributedText *copy_range(const TokenField *field, StringRange range) {
	return text_content_storage_copy(field->text.storage, range);
}

static char *create_trimmed(const char *text, size_t length) {
	while (length && SDL_isspace((Uint8)*text)) text++, length--;
	while (length && SDL_isspace((Uint8)text[length - 1])) length--;
	return length ? SDL_strndup(text, length) : NULL;
}

// text 开头是否为分隔的字，返回它的字节数。
static size_t match_separator(const TokenField *field, const char *text) {
	if (*text == '\n') return 1;
	for (const char *p = field->separators ? field->separators : ""; *p;) {
		const char *start = p;
		SDL_StepUTF8(&p, NULL);
		if (SDL_strncmp(text, start, (size_t)(p - start)) == 0) return (size_t)(p - start);
	}
	return 0;
}

static void append_piece(TokenField *field, AttributedText *out, const char *text, size_t length, bool *added) {
	char *string = create_trimmed(text, length);
	if (!string) return;
	Token *token = !field->should_add || field->should_add(field, string) ? create_token(field, string) : NULL;
	if (token) attributed_text_append_attachment(out, (TextAttachment){.view = &token->base, .alignment = TEXT_ATTACHMENT_CENTER}, (TextStyle){0});
	else attributed_text_append(out, string, (TextStyle){0}); // 不允许的仍然是文字
	*added |= token != NULL;
	SDL_free(string);
}

// 把 [start, end) 中的文字换成标签，其中没有附件。没有分隔的最后一段，finishes 为真时才换。返回是否有变化。
static bool convert(TokenField *field, const char *text, size_t start, size_t end, bool finishes) {
	const char *piece = text + start, *const stop = text + end;
	bool changes = false, added = false;
	for (const char *p = piece; p < stop && !changes; p++) changes = match_separator(field, p);
	if (!changes && !finishes) return false;
	AttributedText *out = attributed_text_create(NULL);
	if (!out) return false;
	for (const char *p = piece; p < stop;) {
		const size_t length = match_separator(field, p);
		if (!length) {
			p++;
			continue;
		}
		append_piece(field, out, piece, (size_t)(p - piece), &added);
		p = piece = p + length;
	}
	if (finishes) append_piece(field, out, piece, (size_t)(stop - piece), &added);
	else attributed_text_append(out, piece, (TextStyle){0}); // 后面没有别的内容，text 在这里结束
	if (added || changes) {
		text_view_select(&field->text, start, end);
		text_view_insert_attributed_text(&field->text, out);
	}
	attributed_text_destroy(out);
	return added || changes;
}

// 从后往前处理每一段文字，前面的位置不变。
static bool tokenize(TokenField *field, bool finishes) {
	AttributedText *all = copy_range(field, (StringRange){0, text_view_get_length(&field->text)});
	char *text = all ? SDL_strdup(attributed_text_get_string(all)) : NULL;
	attributed_text_destroy(all);
	bool changed = false;
	size_t end = text ? SDL_strlen(text) : 0;
	while (text && end) {
		size_t start = end;
		while (start && !(start >= 3 && SDL_strncmp(text + start - 3, ATTACHMENT, 3) == 0)) start--;
		if (start < end) {
			text[end] = 0;
			changed |= convert(field, text, start, end, finishes);
		}
		end = start >= 3 ? start - 3 : 0;
	}
	SDL_free(text);
	if (changed) field->loaded = false;
	return changed;
}

void token_field_tokenize(TokenField *field) {
	tokenize(field, true);
}

// MARK: ---读取---
static void add_string(TokenField *field, char *string) {
	char **grown = string ? SDL_realloc(field->tokens, (size_t)(field->token_count + 1) * sizeof *grown) : NULL;
	if (grown) {
		field->tokens = grown;
		grown[field->token_count++] = string;
	} else {
		SDL_free(string);
	}
}

static void clear_strings(TokenField *field) {
	for (int i = 0; i < field->token_count; i++) SDL_free(field->tokens[i]);
	SDL_free(field->tokens);
	field->tokens = NULL;
	field->token_count = 0;
	field->loaded = false;
}

// 依次读取 range 中的标签和文字。
static void load_range(TokenField *field, StringRange range) {
	AttributedText *text = copy_range(field, range);
	int count = 0;
	const TextStyleRun *runs = text ? attributed_text_get_runs(text, &count) : NULL;
	const char *string = text ? attributed_text_get_string(text) : "";
	clear_strings(field);
	for (int i = 0; i < count; i++) {
		const size_t end = i + 1 < count ? runs[i + 1].start : attributed_text_get_length(text);
		const View *view = runs[i].attachment.view;
		if (view) add_string(field, SDL_strdup(label_get_text(&TO_VIEW(view, Token)->label)));
		else add_string(field, create_trimmed(string + runs[i].start, end - runs[i].start));
	}
	attributed_text_destroy(text);
}

static void load(TokenField *field) {
	if (field->loaded) return;
	load_range(field, (StringRange){0, text_view_get_length(&field->text)});
	field->loaded = true;
}

int token_field_get_count(TokenField *field) {
	load(field);
	return field->token_count;
}

const char *token_field_get_token(TokenField *field, int index) {
	load(field);
	return index >= 0 && index < field->token_count ? field->tokens[index] : NULL;
}

// MARK: ---响应---
static void SDLCALL text_changed(TextView *text) {
	TokenField *field = TO_VIEW(&text->base, TokenField);
	field->loaded = false;
	tokenize(field, false);
	if (field->on_change) field->on_change(field); // 里面可能释放 field
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	TokenField *field = to_field(view);
	const bool is_return = press->key == SDLK_RETURN || press->key == SDLK_KP_ENTER;
	if (!is_return || field->text.mark_length || !field->text.editable) return text_responder->press_began(view, press);
	if (tokenize(field, true)) {
		if (field->on_change) field->on_change(field);
	} else if (field->on_submit) {
		field->on_submit(field);
	}
	return true;
}

static void SDLCALL first_responder_changed(View *view) {
	TokenField *field = to_field(view);
	text_responder->first_responder_changed(view);
	if (!view->is_first_responder && tokenize(field, true) && field->on_change) field->on_change(field);
}

// 拷贝时为用逗号隔开的文字。
static void copy_selection(TokenField *field) {
	size_t start, end, size = 1;
	text_view_get_selection(&field->text, &start, &end);
	load_range(field, (StringRange){start, end - start});
	for (int i = 0; i < field->token_count; i++) size += SDL_strlen(field->tokens[i]) + 2;
	char *joined = field->token_count ? SDL_calloc(1, size) : NULL;
	for (int i = 0; joined && i < field->token_count; i++) {
		if (i) SDL_strlcat(joined, ", ", size);
		SDL_strlcat(joined, field->tokens[i], size);
	}
	if (joined) text_copy_to_clipboard(joined, SDL_strlen(joined));
	SDL_free(joined);
	field->loaded = false;
}

static void SDLCALL perform_command(View *view, Command command) {
	if (command == COMMAND_COPY || command == COMMAND_CUT) copy_selection(to_field(view));
	if (command != COMMAND_COPY) text_responder->perform_command(view, command == COMMAND_CUT ? COMMAND_DELETE : command);
}

// MARK: ---LifeCycle---
void token_field_set_placeholder(TokenField *field, const char *placeholder) {
	text_view_set_placeholder(&field->text, placeholder);
}

bool token_field_set_separators(TokenField *field, const char *separators) {
	char *copied = SDL_strdup(separators ? separators : "");
	if (!copied) return false;
	SDL_free(field->separators);
	field->separators = copied;
	return true;
}

bool token_field_set_tokens(TokenField *field, const char *const *tokens, int count) {
	AttributedText *text = attributed_text_create(NULL);
	bool ok = text;
	for (int i = 0; ok && i < count; i++) {
		Token *token = create_token(field, tokens[i]);
		ok = token;
		if (ok) attributed_text_append_attachment(text, (TextAttachment){.view = &token->base, .alignment = TEXT_ATTACHMENT_CENTER}, (TextStyle){0});
	}
	ok = ok && text_view_set_attributed_text(&field->text, text);
	attributed_text_destroy(text);
	field->loaded = false;
	return ok;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	TokenField *field = to_field(view);
	static char text[1024]; // 读屏软件立即复制
	load(field);
	*text = 0;
	for (int i = 0; i < field->token_count; i++) {
		if (i) SDL_strlcat(text, ", ", sizeof text);
		SDL_strlcat(text, field->tokens[i], sizeof text);
	}
	text_class->get_accessibility(view, element);
	element->role = ACCESSIBILITY_ROLE_TEXT_FIELD;
	element->text = text;
}

static void SDLCALL deinit_field(View *view) {
	TokenField *field = to_field(view);
	text_class->deinit(view);
	for (int i = 0; i < field->view_count; i++) view_release(&field->views[i]->base);
	SDL_free(field->views);
	clear_strings(field);
	SDL_free(field->separators);
	field->views = NULL;
	field->view_count = 0;
	field->separators = NULL;
}

static void prepare_classes(const View *base, const ViewClass **view_class, const ViewResponder **responder) {
	static ViewClass field_class;
	static ViewResponder field_responder;
	if (!text_class) {
		text_class = base->view_class;
		text_responder = base->responder;
		field_class = view_class_inherit(text_class);
		field_class.get_accessibility = get_accessibility;
		field_class.accessibility_text = NULL; // 位置与标签的文字对不上
		field_class.deinit = deinit_field;
		field_responder = *text_responder;
		field_responder.press_began = press_began;
		field_responder.first_responder_changed = first_responder_changed;
		field_responder.perform_command = perform_command;
	}
	*view_class = &field_class;
	*responder = &field_responder;
}

TokenField *token_field_create(void) {
	TokenField *field = calloc(1, sizeof *field);
	if (!field) return NULL;
	View *base = &field->base;
	if (!text_view_init(&field->text, NULL)) {
		free(field);
		return NULL;
	}
	view_manage_allocation(base);
	prepare_classes(base, &base->view_class, &base->responder);
	base->sizing_rule_horizontal = SIZING_RULE_GROW;
	base->sizing_rule_vertical = SIZING_RULE_FIT;
	base->min_height = FIELD_HEIGHT;
	base->padding = (EdgeInset){FIELD_PADDING, FIELD_PADDING, FIELD_PADDING, FIELD_PADDING};
	base->corner_radius = (CornerRadii){FIELD_RADIUS, FIELD_RADIUS, FIELD_RADIUS, FIELD_RADIUS};
	base->background = background_color(color_create_dynamic((SDL_Color){255, 255, 255, 217}, (SDL_Color){22, 22, 22, 217})); // 与 TextField 相同
	base->border = (Border){.width = 1, .color = color_create_dynamic((SDL_Color){0, 0, 0, 20}, (SDL_Color){255, 255, 255, 12})};
	field->text.inserts_tabs = false;
	field->text.on_change = text_changed;
	if (token_field_set_separators(field, ",，")) return field;
	view_release(base);
	return NULL;
}
