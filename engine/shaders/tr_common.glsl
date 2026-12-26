// Draft Core - what the video transitions share. This file and the tr_*.glsl files beside it are written once and run
// twice: the compute shaders include them, and engine/src/effects/SceneTransitions.cpp includes them inside a struct
// whose vec2, vec3 and vec4 behave as GLSL's do. So the picture of the processor and of the graphics card come from the
// same lines. That asks for a little care: figures end in f, no swizzles, no arrays, no const at file level, values that
// come back through a parameter are OUT2(name), and chance comes from whole numbers (chance), never from sin.
//
// u is the place in the frame, 0..1 both ways from the top left. P(i) are the numbers of the transition. Colours are
// linear light, multiplied by their alpha. Every transition shows A alone at 0 and B alone at 1.

float sat(float v) { return clamp(v, 0.0f, 1.0f); }
// The angle of a direction; of no direction at all it is 0, which atan leaves to each graphics card.
float turnOf(float y, float x) { return abs(x) + abs(y) < 0.0000001f ? 0.0f : atan(y, x); }
float ease(float v) { return v * v * (3.0f - 2.0f * v); }
float hump(float v) { return sin(sat(v) * 3.14159265f); }  // 0 at both ends, 1 in the middle
float fold1(float v) { float m = v - 2.0f * floor(v * 0.5f); return m > 1.0f ? 2.0f - m : m; }
vec2 turn(vec2 v, float a) { float c = cos(a), s = sin(a); return vec2(v.x * c - v.y * s, v.x * s + v.y * c); }

// The two pictures, where the frame ends: nothing beyond it; its last points repeated; or it seen in a mirror.
vec4 A(vec2 u) { return pictureA(u.x * W, u.y * H); }
vec4 B(vec2 u) { return pictureB(u.x * W, u.y * H); }
vec2 heldIn(vec2 u) { return vec2(clamp(u.x, 0.5f / W, 1.0f - 0.5f / W), clamp(u.y, 0.5f / H, 1.0f - 0.5f / H)); }
vec4 AE(vec2 u) { return A(heldIn(u)); }
vec4 BE(vec2 u) { return B(heldIn(u)); }
vec4 AM(vec2 u) { return AE(vec2(fold1(u.x), fold1(u.y))); }
vec4 BM(vec2 u) { return BE(vec2(fold1(u.x), fold1(u.y))); }
vec4 over(vec4 top, vec4 under) { return top + under * (1.0f - top.w); }
vec4 lit(vec4 c, vec3 add) {  // light added to a picture: it lights what is there, and shows where nothing is
    float a = max(c.w, sat(max(add.x, max(add.y, add.z))));
    return vec4(c.x + add.x, c.y + add.y, c.z + add.z, a);
}
vec4 shade(vec4 c, float k) { return vec4(c.x * k, c.y * k, c.z * k, c.w); }
float brightness(vec4 c) { return pow(sat((0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z) / max(c.w, 0.00001f)), 0.4545f); }

// Chance, the same on every machine: 0..1 for a pair of whole numbers.
float chance(int x, int y) {
    uint h = uint(x) * 374761393u + uint(y) * 668265263u + uint(int(SEED)) * 974711u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h = h ^ (h >> 16);
    return float(h & 0xFFFFFFu) / 16777215.0f;
}
float grain(vec2 v) {  // smooth chance
    float fx = floor(v.x), fy = floor(v.y);
    int x = int(fx), y = int(fy);
    float a = ease(v.x - fx), b = ease(v.y - fy);
    return mix(mix(chance(x, y), chance(x + 1, y), a), mix(chance(x, y + 1), chance(x + 1, y + 1), a), b);
}
float cloud(vec2 v) {
    return grain(v) * 0.5333f + grain(vec2(v.x * 2.03f + 17.0f, v.y * 2.03f + 5.0f)) * 0.2667f + grain(vec2(v.x * 4.1f + 3.0f, v.y * 4.1f + 29.0f)) * 0.1333f +
           grain(vec2(v.x * 8.3f + 41.0f, v.y * 8.3f + 11.0f)) * 0.0667f;
}
// The middle of the frame as 0, 0 and the height as 1.
vec2 centred(vec2 u) { return vec2((u.x - 0.5f) * W / H, u.y - 0.5f); }
vec2 fromCentred(vec2 c) { return vec2(c.x * H / W + 0.5f, c.y + 0.5f); }
// How far along a direction (degrees, 0 = to the right, 90 = down) a place lies, 0..1 from side to side.
float along(vec2 u, float degrees_) {
    float a = degrees_ * 0.0174532925f, c = cos(a), s = sin(a);
    vec2 v = centred(u);
    return (v.x * c + v.y * s) / (W / H * abs(c) + abs(s)) + 0.5f;
}
// How much of B shows where B arrives at `when` (0..1), its edge `soft` wide (0..1).
float arrived(float when, float t, float soft) {
    float f = max(soft, 1.5f / H);
    return sat((t * (1.0f + f) - when) / f);
}
// A place on the ball of a 360-degree picture, and back.
vec3 onBall(vec2 u) {
    float lon = (u.x - 0.5f) * 6.2831853f, lat = (0.5f - u.y) * 3.14159265f;
    return vec3(cos(lat) * sin(lon), sin(lat), cos(lat) * cos(lon));
}
vec2 fromBall(vec3 d) { return vec2(turnOf(d.x, d.z) / 6.2831853f + 0.5f, 0.5f - asin(clamp(d.y, -1.0f, 1.0f)) / 3.14159265f); }
float ballCloud(vec3 d, float k) {  // smooth chance over the ball, without a seam
    return (cloud(vec2(d.x * k + 9.0f, d.y * k + 4.0f)) + cloud(vec2(d.y * k + 31.0f, d.z * k + 13.0f)) + cloud(vec2(d.z * k + 57.0f, d.x * k + 23.0f))) / 3.0f;
}
// Seen from a point in front of the middle of the screen: where the line through `s` (centred) meets a flat picture whose
// middle is c and whose half sides are a and b. How far away it is comes back (below 0: not at all); q is the place on it.
float meets(vec2 s, vec3 c, vec3 a, vec3 b, OUT2(q)) {
    vec3 eye = vec3(0.0f, 0.0f, -1.7f), ray = vec3(s.x, s.y, 1.7f), n = cross(a, b);
    float d = dot(ray, n);
    q = vec2(-1.0f, -1.0f);
    if (abs(d) < 0.000001f) return -1.0f;
    float far_ = dot(c - eye, n) / d;
    if (far_ <= 0.0f) return -1.0f;
    vec3 p = eye + ray * far_ - c;
    q = vec2(dot(p, a) / dot(a, a) * 0.5f + 0.5f, dot(p, b) / dot(b, b) * 0.5f + 0.5f);
    if (q.x < 0.0f || q.x > 1.0f || q.y < 0.0f || q.y > 1.0f) return -1.0f;
    return far_;
}
