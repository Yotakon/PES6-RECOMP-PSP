#version 450
/* PES6PORT — fragment shader de malla: textura * color de vértice/material y alpha test. */
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_col;
layout(location = 2) in float v_shade;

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
    out_color = vec4(c.rgb * v_shade, c.a);
}
