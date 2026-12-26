// Draft Core - the transitions most used: dissolves, dips, pushes, slides, splits, the cross zoom, the page and the flare, each
// with everything it can be set to. See tr_common.glsl. What each number is stands at its transition: they have more of them.

float quint(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
// How far a move has come at t: 0 gently, 1 past its end and back, 2 falling on it. `before`: a little the other way first.
float carried(int kind, float t, float before, float past) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    float g = ease(t);
    if (kind == 1) { float k = 3.4f * past, v = t - 1.0f; g = 1.0f + (k + 1.0f) * v * v * v + k * v * v; }
    if (kind == 2) {
        float v = t * 2.75f;
        if (v < 1.0f) g = v * v;
        else if (v < 2.0f) { v -= 1.5f; g = v * v + 0.75f; }
        else if (v < 2.5f) { v -= 2.25f; g = v * v + 0.9375f; }
        else { v -= 2.625f; g = v * v + 0.984375f; }
    }
    if (t < 0.35f) g -= before * 0.3f * hump(t / 0.35f);
    return g;
}
bool within(vec2 q) { return q.x >= 0.0f && q.x <= 1.0f && q.y >= 0.0f && q.y <= 1.0f; }
vec4 one(bool b, vec2 u) { return b ? B(u) : A(u); }
// Past the edge of a picture: 0 its last points, 1 it again, 2 it in a mirror, 3 nothing.
vec4 edged(bool b, vec2 u, int edge) {
    if (edge == 3) return one(b, u);
    vec2 q = heldIn(u);
    if (edge == 1) q = heldIn(vec2(fract(u.x), fract(u.y)));
    if (edge == 2) q = heldIn(vec2(fold1(u.x), fold1(u.y)));
    return one(b, q);
}
vec4 soften(vec2 u, float r, bool b) {  // out of focus
    vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
    for (int i = 0; i < 40; ++i) {
        float a = float(i) * 2.39996323f, q = sqrt((float(i) + 0.5f) / 40.0f) * r;
        sum = sum + edged(b, vec2(u.x + cos(a) * q * H / W, u.y + sin(a) * q), 2);
    }
    return sum / 40.0f;
}
float seen_(float v) { return pow(max(v, 0.0f), 0.4545454f); }
float lightOf_(float v) { return pow(max(v, 0.0f), 2.2f); }

