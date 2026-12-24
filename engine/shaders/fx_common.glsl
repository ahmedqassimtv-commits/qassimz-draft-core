// Draft Core - what the picture effects of fx_blur, fx_light, fx_shape and fx_ball share, after tr_common.glsl (its rules of
// writing hold here too: the processor runs these lines as C++). A is the picture; B is the picture made softer, by as much
// as the effect asks for, so that few looks at it are enough. Sizes in P(i) are pixels of the picture that is made.

vec2 atPixel(vec2 u, float dx, float dy) { return vec2(u.x + dx / W, u.y + dy / H); }
vec3 plain(vec4 c) { return c.w > 0.0001f ? vec3(c.x / c.w, c.y / c.w, c.z / c.w) : vec3(0.0f, 0.0f, 0.0f); }
vec4 inked(vec3 c, float a) { return vec4(c.x * a, c.y * a, c.z * a, a); }
vec3 times(vec3 a, vec3 b) { return vec3(a.x * b.x, a.y * b.y, a.z * b.z); }
float most(vec3 c) { return max(c.x, max(c.y, c.z)); }
float light1(vec3 c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }
float smooth1(float a, float b, float v) { return ease(sat((v - a) / max(b - a, 0.00001f))); }
vec4 masked(vec4 c, float k) { return c * k; }
vec3 colourA() { return vec3(P(8), P(9), P(10)); }
vec3 colourB() { return vec3(P(11), P(12), P(13)); }
// How a picture stores light, and back.
float coded1(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * pow(v, 0.41666667f) - 0.055f; }
float decoded1(float v) { return v <= 0.04045f ? v / 12.92f : pow((v + 0.055f) / 1.055f, 2.4f); }
vec3 coded(vec3 c) { return vec3(coded1(max(c.x, 0.0f)), coded1(max(c.y, 0.0f)), coded1(max(c.z, 0.0f))); }
vec3 decoded(vec3 c) { return vec3(decoded1(max(c.x, 0.0f)), decoded1(max(c.y, 0.0f)), decoded1(max(c.z, 0.0f))); }
// The light of a colour that lies above a level.
vec3 above(vec4 c, float level) {
    float m = max(c.x, max(c.y, c.z)), k = m > 0.00001f ? max(m - level, 0.0f) / m : 0.0f;
    return vec3(c.x * k, c.y * k, c.z * k);
}
