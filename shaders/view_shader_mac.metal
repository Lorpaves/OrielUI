#include <metal_stdlib>
using namespace metal;


struct ScreenUniform {
	float2 size; // 窗口逻辑尺寸，与 View 布局使用同一单位
	uint first_instance; // 当前批次的起始实例或文字顶点
	uint _pad;
};

struct ViewIn {
	float4 rect;           // x, y, w, h
	float4 color;          // 背景颜色 RGBA
	float4 corner_radius;  // 左上、右上、右下、左下
	float4 border_color;   // 边框颜色 RGBA

	float z;               // 深度
	float border_width;    // 边框宽度
	float opacity;         // 整体透明度
	float _pad;            // 内存对齐
};
struct ViewOut {
	float4 pos [[position]]; // 裁剪空间坐标
	float4 color;            // 背景颜色
	float4 border_color;     // 边框颜色
	float4 corner_radius;    // 左上、右上、右下、左下

	float2 local_pos;        // 相对于视图中心的坐标
	float2 half_size;        // 视图宽高的一半

	float border_width;      // 边框宽度
	float opacity;           // 整体透明度
};

float sd_rounded_box(float2 p, float2 half_size, float4 corner_radius) {
	float2 side = (p.x > 0.0) ? corner_radius.yz : corner_radius.xw; // x>0位于右边
	float r = (p.y > 0.0) ? side.y : side.x; // y>0位于下边
	r = clamp(r, 0.0, min(half_size.x, half_size.y)); // 限制圆角半径

	// 延长起弯区间，尽量保持原圆弧在 45° 处的位置。
	float R = min(1.42f * r, min(half_size.x, half_size.y));
	float2 q = abs(p) - (half_size - R);

	// 直边、内部和零半径的直角仍用原来的距离公式。
	if (min(q.x, q.y) <= 0.0f || R <= 0.0f) {
		return min(0.0f, max(q.x, q.y)) + length(max(q, 0.0f)) - R;
	}

	// 三次超椭圆：q.x³ + q.y³ = R³，与直边相接时曲率为 0。
	float L = pow(dot(q * q, q), 1.0f / 3.0f);

	// 用梯度长度校正轮廓附近的距离，让边框和阴影宽度更均匀。
	float g = length(q * q) / (L * L);
	return (L - R) / mix(1.0f, g, smoothstep(0.0f, R, L));
}

// 圆角裁剪。直角裁剪由裁剪矩形完成，不经过着色器。
struct ClipMask {
	float4 rect;           // x, y, w, h
	float4 corner_radius;  // 左上、右上、右下、左下
	float inset;           // 从轮廓向内收缩的距离，即边框宽度
};
static_assert(sizeof(ClipMask) == 48, "ClipMask layout");

struct ClipUniform {
	float2 scale;          // 物理像素到逻辑坐标
	uint count;
	uint _pad;
	ClipMask masks[8];     // 与 CLIP_MASK_MAX 一致
};

// 返回当前像素在所有圆角区域内的覆盖率。含 fwidth，需在 discard 之前调用。
float clip_coverage(float2 pixel, constant ClipUniform &clip) {
	float2 p = pixel * clip.scale;
	float coverage = 1.0;
	for (uint i = 0; i < clip.count; i++) {
		constant ClipMask &mask = clip.masks[i];
		float2 half_size = mask.rect.zw * 0.5;
		float d = sd_rounded_box(p - mask.rect.xy - half_size, half_size, mask.corner_radius) + mask.inset;
		float aa = max(fwidth(d) * 0.5, 0.0001);
		coverage *= 1.0 - smoothstep(-aa, aa, d);
	}
	return coverage;
}

// vertex shader for view geometry
vertex ViewOut vs_view(
	uint vertex_idx [[ vertex_id ]],
	uint view_idx [[ instance_id ]],
	constant ScreenUniform &screen [[ buffer(0) ]],
	const device ViewIn *views [[ buffer(1) ]]
) {
	// the rect's vertex location, two triangle
	const float2 corners[6] = {
		{0, 0}, {1, 0}, {0, 1},
		{1, 0}, {1, 1}, {0, 1}
	};
	ViewIn view = views[screen.first_instance + view_idx];
	float2 size = view.rect.zw;
	float2 half_size = size * 0.5;
	// 顶点在窗口中的逻辑坐标
	float2 p = view.rect.xy + corners[vertex_idx] * size;

	float2 norm = p / screen.size;
	float2 ndc = float2(2.0 * norm.x - 1.0, 1.0 - 2.0 * norm.y);
	ViewOut out;
	out.pos = float4(ndc, view.z, 1.0);
	out.color = view.color;
	out.local_pos = (corners[vertex_idx] - 0.5) * size;
	out.half_size = half_size;
	float l = min(half_size.x, half_size.y);
	out.corner_radius = min(view.corner_radius, l);

	out.border_color = view.border_color;
	out.border_width = max(view.border_width, 0.0);
	out.opacity = view.opacity;
	return out;
}
// fragment shader for view geometry
fragment float4 fs_view(ViewOut in [[stage_in]], constant ClipUniform &clip [[buffer(0)]]) {
	float coverage = clip_coverage(in.pos.xy, clip);
	float d = sd_rounded_box(in.local_pos, in.half_size, in.corner_radius);
	float aa = max(fwidth(d) * 0.5, 0.0001);
	
	// don't draw anything if the pixel outside of the view
	if (d >= aa) {
		discard_fragment();
	}

	float outer = 1.0 - smoothstep(-aa, aa, d);
	float inner = 1.0 - smoothstep(-aa, aa, d + in.border_width);
	float border = outer - inner;

	float border_alpha = in.border_color.a * border;
	float bg_alpha = in.color.a * (outer - border_alpha);

	float alpha = bg_alpha + border_alpha;

	if (alpha <= 0.0 || in.opacity <= 0.0 || coverage <= 0.0) {
		discard_fragment();
	}

	float3 rgb = (in.color.rgb * bg_alpha + in.border_color.rgb * border_alpha) / alpha;
	return float4(rgb, alpha * in.opacity * coverage);
}

