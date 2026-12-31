#pragma once
#include "BlendMode.h"
#include "Blur.h"
#include "Filter.h"
#include "Platform/SystemBackdrop.h"
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_video.h>
#include <SDL3_ttf/SDL_ttf.h>

// 与着色器（view_shader_mac.metal 和 view_shader.hlsl）中的 ViewIn、ViewShadowIn 一一对应。
typedef struct {
	_Alignas(16) float rect[4];
	float color[4];
	float corner_radius[4];
	float border_color[4];
	float z, border_width, opacity;
	Uint32 gradient; // 渐变编号，从 1 开始，0 表示使用 color
} ViewInstance;

enum { GRADIENT_DATA_STOPS = 8 };

// 与着色器中的 GradientData 一一对应。
typedef struct {
	_Alignas(16) float start[2];
	float end[2];
	Uint32 radial, count, wide, _pad; // wide 表示颜色为 P3 的数值，插值之后再换到 sRGB
	float positions[GRADIENT_DATA_STOPS];
	float colors[GRADIENT_DATA_STOPS][4];
} GradientData;

typedef struct {
	_Alignas(16) float rect[4];
	float blur_radius;
	_Alignas(8) float offset[2];
	float color[4];
	float opacity, z;
	_Alignas(16) float corner_radius[4];
	float _pad;
} ShadowInstance;

enum { TEXT_ATLAS_SIZE = 1024 }; // 字形图集的边长

typedef struct {
	_Alignas(16) SDL_FPoint pos;
	SDL_FPoint uv;
	SDL_FColor color;
} TextVertex;

// 圆角裁剪区域，与着色器中的 ClipMask 一一对应。
typedef struct {
	_Alignas(16) float rect[4];
	float corner_radius[4]; // 左上、右上、右下、左下
	float inset;            // 从轮廓向内收缩的距离，即边框宽度
	Uint32 parent;          // 外层遮罩，编号从 1 开始，0 表示没有
	Uint32 _pad[2];
} ClipMask;

// 名称以 ADD 结尾的与已有的内容相加，而不是盖在上面。两种画面在同一个组中按比例相加，就是准确的淡入淡出。
// DRAW_IMAGE_MASK 不画出图片，只按它的不透明度保留已有的内容，用于在组中按任意形状裁剪。
// DRAW_VIEW_ERASE 按视图的形状去掉已有的内容，露出窗口后面的桌面。
typedef enum {
	DRAW_VIEW, DRAW_VIEW_ADD, DRAW_SHADOW, DRAW_TEXT, DRAW_TEXT_ADD, DRAW_IMAGE, DRAW_IMAGE_ADD, DRAW_IMAGE_MASK, DRAW_GROUP, DRAW_INNER_SHADOW, DRAW_VIEW_ERASE, DRAW_KIND_COUNT,
	// 以下没有自己的管线。毛玻璃分为两步：先取出现在的画面并模糊，画完阴影后再显示，这样阴影不会透过来。
	DRAW_BACKDROP, DRAW_GLASS
} DrawKind;

// 按内容形状的阴影：取出组中内容的形状，模糊后画在内容下面。用 render_list_set_shadow 填写。
typedef struct {
	bool enabled;
	Blur blur;
	int offset_x, offset_y; // 物理像素
	Uint32 first_vertex;    // 边长为 1 的方形，颜色为阴影的颜色
	float radius;           // 物理像素，相同的可以一起模糊
} GroupShadow;

// 组画完之后，先整张处理一遍再叠加。用 render_list_set_filter 填写。
typedef struct {
	FilterEffect effect;
	bool blurs;
	Blur blur;
	Uint32 first_vertex; // 边长为 1 的方形
} LayerFilter;

enum { LIQUID_MAX_SHAPES = 8 };

