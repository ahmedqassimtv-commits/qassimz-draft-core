// Draft Core - transitions that carry the pictures about: slides, folds, pages and pictures in space. See tr_common.glsl.
// P0 direction, P1 amount 0..1, P2 count, P3 bounce 0..1, P6 blur 0..1, P8..10 a colour.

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
bool sideways() { return abs(cos(P(0) * 0.0174532925f)) > 0.7f; }
float sign_() { float a = P(0) * 0.0174532925f; return (sideways() ? cos(a) : sin(a)) < 0.0f ? -1.0f : 1.0f; }
// A flat picture turned about its upright middle line (sideways) or its level one, by `turned`, its middle at c.
float turnedCard(vec2 s, vec3 c, float turned, float size, OUT2(q)) {
    float x = W / H * 0.5f * size, y = 0.5f * size, k = cos(turned), z = sin(turned);
    if (sideways()) return meets(s, c, vec3(x * k, 0.0f, x * z), vec3(0.0f, y, 0.0f), q);
    return meets(s, c, vec3(x, 0.0f, 0.0f), vec3(0.0f, y * k, y * z), q);
}
// Four faces of a box turning; the faces after the first are B, A, B.
vec4 box(vec2 u, float turned) {
    vec2 s = centred(u), q = vec2(0.0f, 0.0f), best = vec2(0.0f, 0.0f);
    float deep = (sideways() ? W / H : 1.0f) * 0.5f, near_ = 100000.0f, side = sign_();
    int face = -1;
    for (int i = 0; i < 4; ++i) {
        float a = (float(i) * 1.5707963f - turned) * side;
        vec3 n = sideways() ? vec3(sin(a), 0.0f, -cos(a)) : vec3(0.0f, sin(a), -cos(a));
        if (cos(a) < -0.2f) continue;
        float d = turnedCard(s, vec3(0.0f, 0.0f, deep) + n * deep, a, 1.0f, q);
        if (d > 0.0f && d < near_) { near_ = d; best = q; face = i; }
    }
    if (face < 0) return vec4(0.0f, 0.0f, 0.0f, 0.0f);
    float a = float(face) * 1.5707963f - turned, light = mix(1.0f, 0.35f + 0.65f * abs(cos(a)), P(1));
    return shade(face % 2 == 0 ? A(best) : B(best), light);
}
vec4 card(vec2 u, float turned, float size, float back, bool b, bool mirrored) {
    vec2 q = vec2(0.0f, 0.0f);
    float d = turnedCard(centred(u), vec3(0.0f, 0.0f, back), turned, size, q);
    if (d <= 0.0f) return vec4(0.0f, 0.0f, 0.0f, 0.0f);
    if (mirrored) { if (sideways()) q.x = 1.0f - q.x; else q.y = 1.0f - q.y; }
    return shade(b ? B(q) : A(q), mix(1.0f, 0.35f + 0.65f * abs(cos(turned)), P(1)));
}
vec4 backing(vec4 c) { return over(c, vec4(P(8), P(9), P(10), 1.0f)); }  // what is seen past the pictures

