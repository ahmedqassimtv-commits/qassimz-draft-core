// Draft Core - effects for pictures all around (360 degrees, twice as wide as high): what they do they do on the ball, so
// there is no seam at the back and nothing is squeezed at the top. See fx_common.glsl.

vec3 aboutX(vec3 d, float a) { return vec3(d.x, d.y * cos(a) - d.z * sin(a), d.y * sin(a) + d.z * cos(a)); }
vec3 aboutY(vec3 d, float a) { return vec3(d.x * cos(a) + d.z * sin(a), d.y, d.z * cos(a) - d.x * sin(a)); }
vec3 aboutZ(vec3 d, float a) { return vec3(d.x * cos(a) - d.y * sin(a), d.x * sin(a) + d.y * cos(a), d.z); }
vec4 seen(vec3 d) {  // what lies in a direction; the left edge follows the right one
    vec2 q = fromBall(d);
    float x = q.x * W - 0.5f, y = clamp(q.y * H - 0.5f, 0.0f, H - 1.0f), fx = floor(x), fy = floor(y), a = x - fx, b = y - fy;
    float x0 = (fx < 0.0f ? fx + W : fx) + 0.5f, x1 = (fx + 1.0f >= W ? fx + 1.0f - W : fx + 1.0f) + 0.5f, y0 = fy + 0.5f, y1 = min(fy + 1.0f, H - 1.0f) + 0.5f;
    return mix(mix(pictureA(x0, y0), pictureA(x1, y0), a), mix(pictureA(x0, y1), pictureA(x1, y1), a), b);
}
vec3 beside(vec3 d, float a, float q) {  // a direction q radians away
    vec3 up = abs(d.y) < 0.99f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f), side = normalize(cross(up, d)), high = cross(d, side);
    return normalize(d + side * (cos(a) * q) + high * (sin(a) * q));
}
vec4 around(vec3 d, float r, float level) {  // the mean around a direction, of the light above a level
    vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
    float all_ = 0.0f;
    for (int i = 0; i < 90; ++i) {
        float q = sqrt((float(i) + 0.5f) / 90.0f), w = exp(-q * q * 2.0f);
        vec4 c = seen(beside(d, float(i) * 2.39996323f, q * r));
        vec3 l = above(c, level);
        sum = sum + vec4(l.x, l.y, l.z, c.w) * w;
        all_ += w;
    }
    return sum / all_;
}

