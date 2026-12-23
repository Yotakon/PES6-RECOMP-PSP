#version 450
// The touch controls' fragment shader (runtime/android/main.c OV_FS, for the GLES path), as Vulkan GLSL.
layout(location=0) in vec2 uv; layout(location=1) in vec3 col; layout(location=2) in vec3 prm;
layout(location=0) out vec4 o; layout(set=0, binding=0) uniform sampler2D tex;
float seg(vec2 p, vec2 a, vec2 b) { vec2 pa = p - a, ba = b - a;
  return length(pa - ba * clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0)); }
float box(vec2 p, vec2 h) { vec2 q = abs(p) - h; return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0); }
float gface(int f, vec2 p) {   /* 1 triangle, 2 circle, 3 cross, 4 square */
  if (f == 1) return min(seg(p, vec2(0.0, -0.50), vec2(-0.47, 0.33)), min(seg(p, vec2(-0.47, 0.33), vec2(0.47, 0.33)), seg(p, vec2(0.47, 0.33), vec2(0.0, -0.50))));
  if (f == 2) return abs(length(p) - 0.44);
  if (f == 3) return min(seg(p, vec2(-0.38, -0.38), vec2(0.38, 0.38)), seg(p, vec2(-0.38, 0.38), vec2(0.38, -0.38)));
  return abs(box(p, vec2(0.38))); }
float gletter(int r, vec2 p) {  /* 0 L, 1 R */
  if (r == 0) return min(seg(p, vec2(-0.17, -0.40), vec2(-0.17, 0.40)), seg(p, vec2(-0.17, 0.40), vec2(0.23, 0.40)));
  vec2 c = vec2(0.03, -0.20); float g = seg(p, vec2(-0.21, -0.40), vec2(-0.21, 0.40));
  g = min(g, min(seg(p, vec2(-0.21, -0.40), vec2(c.x, -0.40)), seg(p, vec2(-0.21, 0.0), vec2(c.x, 0.0))));
  if (p.x >= c.x) g = min(g, abs(length(p - c) - 0.20));
  return min(g, seg(p, vec2(c.x, 0.0), vec2(0.24, 0.40))); }
