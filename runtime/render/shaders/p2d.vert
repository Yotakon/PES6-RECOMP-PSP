#version 450
// Lo que dibuja el juego en P6VK: vertices ya recortados y proyectados por el GE (common/ge.c).
// Se multiplica por w para que UV y niebla se interpolen con perspectiva; color lineal en pantalla.
layout(location=0) in vec4 a_pos;
layout(location=1) in vec2 a_uv;
layout(location=2) in float a_fog;
layout(location=3) in vec4 a_col;
layout(location=0) out vec2 v_uv;
layout(location=1) out vec4 v_col;
layout(location=2) out float v_fog;
layout(location=3) out float v_z;     // profundidad: el GE la limita por pixel, no recorta
// Lo lineal en pantalla (color, z) sale multiplicado por w; el fragment shader lo multiplica por
// gl_FragCoord.w. Con noperspective, llvmpipe daba NaN en los triangulos que recorta Vulkan.
void main() {
    v_uv = a_uv; v_col = a_col * a_pos.w; v_fog = a_fog; v_z = a_pos.z * a_pos.w;
    gl_Position = vec4(a_pos.xy * a_pos.w, 0.5 * a_pos.w, a_pos.w);
}
