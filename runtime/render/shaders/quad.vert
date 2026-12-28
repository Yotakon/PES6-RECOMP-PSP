#version 450
/* PES6PORT — quad 2D del motor propio: píxeles con origen arriba-izquierda. */
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_col;
layout(push_constant) uniform PC { vec2 size; } pc;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_col;
void main() {
    vec2 ndc = vec2(in_pos.x / pc.size.x * 2.0 - 1.0, 1.0 - in_pos.y / pc.size.y * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_uv = in_uv;
    v_col = in_col;
}
