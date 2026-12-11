#version 450
// Vertex stage of the GE rasterizer (Vulkan). Same maths as the GL one in ge_gl.c, but depth is 0..1
// and +y goes down the picture (row 0 on top), so there is no flip anywhere.
layout(location=0) in vec4 a_pos;
layout(location=1) in vec2 a_uv;
layout(location=2) in vec4 a_col;
layout(location=3) in float a_fog;
layout(push_constant) uniform PC {
    vec4 xf;        // x scale, x offset, y scale, y offset (GE viewport)
    vec4 zw;        // z scale, z offset, widescreen: x added to the 480 wide picture, half the frame's width
    vec4 ts;        // tex size (xy), env colour (zw = r, g)
    ivec4 tm;       // texture enabled, function, use texture alpha, flat
    ivec4 at;       // alpha test: enabled, function, reference, mask
    vec4 env2;      // env colour b (x), fog colour (yzw)
    uvec4 dither;   // a row each: 4 signed nibbles, bit 16 = on, 17 = opaque pixels only, bits 24.. = internal scale
} pc;
layout(location=0) out vec4 v_col;
layout(location=1) flat out vec4 v_flat;
layout(location=2) out vec2 v_uv;
layout(location=3) out float v_fog;     // 1 = no fog
void main() {
    float sx = a_pos.x * pc.xf.x + pc.xf.y * a_pos.w;
    float sy = a_pos.y * pc.xf.z + pc.xf.w * a_pos.w;
    float sz = a_pos.z * pc.zw.x + pc.zw.y * a_pos.w;
    gl_Position = vec4((sx + pc.zw.z * a_pos.w) / pc.zw.w - a_pos.w, sy / 136.0 - a_pos.w, sz / 65535.0, a_pos.w);
    v_col = a_col; v_flat = a_col; v_uv = a_uv / pc.ts.xy; v_fog = a_fog;
}