// 液态玻璃的参数，与着色器中的 LiquidUniform 一一对应。
typedef struct {
	float rects[LIQUID_MAX_SHAPES][4]; // 逻辑坐标
	float radii[LIQUID_MAX_SHAPES][4]; // 左上、右上、右下、左下
	float press[LIQUID_MAX_SHAPES][4]; // 按下时的变化：光的中心，光的强度，整体变亮多少
	SDL_FColor tint, tint_low;
	float capture[4]; // 由 Renderer 填写
	float count, smoothness, pixels, opacity;
	float refraction, height, blur_near, blur_far;
	float depth, lighten, darken, frost;
	float black, white, saturation, dark;
	float fill, fill_opacity, frosted, highlight;
	float lift, contrast, chroma, prepared;
	float pressed, thickness, damping, rim_width;
	float rim_threshold, rim_curve, rim_shade, _pad;
} LiquidUniform;

// 毛玻璃：模糊后面的画面，再提高饱和度、盖上颜色、限制亮度。
typedef struct {
	SDL_Rect region;       // 所在的范围，单位为当前画布的物理像素
	Uint32 group;          // 所在的组，编号从 1 开始，0 表示直接在窗口中
	Blur blur;
	float saturation, darkest, brightest;
	SDL_FColor tint;
	// 三个边长为 1 的方形：先是从窗口取景用的，uv 为对应窗口中的位置，再是显示用的，最后是没有 fs_glass 时用的。
	Uint32 first_vertex;
	SDL_GPUTexture *steps[BLUR_MAX_STEPS], *texture; // 由 Renderer 持有，texture 为最后的结果

	// 液态玻璃。region 比玻璃大一圈，折射和高光在显示时由着色器计算。
	bool is_liquid;
	SDL_Rect bounds;        // 玻璃自己的范围
	LiquidUniform liquid;
	Blur frost;             // 在 blur 的基础上继续模糊
	SDL_GPUTexture *sharp, *frost_steps[2]; // Regular 的 sharp 就是缩小后的画面，与系统一样略微柔和
	bool is_sharp;          // 只需要 sharp，不用模糊，没有 steps 和 frost_steps
	bool is_blend;          // 只取景，不模糊，供混合模式使用
} GlassItem;

// 半透明、旋转或缩放的子树先画到离屏纹理，再作为一个整体叠加，内部重叠的部分不会互相透出。
typedef struct {
	float opacity;
	float scale;             // 组内每个逻辑单位对应的像素数
	bool transformed;        // 用顶点指定叠加的位置，否则原位叠加
	bool in_transform;       // 自身或外层有旋转、缩放，组内坐标与窗口不对应
	bool has_glass;          // 其中有毛玻璃，等后面的画面画好之后才能画

	BlendMode blend_mode;
	Uint32 backdrop;         // 使用混合模式时，后面的画面是第几块毛玻璃，从 1 开始

	Uint32 begin, end;       // 组内命令的范围，紧跟在对应的 DRAW_GROUP 之后
	Uint32 parent;           // 外层组，编号从 1 开始，0 表示没有
	Uint32 first_vertex, vertex_count; // transformed 时使用，有透视时由许多小格组成
	SDL_Rect bounds;         // 组内全部绘制的范围，单位为物理像素
	SDL_Rect region;         // 纹理实际覆盖的范围，即 bounds 在窗口内的部分。有阴影时四周多出 blur.margin
	GroupShadow shadow;
	Uint32 filter;           // 第几个滤镜，从 1 开始，0 表示没有。不能同时有 shadow
	// 由 Renderer 填写，画在第几张 GroupPage 的什么位置。不需要绘制时 page 为 0，否则从 1 开始。
	Uint32 page, next_in_page;
	int page_x, page_y;
} RenderGroup;

// 一张离屏纹理，由许多小的组共用。每次切换绘制目标都有固定的开销，拼在一起后只需要切换一次。
// 同一张中的组互不包含，阴影的模糊程度也相同，可以一起模糊。
typedef struct {
	Uint32 depth;           // 组的层数，先画里面的
	Uint32 first, last;     // 其中的组，编号从 1 开始，用 next_in_page 遍历
	bool exclusive;         // 只有一个组，大小与它相同
	float radius;           // 阴影的模糊程度，没有阴影时为负数
	int width, height;
	int x, y, row_height;   // 正在排列的一行
	SDL_GPUTexture *texture; // 由 Renderer 持有
	SDL_GPUTexture *result;  // 按滤镜处理之后的内容，没有滤镜时就是 texture
	SDL_GPUTexture *steps[BLUR_MAX_LEVELS + 3], *shadow; // 模糊的各个步骤，shadow 为最后的结果
} GroupPage;

