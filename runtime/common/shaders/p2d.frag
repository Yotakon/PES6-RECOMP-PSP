#version 450
#extension GL_EXT_samplerless_texture_functions : require
// P6VK 2D: the GE's pixel pipeline in integers, as PPSSPP's software rasterizer does it (measured on
// the PSP). Coverage, interpolation, texturing, blending, masks, dithering and the framebuffer's
// format are all computed here; the destination is read as an input attachment.
layout(push_constant) uniform PC {
    vec4 screen;        // widescreen x offset, 1 / internal scale, texture scale x, y
    uvec4 tex;          // x: 1 textured, 2 texture alpha, 4 linear, 8 clamp u, 16 clamp v, 32 alpha test,
                        //    64 dither, 128 blend, 256 clear colour, 512 clear alpha, 1024 clear,
                        //    2048 linear minification, 4096 linear between levels; y: function, 8 colour doubling
    uvec4 atest;
    uvec4 dither;
    uvec4 blend;
    uvec4 mip;
    vec4 extra;
} pc;
layout(set=0, binding=0) uniform texture2D u_tex;
layout(input_attachment_index=0, set=1, binding=0) uniform subpassInput u_dst;
layout(location=0) flat in ivec4 f_v01;
layout(location=1) flat in ivec4 f_v2a;
layout(location=2) flat in ivec4 f_u;
layout(location=3) flat in ivec4 f_v;
layout(location=4) flat in ivec4 f_r;
layout(location=5) flat in ivec4 f_g;
layout(location=6) flat in ivec4 f_b;
layout(location=7) flat in ivec4 f_a;
layout(location=8) flat in ivec4 f_ex;
layout(location=0) out vec4 o_col;

ivec4 unpack(uint c) { return ivec4(c & 255u, (c >> 8) & 255u, (c >> 16) & 255u, c >> 24); }

// What the framebuffer keeps of a colour, read back.
ivec4 stored(ivec4 c) {
    uint fmt = pc.tex.w;
    if (fmt == 3u) return c;
    if (fmt == 2u) return (c >> 4) * 17;
    ivec3 q = c.rgb >> 3;
    q = (q << 3) | (q >> 2);
    if (fmt == 1u) return ivec4(q, c.a >= 128 ? 255 : 0);
    int g = c.g >> 2;
    return ivec4(q.r, (g << 2) | (g >> 4), q.b, 255);
}

int level_w, level_h, level_y;
ivec4 texel(ivec2 p) {
    p.x = (pc.tex.x & 8u) != 0u ? clamp(p.x, 0, level_w - 1) : (p.x & (level_w - 1));
    p.y = (pc.tex.x & 16u) != 0u ? clamp(p.y, 0, level_h - 1) : (p.y & (level_h - 1));
    return ivec4(texelFetch(u_tex, p + ivec2(0, level_y), 0) * 255.0 + 0.5);
}

// A plane value with exponent e as texels in 1/16, truncated toward zero: value * 2^(e - 10).
int texfix(int v, int e) {
    int s = e - 10;
    if (s >= 0) return v << s;
    return v < 0 ? -((-v) >> -s) : v >> -s;
}

// st: the u and v planes' values. Each level takes them at its own size.
ivec4 sample_level(int n, ivec2 st, bool linear) {
    ivec2 e = f_ex.yz;
    if (pc.mip.z == 0u) {
        ivec2 s = textureSize(u_tex, 0);
        level_w = s.x; level_h = s.y; level_y = 0;
    } else {
        level_y = 0;
        for (int i = 0; i < n; i++) level_y += 1 << int((pc.mip.y >> (i * 4)) & 15u);
        level_w = 1 << int((pc.mip.x >> (n * 4)) & 15u);
        level_h = 1 << int((pc.mip.y >> (n * 4)) & 15u);
        e += ivec2(int((pc.mip.x >> (n * 4)) & 15u) - int(pc.mip.x & 15u),
                   int((pc.mip.y >> (n * 4)) & 15u) - int(pc.mip.y & 15u));
    }
    ivec2 uv = ivec2(texfix(st.x, e.x), texfix(st.y, e.y));
    if (!linear) return texel(uv >> 4);
    ivec2 f = uv - 8, p = f >> 4;
    int a = f.x & 15, b = f.y & 15;
    // Horizontal lerps truncated to 8 bits, then the vertical one.
    ivec4 top = (texel(p) * (16 - a) + texel(p + ivec2(1, 0)) * a) >> 4;
    ivec4 bot = (texel(p + ivec2(0, 1)) * (16 - a) + texel(p + ivec2(1, 1)) * a) >> 4;
    return (top * (16 - b) + bot * b) >> 4;
}

