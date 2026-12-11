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
    mat4 xm;        // model -> clip, when gx.x != 0 (PES6_GPU_XFORM=1, docs/43)
    ivec4 gx;       // x: 1 = a_pos is a model-space position, the shader transforms it
} pc;
layout(location=0) out vec4 v_col;
layout(location=1) flat out vec4 v_flat;
layout(location=2) out vec2 v_uv;
layout(location=3) out float v_fog;     // 1 = no fog
void main() {
    // Hardware vertex transform: with the flag on, the CPU hands over the model position and the
    // projection x view x world, and the clipping is the pipeline's. Otherwise a_pos arrives in
    // clip space, as it always has.
    vec4 p = (pc.gx.x != 0) ? pc.xm * vec4(a_pos.xyz, 1.0) : a_pos;
    float sx = p.x * pc.xf.x + pc.xf.y * p.w;
    float sy = p.y * pc.xf.z + pc.xf.w * p.w;
    float sz = p.z * pc.zw.x + pc.zw.y * p.w;
    gl_Position = vec4((sx + pc.zw.z * p.w) / pc.zw.w - p.w, sy / 136.0 - p.w, sz / 65535.0, p.w);
    v_col = a_col; v_flat = a_col; v_uv = a_uv / pc.ts.xy; v_fog = a_fog;
}