typedef struct {
	DrawKind kind;
	Uint32 first; // 视图、阴影用实例下标，文字、图片用顶点下标，组用组下标
	Uint32 count;
	SDL_GPUTexture *texture; // 文字图集由 SDL_ttf 持有，图片纹理由 Renderer 持有
	SDL_Rect clip;           // 裁剪矩形，单位为物理像素
	Uint32 mask;             // 圆角遮罩编号，0 表示没有
	float headroom;          // 图片最亮处是普通白色的多少倍，非图片为 0
} DrawCommand;

// 由 Renderer 持有并复用。实例按类型存储，命令保留树的绘制顺序。
// 透出窗口后面的一块，由系统画在整个窗口的下面，见 SystemBackdrop.h。
enum { MAX_WINDOW_BACKDROPS = 16 };

typedef struct WindowBackdrop {
	SystemBackdrop system;
	Uint32 view; // 对应的 DRAW_VIEW_ERASE 的编号，颜色为看不到桌面时使用的颜色
} WindowBackdrop;

typedef struct RenderList {
	ViewInstance *views;
	ShadowInstance *shadows;
	TextVertex *vertices; // 文字和图片共用
	ClipMask *clips;
	GradientData *gradients;
	const void *last_gradient; // 最近加入的渐变，连续使用同一个时不重复上传
	RenderGroup *groups;
	GlassItem *glasses;
	LayerFilter *filters;
	WindowBackdrop window_backdrops[MAX_WINDOW_BACKDROPS];
	Uint32 window_backdrop_count;
	TTF_Text **lines; // 每行一段或多段文字，保持图集引用直到下一次构建
	Uint32 vertex_count, vertex_capacity;
	Uint32 line_count, line_capacity;
	Uint32 clip_count, clip_capacity;
	Uint32 gradient_count, gradient_capacity;
	Uint32 group_count, group_capacity;
	Uint32 glass_count, glass_capacity;
	Uint32 filter_count, filter_capacity;
	Uint32 current_group; // 正在构建的组，编号从 1 开始
	Uint32 merge_start;   // 此前的命令属于已结束的组，不能再合并
	bool has_deep_color;  // 含有 HDR、16 位图片，或者广色域的颜色和图片
	bool follows_window_state; // 有的内容随窗口是否激活变化，由 view_window_is_active 设置
	DrawCommand *commands;
	Uint32 view_count, shadow_count, command_count;
	Uint32 view_capacity, shadow_capacity, command_capacity;
} RenderList;

// 编译好的着色器和取样方式，输出格式相同的窗口共用一份，存成图片时也共用。
typedef struct RenderShared {
	struct RenderShared *next;
	int users; // 有几个 Renderer 正在使用，最后一个释放
	SDL_GPUTextureFormat format; // 普通的输出格式。有 HDR 或广色域的内容时为浮点
	// 渲染管线，按 DrawKind 排列。第二组输出到浮点画布，首次需要时才创建。
	SDL_GPUGraphicsPipeline *pipelines[2][DRAW_KIND_COUNT];
	SDL_GPUGraphicsPipeline *present_pipeline;
	SDL_GPUGraphicsPipeline *glass_pipeline;
	SDL_GPUGraphicsPipeline *filter_pipeline;
	SDL_GPUGraphicsPipeline *liquid_pipelines[2]; // 普通和 HDR 的输出格式
	SDL_GPUGraphicsPipeline *blend_pipelines[2];
	bool blend_missing; // 没有这个平台的 fs_blend，不使用混合模式
	bool liquid_missing; // 没有这个平台的 fs_liquid，改用毛玻璃
	bool glass_missing; // 没有这个平台的 fs_glass，只盖上颜色，不改变饱和度
	bool filter_missing; // 没有这个平台的 fs_filter，滤镜只能模糊，不改变颜色
	SDL_GPUSampler *text_sampler;
	SDL_GPUSampler *image_sampler;
} RenderShared;

