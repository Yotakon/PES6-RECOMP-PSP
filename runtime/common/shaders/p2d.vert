#version 450
// P6VK 2D: one instance per GE primitive (sprite or triangle); six vertices cover its bounding box.
// Positions are in 1/16 pixel. Coverage and interpolation are done in the fragment shader.
layout(location=0) in ivec4 a_v01;
layout(location=1) in ivec4 a_v2a;
layout(location=2) in ivec4 a_u;     // plane of u, flags
layout(location=3) in ivec4 a_v;     // plane of v, flat colour
layout(location=4) in ivec4 a_r;     // colour planes; .w of r, g, b: the depth plane
layout(location=5) in ivec4 a_g;
layout(location=6) in ivec4 a_b;
layout(location=7) in ivec4 a_a;
layout(location=8) in ivec4 a_ex;    // level of detail, exponents of u and v
layout(push_constant) uniform PC {
    vec4 screen;        // widescreen x offset, 1 / internal scale, -, -
    uvec4 tex;          // flags, function, env colour, framebuffer format
    uvec4 atest;        // function, reference, mask, -
    uvec4 dither;
    uvec4 blend;        // src | dst<<4 | equation<<8, fixed A, fixed B, write mask
    uvec4 mip;          // log2 widths (4 bits a level), log2 heights, levels, -
    vec4 extra;         // half the frame's width
} pc;
layout(location=0) flat out ivec4 f_v01;
layout(location=1) flat out ivec4 f_v2a;
layout(location=2) flat out ivec4 f_u;
layout(location=3) flat out ivec4 f_v;
layout(location=4) flat out ivec4 f_r;
layout(location=5) flat out ivec4 f_g;
layout(location=6) flat out ivec4 f_b;
layout(location=7) flat out ivec4 f_a;
layout(location=8) flat out ivec4 f_ex;
void main() {
    ivec2 lo = min(a_v01.xy, a_v01.zw), hi = max(a_v01.xy, a_v01.zw);
    if ((a_u.w & 1) == 0) { lo = min(lo, a_v2a.xy); hi = max(hi, a_v2a.xy); }
    vec2 l = vec2(lo >> 4) - 1.0, h = vec2(hi >> 4) + 2.0;
    int i = gl_VertexIndex;
    vec2 p = vec2((i == 1 || i == 3 || i == 4) ? h.x : l.x, (i == 2 || i == 4 || i == 5) ? h.y : l.y);
    gl_Position = vec4((p.x + pc.screen.x) / pc.extra.x - 1.0, p.y / 136.0 - 1.0, 0.5, 1.0);
    f_v01 = a_v01; f_v2a = a_v2a; f_u = a_u; f_v = a_v;
    f_r = a_r; f_g = a_g; f_b = a_b; f_a = a_a; f_ex = a_ex;
}