struct ViewShadowIn {
	float4 rect;
	float blur_radius;
	float2 offset;
	float4 color;
	float opacity; 
	float z;
	float4 corner_radius;
	float _pad;
};

struct ViewShadowOut {
	float4 pos [[position]];
	float4 color;
	float2 local_pos;
	float2 half_size;
	float4 corner_radius;
	float blur_radius;
	float opacity;
	float2 _pad;
};

vertex ViewShadowOut vs_view_shadow(
    uint vertex_idx [[vertex_id]],
    uint view_idx [[instance_id]],
    constant ScreenUniform &screen [[buffer(0)]],
    const device ViewShadowIn *shadows [[buffer(1)]]
) {
    const float2 corners[6] = {
        {0, 0}, {1, 0}, {1, 1},
        {1, 1}, {0, 1}, {0, 0}
    };

    ViewShadowIn view_shadow = shadows[screen.first_instance + view_idx];

    float blur = view_shadow.blur_radius;
    float2 half_size = view_shadow.rect.zw * 0.5;

    float2 corner = corners[vertex_idx];

    float2 expand_origin = view_shadow.rect.xy
                         + view_shadow.offset
                         - float2(blur, blur);

    float2 expand_size = view_shadow.rect.zw
                       + float2(blur * 2.0, blur * 2.0);

    float2 px = expand_origin + corner * expand_size;

    float2 ndc = (px / screen.size) * 2.0 - 1.0;
    ndc.y = -ndc.y;

    ViewShadowOut out;

    out.pos = float4(ndc, view_shadow.z, 1.0);
    out.color = view_shadow.color;

    out.local_pos = (corner - 0.5) * expand_size;
    out.half_size = half_size;

    out.corner_radius = min(
        view_shadow.corner_radius,
        min(half_size.x, half_size.y)
    );

    out.blur_radius = max(blur, 1.0);
    out.opacity = view_shadow.opacity;

    return out;
}

fragment float4 fs_view_shadow(
    ViewShadowOut in [[stage_in]],
    constant ClipUniform &clip [[buffer(0)]]
) {
    float d = sd_rounded_box(
        in.local_pos,
        in.half_size,
        in.corner_radius
    );

    float alpha = 1.0 - smoothstep(
        -in.blur_radius,
         in.blur_radius,
         d
    );

    return float4(
        in.color.rgb,
        in.color.a * alpha * in.opacity * clip_coverage(in.pos.xy, clip)
    );
}

struct TextVertex {
	float2 pos;
	float2 uv;
	float4 color;
};

struct TextOut {
	float4 pos [[position]];
	float2 uv;
	float4 color;
};

vertex TextOut vs_text(
	uint vid [[vertex_id]],
	constant ScreenUniform &screen [[buffer(0)]],
	const device TextVertex *vertices [[buffer(1)]]
) {
	TextVertex v = vertices[screen.first_instance + vid];
	float2 ndc = v.pos / screen.size * 2.0f - 1.0f;
	ndc.y = -ndc.y;
	return {float4(ndc, 0.0f, 1.0f), v.uv, v.color};
}

fragment float4 fs_text(
	TextOut in [[stage_in]],
	constant ClipUniform &clip [[buffer(0)]],
	texture2d<float> atlas [[texture(0)]],
	sampler text_sampler [[sampler(0)]]
) {
	// 普通字形的 RGB 为白色，Alpha 表示覆盖率。彩色字形保留图集原色。
	float4 color = atlas.sample(text_sampler, in.uv) * in.color;
	color.a *= clip_coverage(in.pos.xy, clip);
	return color;
}

fragment float4 fs_image(
	TextOut in [[stage_in]],
	constant ClipUniform &clip [[buffer(0)]],
	texture2d<float> image [[texture(0)]],
	sampler image_sampler [[sampler(0)]]
) {
	// 纹理为预乘 Alpha，过滤后还原，以便与其他内容使用同一种混合方式。
	float4 color = image.sample(image_sampler, in.uv);
	if (color.a > 0.0) color.rgb /= color.a;
	color *= in.color;
	color.a *= clip_coverage(in.pos.xy, clip);
	return color;
}
