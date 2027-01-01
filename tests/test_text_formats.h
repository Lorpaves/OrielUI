#pragma once
#include "test_rich_text.h"
#include "Text/TextFormats.h"

// 每一段样式写成一行文字：内容用 [] 括起来，后面为设置了的样式。
static char *describe_text(const AttributedText *text) {
	static char result[16384];
	int count;
	const TextStyleRun *runs = attributed_text_get_runs(text, &count);
	const char *string = attributed_text_get_string(text);
	*result = 0;
	#define ADD(...) do { char part[300]; SDL_snprintf(part, sizeof part, __VA_ARGS__); SDL_strlcat(result, part, sizeof result); } while (0)
	for (int i = 0; i < count; i++) {
		const size_t end = i + 1 < count ? runs[i + 1].start : attributed_text_get_length(text);
		const TextStyle *s = &runs[i].style;
		const ParagraphStyle *p = &runs[i].paragraph;
		char content[256];
		SDL_strlcpy(content, string + runs[i].start, SDL_min(end - runs[i].start + 1, sizeof content));
		for (char *c = content; *c; c++) if (*c == '\n') *c = '|';
		ADD("[%s]", runs[i].attachment.image ? "image" : content);
		if (s->attributes & TEXT_SIZE) ADD(" %g", (double)s->size);
		if (s->attributes & TEXT_WEIGHT) ADD(" b");
		if (s->attributes & TEXT_ITALIC) ADD(" i");
		if (s->attributes & TEXT_MONOSPACED) ADD(" mono");
		if (s->attributes & TEXT_UNDERLINE) ADD(" u");
		if (s->attributes & TEXT_STRIKETHROUGH) ADD(" s");
		if (s->attributes & TEXT_COLOR) ADD(" #%02x%02x%02x", s->color.r, s->color.g, s->color.b);
		if (s->attributes & TEXT_BACKGROUND) ADD(" on#%02x%02x%02x", s->background.r, s->background.g, s->background.b);
		if (s->attributes & TEXT_BASELINE_OFFSET) ADD(s->baseline_offset > 0 ? " up" : " down");
		if (s->attributes & TEXT_LINK) ADD(" <%s>", s->link);
		if (p->alignment) ADD(" align%d", p->alignment);
		if (p->spacing > 0) ADD(" after%g", (double)p->spacing);
		if (p->list_marker) ADD(" list%d.%d.%d", p->list_marker, p->list_level, p->list_start);
		if (p->cell) ADD(" (%d,%d %dx%d/%d)", p->cell->row, p->cell->column, p->cell->row_span, p->cell->column_span, text_table_get_column_count(p->cell->table));
		if (text_table_cell_get_depth(p->cell) > 1) ADD("@%d", text_table_cell_get_depth(p->cell));
		ADD("\n");
	}
	#undef ADD
	return result;
}

static bool parses_to(AttributedText *text, const char *expected) {
	const char *found = text ? describe_text(text) : "";
	const bool same = SDL_strcmp(found, expected) == 0;
	if (!same) fprintf(stderr, "得到：\n%s应为：\n%s", found, expected);
	attributed_text_destroy(text);
	return same;
}

static bool html_is(const char *html, const char *expected) {
	return parses_to(attributed_text_create_html(html, SDL_strlen(html)), expected);
}

