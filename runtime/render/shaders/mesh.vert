#version 450
/* PES6PORT — shader de malla del motor propio (P6M/P6PAK). */
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_nrm;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_col;
layout(location = 4) in uvec4 in_joints;
layout(location = 5) in vec4 in_weights;

layout(set = 0, binding = 1) uniform Bones {
    mat4 bone[64];
} bones;

struct PLight {
    vec4 pos;
    vec4 att;
    vec4 amb;
    vec4 dif;
};
layout(set = 0, binding = 2) uniform Lighting {
    mat4 model;
    vec4 emissive_alpha;
    vec4 ambient_g;
    vec4 mat_amb;
    vec4 mat_dif;
    vec4 counts;          /* nlights, lit, fog, enabled */
    vec4 fog_color;
    vec4 fog_end_scale;   /* fog_end, fog_scale */
    PLight light[4];
} lt;

layout(push_constant) uniform PC {
    mat4 mvp;
    vec4 light;
    vec4 base_color;
    vec4 uv_xf;
    vec4 params;
} pc;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_col;
layout(location = 2) out float v_shade;
layout(location = 3) out float v_fog;

void main() {
    vec4 w = in_weights * (255.0 / 128.0);
    float wsum = w.x + w.y + w.z + w.w;
    vec3 pos = in_pos;
    vec3 nrm = in_nrm;
    if (wsum > 0.001) {
        int j0 = min(int(in_joints.x), 63), j1 = min(int(in_joints.y), 63);
        int j2 = min(int(in_joints.z), 63), j3 = min(int(in_joints.w), 63);
        vec4 sp = (bones.bone[j0] * vec4(in_pos, 1.0)) * w.x +
                  (bones.bone[j1] * vec4(in_pos, 1.0)) * w.y +
                  (bones.bone[j2] * vec4(in_pos, 1.0)) * w.z +
                  (bones.bone[j3] * vec4(in_pos, 1.0)) * w.w;
        vec3 sn = (mat3(bones.bone[j0]) * in_nrm) * w.x +
                  (mat3(bones.bone[j1]) * in_nrm) * w.y +
                  (mat3(bones.bone[j2]) * in_nrm) * w.z +
                  (mat3(bones.bone[j3]) * in_nrm) * w.w;
        pos = sp.xyz / wsum;
        nrm = sn / wsum;
    }
    gl_Position = pc.mvp * vec4(pos, 1.0);
    v_uv = in_uv * pc.uv_xf.xy + pc.uv_xf.zw;
    vec4 vcol = in_col;
    float shade = 1.0;
    float fogf = 1.0;
    if (lt.counts.w > 0.5) {
        vec3 wpos = (lt.model * vec4(pos, 1.0)).xyz;
        vec3 wn = mat3(lt.model) * nrm;
        float nl = length(wn);
        if (nl > 0.00001) wn = wn / nl;
        wn *= lt.ambient_g.w;
        if (lt.counts.y > 0.5) {
            vec3 amb = lt.mat_amb.rgb;
            vec3 dif = lt.mat_dif.rgb;
            vec3 o = lt.emissive_alpha.rgb + lt.ambient_g.rgb * amb;
            int n = int(lt.counts.x + 0.5);
            for (int i = 0; i < 4; i++) {
                if (i >= n) break;
                vec3 L = lt.light[i].pos.xyz;
                float point = lt.light[i].pos.w;
                if (point > 0.5) L = L - wpos;
                float d = length(L);
                float att = 1.0;
                if (point > 0.5) {
                    float q = lt.light[i].att.x + lt.light[i].att.y * d + lt.light[i].att.z * d * d;
                    att = q > 0.0 ? 1.0 / q : 1.0;
                    if (att > 1.0) att = 1.0;
                }
                float ndl = d > 0.0 ? max(dot(L / d, wn), 0.0) : 0.0;
                o += att * (lt.light[i].amb.rgb * amb + lt.light[i].dif.rgb * dif * ndl);
            }
            vcol = vec4(clamp(o, 0.0, 1.0), lt.emissive_alpha.a);
        } else {
            vcol = vec4(in_col.rgb * lt.mat_amb.rgb, in_col.a * lt.emissive_alpha.a);
        }
        if (lt.counts.z > 0.5) {
            float k = (gl_Position.w + lt.fog_end_scale.x) * lt.fog_end_scale.y;
            fogf = clamp(k, 0.0, 1.0);
        }
    } else {
        vec3 n = length(nrm) > 1e-6 ? normalize(nrm) : vec3(0.0, 1.0, 0.0);
        vec3 l = normalize(pc.light.xyz);
        float ndl = abs(dot(n, l));
        shade = mix(1.0, 0.55 + 0.45 * ndl, pc.light.w);
    }
    v_col = vcol * pc.base_color;
    v_shade = shade;
    v_fog = fogf;
}
