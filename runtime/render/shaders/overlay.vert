#version 450
/* PES6PORT — triangulos de clima/overlay en espacio de mundo (lluvia, nieve, salpicaduras, vaho). */
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_col;
layout(push_constant) uniform PC { mat4 vp; } pc;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_col;
void main() {
    gl_Position = pc.vp * vec4(in_pos, 1.0);
    v_uv = in_uv;
    v_col = in_col;
}
