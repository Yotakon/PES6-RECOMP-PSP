#version 450
// P6VK 2D, native path: the GE's through-mode primitives as ordinary GPU triangles.
layout(location=0) in vec3 a_pos;       // PSP pixels, depth 0..1
layout(location=1) in vec2 a_uv;        // texels of the bound image
layout(location=2) in vec4 a_rect;      // a sprite's texel rectangle (min, max)
layout(location=3) in vec4 a_col;
layout(push_constant) uniform PC {
    vec4 screen;        // widescreen x offset, half the frame's width
    uvec4 tex;          // flags, env colour, source factor done here, its fixed colour
    uvec4 atest;        // function, reference, mask
} pc;
layout(location=0) out vec2 v_uv;
layout(location=1) flat out vec4 v_rect;
layout(location=2) out vec4 v_col;
layout(location=3) out float v_fog;
void main() {
    gl_Position = vec4((a_pos.x + pc.screen.x) / pc.screen.y - 1.0, a_pos.y / 136.0 - 1.0, a_pos.z, 1.0);
    v_uv = a_uv; v_rect = a_rect; v_col = a_col; v_fog = 1.0;
}
