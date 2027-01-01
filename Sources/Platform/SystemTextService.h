#pragma once
#include <SDL3/SDL.h>

// 对选中的文字使用系统的功能，由输入框的右键菜单使用。
typedef enum SystemTextService {
	SYSTEM_TEXT_LOOK_UP,   // 在词典等中查询，只有 macOS 有，以下除了搜索都是
	SYSTEM_TEXT_TRANSLATE,
	SYSTEM_TEXT_SEARCH,    // 在浏览器中搜索。macOS 使用系统设置的搜索引擎，其他系统为必应
	SYSTEM_TEXT_SHARE
} SystemTextService;

// text 可以只有开头一部分，用来判断能不能翻译。
bool system_text_service_is_available(SystemTextService service, const char *text);
// 搜索引擎的名称，下次调用之前有效。
const char *system_text_service_get_search_provider(void);
// rect 为文字占据的范围，以窗口的左上角为原点，以窗口坐标为单位，弹出的内容显示在旁边。font_size 为文字的大小。立即返回。
void system_text_service_perform(SystemTextService service, SDL_Window *window, const char *text, SDL_FRect rect, float font_size);
