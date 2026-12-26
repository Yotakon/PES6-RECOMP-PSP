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
    v_col = in_col * pc.base_color;
    vec3 n = length(nrm) > 1e-6 ? normalize(nrm) : vec3(0.0, 1.0, 0.0);
    vec3 l = normalize(pc.light.xyz);
    float ndl = abs(dot(n, l));
    v_shade = mix(1.0, 0.55 + 0.45 * ndl, pc.light.w);
}
