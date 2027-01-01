#include "ColorNames.h"
#include "Foundation/utils.h"

// 名称和数值与 macOS 的颜色面板相同。
const NamedColor pencil_colors[PENCIL_COUNT] = {
	{"Licorice", "纯黑色", 0x000000}, {"Lead", "铅黑色", 0x212121}, {"Tungsten", "钨黑", 0x424242}, {"Iron", "铁黑色", 0x5E5E5E},
	{"Steel", "铁灰色", 0x797979}, {"Tin", "锡灰色", 0x919191}, {"Nickel", "镍灰色", 0x929292}, {"Aluminum", "灰色", 0xA9A9A9},
	{"Magnesium", "浅灰色", 0xC0C0C0}, {"Silver", "银色", 0xD6D6D6}, {"Mercury", "银白色", 0xEBEBEB}, {"Snow", "雪白色", 0xFFFFFF},
	{"Cayenne", "辣椒红", 0x941100}, {"Mocha", "深褐色", 0x945200}, {"Asparagus", "芦笋绿", 0x929000}, {"Fern", "草绿色", 0x4F8F00},
	{"Clover", "三叶草绿", 0x008F00}, {"Moss", "苔藓绿", 0x009051}, {"Teal", "深青色", 0x009193}, {"Ocean", "海水蓝", 0x005493},
	{"Midnight", "夜空蓝", 0x011993}, {"Eggplant", "茄紫色", 0x531B93}, {"Plum", "深紫色", 0x942193}, {"Maroon", "栗色", 0x941751},
	{"Maraschino", "樱桃红", 0xFF2600}, {"Tangerine", "橘红色", 0xFF9300}, {"Lemon", "柠檬黄", 0xFFFB00}, {"Lime", "浅绿色", 0x8EFA00},
	{"Spring", "春天新绿", 0x00F900}, {"Sea Foam", "亮绿色", 0x00FA92}, {"Turquoise", "蓝绿色", 0x00FDFF}, {"Aqua", "浅蓝色", 0x0096FF},
	{"Blueberry", "蓝莓色", 0x0433FF}, {"Grape", "葡萄紫", 0x9437FF}, {"Magenta", "洋红", 0xFF40FF}, {"Strawberry", "草莓红", 0xFF2F92},
	{"Salmon", "橙红色", 0xFF7E79}, {"Cantaloupe", "橘黄色", 0xFFD479}, {"Banana", "香蕉黄", 0xFFFC79}, {"Honeydew", "嫩绿色", 0xD4FB79},
	{"Flora", "青绿色", 0x73FA79}, {"Spindrift", "浅蓝绿色", 0x73FCD6}, {"Ice", "冰晶蓝", 0x73FDFF}, {"Sky", "天空蓝", 0x76D6FF},
	{"Orchid", "淡紫色", 0x7A81FF}, {"Lavender", "浅紫色", 0xD783FF}, {"Bubblegum", "桃红色", 0xFF85FF}, {"Carnation", "粉红色", 0xFF8AD8}
};

const NamedColor standard_colors[STANDARD_COLOR_COUNT] = {
	{"Black", "黑色", 0x000000}, {"Blue", "蓝色", 0x0433FF}, {"Brown", "褐色", 0xAA7942}, {"Cyan", "青色", 0x00FDFF}, {"Green", "绿色", 0x00F900}, {"Magenta", "洋红", 0xFF40FF},
	{"Orange", "橙色", 0xFF9300}, {"Purple", "紫色", 0x942192}, {"Red", "红色", 0xFF2600}, {"Yellow", "黄色", 0xFFFB00}, {"White", "白色", 0xFFFFFF}
};

const char *named_color_get_name(const NamedColor *color) {
	return prefers_chinese() ? color->chinese : color->english;
}