// f_ex.x: level | sixteenths towards the next << 4 | linear << 8 (chosen per primitive).
ivec4 sample_tex(ivec2 st) {
    int level = f_ex.x & 15, k = (f_ex.x >> 4) & 15;
    bool linear = (f_ex.x & 256) != 0;
    ivec4 c0 = sample_level(level, st, linear);
    if (k == 0) return c0;
    return (c0 * (16 - k) + sample_level(level + 1, st, linear) * k) >> 4;
}

ivec4 shade(ivec4 c, ivec2 st) {
    if ((pc.tex.x & 1u) == 0u) return c;
    ivec4 t = sample_tex(st);
    bool ta = (pc.tex.x & 2u) != 0u;
    ivec3 env = unpack(pc.tex.z).rgb;
    int alpha = ta ? (c.a + 1) * t.a >> 8 : c.a;
    uint fn = pc.tex.y & 7u;
    int dbl = int((pc.tex.y >> 3) & 1u);
    ivec3 rgb;
    if (fn == 0u)      rgb = (c.rgb + 1) * (t.rgb << dbl) >> 8;
    else if (fn == 1u) { rgb = ta ? ((c.rgb + 1) * (255 - t.a) + (t.rgb + 1) * t.a) >> (8 - dbl) : t.rgb << dbl; alpha = c.a; }
    else if (fn == 2u) rgb = ((255 - t.rgb) * c.rgb + t.rgb * env + 255) >> (8 - dbl);
    else if (fn == 3u) { rgb = t.rgb << dbl; alpha = ta ? t.a : c.a; }
    else               rgb = (c.rgb + t.rgb) << dbl;
    return ivec4(min(rgb, ivec3(255)), alpha);
}

ivec3 factor(uint sel, ivec3 other, int sa, int da, uint fix) {
    if (sel == 0u) return other;
    if (sel == 1u) return 255 - other;
    if (sel == 2u) return ivec3(sa);
    if (sel == 3u) return ivec3(255 - sa);
    if (sel == 4u) return ivec3(da);
    if (sel == 5u) return ivec3(255 - da);
    if (sel == 6u) return ivec3(2 * sa);
    if (sel == 7u) return ivec3(255 - 2 * sa);
    if (sel == 8u) return ivec3(2 * da);
    if (sel == 9u) return ivec3(255 - 2 * da);
    return unpack(fix).rgb;
}

// One blend term: the factors are negative only for the doubled inverses.
ivec3 term(ivec3 c, ivec3 f) { return ((2 * c + 1) * (2 * abs(f) + 1) >> 10) * (ivec3(1) - 2 * ivec3(lessThan(f, ivec3(0)))); }

// A plane at the sample point q. All in 32 bits: the result fits, whatever the steps in between wrap.
int plane(ivec3 p, ivec2 q) { return ((p.z << 14) + p.x * (q.x - f_v2a.z) + p.y * (q.y - f_v2a.w)) >> 14; }

// Whether p is on the inner side of the edge from a to b (64-bit: vertices can be far off screen).
bool inside(ivec2 a, ivec2 b, ivec2 p, bool includes) {
    ivec2 d = b - a, r = p - a;
    int h0, l0, h1, l1;
    imulExtended(d.x, r.y, h0, l0);
    imulExtended(d.y, r.x, h1, l1);
    if (h0 != h1) return h0 > h1;
    return uint(l0) > uint(l1) || (l0 == l1 && includes);
}