// One moment of a push. P0 where from, P1 kind, P2 before, P3 past, P4 stretch, P5 rolling shutter, P6 colours apart, P7 blur, P9 who moves.
vec4 pushAt(vec2 u, float t, int channel) {
    int from = int(P(0) + 0.5f), kind = int(P(1) + 0.5f), who = int(P(9) + 0.5f);
    vec2 d = from == 0 ? vec2(-1.0f, 0.0f) : from == 1 ? vec2(1.0f, 0.0f) : from == 2 ? vec2(0.0f, -1.0f) : vec2(0.0f, 1.0f);
    float beside = (from < 2 ? u.y : u.x) - 0.5f, at = sat(t + beside * P(5) * 0.18f * hump(t));
    float g = carried(kind, at, P(2), P(3)), speed = (carried(kind, sat(at + 0.02f), P(2), P(3)) - carried(kind, sat(at - 0.02f), P(2), P(3))) / 0.04f;
    float drawn = 1.0f + P(4) * abs(speed) * 0.35f;
    vec2 v = from < 2 ? vec2(0.5f + (u.x - 0.5f) / drawn, u.y) : vec2(u.x, 0.5f + (u.y - 0.5f) / drawn);
    g += float(channel) * P(6) * speed * 0.012f;
    vec2 a = v - d * g, b = a + d;
    if (who == 1) return within(b) ? over(B(b), A(u)) : g > 1.0f ? BM(b) : A(u);
    if (who == 2) return within(a) ? over(A(a), B(u)) : g < 0.0f ? AM(a) : B(u);
    if (within(a)) return A(a);
    if (within(b)) return B(b);
    return g < 0.5f ? AM(a) : BM(b);
}
// Where a slide is: it arrives, swings past its place and comes to rest. P1 kind, P2 how often, P3 how far, P4 how soon at rest.
float slid(float t) {
    int kind = int(P(1) + 0.5f);
    if (kind != 1) return carried(kind, t, 0.0f, 0.0f);
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    float s = (t - 0.4f) / 0.6f;
    if (s < 0.0f) { float v = t / 0.4f; return v * v; }
    return 1.0f + P(3) * 0.35f * sin(s * 6.2831853f * P(2)) * exp(-(1.0f + 7.0f * P(4)) * s) * (1.0f - s);
}
// P0 angle, P5 dolly.
vec4 slideAt(vec2 u, float t) {
    float a = P(0) * 0.0174532925f, c = cos(a), s = sin(a), m = max(abs(c), abs(s)), g = slid(t), k = 1.0f - 0.45f * P(5) * hump(t);
    vec2 d = vec2(c / m, s / m), v = vec2(0.5f + (u.x - 0.5f) / k, 0.5f + (u.y - 0.5f) / k), b = v + d * (1.0f - g);
    vec4 under = k < 1.0f ? AM(v) : A(v);
    if (within(b)) return over(B(b), under);
    return g > 1.0f ? BM(b) : under;  // swung past its place, the picture goes on in a mirror
}
// P0 angle, P1 where, P2 opens or closes, P3 the halves are carried, P4 zoom, P5 softness, P6 past the edge, P9 timing.
vec4 splitAt(vec2 u, float t) {
    float a = P(0) * 0.0174532925f, c = cos(a), s = sin(a), asp = W / H;
    float half_ = 0.5f * (asp * abs(c) + abs(s)), at = (P(1) - 0.5f) * 2.0f * half_, soft = P(5) * 0.35f;
    int timing = int(P(9) + 0.5f), edge = int(P(6) + 0.5f);
    float g = timing == 1 ? 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t) : timing == 2 ? t * t * t : ease(t);
    bool closes = P(2) > 0.5f;
    float open = closes ? 1.0f - g : g, gap = open * (half_ + abs(at) + soft);
    vec2 v = centred(u);
    float w = v.x * c + v.y * s - at, side = w < 0.0f ? -1.0f : 1.0f;
    float k = soft > 0.001f ? ease(sat((abs(w) - gap) / soft + 1.0f)) : (abs(w) > gap ? 1.0f : 0.0f);
    if (gap <= 0.0f) k = 1.0f;
    float shift = side * gap * P(3), size = 1.0f + P(4) * (1.0f - open);
    vec4 halves = edged(closes, fromCentred(vec2(v.x - c * shift, v.y - s * shift)), P(3) > 0.999f && soft <= 0.001f ? 3 : 0);
    vec4 back = edged(!closes, vec2(0.5f + (u.x - 0.5f) / size, 0.5f + (u.y - 0.5f) / size), edge);
    return mix(back, halves, k);
}
// P0 the point travels, P1 amount, P2 direction, P3 P4 centre, P5 vertigo, P7 colours apart, P12 past the edge. f: how far, from 0 to 1.
vec4 zoomAt(vec2 u, float f, float t, float speed, int channel) {
    float z = pow(1.0f + 15.0f * P(1) * P(1), (f < 0.5f ? f : f - 1.0f) * P(2)) * (1.0f + float(channel) * P(7) * speed * 0.02f);
    vec2 c = vec2(P(3), P(4));
    if (P(0) > 0.5f) c = f < 0.5f ? vec2(mix(0.5f, c.x, f * 2.0f), mix(0.5f, c.y, f * 2.0f)) : vec2(mix(c.x, 0.5f, f * 2.0f - 1.0f), mix(c.y, 0.5f, f * 2.0f - 1.0f));
    vec2 v = u - c;
    float r = length(centred(v + vec2(0.5f, 0.5f))), bend = 1.0f - P(5) * hump(t) * 0.9f * r / (1.0f + r);  // the middle comes nearer than the sides
    return edged(f >= 0.5f, c + v * (bend / max(z, 0.0001f)), int(P(12) + 0.5f));
}
// P0 angle, P1 radius, P2 how the angle turns, P3 from the other corner, P4 light, P5 shadow, P6 dolly, P7 fade, P8..10 colour, P11 what is
// on the back, P12 how much colour, P13 how grey, P14 out of focus, P15 how solid, P16 comes back instead of leaving.
vec4 peelBack(vec2 q, bool swapped) {
    bool b = (P(11) > 0.5f) == swapped;  // the incoming clip, or the outgoing
    vec4 p = P(14) > 0.001f ? soften(q, P(14) * 0.05f, b) : one(b, q);
    float l = 0.2126f * p.x + 0.7152f * p.y + 0.0722f * p.z;
    vec4 grey = vec4(l, l, l, p.w), sheet = vec4(P(8) * p.w, P(9) * p.w, P(10) * p.w, p.w);
    return mix(mix(p, grey, P(13)), sheet, P(12)) * P(15);
}
vec4 peelAt(vec2 u0, float t0) {
    bool swapped = P(16) > 0.5f;
    float t = swapped ? 1.0f - t0 : t0, e = ease(t);
    float zoom = 1.0f - 0.35f * P(6) * hump(t);
    vec2 u = vec2(0.5f + (u0.x - 0.5f) * zoom, 0.5f + (u0.y - 0.5f) * zoom);
    float a = (P(0) + (P(3) > 0.5f ? 180.0f : 0.0f) + P(2) * (e - 0.5f)) * 0.0174532925f, asp = W / H, r = 0.01f + 0.45f * P(1);
    vec2 d = vec2(cos(a), sin(a)), s = centred(u);
    float reach = asp * 0.5f * abs(d.x) + 0.5f * abs(d.y), at = -(s.x * d.x + s.y * d.y);
    float line = mix(reach, -reach - 3.2f * r, e), off = at - line, on = sat(t * 20.0f), solid = 1.0f - P(7) * ease(sat(t * 2.0f - 1.0f));
    vec4 under = one(!swapped, u);
    if (off >= r) return shade(under, 1.0f - 0.9f * P(5) * exp(-off / (r + 0.02f)) * on);
    if (off > 0.0f) {
        under = shade(under, 1.0f - 0.9f * P(5) * exp(-off / (r + 0.02f)) * on);
        float round_ = asin(sat(off / r)), first = round_ * r, second = (3.14159265f - round_) * r;
        vec2 near_ = fromCentred(s - d * (first - off)), far_ = fromCentred(s - d * (second - off));
        vec4 c = under;
        if (within(near_)) c = over(shade(one(swapped, near_), 1.0f - 0.7f * P(4) * sat(off / r)) * solid, c);
        if (within(far_)) {
            float bright = sat(off / r), glint = exp(-(bright - 0.45f) * (bright - 0.45f) * 28.0f) * P(4) * 0.35f;
            vec4 p = peelBack(far_, swapped) * solid;
            p = shade(p, 1.0f - 0.7f * P(4) * (1.0f - bright));
            c = over(vec4(p.x + glint * p.w, p.y + glint * p.w, p.z + glint * p.w, p.w), c);
        }
        return c;
    }
    vec2 far_ = fromCentred(s - d * (3.14159265f * r - 2.0f * off));
    vec4 lies = over(one(swapped, u) * solid, under);
    if (within(far_)) return over(shade(peelBack(far_, swapped), 1.0f - 0.7f * P(4)) * solid, lies);
    return shade(lies, 1.0f - 0.6f * P(5) * exp(off / (r + 0.02f)) * on);
}

