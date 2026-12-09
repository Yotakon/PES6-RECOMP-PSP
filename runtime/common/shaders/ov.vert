#version 450
// The touch controls: pixel positions to clip space (+y down the picture, as in ge.vert).
layout(location=0) in vec2 a_p; layout(location=1) in vec2 a_uv;
layout(location=2) in vec3 a_col; layout(location=3) in vec3 a_prm;
layout(push_constant) uniform PC { vec2 size; float rot; } pc;
layout(location=0) out vec2 uv; layout(location=1) out vec3 col; layout(location=2) out vec3 prm;
void main() {
    uv = a_uv; col = a_col; prm = a_prm;
    vec2 n = vec2(a_p.x / pc.size.x * 2.0 - 1.0, a_p.y / pc.size.y * 2.0 - 1.0);
    int q = int(pc.rot + 0.5);   // a swapchain pre-rotated by ROTATE_90/180/270: the same picture, turned
    if (q == 1) n = vec2(n.y, -n.x); else if (q == 2) n = vec2(-n.x, -n.y); else if (q == 3) n = vec2(-n.y, n.x);
    gl_Position = vec4(n, 0.0, 1.0);
}