typedef struct Renderer {
	SDL_GPUDevice *device; // 所有 Renderer 共用
	SDL_Window *window;

	struct RenderShared *shared;
	struct Renderer *offscreen;   // 存成图片时使用，见 RenderCapture.c
	struct Renderer *owner;       // offscreen 属于哪一个 Renderer，不是 offscreen 时为 NULL
	struct { bool checked, visible, used; } desktop; // 能不能透出窗口后面的桌面，每次重新生成命令时检查；上一帧有没有用到

	// 没有窗口时画到 output，由 RenderCapture.c 填写。
	SDL_GPUTexture *output;
	int output_width, output_height; // 像素
	float output_scale;              // 每个逻辑单位的像素数

	// 画面中有 HDR、16 位图片或广色域的颜色时，先画到浮点画布，再转换为线性亮度输出。
	// 画布仍使用 sRGB 曲线，所以混合效果与普通模式一致，只是数值可以超出 0–1。
	bool deep_color;
	SDL_GPUTexture *canvas; // 有毛玻璃时也需要，窗口的纹理不能读取
	SDL_GPUTextureFormat canvas_format;
	int canvas_width, canvas_height;
	float headroom; // 屏幕当前能显示的最大亮度是普通白色的多少倍，随环境和系统亮度变化

	TTF_TextEngine *text_engine;
	TTF_TextEngine *blend_engine; // 粗细变化的途中使用，结束后连同其中的字形一起释放
	bool blending;                // 这一帧用到了 blend_engine
	struct RenderFont *fonts;
	struct RenderImage *images;
	SDL_Surface *white; // 只有一个白色的像素
	struct RenderTarget *targets;

	// GPU实例数据
	SDL_GPUBuffer *view_buffer;
	SDL_GPUBuffer *shadow_buffer;
	SDL_GPUBuffer *text_buffer;
	SDL_GPUBuffer *clip_buffer;
	SDL_GPUBuffer *gradient_buffer;

	// CPU到GPU的数据传输
	SDL_GPUTransferBuffer *transfer_buffer;

	struct FrameClock *clock;
	bool animating;    // 上次绘制时有动画，下一次刷新需要更新

	// 正在输入文字的位置，绘制时由有焦点的输入框填写，绘制后据此打开或关闭系统输入法。
	struct {
		bool wanted, started;
		bool hidden, started_hidden; // 输入的是密码
		SDL_FRect area; // 窗口中的逻辑坐标，候选窗口显示在它下方
	} text_input;

	RenderList list;

	// 当前提交的数据，默认取自 list，也可以借用外部实例数组。
	const ViewInstance *views;
	const ShadowInstance *shadows;

	Uint32 view_count;
	Uint32 shadow_count;

	// Buffer容量
	Uint32 view_capacity;
	Uint32 shadow_capacity;
	Uint32 text_capacity;
	Uint32 clip_capacity;
	Uint32 gradient_capacity;

	// 离屏组对应的窗口大小，变化后需要重画
	int group_width, group_height;
	GroupPage *pages;
	Uint32 page_count, page_capacity;

	// 脏标记
	bool view_dirty;
	bool shadow_dirty;
	bool text_dirty;
	bool clip_dirty;
	bool gradient_dirty;
	bool groups_dirty;
} Renderer;

Renderer *renderer_create(void);
// window 为 NULL 时没有窗口，只能用 view_cache_display 画成图片，如在命令行中生成图片。需要先 SDL_Init(SDL_INIT_VIDEO)。
// 每个窗口一个，显卡和着色器只在创建第一个时准备，之后创建得很快。
bool renderer_init(Renderer *renderer, SDL_Window *window);
// 画到 window 的 Renderer，没有时返回 NULL。
Renderer *renderer_find(SDL_Window *window);
void renderer_deinit(Renderer *renderer);
void renderer_destory(Renderer *renderer);