// A flat picture turned by rx, ry and rz (degrees) about a point of it, `back` farther away. Which side is seen comes with how far it is: below 0 none.
float turnedSheet(vec2 s, vec3 r, vec2 pivot, float back, bool front, OUT2(q)) {
    float a = r.x * 0.0174532925f, b = r.y * 0.0174532925f, c = r.z * 0.0174532925f, asp = W / H;
    float ca = cos(a), sa = sin(a), cb = cos(b), sb = sin(b), cc = cos(c), sc = sin(c);
    vec3 x = vec3(cb * cc, sa * sb * cc + ca * sc, sa * sc - ca * sb * cc), y = vec3(-cb * sc, ca * cc - sa * sb * sc, ca * sb * sc + sa * cc);
    vec3 at = vec3(pivot.x, pivot.y, back) - x * pivot.x - y * pivot.y;
    float far_ = meets(s, at, x * (asp * 0.5f), y * 0.5f, q);
    return front && far_ > 0.0f && dot(cross(x, y), at - vec3(0.0f, 0.0f, -1.7f)) < 0.0f ? -1.0f : far_;
}
// P0 P1 P2 the turns, P3 P4 the point it turns about, P5 dolly, P6 its back is not shown, P7 how long one goes over to the other, P8..10 a colour.
vec4 spunAt(vec2 u, float t) {
    // One card: it turns away, the one clip goes over to the other on it, and it turns back.
    float k = sat((t - 0.5f) / max(P(7), 0.02f) + 0.5f), away = ease(hump(t)), back = 1.1f * P(5) * away;
    vec2 q = vec2(0.0f, 0.0f);
    vec4 c = vec4(0.0f, 0.0f, 0.0f, 0.0f);
    if (turnedSheet(centred(u), vec3(P(0), P(1), P(2)) * away, centred(vec2(P(3), P(4))), back, P(6) > 0.5f, q) > 0.0f) c = mix(A(q), B(q), k);
    return over(c, vec4(P(8), P(9), P(10), 1.0f));
}
// P0 kind, P1 bounces, P2 how it sets off, P3 P4 centre, P5 how high it bounces, P6 angle, P7 the other way, P11 turns, P12 perspective, P13 dolly, P8..10 a colour.
float landed(float t) {
    float n = floor(P(1) + 0.5f), all_ = 0.0f, w = 1.0f, from = 0.55f, high = P(5);
    if (int(P(0) + 0.5f) != 2 || n < 0.5f) return carried(int(P(0) + 0.5f), t, 0.0f, 0.5f);
    if (t < from) { float v = t / from; return mix(v * v, v, P(2)); }
    for (int i = 0; i < int(n); ++i) { all_ += w; w *= 0.62f; }
    w = 0.45f / all_;
    for (int i = 0; i < int(n); ++i) {
        if (t < from + w) { float v = (t - from) / w; return 1.0f - high * 4.0f * v * (1.0f - v); }
        from += w;
        w *= 0.62f;
        high *= 0.45f;
    }
    return 1.0f;
}
vec4 flippedAt(vec2 u, float t) {
    float turned = landed(t) * 3.14159265f * (2.0f * max(1.0f, floor(P(11) + 0.5f)) - 1.0f) * (P(7) > 0.5f ? -1.0f : 1.0f);
    bool b = cos(turned) < 0.0f;  // the other clip is on the back of the card
    float r = b ? turned - 3.14159265f : turned, a = P(6) * 0.0174532925f, asp = W / H, k = cos(r), z = sin(r) * P(12) * 2.5f;
    vec2 axis = vec2(cos(a), sin(a)), side = vec2(-axis.y, axis.x), s = centred(u), pivot = centred(vec2(P(3), P(4))), q = vec2(0.0f, 0.0f);
    float xa = axis.x, xs = side.x, ya = axis.y, ys = side.y, pa = pivot.x * axis.x + pivot.y * axis.y, ps = pivot.x * side.x + pivot.y * side.y;
    vec3 x = vec3(axis.x * xa + side.x * xs * k, axis.y * xa + side.y * xs * k, xs * z), y = vec3(axis.x * ya + side.x * ys * k, axis.y * ya + side.y * ys * k, ys * z);
    vec3 at = vec3(pivot.x - axis.x * pa - side.x * ps * k, pivot.y - axis.y * pa - side.y * ps * k, 1.1f * P(13) * hump(t) + 0.12f * abs(sin(r)) - ps * z);
    vec4 c = vec4(0.0f, 0.0f, 0.0f, 0.0f);
    if (meets(s, at, x * (asp * 0.5f), y * 0.5f, q) > 0.0f) c = shade(one(b, q), 0.45f + 0.55f * abs(k));
    return over(c, vec4(P(8), P(9), P(10), 1.0f));
}
// P0 angle, P1 how soft, P2 hands, P3 P4 centre, P5 the other way, P6 both ways at once, P7 how soft between two hands, P11 P12 the clips turn.
vec4 clockAt(vec2 u, float t) {
    vec2 c = centred(vec2(P(3), P(4))), v = centred(u) - c;
    float x = fract(turnOf(v.x, -v.y) / 6.2831853f - P(0) / 360.0f + 3.0f), n = max(1.0f, floor(P(2) + 0.5f));
    if (P(5) > 0.5f) x = 1.0f - x;
    if (P(6) > 0.5f) x = x < 0.5f ? x * 2.0f : 2.0f - x * 2.0f;
    x = fract(x * n);
    float soft = P(1) * 0.5f, k = arrived(x, t, soft), wide = P(7) * 0.5f, d = min(x, 1.0f - x);
    if (d < wide) k = mix(0.5f * (k + arrived(1.0f - x, t, soft)), k, ease(d / wide));
    vec4 a = abs(P(11)) < 0.001f ? A(u) : AM(fromCentred(turn(v, -6.2831853f * P(11) * ease(t)) + c));
    vec4 b = abs(P(12)) < 0.001f ? B(u) : BM(fromCentred(turn(v, 6.2831853f * P(12) * (1.0f - ease(t))) + c));
    return mix(a, b, k);
}
vec3 hueOf(float v) {
    return vec3(sat(abs(fract(v) * 6.0f - 3.0f) - 1.0f), sat(2.0f - abs(fract(v) * 6.0f - 2.0f)), sat(2.0f - abs(fract(v) * 6.0f - 4.0f)));
}
// Light that got into the camera. P0 how many colours, P1 hue, P2 feather, P3 P4 where, P5 streak, P6 spots, P7 turned, P8 and turning, P9 saturation,
// P10 diffraction, P11 softness, P12 colours apart, P13 exposure, P14 flash, P15 vibrance, P16 how long one clip goes over to the other.
vec4 leakAt(vec2 u, float t) {
    float k = sat((t - 0.5f) / max(P(16), 0.01f) + 0.5f), m = hump(t), asp = W / H, apart = P(12) * 0.02f * m;
    vec4 p = mix(AE(u), BE(u), k);
    if (apart > 0.0001f) {
        vec2 d = vec2((u.x - 0.5f) * apart, (u.y - 0.5f) * apart);
        p = vec4(mix(AE(u + d), BE(u + d), k).x, p.y, mix(AE(u - d), BE(u - d), k).z, p.w);
    }
    vec2 v = turn(centred(u) - centred(vec2(P(3), P(4))), -(P(7) + P(8) * (t - 0.5f)) * 0.0174532925f);
    float rough = mix(2.6f, 0.9f, P(11)), drift = t * 1.6f;
    float cloudy = cloud(vec2(v.x * rough + drift + 5.0f, v.y * rough * 1.4f - drift * 0.4f + 9.0f)), far_ = cloud(vec2(v.x * rough * 0.7f - drift + 21.0f, v.y * rough + 2.0f));
    float wide = 0.06f + 0.55f * P(2), across = v.y + (cloudy - 0.5f) * 0.7f;
    float streak = exp(-across * across / (wide * wide)) * (0.35f + 1.3f * far_) * P(5);
    vec2 one_ = vec2(v.x - mix(-0.7f, 0.7f, t) * asp, v.y + 0.22f), two = vec2(v.x + mix(-0.5f, 0.6f, t) * asp, v.y - 0.3f);
    float spots = (exp(-(one_.x * one_.x + one_.y * one_.y) / (wide * 0.4f + 0.02f)) + 0.7f * exp(-(two.x * two.x + two.y * two.y) / (wide * 0.25f + 0.02f))) * P(6);
    float fine = 1.0f + P(10) * 0.7f * sin(v.x * 70.0f + cloudy * 22.0f) * sin(v.y * 41.0f + far_ * 18.0f);
    int many = int(P(0) + 0.5f);
    float hue = P(1) / 360.0f + (many == 0 ? cloudy * 1.7f + t * 0.35f : many == 1 ? (far_ > 0.5f ? 0.08f : 0.5f) : 0.04f * (cloudy - 0.5f));
    vec3 tint = mix(hueOf(hue), vec3(1.0f, 1.0f, 1.0f), 0.12f);
    float l = 0.2126f * tint.x + 0.7152f * tint.y + 0.0722f * tint.z, much = P(9) + P(15) * (1.0f - P(9)) * 0.6f;
    tint = mix(vec3(l, l, l), tint, much);
    float bright = (streak + spots) * fine * m * sqrt(m) * 2.2f * pow(2.0f, P(13) * 2.0f), peak = P(14) * pow(m, 8.0f);
    return lit(shade(p, 1.0f + 2.2f * peak), tint * bright + mix(tint, vec3(1.0f, 1.0f, 1.0f), 0.6f) * (peak * 0.8f));
}