static const char word_rtf[] = "{\\rtf1\\adeflang1025\\ansi\\ansicpg936\\uc2\\deff0{\\fonttbl{\\f0\\fbidi \\froman\\fcharset0\\fprq2 Times New Roman;}{\\f13\\fbidi \\fnil\\fcharset134\\fprq2 SimSun{\\*\\falt \\'cb\\'ce\\'cc\\'e5};}{\\f37\\fmodern Courier New;}}{\\colortbl;\\red0\\green0\\blue0;\\red255\\green0\\blue0;}{\\stylesheet{\\s0 Normal;}}{\\*\\listtable{\\list{\\listlevel\\levelnfc2\\levelstartat4{\\leveltext\\'02\\'00.;}{\\levelnumbers\\'01;}}\\listid77}}{\\*\\listoverridetable{\\listoverride\\listid77\\listoverridecount0\\ls3}}{\\info{\\author me}}\\pard\\plain \\ltrpar\\sa160 {\\rtlch\\ltrch\\b\\f0\\fs28 Head}{\\par }\\pard\\plain {\\f13\\fs24 \\'d6\\'d0\\'ce\\'c4}{\\fs24  \\u8212\\'a1\\'aa dash {\\v hidden}\\super 2\\nosupersub  \\highlight2 hi}\\par \\pard\\ls3\\ilvl0 {\\listtext iv.\\tab}four\\par \\pard\\trowd\\clvmgf\\clbrdrt\\brdrs\\cellx1000\\clbrdrt\\brdrs\\cellx3000\\pard\\intbl a\\cell b\\cell\\row\\trowd\\clvmrg\\clbrdrt\\brdrs\\cellx1000\\clbrdrt\\brdrs\\cellx2000\\clbrdrt\\brdrs\\cellx3000\\pard\\intbl\\cell c\\cell d\\cell\\row\\pard {\\field{\\*\\fldinst HYPERLINK \"https://a.b/?q=1\"}{\\fldrslt{\\ul\\cf2 go}}} {\\*\\unknown skip {me}}end}";