void main() {
    // The sample point in 1/16 PSP pixels: the pixel's centre at the PSP's resolution.
    int scale = int(1.0 / pc.screen.y + 0.5);
    ivec2 px = ivec2(gl_FragCoord.xy);
    ivec2 q = (px * 16 + 8) / scale - ivec2(int(pc.screen.x) * 16, 0);
    ivec4 col;
    int z;
    int flags = f_u.w;
    bool clear = (pc.tex.x & 1024u) != 0u;
    if ((flags & 1) != 0) {
        // The GE's sprite edges: columns from (x0 + 6) >> 4, rows from (y0 + 7) >> 4.
        if (q.x < f_v01.x - 1 || q.x >= f_v01.z || q.y < f_v01.y - ((flags & 16) != 0 ? 1 : 0) || q.y >= f_v01.w) discard;
        col = unpack(uint(f_v.w));
        z = f_b.w;
    } else {
        if (!inside(f_v01.zw, f_v2a.xy, q, (flags & 2) != 0) || !inside(f_v2a.xy, f_v01.xy, q, (flags & 4) != 0) ||
            !inside(f_v01.xy, f_v01.zw, q, (flags & 8) != 0)) discard;
        col = clamp(ivec4(plane(f_r.xyz, q), plane(f_g.xyz, q), plane(f_b.xyz, q), plane(f_a.xyz, q)), ivec4(0), ivec4(255));
        z = clamp(plane(ivec3(f_r.w, f_g.w, f_b.w), q), 0, 65535);
    }
    if (!clear && (pc.tex.x & 1u) != 0u) col = shade(col, ivec2(plane(f_u.xyz, q), plane(f_v.xyz, q)));

    ivec4 dst = stored(ivec4(subpassLoad(u_dst) * 255.0 + 0.5));
    if (pc.tex.w == 0u) dst.a = 0;     // a 565 buffer has no stencil: the GE reads 0
    if (!clear) {
        if ((pc.tex.x & 32u) != 0u) {
            uint a = uint(col.a) & pc.atest.z, r = pc.atest.y & pc.atest.z, f = pc.atest.x;
            bool pass = f == 1u || (f == 2u && a == r) || (f == 3u && a != r) || (f == 4u && a < r) ||
                        (f == 5u && a <= r) || (f == 6u && a > r) || (f == 7u && a >= r);
            if (!pass) discard;
        }
        if ((pc.tex.x & 128u) != 0u) {
            uint fa = pc.blend.x & 15u, fb = (pc.blend.x >> 4) & 15u, eq = (pc.blend.x >> 8) & 7u;
            ivec3 s = col.rgb, d = dst.rgb, o;
            ivec3 sf = factor(fa, d, col.a, dst.a, pc.blend.y), df = factor(fb, s, col.a, dst.a, pc.blend.z);
            if (eq == 0u)      o = term(s, sf) + term(d, df);
            else if (eq == 1u) o = term(s, sf) - term(d, df);
            else if (eq == 2u) o = term(d, df) - term(s, sf);
            else if (eq == 3u) o = min(s, d);
            else if (eq == 4u) o = max(s, d);
            else               o = abs(s - d);
            col.rgb = o;
        }
        col.a = dst.a;                  // the stencil stays
    }
    if ((pc.tex.x & 64u) != 0u) {
        int d = bitfieldExtract(int(pc.dither[(q.y >> 4) & 3]), ((q.x >> 4) & 3) * 4, 4);
        col.rgb += d;
    }
    col.rgb = clamp(col.rgb, 0, 255);
    if (clear) {
        if ((pc.tex.x & 256u) == 0u) col.rgb = dst.rgb;
        if ((pc.tex.x & 512u) == 0u) col.a = dst.a;
    }
    if (pc.blend.w != 0u) {
        ivec4 m = unpack(pc.blend.w);
        col = (col & (255 - m)) | (dst & m);
    }
    o_col = vec4(stored(col)) / 255.0;
    gl_FragDepth = float(z) / 65535.0;
}