vec4 whole(int mode, vec2 u, float t) {
    if (t <= 0.0f) return A(u);
    if (t >= 1.0f) return B(u);
    float asp = W / H, m = hump(t);
    if (mode == 0) {  // Dissolves: P0 kind, P1 focus, P3 P4 where, P5 the other way round
        vec2 v = centred(u) - centred(vec2(P(3), P(4)));
        float held = exp(-dot(vec3(v.x, v.y, 0.0f), vec3(v.x, v.y, 0.0f)) * 9.0f), late = P(1) * 0.6f * (P(5) > 0.5f ? 1.0f - held : held);
        float k = sat((t - late) / (1.0f - 0.6f * P(1)));
        if (P(1) < 0.001f) k = t;
        vec4 a = A(u), b = B(u);
        int kind = int(P(0) + 0.5f);
        if (kind == 1) {  // Film: what is bright holds, as on a print
            vec4 c = mix(a, b, k);
            return vec4(sqrt(mix(a.x * a.x, b.x * b.x, k)), sqrt(mix(a.y * a.y, b.y * b.y, k)), sqrt(mix(a.z * a.z, b.z * b.z, k)), c.w);
        }
        if (kind == 2)  // Natural: even steps to the eye
            return vec4(lightOf_(mix(seen_(a.x), seen_(b.x), k)), lightOf_(mix(seen_(a.y), seen_(b.y), k)), lightOf_(mix(seen_(a.z), seen_(b.z), k)), mix(a.w, b.w, k));
        if (kind == 3) {  // Shadow: the dark parts first
            float dark = 1.0f - brightness(a);
            return mix(a, b, ease(sat(k * 1.7f - 0.7f * (1.0f - dark))));
        }
        if (kind == 4) {  // Additive
            vec4 c = a * min(1.0f, 2.0f * (1.0f - k)) + b * min(1.0f, 2.0f * k);
            return vec4(c.x, c.y, c.z, min(c.w, 1.0f));
        }
        return mix(a, b, k);
    }
    if (mode == 1) {  // Dips: P0 how long the fade is, P1 blur, P2 how long the blur is, P6 colours apart, P8..10 tone, P11 duo, P12..14 ambient, P15 from the clips
        bool b = t >= 0.5f;
        float to = abs(2.0f * t - 1.0f), k = sat(1.0f - to / max(P(0), 0.02f)), r = P(1) * 0.09f * ease(sat(1.0f - to / max(P(2), 0.02f)));
        vec4 p = r > 0.0006f ? soften(u, r, b) : one(b, u);
        if (P(6) > 0.001f) {
            float apart = P(6) * 0.03f * sat(1.0f - to);
            p = vec4(edged(b, vec2(u.x + (u.x - 0.5f) * apart, u.y + (u.y - 0.5f) * apart), 0).x, p.y, edged(b, vec2(u.x - (u.x - 0.5f) * apart, u.y - (u.y - 0.5f) * apart), 0).z, p.w);
        }
        vec3 tone = vec3(P(8), P(9), P(10)), beside = vec3(P(12), P(13), P(14));
        float duo = P(11);
        if (P(15) > 0.5f) {  // the clips' own: what the one is like, going over to what the other is like
            vec4 a4 = vec4(0.0f, 0.0f, 0.0f, 0.0f), b4 = a4;
            for (int i = 0; i < 16; ++i) {
                vec2 q = vec2((float(i % 4) + 0.5f) * 0.25f, (float(i / 4) + 0.5f) * 0.25f);
                a4 = a4 + AE(q), b4 = b4 + BE(q);
            }
            vec4 c = mix(a4, b4, t) * 0.0625f;
            tone = vec3(c.x, c.y, c.z);
            duo = 0.0f;
        }
        vec3 sheet = mix(tone, beside, duo * sat(u.y + 0.15f * (u.x - 0.5f)));
        return mix(p, vec4(sheet.x, sheet.y, sheet.z, 1.0f), k);
    }
    if (mode == 2 || mode == 3 || mode == 4 || mode == 6 || mode == 9 || mode == 10) {  // Push, Slide, Split, Page Peel, 3D Spin, Flip Motion: seen through an open shutter
        float open = (mode >= 6 ? P(17) : P(7)) * (mode == 2 ? 0.12f : 0.07f);
        int many = open < 0.0005f ? 1 : 12;
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < many; ++i) {
            float at = many == 1 ? t : sat(t + open * hump(t) * ((float(i) + 0.5f) / float(many) - 0.5f));
            vec4 c = mode == 2 ? pushAt(u, at, 0) : mode == 3 ? slideAt(u, at) : mode == 4 ? splitAt(u, at) : mode == 6 ? peelAt(u, at) : mode == 9 ? spunAt(u, at) : flippedAt(u, at);
            if (mode == 2 && P(6) > 0.001f) c = vec4(pushAt(u, at, 1).x, c.y, pushAt(u, at, -1).z, c.w);
            sum = sum + c;
        }
        return sum / float(many);
    }
    if (mode == 5) {  // Cross Zoom: P6 blur, P11 exposure
        float f = quint(t), speed = 30.0f * t * t * (t - 1.0f) * (t - 1.0f), fast = P(6) * speed * 0.09f;
        int many = fast < 0.0005f ? 1 : 24;
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < many; ++i) {
            float g = many == 1 ? f : clamp(f + fast * ((float(i) + 0.5f) / 24.0f - 0.5f), 0.0f, 1.0f);
            vec4 c = zoomAt(u, g, t, speed, 0);
            if (P(7) > 0.001f) c = vec4(zoomAt(u, g, t, speed, 1).x, c.y, zoomAt(u, g, t, speed, -1).z, c.w);
            sum = sum + c;
        }
        return shade(sum / float(many), 1.0f + 2.0f * P(11) * pow(m, 4.0f));
    }
    if (mode == 8) return clockAt(u, t);   // Clock Wipe
    if (mode == 11) return leakAt(u, t);   // Light Leak
    if (mode == 7) {  // Flare: P0 angle, P1 flare, P2 flash, P3 size, P4 how it grows, P5 back, P6 up and down, P8..10 a colour
        float w = P(5) > 0.5f ? 1.0f - t : t, size = max(0.05f, P(3) * (1.0f + P(4) * (t - 0.5f) * 1.6f)), k = ease(sat(t * 2.5f - 0.75f));
        vec2 at = P(6) > 0.5f ? vec2(0.18f, mix(-0.75f, 0.75f, w)) : vec2(mix(-0.75f, 0.75f, w) * asp, -0.18f);
        at = turn(at, P(0) * 0.0174532925f);
        vec2 s = centred(u), q = turn(s - at, -P(0) * 0.0174532925f) / size;
        vec3 colour = vec3(P(8), P(9), P(10));
        float r = length(q), core = 0.012f / (r * r + 0.004f), streak = exp(-abs(q.y) * 60.0f) * exp(-abs(q.x) * 2.2f), ghosts = 0.0f;
        for (int i = 1; i < 5; ++i) {
            float f = float(i) * 0.42f - 0.3f, g = length(s + at * f), wide = (0.04f + 0.03f * float(i % 3)) * size;
            ghosts += sat((wide - g) * 30.0f) * 0.12f;
        }
        vec4 p = mix(AE(u), BE(u), k);
        float flash = P(2) * pow(m, 6.0f);
        vec3 add = (colour * (core + ghosts) + mix(colour, vec3(0.4f, 0.6f, 1.0f), 0.6f) * (streak * 1.5f)) * (m * m * P(1) * 1.4f) + colour * (flash * 1.2f);
        return lit(shade(p, 1.0f + 3.0f * flash), add);
    }
    return mix(A(u), B(u), t);
}