static void test_html_import(void) {
	// 依次为浏览器、代码编辑器、在线文档、Word 和电子表格的写法。
	assert(html_is("<meta charset='utf-8'><h2 style=\"box-sizing: border-box; margin-top: 24px; margin-bottom: 16px; font-size: 1.5em; font-weight: 600; color: rgb(31, 35, 40); font-family: -apple-system, BlinkMacSystemFont; white-space: normal; background-color: rgb(255, 255, 255);\">Install &amp; run</h2><p style=\"margin-top: 0px; margin-bottom: 16px; font-size: 16px; color: rgb(31, 35, 40);\">Use <code style=\"padding: 0.2em 0.4em; background-color: rgba(129, 139, 152, 0.12); font-family: ui-monospace, SFMono-Regular; font-size: 13.6px;\">npm i</code><span> </span>or <a href=\"https://a.b/c\" style=\"color: rgb(9, 105, 218); text-decoration: underline;\">docs</a>.</p><ul dir=\"auto\" style=\"padding-left: 2em;\"><li style=\"box-sizing: border-box;\">one</li><li>two<ul><li>deep</li></ul></li></ul><table><thead><tr><th>Name</th><th align=\"right\">Size</th></tr></thead><tbody><tr><td>a</td><td align=\"right\">1</td></tr><tr><td colspan=\"2\">both</td></tr></tbody></table><p>after</p><br class=\"Apple-interchange-newline\">",
		"[Install & run|] 24 b after16\n[Use ] 16 after16\n[npm i] 13.6 mono on#818b98 after16\n[ or ] 16 after16\n[docs] 16 <https://a.b/c> after16\n[.|] 16 after16\n"
		"[one|two|] list1.0.0\n[deep|] list2.1.0\n[Name|] b align2 (0,0 1x1/2)\n[Size|] b align3 (0,1 1x1/2)\n[a|] (1,0 1x1/2)\n[1|] align3 (1,1 1x1/2)\n[both|] (2,0 1x2/2)\n[after] after13\n"));
	assert(html_is("<meta charset='utf-8'><div style=\"color: #d4d4d4;background-color: #1e1e1e;font-family: Menlo, Monaco, 'Courier New', monospace;font-weight: normal;font-size: 12px;line-height: 18px;white-space: pre;\"><div><span style=\"color: #569cd6;\">int</span><span style=\"color: #d4d4d4;\"> main() {</span></div><div><span style=\"color: #d4d4d4;\">    </span><span style=\"color: #c586c0;\">return</span><span style=\"color: #d4d4d4;\"> 0;</span></div><br><div><span style=\"color: #d4d4d4;\">}</span></div></div>",
		"[int] 12 mono #569cd6 on#1e1e1e\n[ main() {] 12 mono #d4d4d4 on#1e1e1e\n[|] 12 mono\n[    ] 12 mono #d4d4d4 on#1e1e1e\n[return] 12 mono #c586c0 on#1e1e1e\n[ 0;] 12 mono #d4d4d4 on#1e1e1e\n[||] 12 mono\n[}] 12 mono #d4d4d4 on#1e1e1e\n"));
	assert(html_is("<meta charset=\"utf-8\"><b style=\"font-weight:normal;\" id=\"docs-internal-guid-1\"><p dir=\"ltr\" style=\"line-height:1.38;margin-top:0pt;margin-bottom:0pt;\"><span style=\"font-size:11pt;font-family:Arial,sans-serif;color:#000000;background-color:transparent;font-weight:700;font-style:normal;text-decoration:none;vertical-align:baseline;white-space:pre-wrap;\">Bold</span><span style=\"font-size:11pt;color:#ff0000;font-weight:400;white-space:pre-wrap;\"> red  two</span></p><br /><ol style=\"margin-top:0;margin-bottom:0;\" start=\"3\"><li dir=\"ltr\" style=\"list-style-type:lower-alpha;font-size:11pt;\" aria-level=\"1\"><p dir=\"ltr\" style=\"margin-top:0pt;margin-bottom:0pt;\" role=\"presentation\"><span style=\"font-size:11pt;\">item</span></p></li></ol></b>", "[Bold] 11 b\n[ red  two] 11 #ff0000\n[|] 11\n[|]\n[item] 11 list6.0.3\n"));
	assert(html_is("<html xmlns:o=\"urn:schemas-microsoft-com:office:office\" xmlns=\"http://www.w3.org/TR/REC-html40\"><head><meta charset=utf-8><style><!-- /* Font Definitions */ @font-face {font-family:\"Cambria Math\"; panose-1:2 4 5 3;} /* Style */ p.MsoNormal, li.MsoNormal {mso-style-unhide:no; margin:0cm; font-size:12.0pt; font-family:\"Calibri\",sans-serif;} --></style></head><body lang=EN-US style='tab-interval:36.0pt'><!--StartFragment--><p class=MsoNormal><b>Bold</b> text<span style='mso-spacerun:yes'>  </span>x<o:p></o:p></p>\r\n<p class=MsoNormal align=center style='text-align:center'><span lang=EN-US style='color:#4472C4'>mid<o:p></o:p></span></p><!--EndFragment--></body></html>", "[Bold] 12 b\n[ text x|] 12\n[mid] 12 #4472c4 align2\n"));
	assert(html_is("<html><head><style>td {padding-top:1px; color:black; font-size:12.0pt; font-weight:400; text-align:general; border:none; white-space:nowrap;} .xl65 {border:.5pt solid windowtext; background:#FFFF00;}</style></head><body link=\"#0563C1\"><table border=0 cellpadding=0 cellspacing=0 width=174 style='border-collapse:collapse;width:130pt'><!--StartFragment--><col width=87 span=2 style='width:65pt'><tr height=21 style='height:16.0pt'><td height=21 class=xl65 width=87 style='height:16.0pt;width:65pt'>A1</td><td width=87 style='width:65pt'>B1</td></tr><tr height=21><td rowspan=2>2</td><td align=right>3.5</td></tr><tr><td>c</td></tr><!--EndFragment--></table></body></html>", "[A1|] 12 (0,0 1x1/2)\n[B1|] 12 (0,1 1x1/2)\n[2|] 12 (1,0 2x1/2)\n[3.5|] 12 align3 (1,1 1x1/2)\n[c|] 12 (2,1 1x1/2)\n"));
	// 不完整和不支持的内容。
	assert(html_is("<p>open <b>bold <i>both</b> still</p><table><tr><td>x<table><tr><td>in1</td><td>in2</td></tr><tr><td>in3</td></tr></table>y</table><li>stray<div>tail &unknown; &#x1F44D; a<b 3 < 4 <span style=\"display:none\">hidden</span></div><script>if (a < b) \"</p>\"</script><img src=\"http://x/y.png\" alt=\"pic\"><img src=\"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==\" width=20>", "[open ] after13\n[bold ] b after13\n[both] b i after13\n[ still|] after13\n[x|] (0,0 1x1/1)\n[in1|] (0,0 1x1/2)@2\n[in2|] (0,1 1x1/2)@2\n[in3|] (1,0 1x1/2)@2\n[y|] (0,0 1x1/1)\n[stray|tail &unknown; 👍 a|pic]\n[image]\n"));
	assert(html_is("", "") && html_is("<", "[<]\n") && html_is("a &lt; b &#0; &#xD800;", "[a < b &#0; &#xD800;]\n") && html_is("</td></table></p>x", "[x]\n"));
	assert(html_is("<pre>a\n  b\n</pre>c", "[a|  b|] mono\n[c]\n") && html_is("x<sup>2</sup>", "[x]\n[2] 9.75 up\n"));
	assert(html_is("a<span class='Apple-converted-space'>\xC2\xA0</span>b\xC2\xA0" "c", "[a b\xC2\xA0" "c]\n"));
	printf("PASS: %s\n", __func__);
}

