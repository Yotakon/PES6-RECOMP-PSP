#version 450
// P6VK 2D, native path: texture function and alpha test here; blending, masks and depth are the GPU's.
// Also the 3D path (p3d.vert): tex.x 64 fog, 128 nearest, 2048 mip levels.
layout(push_constant) uniform PC {
    vec4 screen;
    uvec4 tex;          // x: 1 textured, 2 texture alpha, 4 sharp (the game asks for nearest), 8 keep
                        //    inside the sprite's texels, 16 alpha test, 32 colour doubling, function << 8
    uvec4 atest;
    uvec4 dither;       // 3D, as ge.frag: the row's matrix, 0x10000 on, 0x20000 only opaque pixels, scale << 24
} pc;
layout(set=0, binding=0) uniform texture2D u_tex;
layout(set=1, binding=0) uniform sampler u_smp;
layout(location=0) in vec2 v_uv;
layout(location=1) flat in vec4 v_rect;
layout(location=2) in vec4 v_col;
layout(location=3) in float v_fog;     // 1 = no fog
layout(location=0) out vec4 o_col;

vec3 unpack(uint c) { return vec3(c & 255u, (c >> 8) & 255u, (c >> 16) & 255u) / 255.0; }

vec4 sample_tex() {
    vec2 size = vec2(textureSize(sampler2D(u_tex, u_smp), 0));
    vec2 uv = v_uv;
    if ((pc.tex.x & 4u) != 0u) {
        // Sharp bilinear: whole texels, blended only across the one screen pixel on their border.
        vec2 i = floor(uv - 0.5), f = uv - 0.5 - i;
        vec2 w = max(fwidth(v_uv), vec2(1e-4));
        uv = i + 0.5 + clamp((f - 0.5) / w + 0.5, 0.0, 1.0);
    }
    if ((pc.tex.x & 128u) != 0u) uv = floor(uv) + 0.5;     // nearest (3D): a cut-out's edge, and the depth it writes, stay the game's
    if ((pc.tex.x & 8u) != 0u) uv = clamp(uv, v_rect.xy, v_rect.zw);
    if ((pc.tex.x & 2048u) != 0u) return texture(sampler2D(u_tex, u_smp), uv / size);    // 3D with mip levels
    return textureLod(sampler2D(u_tex, u_smp), uv / size, 0.0);
}

void main() {
    vec4 c = v_col;
    if ((pc.tex.x & 1u) != 0u) {
        vec4 t = sample_tex();
        bool ta = (pc.tex.x & 2u) != 0u;
        float dbl = (pc.tex.x & 32u) != 0u ? 2.0 : 1.0;
        uint fn = (pc.tex.x >> 8) & 7u;
        float alpha = ta ? c.a * t.a : c.a;
        vec3 rgb;
        if (fn == 0u)      rgb = c.rgb * t.rgb * dbl;
        else if (fn == 1u) { rgb = (ta ? mix(c.rgb, t.rgb, t.a) : t.rgb) * dbl; alpha = c.a; }
        else if (fn == 2u) rgb = mix(c.rgb, unpack(pc.tex.y), t.rgb) * dbl;
        else if (fn == 3u) { rgb = t.rgb * dbl; alpha = ta ? t.a : c.a; }
        else               rgb = (c.rgb + t.rgb) * dbl;
        c = vec4(min(rgb, vec3(1.0)), alpha);
    }
    if ((pc.tex.x & 64u) != 0u) c.rgb = mix(unpack(pc.atest.w), c.rgb, clamp(v_fog, 0.0, 1.0));
    if ((pc.tex.x & 16u) != 0u) {
        uint a = uint(c.a * 255.0 + 0.5) & pc.atest.z, r = pc.atest.y & pc.atest.z, f = pc.atest.x;
        bool pass = f == 1u || (f == 2u && a == r) || (f == 3u && a != r) || (f == 4u && a < r) ||
                    (f == 5u && a <= r) || (f == 6u && a > r) || (f == 7u && a >= r);
        if (!pass) discard;
    }
    if ((pc.dither.x & 0x10000u) != 0u && ((pc.dither.x & 0x20000u) == 0u || c.a > 254.5 / 255.0)) {
        ivec2 p = (ivec2(gl_FragCoord.xy) / int(pc.dither.x >> 24)) & 3;
        int d = bitfieldExtract(int(pc.dither[p.y]), p.x * 4, 4);
        ivec3 q = clamp(ivec3(c.rgb * 255.0 + 0.5) + d, 0, 255) >> 3;
        c.rgb = vec3((q << 3) | (q >> 2)) / 255.0;
    }
    // The source's factor when it only depends on the source; alpha stays for the destination's.
    uint s = pc.tex.z;
    if (s == 2u)       c.rgb *= c.a;
    else if (s == 3u)  c.rgb *= 1.0 - c.a;
    else if (s == 6u)  c.rgb *= 2.0 * c.a;
    else if (s == 10u) c.rgb *= unpack(pc.tex.w);
    o_col = c;
}
