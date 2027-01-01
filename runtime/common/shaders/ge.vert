#version 450
// Vertex stage of the GE rasterizer (Vulkan). Same maths as the GL one in ge_gl.c, but depth is 0..1
// and +y goes down the picture (row 0 on top), so there is no flip anywhere.
layout(location=0) in vec4 a_pos;
layout(location=1) in vec2 a_uv;
layout(location=2) in vec4 a_col;
layout(location=3) in float a_fog;
layout(location=4) in vec4 a_w0;        // skinning weights 0..3, 8 bits each (PES6_GPU_XFORM=2)
layout(location=5) in vec4 a_w1;        // weights 4..7
layout(location=6) in vec4 a_n;         // the model normal, 16-bit signed
layout(push_constant) uniform PC {
    vec4 xf;        // x scale, x offset, y scale, y offset (GE viewport)
    vec4 zw;        // z scale, z offset, widescreen: x added to the 480 wide picture, half the frame's width
    vec4 ts;        // tex size (xy), env colour (zw = r, g)
    ivec4 tm;       // texture enabled, function, use texture alpha, flat
    ivec4 at;       // alpha test: enabled, function, reference, mask
    vec4 env2;      // env colour b (x), fog colour (yzw)
    uvec4 dither;   // a row each: 4 signed nibbles, bit 16 = on, 17 = opaque pixels only, bits 24.. = internal scale
} pc;
// One draw's bones, world matrix, lights, material and fog row (ge.c, xf_block_new): the same maths
// as light_vertex, done per vertex here.
layout(set = 0, binding = 1) uniform DrawData {
    vec4 bone[32];      // eight bones, four columns each: c0, c1, c2 and the translation
    vec4 world[4];      // the world matrix, columns
    vec4 lightv[4];     // each light's direction (or position), w = 1 for a point light
    vec4 lighta[4];     // its attenuation: constant, linear, quadratic
    vec4 lightamb[4];
    vec4 lightdif[4];
    vec4 m0;            // emissive (rgb), material alpha
    vec4 m1;            // global ambient (rgb), MATUPDATE
    vec4 m2;            // material ambient (rgb), the normal sign
    vec4 m3;            // material diffuse (rgb), light count
    vec4 fogz;          // the view z row of view x world
    vec4 fog2;          // fog end, fog scale, fog on, lit
    vec4 m4;            // a vertex colour is present, MATALPHA | 1
    vec4 xm[4];         // model -> clip (PES6_GPU_XFORM, docs/43)
    vec4 mode;          // x: 0 none, 1 the matrix only, 2 the bones, the lights and the fog too,
                        // 3 face gestures (no bones: bone[] carries the data below), lights and fog
} dd;
// Mode 3: the 15 gesture offsets of every face vertex, written once (ge_vk.c, gl_morph_ready).
// bone[0..3] = the 15 weights; bone[4..6] = rows of the mods' turn, scale and offset;
// bone[7], bone[8] = texels = uv * xy + zw, for z <= 0 and z > 0 (each eye has its own look).
layout(std430, set = 1, binding = 0) readonly buffer Morph { float md[]; };
layout(location=0) out vec4 v_col;
layout(location=1) flat out vec4 v_flat;
layout(location=2) out vec2 v_uv;
layout(location=3) out float v_fog;     // 1 = no fog
layout(location=4) out float v_clip;    // distance to the near plane (p.z + p.w): clipped in ge.frag
void main() {
    // Hardware vertex transform: with the flag on, the CPU hands over the model position and the
    // projection x view x world, and the clipping is the pipeline's. Otherwise a_pos arrives in
    // clip space, as it always has. At 2 the shader also blends the bones, lights the vertex and
    // works out its fog factor (model here is the skinned position).
    vec4 p;
    vec4 col = a_col;
    float fog = a_fog;
    vec3 sp = a_pos.xyz;                 // the vertex in model space (skinned below, if it has bones)
    vec3 sn = a_n.xyz;
    vec2 uv = a_uv;
    if (dd.mode.x == 3.0) {
        // the vertex's slot in md, carried in the eight weight bytes' first four
        uvec4 b = uvec4(a_w0 * 255.0 + 0.5);
        uint at = (b.x | (b.y << 8) | (b.z << 16) | (b.w << 24)) * 45u;
        vec3 q = a_pos.xyz;
        for (int t = 0; t < 15; t++) {
            float wt = dd.bone[t >> 2][t & 3];
            if (wt == 0.0) continue;
            uint o = at + uint(t) * 3u;
            q += wt * vec3(md[o], md[o + 1u], md[o + 2u]);
        }
        vec4 h = vec4(q, 1.0);
        sp = vec3(dot(dd.bone[4], h), dot(dd.bone[5], h), dot(dd.bone[6], h));
        vec4 k = a_pos.z > 0.0 ? dd.bone[8] : dd.bone[7];
        uv = a_uv * k.xy + k.zw;
    } else if (dd.mode.x == 2.0) {
        // 8-bit weights stored as w * 128 (the GE's own scale), read as UNORM (* 255/128)
        const float KW = 255.0 / 128.0;
        float w[8] = float[8](a_w0.x, a_w0.y, a_w0.z, a_w0.w, a_w1.x, a_w1.y, a_w1.z, a_w1.w);
        vec3 at = a_pos.xyz;
        sp = vec3(0.0); sn = vec3(0.0);
        for (int i = 0; i < 8; i++) {
            float wi = w[i] * KW;
            if (wi == 0.0) continue;
            vec4 c0 = dd.bone[i * 4 + 0], c1 = dd.bone[i * 4 + 1], c2 = dd.bone[i * 4 + 2], c3 = dd.bone[i * 4 + 3];
            sp += wi * (at.x * c0.xyz + at.y * c1.xyz + at.z * c2.xyz + c3.xyz);
            sn += wi * (a_n.x * c0.xyz + a_n.y * c1.xyz + a_n.z * c2.xyz);
        }
    }
    p = (dd.mode.x != 0.0) ? mat4(dd.xm[0], dd.xm[1], dd.xm[2], dd.xm[3]) * vec4(sp, 1.0) : a_pos;
    if (dd.mode.x != 0.0) {
        if (dd.fog2.w != 0.0) {
            // Light, as light_vertex does: emissive + global ambient + each light's ambient and
            // diffuse terms, in world space.
            vec3 vc = a_col.rgb;
            int mu = int(dd.m1.w + 0.5);
            bool has = dd.m4.x != 0.0;
            vec3 amb = (has && (mu & 1) != 0) ? vc : dd.m2.rgb;
            vec3 dif = (has && (mu & 2) != 0) ? vc : dd.m3.rgb;
            vec3 wn = (sn.x * dd.world[0].xyz + sn.y * dd.world[1].xyz + sn.z * dd.world[2].xyz) * dd.m2.w;
            float nl = length(wn);
            if (nl > 0.0) wn /= nl;
            vec3 wp = sp.x * dd.world[0].xyz + sp.y * dd.world[1].xyz + sp.z * dd.world[2].xyz + dd.world[3].xyz;
            vec3 out3 = dd.m0.rgb + dd.m1.rgb * amb;
            float a = dd.m0.w;
            if (has && (mu & 1) != 0) a *= (a_col.a * 255.0) / dd.m4.y;
            int n = int(dd.m3.w + 0.5);
            for (int i = 0; i < 4; i++) {
                if (i >= n) break;
                bool point = dd.lightv[i].w != 0.0;
                vec3 L = dd.lightv[i].xyz;
                if (point) L -= wp;
                float d = length(L);
                float att = 1.0;
                if (point) {
                    float q = dd.lighta[i].x + dd.lighta[i].y * d + dd.lighta[i].z * d * d;
                    att = q > 0.0 ? 1.0 / q : 1.0;
                    att = min(att, 1.0);
                }
                float dt = d > 0.0 ? dot(L / d, wn) : 0.0;
                dt = max(dt, 0.0);
                out3 += att * (dd.lightamb[i].rgb * amb + dd.lightdif[i].rgb * dif * dt);
            }
            // The GE stores eight bits a channel: truncate as the CPU does.
            col = vec4(floor(clamp(out3, 0.0, 1.0) * 255.0) / 255.0,
                       floor(clamp(a, 0.0, 1.0) * 255.0 + 0.5) / 255.0);
        }
        if (dd.fog2.z != 0.0) {
            float vz = dot(sp, dd.fogz.xyz) + dd.fogz.w;
            fog = clamp((vz + dd.fog2.x) * dd.fog2.y, 0.0, 1.0);
        }
    }
    float sx = p.x * pc.xf.x + pc.xf.y * p.w;
    float sy = p.y * pc.xf.z + pc.xf.w * p.w;
    float sz = p.z * pc.zw.x + pc.zw.y * p.w;
    gl_Position = vec4((sx + pc.zw.z * p.w) / pc.zw.w - p.w, sy / 136.0 - p.w, sz / 65535.0, p.w);
    // El GE recorta contra el plano cercano (z < -w), como la ruta por software. depthClamp, que hace
    // falta para acotar la profundidad como el GE, apaga ese recorte en Vulkan: sin esta distancia, lo
    // que queda pegado a la cámara se dibujaba con profundidad máxima y tapaba el 2D. En 2D z + w > 0.
    // No se usa gl_ClipDistance: el compilador de Mali (libGLES_mali, cmpbe_v2_compile_multiple_shaders)
    // cae con SIGSEGV al compilar un shader que la escribe. ge.frag recibe la distancia y descarta el
    // fragmento que queda detrás del plano.
    v_clip = p.z + p.w;
    v_col = col; v_flat = col; v_uv = uv / pc.ts.xy; v_fog = fog;
}