// 资源与命令列表管理。Renderer 不依赖 View 或任何控件类型。
void renderer_reset_list(Renderer *renderer);
void renderer_finish_list(Renderer *renderer, bool success);
void *render_list_reserve(void *array, Uint32 required, Uint32 *capacity, size_t stride);
// bounds 为绘制范围，单位为物理像素，用来确定离屏组的大小。
bool render_list_append(RenderList *list, DrawCommand command, SDL_FRect bounds);
TextVertex *render_list_add_vertices(RenderList *list, Uint32 count);
// 在 *index 指向的遮罩内再嵌套一层，成功后 *index 改为新遮罩的编号。
bool render_list_add_mask(RenderList *list, ClipMask mask, Uint32 *index);
// source 用来识别相同的渐变。失败时返回 0。
Uint32 render_list_add_gradient(RenderList *list, const GradientData *gradient, const void *source);
// 两者之间追加的命令作为一个整体叠加到外层，可以嵌套。group 只需要填写前四项。
// 在 render_list_begin_group 之前调用，给 group 加上按内容形状的阴影。radius 为模糊的距离，与 offset 都以物理像素为单位。
bool render_list_set_shadow(RenderList *list, RenderGroup *group, SDL_FColor color, float radius, SDL_FPoint offset);
// 在 render_list_begin_group 之前调用，group 画完之后按 effect 处理。scale 为每个逻辑单位的像素数。
// margin 返回模糊会用到四周多少像素的内容，看不见的部分也需要画出来。
bool render_list_set_filter(RenderList *list, RenderGroup *group, const FilterEffect *effect, float scale, int *margin);
// 添加一块毛玻璃，返回编号。glass 中需要填写 region、饱和度、颜色和亮度，sigma 为模糊的标准差，单位为物理像素。
// corners 为 region 的左上、右上、左下、右下角在窗口中的位置，0–1。
bool renderer_add_glass(Renderer *renderer, GlassItem glass, float sigma, const SDL_FPoint corners[4], float opacity, Uint32 *index);
// 能否绘制液态玻璃，不能时改用毛玻璃。
bool renderer_supports_liquid(Renderer *renderer);
// 与 renderer_add_glass 相同，但为液态玻璃，需要填写 region、bounds 和 liquid。sigma 为略微模糊和磨砂的画面的标准差。
bool renderer_add_liquid(Renderer *renderer, GlassItem glass, const float sigma[2], const SDL_FPoint corners[4], Uint32 *index);
// 能否使用混合模式，不能时正常叠加。
bool renderer_supports_blend(Renderer *renderer);
// 添加混合模式需要的后面的画面，返回编号。在 render_list_begin_group 之前调用，组结束后再用 renderer_set_backdrop 填写范围。
bool renderer_add_backdrop(Renderer *renderer, Uint32 *index);
void renderer_set_backdrop(Renderer *renderer, Uint32 index, SDL_Rect region, const SDL_FPoint corners[4]);
bool render_list_begin_group(RenderList *list, RenderGroup group, SDL_Rect clip, Uint32 mask);
// bounds 为叠加后在外层占据的范围，NULL 表示与组内范围相同。
void render_list_end_group(RenderList *list, const SDL_FRect *bounds);
TTF_Font *renderer_get_font(Renderer *renderer, TTF_Font *source, float scale);

// 粗细变化的途中，由相近的两种粗细按比例合成。
typedef struct BlendedFont {
	TTF_Font *ends[2];  // 起点和终点的字体，每个字的位置在两者之间按 ratio 过渡
	float weights[2];   // ends 的粗细
	TTF_Font *steps[2]; // 更接近的两种粗细，用来绘制，使用 blend_engine。不是可变字体时与 ends 相同
	float ratio, step_ratio; // 后一种所占的比例
	float chinese_ratio;     // steps 中的中文所占的比例，中文不是可变字体时与 ends 相同，使用 ratio
} BlendedFont;

// source 为 FontManager 提供的字体，weight 为数值，见 font_get_weight。
bool renderer_get_blended_font(Renderer *renderer, TTF_Font *source, float scale, float weight, BlendedFont *result);

typedef struct RenderTexture {
	SDL_GPUTexture *texture;
	float headroom;
} RenderTexture;

// 首次使用时上传，之后复用。不再绘制的纹理在下一次构建后释放。
// mask 为真时只使用不透明度，颜色全部改为白色，绘制时可以乘以任意颜色。
bool renderer_get_texture(Renderer *renderer, SDL_Surface *surface, bool mask, RenderTexture *texture);
// 本次不绘制，但保留已经上传的纹理。没有上传过时什么也不做。
void renderer_keep_texture(Renderer *renderer, SDL_Surface *surface);
// 只有一个白色像素的图片，用来画没有形状的渐变。失败时返回 NULL。
SDL_Surface *renderer_get_white(Renderer *renderer);

