#version 450
// Fragment stage: texture function and alpha test, as in ge_gl.c. ATEST, FAST and CLIP_NEAR are
// specialization constants (the same variants as the GL programs, plus the near-plane clip).
layout(constant_id=0) const bool ATEST = true;
layout(constant_id=1) const bool FAST_MOD = false;
layout(constant_id=2) const bool CLIP_NEAR = false;
layout(push_constant) uniform PC {
    vec4 xf; vec4 zw; vec4 ts; ivec4 tm; ivec4 at; vec4 env2; uvec4 dither;
} pc;
layout(set=0, binding=0) uniform sampler2D u_tex;
layout(location=0) in vec4 v_col;
layout(location=1) flat in vec4 v_flat;
layout(location=2) in vec2 v_uv;
layout(location=3) in float v_fog;
layout(location=4) in float v_clip;
layout(location=0) out vec4 o_col;
void main() {
    if (CLIP_NEAR && v_clip < 0.0) discard;     /* recorte del plano cercano (ge.vert) */
    vec4 c;
    if (FAST_MOD) {
        c = v_col * texture(u_tex, v_uv);
    } else {
        c = pc.tm.w != 0 ? v_flat : v_col;
        if (pc.tm.x != 0) {
            vec4 t = texture(u_tex, v_uv);
            vec3 env = vec3(pc.ts.z, pc.ts.w, pc.env2.x);
            float a = pc.tm.z != 0 ? c.a * t.a : c.a;
            int f = pc.tm.y;
            if (f == 0)      c = vec4(c.rgb * t.rgb, a);
            else if (f == 1) c = vec4(pc.tm.z != 0 ? mix(c.rgb, t.rgb, t.a) : t.rgb, c.a);
            else if (f == 2) c = vec4(mix(c.rgb, env, t.rgb), a);
            else if (f == 3) c = vec4(t.rgb, pc.tm.z != 0 ? t.a : c.a);
            else             c = vec4(min(c.rgb + t.rgb, vec3(1.0)), a);
        }
    }
    if (ATEST && pc.at.x != 0) {
        int a = int(c.a * 255.0 + 0.5) & pc.at.w, r = pc.at.z & pc.at.w, f = pc.at.y;
        bool pass = f == 1 || (f == 2 && a == r) || (f == 3 && a != r) || (f == 4 && a < r) ||
                    (f == 5 && a <= r) || (f == 6 && a > r) || (f == 7 && a >= r);
        if (!pass) discard;
    }
    c.rgb = mix(pc.env2.yzw, c.rgb, v_fog);
    if ((pc.dither.x & 0x10000u) != 0u && ((pc.dither.x & 0x20000u) == 0u || c.a > 254.5 / 255.0)) {
        // The PSP's framebuffer here is 5551: add the matrix (per PSP pixel), keep 5 bits.
        ivec2 p = (ivec2(gl_FragCoord.xy) / int(pc.dither.x >> 24)) & 3;
        int d = bitfieldExtract(int(pc.dither[p.y]), p.x * 4, 4);
        ivec3 q = clamp(ivec3(c.rgb * 255.0 + 0.5) + d, 0, 255) >> 3;
        c.rgb = vec3((q << 3) | (q >> 2)) / 255.0;
    }
    o_col = c;
}