static void test_rtf_import(void) {
	assert(parses_to(attributed_text_create_rtf(word_rtf, sizeof word_rtf - 1),
		"[Head|] 14 b after8\n[中文 — dash ] 12\n[2] 12 up\n[ ] 12\n[hi] 12 on#ff0000\n[|] 12\n[four|] list8.0.4\n[a|] (0,0 2x1/3)\n[b|] (0,1 1x2/3)\n[c|] (1,1 1x1/3)\n[d|] (1,2 1x1/3)\n[go] u #ff0000 <https://a.b/?q=1>\n[ end]\n"));
	assert(!attributed_text_create_rtf("plain", 5) && !attributed_text_create_rtf("", 0));
	static const char escaped[] = "{\\rtf1 a\\\nb\\par c\\{\\}\\\\\\u-10179 ?\\u-9139 ?}";
	assert(parses_to(attributed_text_create_rtf(escaped, sizeof escaped - 1), "[a|b|c{}\\👍]\n"));
	printf("PASS: %s\n", __func__);
}

// 写出再读取，内容和样式不变。
static void test_format_round_trip(void) {
	AttributedText *text = create_table_text(true, 0);
	attributed_text_append(text, "\n标题", (TextStyle){TEXT_SIZE | TEXT_WEIGHT, .size = 22, .weight = FONT_WEIGHT_BOLD});
	attributed_text_append(text, "  two  spaces\t", (TextStyle){TEXT_ITALIC | TEXT_UNDERLINE, .italic = true, .underline = TEXT_LINE_SINGLE});
	attributed_text_append(text, "<a & \"b\"> {c} \\ 👍", (TextStyle){TEXT_COLOR | TEXT_BACKGROUND | TEXT_STRIKETHROUGH, .color = {200, 10, 90, 255}, .background = {255, 240, 0, 255}, .strikethrough = TEXT_LINE_SINGLE});
	attributed_text_append(text, "link", (TextStyle){TEXT_LINK, .link = "https://a.b/?x=1&y=2"});
	attributed_text_append(text, "code", (TextStyle){TEXT_MONOSPACED, .monospaced = true});
	SDL_Surface *image = SDL_CreateSurface(3, 2, SDL_PIXELFORMAT_RGBA32);
	attributed_text_append_attachment(text, (TextAttachment){.image = image, .width = 30, .height = 20}, (TextStyle){0});
	SDL_DestroySurface(image);
	const size_t start = attributed_text_get_length(text) + 1;
	attributed_text_append(text, "\none\ntwo\ndeep\nthree\nright", (TextStyle){0});
	for (int i = 0; i < 4; i++) {
		static const size_t offsets[] = {0, 4, 8, 13};
		attributed_text_set_paragraph(text, (StringRange){start + offsets[i], 1}, (ParagraphStyle){.list_marker = i == 2 ? TEXT_LIST_SQUARE : TEXT_LIST_UPPER_ROMAN, .list_level = i == 2});
	}
	attributed_text_set_paragraph(text, (StringRange){attributed_text_get_length(text), 0}, (ParagraphStyle){.alignment = TEXT_ALIGN_RIGHT, .spacing = 7});
	for (int pass = 0; pass < 2; pass++) {
		size_t length;
		char *data = pass ? attributed_text_copy_rtf(text, &length) : attributed_text_copy_html(text, &length);
		AttributedText *again = pass ? attributed_text_create_rtf(data, length) : attributed_text_create_html(data, length);
		assert(data && length == SDL_strlen(data) && again);
		char *string = SDL_strdup(attributed_text_get_string(again));
		for (char *p = string; (p = SDL_strstr(p, "\xC2\xA0"));) { // HTML 中连续的空格需要写成不换行空格
			*p = ' ';
			SDL_memmove(p + 1, p + 2, SDL_strlen(p + 2) + 1);
		}
		assert(SDL_strcmp(string, attributed_text_get_string(text)) == 0);
		SDL_free(string);
		static const char *const words[] = {"after", "标题", "two  ", "{c}", "link", "code", "one", "deep", "three", "right", "sixth", "second"};
		for (size_t i = 0; i < SDL_arraysize(words); i++) {
			const StringRange a = attributed_text_find(text, words[i]), b = attributed_text_find(again, i == 2 ? "  " : words[i]);
			if (i == 2 && !b.length) continue;
			TextStyle first = attributed_text_get_style(text, a.start, NULL), second = attributed_text_get_style(again, b.start, NULL);
			if (!(first.attributes & TEXT_SIZE)) second.attributes &= ~(Uint32)TEXT_SIZE; // RTF 总是写明字号
			assert(text_style_equals(&first, &second));
			ParagraphStyle p = attributed_text_get_paragraph(text, a.start), q = attributed_text_get_paragraph(again, b.start);
			assert(!p.cell == !q.cell && (!p.cell || (p.cell->row == q.cell->row && p.cell->column == q.cell->column)));
			p.cell = q.cell = NULL;
			assert(paragraph_style_equals(&p, &q));
		}
		int count, images = 0;
		const TextStyleRun *runs = attributed_text_get_runs(again, &count);
		for (int i = 0; i < count; i++) images += runs[i].attachment.image && runs[i].attachment.width == 30 && runs[i].attachment.height == 20;
		assert(images == 1);
		attributed_text_destroy(again);
		SDL_free(data);
	}
	attributed_text_destroy(text);
	printf("PASS: %s\n", __func__);
}

