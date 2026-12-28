#version 450
// Capa 2D de P6VK: los vertices ya vienen en coordenadas de recorte.
layout(location=0) in vec3 a_pos;
layout(location=1) in vec2 a_uv;
layout(location=2) in vec4 a_col;
layout(location=0) out vec2 v_uv;
layout(location=1) out vec4 v_col;
void main() {
    v_uv = a_uv; v_col = a_col;
    gl_Position = vec4(a_pos, 1.0);
}
