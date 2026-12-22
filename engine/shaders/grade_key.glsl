// Code values, hue and the choice of one colour of the picture: shared by the kernels that grade and that mask.
// The mirror of engine/src/color/Grade.cpp (encoded, hsv, key).
float toEnc1(float v) { return v <= 0.0 ? 0.0 : (v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1.0 / 2.4) - 0.055); }
float toLin1(float v) { return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4); }
vec3 toEnc(vec3 c) { return vec3(toEnc1(c.r), toEnc1(c.g), toEnc1(c.b)); }
vec3 toLin(vec3 c) { return vec3(toLin1(c.r), toLin1(c.g), toLin1(c.b)); }
float smooth01(float e0, float e1, float x) { float t = clamp((x - e0) / max(e1 - e0, 1e-6), 0.0, 1.0); return t * t * (3.0 - 2.0 * t); }
vec3 gradeHsv(vec3 e) {
    float hi = max(e.r, max(e.g, e.b)), lo = min(e.r, min(e.g, e.b)), d = hi - lo;
    if (d <= 1e-6) return vec3(0.0, 0.0, hi);
    float h = hi == e.r ? (e.g - e.b) / d : hi == e.g ? 2.0 + (e.b - e.r) / d : 4.0 + (e.r - e.g) / d;
    return vec3(h < 0.0 ? h / 6.0 + 1.0 : h / 6.0, d / hi, hi);
}
float gradeKey(float p[16], vec3 c) {
    vec3 e = toEnc(c), h = gradeHsv(e);
    float level = clamp(luma709(e), 0.0, 1.0), away = abs(h.x - p[0]), m = 1.0;
    away = min(away, 1.0 - away);
    if (p[1] < 0.4999) m = (1.0 - smooth01(p[1], p[1] + p[2], away)) * smooth01(0.01, 0.08, h.y);
    m *= smooth01(p[3] - p[5], p[3], h.y) * (1.0 - smooth01(p[4], p[4] + p[5], h.y));
    m *= smooth01(p[6] - p[8], p[6], level) * (1.0 - smooth01(p[7], p[7] + p[8], level));
    return p[9] > 0.5 ? 1.0 - m : m;
}