// 随机改变、截断和重复内容，不能崩溃，结果总是完整的文字。
static void test_format_random(void) {
	static const char *const samples[] = {"<meta charset='utf-8'><h2 style=\"box-sizing: border-box; margin-top: 24px; margin-bottom: 16px; font-size: 1.5em; font-weight: 600; color: rgb(31, 35, 40); font-family: -apple-system, BlinkMacSystemFont; white-space: normal; background-color: rgb(255, 255, 255);\">Install &amp; run</h2><p style=\"margin-top: 0px; margin-bottom: 16px; font-size: 16px; color: rgb(31, 35, 40);\">Use <code style=\"padding: 0.2em 0.4em; background-color: rgba(129, 139, 152, 0.12); font-family: ui-monospace, SFMono-Regular; font-size: 13.6px;\">npm i</code><span> </span>or <a href=\"https://a.b/c\" style=\"color: rgb(9, 105, 218); text-decoration: underline;\">docs</a>.</p><ul dir=\"auto\" style=\"padding-left: 2em;\"><li style=\"box-sizing: border-box;\">one</li><li>two<ul><li>deep</li></ul></li></ul><table><thead><tr><th>Name</th><th align=\"right\">Size</th></tr></thead><tbody><tr><td>a</td><td align=\"right\">1</td></tr><tr><td colspan=\"2\">both</td></tr></tbody></table><p>after</p><br class=\"Apple-interchange-newline\">", "<html><head><style>td {padding-top:1px; color:black; font-size:12.0pt; font-weight:400; text-align:general; border:none; white-space:nowrap;} .xl65 {border:.5pt solid windowtext; background:#FFFF00;}</style></head><body link=\"#0563C1\"><table border=0 cellpadding=0 cellspacing=0 width=174 style='border-collapse:collapse;width:130pt'><!--StartFragment--><col width=87 span=2 style='width:65pt'><tr height=21 style='height:16.0pt'><td height=21 class=xl65 width=87 style='height:16.0pt;width:65pt'>A1</td><td width=87 style='width:65pt'>B1</td></tr><tr height=21><td rowspan=2>2</td><td align=right>3.5</td></tr><tr><td>c</td></tr><!--EndFragment--></table></body></html>", "<meta charset=\"utf-8\"><b style=\"font-weight:normal;\" id=\"docs-internal-guid-1\"><p dir=\"ltr\" style=\"line-height:1.38;margin-top:0pt;margin-bottom:0pt;\"><span style=\"font-size:11pt;font-family:Arial,sans-serif;color:#000000;background-color:transparent;font-weight:700;font-style:normal;text-decoration:none;vertical-align:baseline;white-space:pre-wrap;\">Bold</span><span style=\"font-size:11pt;color:#ff0000;font-weight:400;white-space:pre-wrap;\"> red  two</span></p><br /><ol style=\"margin-top:0;margin-bottom:0;\" start=\"3\"><li dir=\"ltr\" style=\"list-style-type:lower-alpha;font-size:11pt;\" aria-level=\"1\"><p dir=\"ltr\" style=\"margin-top:0pt;margin-bottom:0pt;\" role=\"presentation\"><span style=\"font-size:11pt;\">item</span></p></li></ol></b>", word_rtf, word_rtf};
	static const char *const parts[] = {"<td>", "</table>", "<table>", "<li>", "</ul>", "<style>p{", "}", "{", "\\cell ", "\\row ", "\\trowd ", "\\intbl ", "\\'", "\\u", "&#", "\"", "<", "\\pard ", "\\cellx5 ", "\\bin9 ", "\\itap2 ", "\\nestcell ", "\\nestrow ", "\\itap99 ", "<table><tr><td>", "<!--", "{\\pict\\pngblip 89504e", "colspan=99999999 ", "\\ls3 "};
	SDL_srand(5);
	for (int round = 0; round < 3000; round++) {
		char buffer[6000];
		const int sample = SDL_rand((int)SDL_arraysize(samples));
		SDL_strlcpy(buffer, samples[sample], sizeof buffer);
		for (int i = SDL_rand(8); i >= 0; i--) {
			const size_t length = SDL_strlen(buffer), at = sample > 2 ? 5 + (size_t)SDL_rand((Sint32)length - 5) : (size_t)SDL_rand((Sint32)length);
			const char *part = parts[SDL_rand((int)SDL_arraysize(parts))];
			const size_t size = SDL_strlen(part);
			switch (SDL_rand(4)) {
				case 0: buffer[at] = (char)(1 + SDL_rand(255)); break;
				case 1: if (at > 40) buffer[at] = 0; break;
				case 2: SDL_memmove(buffer + at, buffer + SDL_min(at + 9, length), length - SDL_min(at + 9, length) + 1); break;
				default:
					if (length + size + 1 > sizeof buffer) break;
					SDL_memmove(buffer + at + size, buffer + at, length - at + 1);
					SDL_memcpy(buffer + at, part, size);
					break;
			}
			if (SDL_strlen(buffer) < 10) break;
		}
		AttributedText *text = sample > 2 ? attributed_text_create_rtf(buffer, SDL_strlen(buffer)) : attributed_text_create_html(buffer, SDL_strlen(buffer));
		if (!text) continue;
		assert(SDL_strlen(attributed_text_get_string(text)) == attributed_text_get_length(text));
		char *html = attributed_text_copy_html(text, NULL), *rtf = attributed_text_copy_rtf(text, NULL);
		assert(html && rtf);
		SDL_free(html);
		SDL_free(rtf);
		attributed_text_destroy(text);
	}
	printf("PASS: %s\n", __func__);
}