vec4 page(vec2 u, float t, bool seeThrough) {
    float a = P(0) * 0.0174532925f, asp = W / H, r = 0.03f + 0.17f * P(1);
    vec2 d = vec2(cos(a), sin(a)), s = centred(u);
    float reach = asp * 0.5f * abs(d.x) + 0.5f * abs(d.y), at = -(s.x * d.x + s.y * d.y);  // the page is lifted against the direction
    // The line the page is lifted at goes from past one side to where nothing of the page is left.
    float line = mix(reach, -reach - 3.2f * r, t), off = at - line;
    vec4 under = B(u);
    if (off > 0.0f) {
        under = shade(under, 1.0f - 0.45f * exp(-off / (r + 0.02f)) * sat(t * 20.0f));
        if (off >= r) return under;
        float round_ = asin(sat(off / r)), first = round_ * r, second = (3.14159265f - round_) * r;
        vec2 near_ = fromCentred(s - d * (first - off)), far_ = fromCentred(s - d * (second - off));
        vec4 c = under;
        if (near_.x >= 0.0f && near_.x <= 1.0f && near_.y >= 0.0f && near_.y <= 1.0f) c = over(shade(A(near_), 1.0f - 0.35f * sat(off / r)), c);
        if (far_.x >= 0.0f && far_.x <= 1.0f && far_.y >= 0.0f && far_.y <= 1.0f) {
            vec4 p = A(far_);
            float light = 0.62f + 0.38f * sat(off / r);
            c = over(seeThrough ? shade(p, light) : vec4(vec3(P(8), P(9), P(10)) * (light * p.w), p.w), c);
        }
        return c;
    }
    float turnedOver = 3.14159265f * r - 2.0f * off;
    vec2 far_ = fromCentred(s - d * turnedOver);
    if (far_.x >= 0.0f && far_.x <= 1.0f && far_.y >= 0.0f && far_.y <= 1.0f) {
        vec4 p = A(far_);
        return over(seeThrough ? shade(p, 0.62f) : vec4(vec3(P(8), P(9), P(10)) * (0.62f * p.w), p.w), A(u));
    }
    float edge = 1.0f;  // the shadow of the page on what still lies
    if (off > -0.5f) edge = 1.0f - 0.3f * exp(off / (r + 0.02f)) * sat(t * 20.0f);
    return shade(A(u), edge);
}
// B's place beside A along the direction, `gone` 0..1 of the way.
vec2 step2() { float a = P(0) * 0.0174532925f; float c = cos(a), s = sin(a), m = max(abs(c), abs(s)); return vec2(c / m, s / m); }
vec4 pushed(vec2 u, float gone) {
    vec2 d = step2(), a = u - d * gone;
    vec4 c = A(a);
    return over(c, B(a + d));
}
float spring(float t) {
    float b = P(3);
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return 1.0f - exp(-4.0f * t) * cos(t * (5.0f + 15.0f * b)) * (1.0f - t);
}
float overshoot(float t) { float k = 1.0f + 2.6f * P(3), v = t - 1.0f; return 1.0f + (k + 1.0f) * v * v * v + k * v * v; }
vec4 scaled(vec2 u, float k, bool b) { vec2 q = vec2((u.x - 0.5f) / max(k, 0.0001f) + 0.5f, (u.y - 0.5f) / max(k, 0.0001f) + 0.5f); return b ? B(q) : A(q); }

