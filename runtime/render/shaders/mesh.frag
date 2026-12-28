#version 450
/* PES6PORT — fragment shader de malla: textura * color de vértice/material, alpha test y niebla. */
layout(set = 0, binding = 0) uniform sampler2D tex;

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

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_col;
layout(location = 2) in float v_shade;
layout(location = 3) in float v_fog;

layout(push_constant) uniform PC {
    mat4 mvp;
    vec4 light;
    vec4 base_color;
    vec4 uv_xf;
    vec4 params;
} pc;

layout(location = 0) out vec4 out_color;

void main() {
    vec4 c = texture(tex, v_uv) * v_col;
    if (pc.params.y > 0.5 && c.a < pc.params.x) discard;
    c.rgb *= v_shade;
    if (lt.counts.w > 0.5 && lt.counts.z > 0.5)
        c.rgb = mix(lt.fog_color.rgb, c.rgb, v_fog);
    out_color = c;
}