vec4 balls(int mode, vec2 u, float t) {
    vec3 d = onBall(u), tone = colourA();
    float r = P(0) * 0.0174532925f;
    vec4 c = A(u);
    if (mode == 0) return P(0) < 0.02f ? c : around(d, r, 0.0f);  // VR Blur
    if (mode == 1) {  // VR Glow
        vec4 g = around(d, r, P(2));
        return lit(c, times(vec3(g.x, g.y, g.z), tone) * P(1));
    }
    if (mode == 2) {  // VR Sharpen
        vec4 g = around(d, max(r, 0.0005f), 0.0f);
        return vec4(max(c.x + (c.x - g.x) * P(1), 0.0f), max(c.y + (c.y - g.y) * P(1), 0.0f), max(c.z + (c.z - g.z) * P(1), 0.0f), c.w);
    }
    if (mode == 3) {  // VR De-Noise: neighbours count for as much as they are alike
        vec4 sum = c;
        float all_ = 1.0f, near_ = max(P(1) * 0.3f, 0.002f);
        vec3 x = coded(plain(c));
        for (int i = 0; i < 48; ++i) {
            float q = sqrt((float(i) + 0.5f) / 48.0f);
            vec4 s = seen(beside(d, float(i) * 2.39996323f, q * r));
            vec3 y = coded(plain(s)) - x;
            float w = exp(-dot(y, y) / (near_ * near_)) * (1.0f - q * 0.5f);
            sum = sum + s * w;
            all_ += w;
        }
        return sum / all_;
    }
    if (mode == 4) {  // VR Chromatic Aberrations: colours drawn away from a place, or to it
        vec3 to = onBall(vec2(P(5), P(6)));
        float k = dot(d, to), fall = P(4) > 0.001f ? sat((acos(clamp(k, -1.0f, 1.0f)) / 3.14159265f) / P(4)) : 1.0f;
        vec3 away = d - to * k;
        away = away / max(sqrt(dot(away, away)), 0.0001f);
        vec4 x = seen(normalize(d + away * (P(0) * 0.0174532925f * fall))), y = seen(normalize(d + away * (P(1) * 0.0174532925f * fall))), z = seen(normalize(d + away * (P(2) * 0.0174532925f * fall)));
        return vec4(x.x, y.y, z.z, c.w);
    }
    if (mode == 5) {  // VR Color Gradients
        vec3 to = onBall(vec2(P(5), P(6)));
        vec3 g = mix(tone, colourB(), smooth1(-1.0f, 1.0f, -dot(d, to)));
        vec3 lit_ = P(2) > 0.5f ? vec3(c.x + g.x * c.w, c.y + g.y * c.w, c.z + g.z * c.w) : g * max(c.w, 0.0f);
        return mix(c, vec4(lit_.x, lit_.y, lit_.z, c.w), P(1));
    }
    if (mode == 6) {  // VR Digital Glitch
        int when = int(floor(t * 12.0f)) * (P(4) > 0.5f ? 1 : 0);
        float rows = max(P(2), 1.0f), row = floor(u.y * rows), many = floor(u.x * rows * 0.7f);
        float on = chance(int(row) + when * 131, 17) < P(1) ? 1.0f : 0.0f, cell = chance(int(many) + when * 71, int(row) + 211) < P(1) * 0.35f ? 1.0f : 0.0f;
        float slip = ((chance(int(row) + when * 37, 5) - 0.5f) * on + (chance(int(many), int(row) + when * 13) - 0.5f) * cell) * P(0) * 1.2f, split = P(3) * 0.03f * max(on, cell);
        vec4 x = seen(aboutY(d, slip + split)), y = seen(aboutY(d, slip)), z = seen(aboutY(d, slip - split));
        return vec4(x.x, y.y, z.z, y.w);
    }
    if (mode == 7) {  // VR Fractal Noise
        float n = ballCloud(aboutZ(aboutX(aboutY(d, t * P(3)), 0.65f), 0.4f), max(P(0), 0.1f)), k = sat((n - 0.5f) * P(1) * 4.0f + 0.5f + P(2));
        vec3 g = decoded(vec3(k, k, k));
        return mix(c, vec4(g.x, g.y, g.z, 1.0f), P(4));
    }
    if (mode == 8) return seen(aboutY(aboutX(aboutZ(d, P(2) * 0.0174532925f), P(0) * 0.0174532925f), P(1) * 0.0174532925f));  // VR Rotate Sphere
    if (mode == 9) {  // VR Plane to Sphere: a flat picture hung in the ball
        vec3 e = aboutZ(aboutX(aboutY(d, -P(2) * 0.0174532925f), P(1) * 0.0174532925f), P(3) * 0.0174532925f);
        if (e.z <= 0.001f) return vec4(0.0f, 0.0f, 0.0f, 0.0f);
        float wide = tan(clamp(P(0), 1.0f, 170.0f) * 0.00872664626f);
        vec2 q = vec2(e.x / e.z / (2.0f * wide) + 0.5f, 0.5f - e.y / e.z / (2.0f * wide) * W / H);
        float k = sat(min(min(q.x, 1.0f - q.x) * W, min(q.y, 1.0f - q.y) * H) / max(P(4), 1.0f) + 0.5f);
        return k <= 0.0f ? vec4(0.0f, 0.0f, 0.0f, 0.0f) : AE(q) * k;
    }
    // VR Projection: what a camera inside the ball sees, flat
    float wide = tan(clamp(P(0), 1.0f, 170.0f) * 0.00872664626f);
    vec3 e = normalize(vec3((u.x - 0.5f) * 2.0f * wide, (0.5f - u.y) * 2.0f * wide * H / W, 1.0f));
    return seen(aboutY(aboutX(aboutZ(e, -P(3) * 0.0174532925f), -P(1) * 0.0174532925f), P(2) * 0.0174532925f));
}
