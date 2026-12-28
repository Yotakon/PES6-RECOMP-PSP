#version 450
/* PES6PORT — fragment de overlay: textura * color de vertice. */
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_col;
layout(location = 2) in float v_fog;
layout(location = 3) in flat vec3 v_fog_rgb;
layout(location = 0) out vec4 out_color;
void main() {
    vec4 c = texture(tex, v_uv) * v_col;
    if (c.a < 1.0 / 255.0) discard;    /* transparente: ni color ni profundidad (alpha test > 0 del GE) */
    c.rgb = mix(v_fog_rgb, c.rgb, v_fog);
    out_color = c;
}
