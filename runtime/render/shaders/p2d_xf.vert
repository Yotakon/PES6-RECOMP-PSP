#version 450
// Geometria del juego en P6VK transformada en la GPU: las mismas cuentas que common/shaders/ge.vert
// (huesos, luces, niebla) con las salidas de p2d.vert, para p2d.frag. El bloque lo llena ge.c
// (xf_block_new); el viewport va detras.
layout(location=0) in vec3 a_pos;
layout(location=1) in vec2 a_uv;
layout(location=2) in vec4 a_col;
layout(location=3) in vec4 a_w0;        // pesos 0..3, w * 128
layout(location=4) in vec4 a_w1;        // pesos 4..7
layout(location=5) in vec4 a_n;
layout(set=2, binding=0) uniform DrawData {
    vec4 bone[32];
    vec4 world[4];
    vec4 lightv[4];
    vec4 lighta[4];
    vec4 lightamb[4];
    vec4 lightdif[4];
    vec4 m0;            // emissive (rgb), material alpha
    vec4 m1;            // global ambient (rgb), MATUPDATE
    vec4 m2;            // material ambient (rgb), the normal sign
    vec4 m3;            // material diffuse (rgb), light count
    vec4 fogz;
    vec4 fog2;          // fog end, fog scale, fog on, lit
    vec4 m4;            // a vertex colour is present, MATALPHA | 1
    vec4 xm[4];         // modelo -> recorte del GE
    vec4 mode;          // x: 1 solo la matriz, 2 con huesos
    vec4 vp0;           // viewport: escala x, centro x - 240, escala y, centro y
    vec4 vp1;           // escala z / 65535, centro z / 65535, medio ancho en pixeles PSP
} dd;
layout(location=0) out vec2 v_uv;
layout(location=1) out vec4 v_col;
layout(location=2) out float v_fog;
layout(location=3) out float v_z;
void main() {
    vec3 sp = a_pos, sn = a_n.xyz;
    if (dd.mode.x == 2.0) {
        const float KW = 255.0 / 128.0;
        float w[8] = float[8](a_w0.x, a_w0.y, a_w0.z, a_w0.w, a_w1.x, a_w1.y, a_w1.z, a_w1.w);
        sp = vec3(0.0); sn = vec3(0.0);
        for (int i = 0; i < 8; i++) {
            float wi = w[i] * KW;
            if (wi == 0.0) continue;
            vec4 c0 = dd.bone[i * 4 + 0], c1 = dd.bone[i * 4 + 1], c2 = dd.bone[i * 4 + 2], c3 = dd.bone[i * 4 + 3];
            sp += wi * (a_pos.x * c0.xyz + a_pos.y * c1.xyz + a_pos.z * c2.xyz + c3.xyz);
            sn += wi * (a_n.x * c0.xyz + a_n.y * c1.xyz + a_n.z * c2.xyz);
        }
    }
    vec4 col = a_col;
    float fog = 1.0;
    if (dd.fog2.w != 0.0) {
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
        col = vec4(floor(clamp(out3, 0.0, 1.0) * 255.0) / 255.0, floor(clamp(a, 0.0, 1.0) * 255.0 + 0.5) / 255.0);
    }
    if (dd.fog2.z != 0.0) {
        float vz = dot(sp, dd.fogz.xyz) + dd.fogz.w;
        fog = clamp((vz + dd.fog2.x) * dd.fog2.y, 0.0, 1.0);
    }
    vec4 p = mat4(dd.xm[0], dd.xm[1], dd.xm[2], dd.xm[3]) * vec4(sp, 1.0);
    // como p2d.vert: xy y profundidad (1 - z/65535) ya multiplicadas por w
    float x = (p.x * dd.vp0.x + dd.vp0.y * p.w) / dd.vp1.z;
    float y = p.w - (p.y * dd.vp0.z + dd.vp0.w * p.w) / 136.0;
    v_uv = a_uv;
    v_col = col * p.w;
    v_fog = fog;
    v_z = p.w - (p.z * dd.vp1.x + dd.vp1.y * p.w);
    // la z de la tuberia solo recorta (la profundidad la escribe p2d.frag): plano cercano z = -w
    gl_Position = vec4(x, y, 0.25 * (p.z + p.w), p.w);
}