static const void *SDLCALL provide_rich(void *userdata, const char *type, size_t *size) {
	const char *value = SDL_strcmp(type, (const char *)userdata) == 0 ? (*(const char *)userdata && SDL_strstr(type, "rtf") ? word_rtf : "<b>bold</b> and <table><tr><td>cell</table>") : "plain";
	*size = SDL_strlen(value);
	return value;
}

static void test_rich_paste(void) {
	View root;
	init_box(&root, 300, 200);
	TextView *view = add_text_view(&root, "xy");
	if (!begin_clipboard()) {
		end_clipboard();
		view_destroy(&root);
		printf("SKIP: %s\n", __func__);
		return;
	}
	// 其他应用拷贝的。不允许修改样式时只有文字。
	static const char *const html_types[] = {"text/plain;charset=utf-8", "text/html"}, *const rtf_types[] = {"text/plain;charset=utf-8", "text/rtf"};
	SDL_SetClipboardData(provide_rich, NULL, (void *)"text/html", html_types, 2);
	text_view_select(view, 1, 1);
	view_send_command(&root, COMMAND_PASTE);
	assert(SDL_strcmp(text_view_get_text(view), "xplainy") == 0);
	view_send_command(&root, COMMAND_UNDO);
	view->allows_editing_attributes = true;
	view_send_command(&root, COMMAND_PASTE);
	assert(SDL_strcmp(text_view_get_text(view), "xbold and\ncell\ny") == 0 && is_bold(view, 1) && !is_bold(view, 6) && text_layout_manager_get_fragment(view->manager, 1).cell);
	view_send_command(&root, COMMAND_UNDO);
	view_send_command(&root, COMMAND_PASTE_AND_MATCH_STYLE);
	assert(SDL_strcmp(text_view_get_text(view), "xplainy") == 0);
	view_send_command(&root, COMMAND_UNDO);
	SDL_SetClipboardData(provide_rich, NULL, (void *)"text/rtf", rtf_types, 2);
	view_send_command(&root, COMMAND_PASTE);
	assert(SDL_strncmp(text_view_get_text(view), "xHead\n中文", 12) == 0 && validate_command_for(view, COMMAND_PASTE) == COMMAND_ENABLED);
	// 拷贝时同时有三种格式。没有样式时只有文字。
	text_view_select(view, 0, 5);
	view_send_command(&root, COMMAND_COPY);
	size_t length;
	char *html = SDL_GetClipboardData("text/html", &length), *rtf = SDL_GetClipboardData("text/rtf", &length), *plain = SDL_GetClipboardText();
	assert(html && SDL_strstr(html, "bold") && rtf && SDL_strstr(rtf, "\\b Head") && SDL_strcmp(plain, "xHead") == 0);
	SDL_free(html);
	SDL_free(rtf);
	SDL_free(plain);
	text_view_select(view, 0, 1);
	view_send_command(&root, COMMAND_COPY);
	assert(!SDL_HasClipboardData("text/html"));
	// 粘贴自己拷贝的表格时，得到另一个表格。
	text_view_set_text(view, "ab");
	assert(text_view_insert_table(view, 1, 2));
	type_text(&root, "1");
	text_view_select(view, 0, 3);
	view_send_command(&root, COMMAND_COPY);
	text_view_select(view, text_view_get_length(view), text_view_get_length(view));
	view_send_command(&root, COMMAND_PASTE);
	const TextLayoutFragment first = text_layout_manager_get_fragment(view->manager, 0), last = text_layout_manager_get_fragment(view->manager, 3);
	assert(first.cell && last.cell && first.cell->table != last.cell->table && SDL_strcmp(text_view_get_text(view), "1\n\nab\n1\n\n") == 0);
	SDL_ClearClipboardData();
	end_clipboard();
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