vec4 move(int mode, vec2 u, float t) {
    float e = ease(t), n = max(1.0f, floor(P(2) + 0.5f)), asp = W / H, there = sat(min(t, 1.0f - t) * 12.0f);
    vec2 d = step2();
    if (t <= 0.0f) return A(u);
    if (t >= 1.0f) return B(u);
    if (mode == 0) return backing(box(u, e * 1.5707963f));   // Block Motion
    if (mode == 28) return backing(box(u, e * 4.712389f));   // 3D Roll
    if (mode == 1) {  // Flip Motion
        float a = e * 3.14159265f * sign_(), back = 0.35f * hump(t);
        return backing(e < 0.5f ? card(u, a, 1.0f, back, false, false) : card(u, a, 1.0f, back, true, true));
    }
    if (mode == 2) {  // 3D Spin: whole turns
        float a = e * 6.2831853f * n * sign_(), k = cos(a), back = 1.1f * hump(t) * P(1);
        return backing(card(u, a, 1.0f, back, e > 0.5f, k < 0.0f));
    }
    if (mode == 3) {  // 3D Spinback: away to its edge, and back as the other
        float a = 1.5707963f * hump(e) * sign_();
        return backing(card(u, a, 1.0f, 0.5f * hump(t), t > 0.5f, false));
    }
    if (mode == 4) {  // Fold Motion: one half is folded over the other
        float side = sign_(), a = e * 3.14159265f;
        bool level = sideways();
        float v = level ? (side > 0.0f ? u.x : 1.0f - u.x) : (side > 0.0f ? u.y : 1.0f - u.y);
        vec4 c = v > 0.5f ? B(u) : A(u);
        // The half that turns: hinged in the middle, A on its face and B on its back.
        float half_ = (level ? asp : 1.0f) * 0.25f, k = cos(a), z = -sin(a);
        vec3 m = level ? vec3(half_ * k * side, 0.0f, half_ * z) : vec3(0.0f, half_ * k * side, half_ * z);
        vec3 one = level ? vec3(half_ * k * side, 0.0f, half_ * z) : vec3(asp * 0.5f, 0.0f, 0.0f), two = level ? vec3(0.0f, 0.5f, 0.0f) : vec3(0.0f, half_ * k * side, half_ * z);
        vec2 q = vec2(0.0f, 0.0f);
        c = shade(c, 1.0f - 0.35f * P(1) * hump(t) * (v > 0.5f ? 1.0f - e : e));
        if (meets(centred(u), m, one, two, q) > 0.0f) {
            float w = level ? q.x : q.y, on = e < 0.5f ? 0.5f + w * 0.5f : 0.5f - w * 0.5f;
            if (side < 0.0f) on = 1.0f - on;
            vec2 at = level ? vec2(on, q.y) : vec2(q.x, on);
            c = over(shade(e < 0.5f ? A(at) : B(at), mix(1.0f, 0.45f + 0.55f * abs(k), P(1))), c);
        }
        return c;
    }
    if (mode == 5) return page(u, e, false);  // Page Peel
    if (mode == 6) return page(u, e, true);   // Page Turn
    if (mode == 7) {  // Plateau Wipe: A leans back and goes, B stands up from below
        vec2 q = vec2(0.0f, 0.0f);
        float lean = e * 1.35f, up = (1.0f - e) * 1.35f;
        vec4 c = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        if (meets(centred(u), vec3(0.0f, -0.55f * e, 1.4f * e), vec3(asp * 0.5f, 0.0f, 0.0f), vec3(0.0f, 0.5f * cos(lean), -0.5f * sin(lean)), q) > 0.0f) c = A(q) * (1.0f - e * e);
        if (meets(centred(u), vec3(0.0f, 0.75f * (1.0f - e), -0.5f * (1.0f - e)), vec3(asp * 0.5f, 0.0f, 0.0f), vec3(0.0f, 0.5f * cos(up), 0.5f * sin(up)), q) > 0.0f) c = over(B(q) * sat(t * 4.0f), c);
        return backing(c);
    }
    if (mode == 8) {  // Pull Motion
        float k = 1.0f + 3.0f * P(1);
        return mix(scaled(u, mix(1.0f, k, e), false), over(scaled(u, mix(1.0f / k, 1.0f, e), true), scaled(u, mix(1.0f, k, e), false)), ease(sat(t * 1.6f - 0.3f)));
    }
    if (mode == 9) {  // Pop Motion
        float k = overshoot(sat(t * 1.25f));
        if (t >= 0.8f) k = 1.0f;
        return over(scaled(u, max(k, 0.0001f), true), shade(A(u), 1.0f - 0.5f * e));
    }
    if (mode == 10) {  // Spin Motion
        float a = e * 1.5707963f * sign_(), fast = P(6) * 0.5f * hump(t);
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < 16; ++i) {
            float b = a + fast * ((float(i) + 0.5f) / 16.0f - 0.5f), k = 1.0f + 0.6f * P(1) * hump(t);
            vec2 q = fromCentred(turn(centred(u), e < 0.5f ? -b : 1.5707963f * sign_() - b) / k);
            sum = sum + (e < 0.5f ? AM(q) : BM(q));
        }
        return sum / 16.0f;
    }
    if (mode == 11) return backing(pushed(u, spring(t)));  // Spring Motion
    if (mode == 12) {  // Travel Motion: back a little, along, and in again
        float k = 1.0f - 0.45f * P(1) * hump(t), g = ease(sat(t * 1.5f - 0.25f));
        vec2 q = vec2((u.x - 0.5f) / k + 0.5f, (u.y - 0.5f) / k + 0.5f), a = q + d * (g * 1.12f);
        return backing(over(A(a), B(a - d * 1.12f)));
    }
    if (mode == 13) {  // Split
        float v = abs(d.x) > abs(d.y) ? u.x : u.y, way = v < 0.5f ? 1.0f : -1.0f;
        vec2 q = abs(d.x) > abs(d.y) ? vec2(u.x + way * e * 0.5f, u.y) : vec2(u.x, u.y + way * e * 0.5f);
        float w = abs(d.x) > abs(d.y) ? q.x : q.y;
        return (v < 0.5f && w < 0.5f) || (v >= 0.5f && w >= 0.5f) ? A(q) : B(u);
    }
    if (mode == 14) {  // Center Split
        vec2 way = vec2(u.x < 0.5f ? 1.0f : -1.0f, u.y < 0.5f ? 1.0f : -1.0f), q = vec2(u.x + way.x * e * 0.5f, u.y + way.y * e * 0.5f);
        return (u.x < 0.5f) == (q.x < 0.5f) && (u.y < 0.5f) == (q.y < 0.5f) ? A(q) : B(u);
    }
    if (mode == 15 || mode == 20) {  // Band Slide: B comes in bands; Slice: A leaves in slices, one after another
        bool level = abs(d.x) > abs(d.y);
        float band = floor((level ? u.y : u.x) * n), way = int(band) % 2 == 0 ? 1.0f : -1.0f;
        if (mode == 15) {
            vec2 q = level ? vec2(u.x + way * (1.0f - e), u.y) : vec2(u.x, u.y + way * (1.0f - e));
            return q.x >= 0.0f && q.x <= 1.0f && q.y >= 0.0f && q.y <= 1.0f ? B(q) : A(u);
        }
        float g = sat((t - band / n * 0.45f) / 0.55f);
        g = g * g * (P(5) > 0.5f ? way : 1.0f) * sign_();
        vec2 q = level ? vec2(u.x - g, u.y) : vec2(u.x, u.y - g);
        return q.x >= 0.0f && q.x <= 1.0f && q.y >= 0.0f && q.y <= 1.0f ? A(q) : B(u);
    }
    if (mode == 16 || mode == 22) {  // Whip, Mirror: along over mirrored copies, blurred by its speed
        float turns = mode == 16 ? 2.0f * n : 2.0f, f = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f), v = 30.0f * t * t * (t - 1.0f) * (t - 1.0f);
        float fast = P(6) * v * turns * 0.06f;
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < 20; ++i) {
            float g = f * turns + fast * ((float(i) + 0.5f) / 20.0f - 0.5f);
            vec2 q = u - d * g;
            sum = sum + (f < 0.5f ? AM(q) : BM(u + d * (turns - g)));
        }
        return sum / 20.0f;
    }
    if (mode == 17) {  // Stretch: A is drawn out thin over the frame, and B draws back from it
        bool level = abs(d.x) > abs(d.y);
        float v = level ? u.x : u.y, k = 1.0f + 14.0f * P(1) * (t < 0.5f ? ease(t * 2.0f) : ease(2.0f - t * 2.0f)), from = sign_() > 0.0f ? 1.0f : 0.0f;
        float m = ease(sat(t * 4.0f - 1.5f));
        float w2 = from + (v - from) / k, w3 = (1.0f - from) + (v - 1.0f + from) / k;
        return mix(level ? AE(vec2(w2, u.y)) : AE(vec2(u.x, w2)), level ? BE(vec2(w3, u.y)) : BE(vec2(u.x, w3)), m);
    }
    if (mode == 18) {  // Roll: one strip over a drum
        bool level = abs(d.x) > abs(d.y);
        float v = (level ? u.x : u.y) - 0.5f, bulge = P(1) * hump(t), side = sign_();
        float w = mix(v, asin(clamp(v * 1.98f, -1.0f, 1.0f)) / 3.14159265f, bulge) + 0.5f - e * side, light = mix(1.0f, sqrt(max(0.0f, 1.0f - 3.6f * v * v)), bulge);
        vec2 q = level ? vec2(w, u.y) : vec2(u.x, w);
        vec4 c = w >= 0.0f && w <= 1.0f ? A(q) : level ? B(vec2(w + side, u.y)) : B(vec2(u.x, w + side));
        return shade(c, light);
    }
    if (mode == 19) {  // Film Roll
        float gap = 0.12f * hump(t), v = u.y + e * n * sign_(), at = floor(v), w = v - at;
        bool last = abs(at - n * sign_()) < 0.5f;
        float s = (w - 0.5f) / (1.0f - gap) + 0.5f, x = (u.x - 0.5f) / (1.0f - gap) + 0.5f;
        if (s < 0.0f || s > 1.0f || x < 0.0f || x > 1.0f) {
            float hole = abs(fract(v * 8.0f) - 0.5f), beside = min(u.x, 1.0f - u.x) / max(gap * 0.5f, 0.0001f);
            return hole < 0.28f && beside > 0.3f && beside < 0.7f ? vec4(0.75f, 0.72f, 0.65f, 1.0f) : vec4(0.004f, 0.004f, 0.004f, 1.0f);
        }
        return last ? B(vec2(x, s)) : A(vec2(x, s));
    }
    if (mode == 21) {  // Frame: a bordered picture slides on to the next
        float k = 1.0f - 0.35f * hump(t), g = ease(sat(t * 1.8f - 0.4f)), rim = 0.03f * P(1) * hump(t);
        vec2 q = vec2((u.x - 0.5f) / k + 0.5f, (u.y - 0.5f) / k + 0.5f);
        vec4 c = vec4(P(8) * 0.12f, P(9) * 0.12f, P(10) * 0.12f, 1.0f);
        for (int i = 0; i < 2; ++i) {
            vec2 p = q + d * ((g - float(i)) * 1.35f);
            float ox = max(max(-p.x, p.x - 1.0f) * asp, max(-p.y, p.y - 1.0f));
            if (ox <= 0.0f) c = over(i == 0 ? A(p) : B(p), c);
            else if (ox < rim) c = vec4(P(8), P(9), P(10), 1.0f);
        }
        return c;
    }
    if (mode == 23) {  // Wave
        bool level = abs(d.x) > abs(d.y);
        float h = 0.12f * P(1) * hump(t), v = level ? u.x : u.y, s = sin(v * 6.2831853f * n - t * 12.566f) * h;
        vec2 q = level ? vec2(u.x, u.y + s) : vec2(u.x + s, u.y);
        return mix(AM(q), BM(q), arrived(v, t, 0.5f));
    }
    if (mode == 24) {  // Motion Camera: through one picture into the other
        float f = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f), v = 30.0f * t * t * (t - 1.0f) * (t - 1.0f), z = 1.0f + 2.5f * P(1);
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < 20; ++i) {
            float g = clamp(f + P(6) * v * 0.05f * ((float(i) + 0.5f) / 20.0f - 0.5f), 0.0f, 1.0f), a = 0.25f * P(3) * hump(g);
            float ka = pow(z, g), kb = pow(z, g - 1.0f);
            vec2 s = turn(centred(u), a);
            vec2 qa = fromCentred(s / ka) + d * (0.5f * g), qb = fromCentred(s / kb) - d * (0.5f * (1.0f - g));
            sum = sum + mix(AM(qa), BM(qb), sat(g * 5.0f - 2.0f));
        }
        return sum / 20.0f;
    }
    if (mode == 26) {  // Stretch Wipe: behind the edge B is drawn out, and settles
        float v = along(u, P(0)), f = e * (1.0f + 0.35f * P(1));
        if (v > f) return A(u);
        float back = f - v, k = back / max(0.35f * P(1), 0.0001f), pull = k < 1.0f ? (1.0f - k) * (1.0f - k) * 0.35f * P(1) * there : 0.0f, a = P(0) * 0.0174532925f;
        return BE(vec2(u.x - cos(a) * pull, u.y - sin(a) * pull));
    }
    return mix(A(u), B(u), t);
}
