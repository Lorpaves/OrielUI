#pragma once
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
	Uint32 radial, count, _pad[2];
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
typedef enum {
	DRAW_VIEW, DRAW_VIEW_ADD, DRAW_SHADOW, DRAW_TEXT, DRAW_TEXT_ADD, DRAW_IMAGE, DRAW_IMAGE_ADD, DRAW_GROUP, DRAW_KIND_COUNT
} DrawKind;

// 半透明、旋转或缩放的子树先画到离屏纹理，再作为一个整体叠加，内部重叠的部分不会互相透出。
typedef struct {
	float opacity;
	float scale;             // 组内每个逻辑单位对应的像素数
	bool transformed;        // 用顶点指定叠加的位置，否则原位叠加
	bool in_transform;       // 自身或外层有旋转、缩放，组内坐标与窗口不对应

	Uint32 begin, end;       // 组内命令的范围，紧跟在对应的 DRAW_GROUP 之后
	Uint32 parent;           // 外层组，编号从 1 开始，0 表示没有
	Uint32 first_vertex;     // transformed 时共 6 个顶点
	SDL_Rect bounds;         // 组内全部绘制的范围，单位为物理像素
	SDL_Rect region;         // 纹理实际覆盖的范围，即 bounds 在窗口内的部分
	SDL_GPUTexture *texture; // 由 Renderer 持有
} RenderGroup;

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
typedef struct {
	ViewInstance *views;
	ShadowInstance *shadows;
	TextVertex *vertices; // 文字和图片共用
	ClipMask *clips;
	GradientData *gradients;
	const void *last_gradient; // 最近加入的渐变，连续使用同一个时不重复上传
	RenderGroup *groups;
	TTF_Text **lines; // 每行一段或多段文字，保持图集引用直到下一次构建
	Uint32 vertex_count, vertex_capacity;
	Uint32 line_count, line_capacity;
	Uint32 clip_count, clip_capacity;
	Uint32 gradient_count, gradient_capacity;
	Uint32 group_count, group_capacity;
	Uint32 current_group; // 正在构建的组，编号从 1 开始
	Uint32 merge_start;   // 此前的命令属于已结束的组，不能再合并
	bool has_deep_color;  // 含有 HDR 或 16 位图片
	DrawCommand *commands;
	Uint32 view_count, shadow_count, command_count;
	Uint32 view_capacity, shadow_capacity, command_capacity;
} RenderList;

typedef struct Renderer {
	SDL_GPUDevice *device;
	SDL_Window *window;

	// 渲染管线，按 DrawKind 排列。第二组输出到浮点画布，首次需要时才创建。
	SDL_GPUGraphicsPipeline *pipelines[2][DRAW_KIND_COUNT];
	SDL_GPUGraphicsPipeline *present_pipeline;

	// 画面中有 HDR 或 16 位图片时，先画到浮点画布，再转换为线性亮度输出。
	// 画布仍使用 sRGB 曲线，所以混合效果与普通模式一致，只是数值可以大于 1。
	bool deep_color;
	SDL_GPUTexture *canvas;
	int canvas_width, canvas_height;
	float headroom; // 屏幕当前能显示的最大亮度是普通白色的多少倍，随环境和系统亮度变化

	SDL_GPUSampler *text_sampler;
	SDL_GPUSampler *image_sampler;
	TTF_TextEngine *text_engine;
	TTF_TextEngine *blend_engine; // 粗细变化的途中使用，结束后连同其中的字形一起释放
	bool blending;                // 这一帧用到了 blend_engine
	struct RenderFont *fonts;
	struct RenderImage *images;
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

	// 脏标记
	bool view_dirty;
	bool shadow_dirty;
	bool text_dirty;
	bool clip_dirty;
	bool gradient_dirty;
	bool groups_dirty;
} Renderer;

Renderer *renderer_create(void);
bool renderer_init(Renderer *renderer, SDL_Window *window);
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

typedef struct RenderFrame {
	SDL_GPUCommandBuffer *cmd;
	SDL_GPUTexture *swapchain;
	SDL_GPURenderPass *pass;
	float width, height; // 逻辑尺寸
	SDL_Rect viewport; // 整个窗口，物理像素
	SDL_Rect region;   // 当前通道覆盖的范围，物理像素
	SDL_FPoint unit;   // 当前通道每个像素对应的逻辑尺寸
} RenderFrame;

// 每个逻辑单位对应多少物理像素，即系统的缩放比例。
float renderer_get_scale(const Renderer *renderer);
// 等到屏幕的下一次刷新，返回这次刷新的时间（SDL_GetTicksNS 的时间轴）。
// 在主循环开头、读取输入之前调用，画面才能紧跟输入。返回值可以直接传给 view_update。
// next_update 为 view_update 给出的时间，在此之前没有输入时会一直休眠，不占用 CPU。传入 0 表示不休眠。
Uint64 renderer_wait_frame(Renderer *renderer, Uint64 next_update);
// 窗口重新显示、移到其他屏幕或亮度范围改变时返回 true，即使内容没有变化也需要重新绘制。
bool renderer_handle_event(Renderer *renderer, const SDL_Event *event);
// 把 list 中的全部内容画到窗口，由下面的各个步骤组成。
bool renderer_draw_frame(Renderer *renderer);
// 上传数据并取得窗口纹理。成功但 cmd 为空表示本帧没有可用的窗口纹理，直接跳过。
bool renderer_begin_frame(Renderer *renderer, RenderFrame *frame);
// 为离屏组分配纹理。groups_dirty 为假时可以直接沿用上一帧的内容。
bool renderer_prepare_groups(Renderer *renderer, const RenderFrame *frame);
// target 只覆盖窗口中的 region 部分，绘制时仍使用窗口坐标。scale 为每个逻辑单位的像素数，0 表示与窗口一致。
bool renderer_begin_pass(RenderFrame *frame, SDL_GPUTexture *target, SDL_Rect region, float scale, SDL_FColor clear);
void renderer_end_pass(RenderFrame *frame);
// 返回主画面的渲染目标。普通模式下就是窗口纹理，否则为浮点画布，画完后由 renderer_present 输出到窗口。
SDL_GPUTexture *renderer_get_canvas(Renderer *renderer, const RenderFrame *frame);
bool renderer_present(Renderer *renderer, RenderFrame *frame);
// success 为假时仍会提交命令缓冲区，但保留脏标记，下一帧重新绘制。
bool renderer_end_frame(Renderer *renderer, RenderFrame *frame, bool success);
