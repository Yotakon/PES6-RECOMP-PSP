#version 450
// La etapa de pixel del GE en enteros, como shade() y fragment() de common/ge.c: funcion de textura,
// prueba de alfa, mezcla contra el destino (input attachment), mascara, tramado y formato del FBP.
// La prueba de profundidad la hace la tuberia.
layout(set=0, binding=0) uniform sampler2D u_tex;
layout(input_attachment_index=0, set=1, binding=0) uniform subpassInput u_dst;
layout(push_constant) uniform PC {
    uvec4 tx;      // x textura, y funcion, z usa alfa, w color env
    uvec4 at;      // x activa, y funcion, z referencia, w mascara
    uvec4 bl;      // x activa, y factor A, z factor B, w ecuacion
    uvec4 fx;      // x FIXA, y FIXB, z mascara de escritura, w formato (0 565, 1 5551, 2 4444, 3 8888)
    uvec4 dm;      // filas de la matriz de tramado; bit 16 = activo
    vec4 geo;      // escala x, escala y, margen de pantalla ancha (pixeles PSP), alto del destino
} pc;
layout(location=0) in vec2 v_uv;
layout(location=1) in vec4 v_col;
layout(location=0) out vec4 o_col;

ivec4 bytes4(vec4 v) { return ivec4(v * 255.0 + 0.5); }
ivec3 rgb_of(uint c) { return ivec3(int(c & 255u), int((c >> 8) & 255u), int((c >> 16) & 255u)); }

bool test_func(uint f, int a, int b) {
    if (f == 0u) return false;
    if (f == 1u) return true;
    if (f == 2u) return a == b;
    if (f == 3u) return a != b;
    if (f == 4u) return a < b;
    if (f == 5u) return a <= b;
    if (f == 6u) return a > b;
    return a >= b;
}

// lo que se leeria del framebuffer PSP despues de guardar c
ivec4 stored(ivec4 c) {
    if (pc.fx.w == 3u) return c;
    if (pc.fx.w == 0u) { ivec3 q = ivec3(c.r >> 3, c.g >> 2, c.b >> 3);
        return ivec4((q.r << 3) | (q.r >> 2), (q.g << 2) | (q.g >> 4), (q.b << 3) | (q.b >> 2), 255); }
    if (pc.fx.w == 1u) { ivec3 q = c.rgb >> 3; return ivec4((q << 3) | (q >> 2), c.a >= 128 ? 255 : 0); }
    return (c >> 4) * 17;
}

ivec3 factor(uint sel, ivec3 other, int sa, int da, uint fix_c) {
    if (sel == 0u) return other;
    if (sel == 1u) return 255 - other;
    if (sel == 2u) return ivec3(sa);
    if (sel == 3u) return ivec3(255 - sa);
    if (sel == 4u) return ivec3(da);
    if (sel == 5u) return ivec3(255 - da);
    if (sel == 6u) return ivec3(min(2 * sa, 255));
    if (sel == 7u) return ivec3(max(255 - 2 * sa, 0));
    if (sel == 8u) return ivec3(min(2 * da, 255));
    if (sel == 9u) return ivec3(max(255 - 2 * da, 0));
    return rgb_of(fix_c);
}

void main() {
    ivec4 vc = bytes4(v_col), c = vc;
    if (pc.tx.x != 0u) {
        ivec4 t = bytes4(texture(u_tex, v_uv));
        ivec3 env = rgb_of(pc.tx.w);
        bool ta = pc.tx.z != 0u;
        int ma = ta ? vc.a * t.a / 255 : vc.a;
        if (pc.tx.y == 0u)      c = ivec4(vc.rgb * t.rgb / 255, ma);
        else if (pc.tx.y == 1u) c = ivec4(ta ? (vc.rgb * (255 - t.a) + t.rgb * t.a) / 255 : t.rgb, vc.a);
        else if (pc.tx.y == 2u) c = ivec4((vc.rgb * (255 - t.rgb) + env * t.rgb) / 255, ma);
        else if (pc.tx.y == 3u) c = ivec4(t.rgb, ta ? t.a : vc.a);
        else                    c = ivec4(min(vc.rgb + t.rgb, ivec3(255)), ma);
    }
    if (pc.at.x != 0u && !test_func(pc.at.y, c.a & int(pc.at.w), int(pc.at.z & pc.at.w))) discard;

    ivec4 d = stored(bytes4(subpassLoad(u_dst)));
    if (pc.bl.x != 0u) {
        uint a = pc.bl.y, b = pc.bl.z, eq = pc.bl.w;
        if (eq == 0u && a == 2u && b == 3u && c.a == 255) c.a = d.a;
        else {
            ivec3 fa = factor(a, d.rgb, c.a, d.a, pc.fx.x), fb = factor(b, c.rgb, c.a, d.a, pc.fx.y);
            ivec3 o;
            if (eq == 0u)      o = (c.rgb * fa + d.rgb * fb) / 255;
            else if (eq == 1u) o = (c.rgb * fa - d.rgb * fb) / 255;
            else if (eq == 2u) o = (d.rgb * fb - c.rgb * fa) / 255;
            else if (eq == 3u) o = min(c.rgb, d.rgb);
            else if (eq == 4u) o = max(c.rgb, d.rgb);
            else               o = abs(c.rgb - d.rgb);
            c = ivec4(clamp(o, 0, 255), d.a);        // el alfa es el stencil: mezclar no lo toca
        }
    }
    uint m = pc.fx.z;
    if (m != 0u) {
        uvec4 k = uvec4(m & 255u, (m >> 8) & 255u, (m >> 16) & 255u, m >> 24);
        c = ivec4((uvec4(c) & ~k) | (uvec4(d) & k));
    }
    if ((pc.dm.x & 0x10000u) != 0u) {
        ivec2 p = ivec2(int(floor(gl_FragCoord.x / pc.geo.x - pc.geo.z)),
                        int(floor((pc.geo.w - gl_FragCoord.y) / pc.geo.y))) & 3;
        int v = int((pc.dm[p.y] >> (p.x * 4)) & 15u);
        if (v >= 8) v -= 16;
        c.rgb = clamp(c.rgb + v, 0, 255);
    }
    o_col = vec4(stored(c)) / 255.0;
}
