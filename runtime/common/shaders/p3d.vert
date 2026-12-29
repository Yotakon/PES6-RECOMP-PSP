#version 450
// P6VK 3D: the GE's vertex work (bones, matrices, lights, fog, texture coordinates) on the GPU.
layout(location=0) in vec3 a_pos;       // model space
layout(location=1) in vec2 a_uv;        // as stored, normalised
layout(location=2) in vec4 a_col;       // the vertex colour, or the material's when it has none
layout(location=3) in vec3 a_nrm;
layout(location=4) in vec4 a_w0;        // skinning weights 0..3
layout(location=5) in vec4 a_w1;        // weights 4..7
struct Light { vec4 pos; vec4 att; vec4 amb; vec4 dif; };     // pos.w = 1: a point light
layout(std140, set=2, binding=0) uniform D {
    mat4 pvw;           // projection x view x world
    vec4 bone[32];      // eight 4x3 matrices, a column each
    vec4 world[4];
    vec4 screen;        // viewport x scale, x centre - offset, y scale, y centre - offset
    vec4 zs;            // z scale, z centre, widescreen x offset, half the frame's width
    vec4 uvs;           // texture scale (xy) and offset (zw)
    vec4 ts;            // texture size (xy)
    vec4 fogz;          // the view z row of view x world
    vec4 fogp;          // fog end, fog scale, weights in use, lit
    vec4 emissive;      // rgb, material alpha
    vec4 ambient;       // global ambient rgb, MATUPDATE
    vec4 matamb;        // rgb, the normal's sign
    vec4 matdif;        // rgb, light count
    vec4 matx;          // vertex colour present, MATALPHA | 1
    Light light[4];
} d;
layout(location=0) out vec2 v_uv;
layout(location=1) flat out vec4 v_rect;
layout(location=2) out vec4 v_col;
layout(location=3) out float v_fog;     // 1 = no fog
void main() {
    vec3 p = a_pos, n = a_nrm;
    int nw = int(d.fogp.z);
    if (nw > 0) {
        float w[8] = float[8](a_w0.x, a_w0.y, a_w0.z, a_w0.w, a_w1.x, a_w1.y, a_w1.z, a_w1.w);
        p = vec3(0.0); n = vec3(0.0);
        for (int i = 0; i < nw; i++) {
            if (w[i] == 0.0) continue;
            vec3 c0 = d.bone[i * 4].xyz, c1 = d.bone[i * 4 + 1].xyz, c2 = d.bone[i * 4 + 2].xyz, c3 = d.bone[i * 4 + 3].xyz;
            p += w[i] * (a_pos.x * c0 + a_pos.y * c1 + a_pos.z * c2 + c3);
            n += w[i] * (a_nrm.x * c0 + a_nrm.y * c1 + a_nrm.z * c2);
        }
    }
    vec4 col = a_col;
    if (d.fogp.w != 0.0) {
        int mu = int(d.ambient.w);
        bool has = d.matx.x != 0.0;
        vec3 amb = (has && (mu & 1) != 0) ? a_col.rgb : d.matamb.rgb;
        vec3 dif = (has && (mu & 2) != 0) ? a_col.rgb : d.matdif.rgb;
        vec3 wn = (n.x * d.world[0].xyz + n.y * d.world[1].xyz + n.z * d.world[2].xyz) * d.matamb.w;
        float nl = length(wn);
        if (nl > 0.0) wn /= nl;
        vec3 wp = p.x * d.world[0].xyz + p.y * d.world[1].xyz + p.z * d.world[2].xyz + d.world[3].xyz;
        vec3 rgb = d.emissive.rgb + d.ambient.rgb * amb;
        float a = d.emissive.w;
        if (has && (mu & 1) != 0) a *= a_col.a * 255.0 / d.matx.y;
        for (int i = 0; i < int(d.matdif.w); i++) {
            bool point = d.light[i].pos.w != 0.0;
            vec3 L = d.light[i].pos.xyz;
            if (point) L -= wp;
            float len = length(L), att = 1.0;
            if (point) {
                float q = d.light[i].att.x + d.light[i].att.y * len + d.light[i].att.z * len * len;
                att = q > 0.0 ? min(1.0 / q, 1.0) : 1.0;
            }
            float nd = len > 0.0 ? max(dot(L / len, wn), 0.0) : 0.0;
            rgb += att * (d.light[i].amb.rgb * amb + d.light[i].dif.rgb * dif * nd);
        }
        // eight bits a channel, as the GE stores them
        col = vec4(floor(clamp(rgb, 0.0, 1.0) * 255.0) / 255.0, floor(clamp(a, 0.0, 1.0) * 255.0 + 0.5) / 255.0);
    }
    v_fog = clamp((dot(p, d.fogz.xyz) + d.fogz.w + d.fogp.x) * d.fogp.y, 0.0, 1.0);
    vec4 c = d.pvw * vec4(p, 1.0);
    float sx = c.x * d.screen.x + d.screen.y * c.w;
    float sy = c.y * d.screen.z + d.screen.w * c.w;
    float sz = c.z * d.zs.x + d.zs.y * c.w;
    gl_Position = vec4((sx + d.zs.z * c.w) / d.zs.w - c.w, sy / 136.0 - c.w, sz / 65535.0, c.w);
    v_uv = (a_uv * d.uvs.xy + d.uvs.zw) * d.ts.xy;
    v_rect = vec4(0.0);
    v_col = col;
}
