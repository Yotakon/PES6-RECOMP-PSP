#version 450
/* PES6PORT — shader de malla del motor propio (P6M/P6PAK). */
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_nrm;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_col;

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
    gl_Position = pc.mvp * vec4(in_pos, 1.0);
    v_uv = in_uv * pc.uv_xf.xy + pc.uv_xf.zw;
    v_col = in_col * pc.base_color;
    vec3 n = normalize(in_nrm);
    vec3 l = normalize(pc.light.xyz);
    float ndl = abs(dot(n, l));
    v_shade = mix(1.0, 0.55 + 0.45 * ndl, pc.light.w);
}