void main() {
  int shape = int(prm.x + 0.5); float pressed = prm.y, asp = prm.z;
  if (shape == 22) { vec4 c = texture(tex, uv); o = vec4(c.rgb, c.a * asp); return; }  /* an RGBA picture (the ball preview) */
  if (shape == 20) { o = vec4(texture(tex, uv).rgb, 1.0); return; }   /* the upright picture, turned by ov.vert */
  if (shape == 21) { o = vec4(0.0, 0.0, 0.0, 1.0); return; }   /* alpha only: the window is opaque */
  if (shape == 17) { o = vec4(col, clamp(asp, 0.0, 1.0)); return; }   /* flat panel or bar: asp is its alpha */
  if (shape == 13) {           /* a letter, with a soft edge of shadow to lift it off the pitch */
    float d = texture(tex, uv).r, e = max(fwidth(d) * 0.7, 0.012);
    float ink = smoothstep(0.5 - e, 0.5 + e, d), sh = smoothstep(0.26, 0.5, d) * 0.55;
    o = vec4(mix(vec3(0.0), col, ink), max(ink, sh) * asp); return; }
  if (shape == 14) {           /* FLOW's button: smoked glass, a chalk ring in the play's colour; asp: 1 2 4 8
                                  the gestures, as notches (up down left right); * 16 a PSP symbol */
    float r = length(uv), e = fwidth(r) * 1.1, in1 = 1.0 - smoothstep(1.0 - e, 1.0, r);
    vec3 c = mix(vec3(0.030, 0.070, 0.072), vec3(0.105, 0.165, 0.160), clamp(0.5 - uv.y * 0.5, 0.0, 1.0));
    c = mix(c, col * 0.72, pressed * (0.85 - r * 0.40));
    vec3 rc = mix(col, vec3(1.0), 0.16 - uv.y * 0.16);
    float ring = 1.0 - smoothstep(0.020, 0.020 + e, abs(r - 0.925));
    float hair = 1.0 - smoothstep(0.004, 0.004 + e, abs(r - 0.815));
    float al = mix(0.52, 0.86, pressed) * in1;
    c = mix(c, vec3(1.0), hair * 0.13);
    c = mix(c, rc, ring); al = max(al, ring * in1);
    int m = int(asp + 0.5), sym = m / 16;
    for (int i = 0; i < 4; i++) {
      if ((m >> i & 1) == 0) continue;
      vec2 d = i == 0 ? vec2(0.0, -1.0) : i == 1 ? vec2(0.0, 1.0) : i == 2 ? vec2(-1.0, 0.0) : vec2(1.0, 0.0);
      float n = 1.0 - smoothstep(0.024, 0.024 + e, seg(uv, d * 0.74, d * 0.875));
      c = mix(c, rc, n); al = max(al, n * in1); }
    if (sym > 0) {
      float g2 = sym <= 4 ? gface(sym, uv / 0.66) * 0.66 : gletter(sym - 5, uv / 0.66) * 0.66;
      float n = 1.0 - smoothstep(0.042, 0.042 + e, g2);
      c = mix(c, rc, n); al = max(al, n * in1); }
    o = vec4(c, al); return; }
  if (shape == 16) {           /* FLOW's stick: the same chalk; the Dash zone in the play's colour, the 8
                                  ways it reads, and with asp > 0 the Low-speed zone. pressed 0: idle */
    float r = length(uv), e = fwidth(r) * 1.1, in1 = 1.0 - smoothstep(1.0 - e, 1.0, r);
    float ang = atan(uv.y, uv.x), k = floor(ang / 0.7853982 + 0.5) * 0.7853982;
    vec3 c = vec3(0.030, 0.070, 0.072); float al = mix(0.07, 0.26, pressed) * in1;
    float band = smoothstep(0.80 - e, 0.80 + e, r) * in1;
    c = mix(c, col, band * 0.7); al = max(al, band * mix(0.10, 0.34, pressed));
    float ring = (1.0 - smoothstep(0.012, 0.012 + e, abs(r - 0.975))) * in1;
    c = mix(c, col, ring); al = max(al, ring * mix(0.34, 0.95, pressed));
    float dash = step(0.42, fract(ang * 36.0 / 6.2831853));
    float lim = (1.0 - smoothstep(0.007, 0.007 + e, abs(r - 0.80))) * dash;
    c = mix(c, vec3(1.0), lim); al = max(al, lim * mix(0.16, 0.62, pressed));
    if (asp > 0.0) { float s = (1.0 - smoothstep(0.006, 0.006 + e, abs(r - asp))) * dash;
      c = mix(c, vec3(1.0), s); al = max(al, s * mix(0.10, 0.44, pressed)); }
    float n = 1.0 - smoothstep(0.012, 0.012 + e, seg(uv, vec2(cos(k), sin(k)) * 0.86, vec2(cos(k), sin(k)) * 0.955));
    c = mix(c, vec3(1.0), n); al = max(al, n * mix(0.26, 0.85, pressed));
    o = vec4(c, al); return; }
  vec2 p = uv; float aa = fwidth(uv.y) * 1.3;
  bool pill = shape == 7 || shape == 8 || shape == 18;
  vec2 q = vec2(p.x * asp, p.y);
  float body = pill ? box(q, vec2(asp - 1.0, 0.0)) - 1.0 : length(p) - 1.0;
  float inside = 1.0 - smoothstep(-aa, aa, body);
  float rim = 1.0 - smoothstep(0.0, aa * 1.5, abs(body + 0.075) - 0.03);
  float g = 1e9, w = 0.07;
  if (shape == 1) g = min(seg(p, vec2(0.0, -0.50), vec2(-0.47, 0.33)), min(seg(p, vec2(-0.47, 0.33), vec2(0.47, 0.33)), seg(p, vec2(0.47, 0.33), vec2(0.0, -0.50))));
  else if (shape == 2) g = abs(length(p) - 0.44);
  else if (shape == 3) g = min(seg(p, vec2(-0.38, -0.38), vec2(0.38, 0.38)), seg(p, vec2(-0.38, 0.38), vec2(0.38, -0.38)));
  else if (shape == 4) g = abs(box(p, vec2(0.38)));
  else if (shape == 5) { g = min(seg(p, vec2(-0.17, -0.40), vec2(-0.17, 0.40)), seg(p, vec2(-0.17, 0.40), vec2(0.23, 0.40))); w = 0.048; }
  else if (shape == 6) {      /* R: stem, a round bowl, a straight leg -- thin, geometric strokes */
    vec2 c = vec2(0.03, -0.20); float rb = 0.20;
    g = seg(p, vec2(-0.21, -0.40), vec2(-0.21, 0.40));
    g = min(g, min(seg(p, vec2(-0.21, -0.40), vec2(c.x, -0.40)), seg(p, vec2(-0.21, 0.0), vec2(c.x, 0.0))));
    if (p.x >= c.x) g = min(g, abs(length(p - c) - rb));
    g = min(g, seg(p, vec2(c.x, 0.0), vec2(0.24, 0.40))); w = 0.048; }
  else if (shape == 7) { g = abs(box(q, vec2(0.55, 0.20))); w = 0.06; }
  else if (shape == 8) { g = min(seg(q, vec2(-0.35, -0.40), vec2(0.45, 0.0)), min(seg(q, vec2(0.45, 0.0), vec2(-0.35, 0.40)), seg(q, vec2(-0.35, 0.40), vec2(-0.35, -0.40)))); w = 0.06; }
  else if (shape == 18) { g = min(abs(box(q - vec2(0.0, 0.05), vec2(0.50, 0.30))), min(abs(length(q - vec2(0.0, 0.06)) - 0.15), seg(q, vec2(-0.16, -0.38), vec2(0.16, -0.38)))); w = 0.06; }
  else if (shape == 12) {      /* L or R with a face button: code = face + 10 * (1 L, 2 R) */
    int code = int(asp + 0.5);
    g = min(gface(code % 10, (p - vec2(0.17, 0.14)) / 0.60) * 0.60, gletter(code / 10 - 1, (p - vec2(-0.40, -0.36)) / 0.46) * 0.46);
    w = 0.055; }
  else if (shape == 11) {      /* d-pad arrow, turned to its direction */
    int dir = int(asp + 0.5); vec2 r = dir == 1 ? vec2(p.y, -p.x) : dir == 2 ? -p : dir == 3 ? vec2(-p.y, p.x) : p;
    g = min(seg(r, vec2(0.0, -0.42), vec2(-0.40, 0.22)), min(seg(r, vec2(-0.40, 0.22), vec2(0.40, 0.22)), seg(r, vec2(0.40, 0.22), vec2(0.0, -0.42)))); }
  vec3 rgb = mix(vec3(0.04, 0.05, 0.07), vec3(0.92), pressed * 0.55);
  float a = mix(0.30, 0.50, pressed) * inside;
  if (shape == 9) {            /* stick base: faint well, rim, dashed walk/run boundary */
    a = mix(0.14, 0.22, pressed) * inside;
    float dash = step(0.5, fract(atan(p.y, p.x) * 14.0 / 6.2831853));
    float ring = (1.0 - smoothstep(0.0, aa * 1.5, abs(length(p) - prm.z) - 0.012)) * dash;
    rgb = mix(rgb, col, ring); a = max(a, ring * 0.55);
  } else if (shape == 10) {    /* knob: a lit dome */
    float l = length(p - vec2(-0.25, -0.30));
    rgb = mix(col, col * 0.45, smoothstep(0.0, 1.4, l));
    a = mix(0.62, 0.85, pressed) * inside;
  }
  float rs = shape == 14 ? 0.95 : 0.55;
  rgb = mix(rgb, shape == 14 ? col : vec3(1.0), rim * rs); a = max(a, rim * rs * inside);
  float gm = (1.0 - smoothstep(w - aa, w + aa, g)) * inside;
  rgb = mix(rgb, col, gm); a = max(a, gm * 0.95);
  if (shape == 5 || shape == 6) a *= mix(asp, 1.0, pressed);
  o = vec4(rgb, a);
}