typedef struct RenderFrame {
	SDL_GPUCommandBuffer *cmd;
	SDL_GPUTexture *swapchain;
	SDL_GPURenderPass *pass;
	float width, height; // 逻辑尺寸
	SDL_Rect viewport; // 整个窗口，物理像素
	SDL_Rect region;   // 当前通道覆盖的范围，物理像素
	SDL_Rect limit;    // 其中可以绘制的部分，几个组共用一张纹理时才比 region 小
	SDL_FPoint unit;   // 当前通道每个像素对应的逻辑尺寸
} RenderFrame;

// 每个逻辑单位对应多少物理像素，即系统的缩放比例，或者图片的倍数。
float renderer_get_scale(const Renderer *renderer);
// 窗口或图片的大小，单位为物理像素。都没有时返回 false。
bool renderer_get_output_size(const Renderer *renderer, int *width, int *height);
// 能不能透出窗口后面的桌面。存成图片时总是不能。
bool renderer_shows_desktop(Renderer *renderer);
// 等到屏幕的下一次刷新，返回这次刷新的时间（SDL_GetTicksNS 的时间轴）。
// 在主循环开头、读取输入之前调用，画面才能紧跟输入。返回值可以直接传给 view_update。
// next_update 为 view_update 给出的时间，在此之前没有输入时会一直休眠，不占用 CPU。传入 0 表示不休眠。
Uint64 renderer_wait_frame(Renderer *renderer, Uint64 next_update);
// 等待事件，最多 milliseconds 毫秒，返回是否收到。途中调用 renderer_wake 时也立即返回 true。
bool renderer_wait_event(Sint32 milliseconds);
// 正在等待时让主循环醒来，重新更新和绘制，否则什么也不做。等待时系统仍然会执行主线程的任务，如 Swift 的 MainActor 和 GCD 的主队列，
// 其中改变了视图时需要它，view_set_needs_display 和 view_set_needs_layout 会自动调用。只能在主线程使用。
void renderer_wake(void);
// 用来唤醒主循环的事件，没有内容，收到时忽略。在其他线程中用 SDL_PushEvent 发送它。
Uint32 renderer_get_wake_event(void);
// 窗口重新显示、移到其他屏幕或亮度范围改变时返回 true，即使内容没有变化也需要重新绘制。
bool renderer_handle_event(Renderer *renderer, const SDL_Event *event);
// 把 list 中的全部内容画到窗口，由下面的各个步骤组成。
bool renderer_draw_frame(Renderer *renderer);
// 上传数据并取得窗口纹理。成功但 cmd 为空表示本帧没有可用的窗口纹理，直接跳过。
bool renderer_begin_frame(Renderer *renderer, RenderFrame *frame);
// 为离屏组分配纹理，按层数从里到外排列在 pages 中。groups_dirty 为假时可以直接沿用上一帧的内容。
bool renderer_prepare_groups(Renderer *renderer, const RenderFrame *frame);
// target 只覆盖窗口中的 region 部分，绘制时仍使用窗口坐标。scale 为每个逻辑单位的像素数，0 表示与窗口一致。
bool renderer_begin_pass(RenderFrame *frame, SDL_GPUTexture *target, SDL_Rect region, float scale, SDL_FColor clear);
// 接着画 renderer_end_pass 之前的内容，region、limit 和 unit 需要自己恢复。
bool renderer_continue_pass(RenderFrame *frame, SDL_GPUTexture *target);
void renderer_end_pass(RenderFrame *frame);
// 返回主画面的渲染目标。一般就是窗口纹理，有 HDR 或毛玻璃时为单独的画布，画完后由 renderer_present 输出到窗口。
SDL_GPUTexture *renderer_get_canvas(Renderer *renderer, const RenderFrame *frame);
bool renderer_present(Renderer *renderer, RenderFrame *frame);
// success 为假时仍会提交命令缓冲区，但保留脏标记，下一帧重新绘制。
bool renderer_end_frame(Renderer *renderer, RenderFrame *frame, bool success);
