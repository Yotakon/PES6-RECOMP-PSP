#version 450
/* PES6PORT — triangulos de clima/overlay en espacio de mundo (lluvia, nieve, salpicaduras, vaho). */
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_col;
layout(location = 3) in float in_fog;
/* fog.rgb = color de niebla del GE; fog.a = 1 si el lote la lleva */
layout(push_constant) uniform PC { mat4 vp; vec4 fog; } pc;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_col;
layout(location = 2) out float v_fog;
layout(location = 3) out flat vec3 v_fog_rgb;
void main() {
    gl_Position = pc.vp * vec4(in_pos, 1.0);
    v_uv = in_uv;
    v_col = in_col;
    v_fog = pc.fog.a > 0.5 ? in_fog : 1.0;
    v_fog_rgb = pc.fog.rgb;
}
