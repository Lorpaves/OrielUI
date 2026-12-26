#include <metal_stdlib>
using namespace metal;


struct ScreenUniform {
	float2 size; // 窗口宽、高
};

struct ViewGeometryIn {
	float4 rect;  // x, y, w, h
	float4 color; // r, g, b, a
	float z;     // z index
	float4 corner_radius; // 圆角
	float _pad[3];  // 字节对齐
};
struct ViewGeometryOut {
	float4 pos [[position]]; // 像素坐标
	float4 color;		  // 像素颜色
	float2 local_pos; // 当前像素点相对于窗口中心的坐标
	float2 half_size; // 窗口一半大小
	float4 corner_radius;			// 视图矩形圆角
};

float sd_rounded_box(float2 p, float2 half_size, float4 corner_radius) {
	float2 side = (p.x > 0.0) ? corner_radius.yz : corner_radius.xw; // x>0位于右边
	float r = (p.y > 0.0) ? side.y : side.x; // y>0位于下边
	float2 c = half_size - r;
	float2 q = abs(p) - c;
	return min(0, max(q.x, q.y)) + length(max(q, 0.0)) - r;
}

// vertex shader for view geometry
vertex ViewGeometryOut vs_view_geo(
	uint vertex_idx [[ vertex_id ]],
	uint view_idx [[ view_id ]],
	constant ViewGeometryIn *geos [[ buffer(0) ]],
	constant ScreenUniform &screen [[ buffer(1) ]]
) {
	// the rect's vertex location, two triangle
	const float2 corners[6] = {
		{0, 0}, {1, 0}, {0, 1},
		{1, 0}, {1, 1}, {0, 1}
	};
	ViewGeometryIn geo = geos[view_idx];
	float2 size = geo.rect.zw;
	float2 half_size = size * 0.5;
	// calc pixel location 
	float2 p = geo.rect.xy + corners[vertex_idx] * size;

	float2 norm = p / screen.size;
	float2 ndc = float2(2.0 * norm.x - 1.0, 1.0 - 2.0 * norm.y);
	ViewGeometryOut out;
	out.pos = float4(ndc, geo.z, 1.0);
	out.color = geo.color;
	out.local_pos = (corners[vertex_idx] - 0.5) * size;
	out.half_size = half_size;
	float l = min(half_size.x, half_size.y);
	out.corner_radius = min(geo.corner_radius, l);

	return out;
}
// fragment shader for view geometry
fragment fs_view_geo(ViewGeometryOut in [[ stage_in ]]) {
	float d = sd_rounded_box(in.local_pos, in.half_size, in.corner_radius);
	// don't draw anything if the pixel outside of the view
	if (d > 0.5) {
		discard_fragment();
	}

	// 抗锯齿
	float alpha = 1.0 - smoothstep(-0.5, 0.5, d);
	return float4(in.color.rgb, in.color.a * alpha);
}

struct ViewShadowIn {
	float4 rect;
	float blur_radius;
	float2 offset;
	float4 color;
	float opacity; 
	float z;
	float4 corner_radius;
	float2 offset;
	float _pad;
}

struct ViewShadowOut {
	float4 pos [[position]];
	float4 color;
	float2 local_pos;
	float2 half_size;
	float4 corner_radius;
	float blur_radius;
	float opacity;
	float2 offset;
}

vertex ViewShadowOut vs_view_shadow(
    uint vertex_idx [[vertex_id]],
    uint view_idx [[instance_id]],
    constant ViewShadowIn *shadows [[buffer(0)]],
    constant ScreenUniform &screen [[buffer(1)]]
) {
    const float2 corners[6] = {
        {0, 0}, {1, 0}, {1, 1},
        {1, 1}, {0, 1}, {0, 0}
    };

    ViewShadowIn view_shadow = shadows[view_idx];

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
    ViewShadowOut in [[stage_in]]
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
        in.color.a * alpha * in.opacity
    );
}
