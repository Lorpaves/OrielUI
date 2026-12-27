#pragma once
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_video.h>
#include <SDL3_ttf/SDL_ttf.h>

// 与 view_shader_mac.metal 中的 ViewIn、ViewShadowIn 一一对应。
typedef struct {
	_Alignas(16) float rect[4];
	float color[4];
	float corner_radius[4];
	float border_color[4];
	float z, border_width, opacity, _pad;
} ViewInstance;

typedef struct {
	_Alignas(16) float rect[4];
	float blur_radius;
	_Alignas(8) float offset[2];
	float color[4];
	float opacity, z;
	_Alignas(16) float corner_radius[4];
	float _pad;
} ShadowInstance;

typedef struct {
	_Alignas(16) SDL_FPoint pos;
	SDL_FPoint uv;
	SDL_FColor color;
} TextVertex;

// 圆角裁剪区域，与 Metal 中的 ClipMask 一一对应。
typedef struct {
	_Alignas(16) float rect[4];
	float corner_radius[4]; // 左上、右上、右下、左下
	float inset;            // 从轮廓向内收缩的距离，即边框宽度
	float _pad[3];
} ClipMask;

enum { CLIP_MASK_MAX = 8 }; // 同一条祖先链上最多嵌套的圆角裁剪层数

typedef struct {
	ClipMask mask;
	Uint32 parent; // 外层遮罩，编号从 1 开始，0 表示没有
	Uint32 depth;
} ClipNode;

typedef enum { DRAW_VIEW, DRAW_SHADOW, DRAW_TEXT, DRAW_IMAGE } DrawKind;

typedef struct {
	DrawKind kind;
	Uint32 first; // 视图、阴影用实例下标，文字、图片用顶点下标
	Uint32 count;
	SDL_GPUTexture *texture; // 文字图集由 SDL_ttf 持有，图片纹理由 Renderer 持有
	SDL_Rect clip;           // 裁剪矩形，单位为物理像素
	Uint32 mask;             // 圆角遮罩编号，0 表示没有
} DrawCommand;

// 由 Renderer 持有并复用。实例按类型存储，命令保留树的绘制顺序。
typedef struct {
	ViewInstance *views;
	ShadowInstance *shadows;
	TextVertex *vertices; // 文字和图片共用
	ClipNode *clips;
	TTF_Text **lines; // 保持图集引用，直到下一次构建
	Uint32 vertex_count, vertex_capacity;
	Uint32 line_count, line_capacity;
	Uint32 clip_count, clip_capacity;
	DrawCommand *commands;
	Uint32 view_count, shadow_count, command_count;
	Uint32 view_capacity, shadow_capacity, command_capacity;
} RenderList;

typedef struct Renderer {
	SDL_GPUDevice *device;
	SDL_Window *window;

	// 渲染管线
	SDL_GPUGraphicsPipeline *view_pipline;
	SDL_GPUGraphicsPipeline *shadow_pipline;
	SDL_GPUGraphicsPipeline *text_pipeline;
	SDL_GPUGraphicsPipeline *image_pipeline;
	SDL_GPUSampler *text_sampler;
	SDL_GPUSampler *image_sampler;
	TTF_TextEngine *text_engine;
	struct RenderFont *fonts;
	struct RenderImage *images;

	// GPU实例数据
	SDL_GPUBuffer *view_buffer;
	SDL_GPUBuffer *shadow_buffer;
	SDL_GPUBuffer *text_buffer;

	// CPU到GPU的数据传输
	SDL_GPUTransferBuffer *transfer_buffer;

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

	// 脏标记
	bool view_dirty;
	bool shadow_dirty;
	bool text_dirty;
} Renderer;

Renderer *renderer_create(void);
bool renderer_init(Renderer *renderer, SDL_Window *window);
void renderer_deinit(Renderer *renderer);
void renderer_destory(Renderer *renderer);

// 资源与命令列表管理。Renderer 不依赖 View 或任何控件类型。
void renderer_reset_list(Renderer *renderer);
void renderer_finish_list(Renderer *renderer, bool success);
void *render_list_reserve(void *array, Uint32 required, Uint32 *capacity, size_t stride);
bool render_list_append(RenderList *list, DrawCommand command);
TextVertex *render_list_add_vertices(RenderList *list, Uint32 count);
// 在 *index 指向的遮罩内再嵌套一层，成功后 *index 改为新遮罩的编号。
bool render_list_add_mask(RenderList *list, ClipMask mask, Uint32 *index);
TTF_Font *renderer_get_font(Renderer *renderer, TTF_Font *source, float scale);
// 首次使用时上传，之后复用。不再绘制的纹理在下一次构建后释放。
SDL_GPUTexture *renderer_get_texture(Renderer *renderer, SDL_Surface *surface);

typedef struct RenderFrame {
	SDL_GPUCommandBuffer *cmd;
	SDL_GPURenderPass *pass;
	int width, height; // 逻辑尺寸
	SDL_Rect viewport; // 物理像素
} RenderFrame;

// 成功但 pass 为空表示本帧没有可用的窗口纹理，直接跳过。
bool renderer_begin_frame(Renderer *renderer, RenderFrame *frame);
bool renderer_end_frame(Renderer *renderer, RenderFrame *frame);
