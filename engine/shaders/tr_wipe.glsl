// Draft Core - wipes, irises and blocks: B arrives at each place at its own moment. See tr_common.glsl.
// P0 angle, P1 softness 0..1, P2 count, P3 P4 centre 0..1, P5 the other way round, P6 amount 0..1, P8..10 a colour.

float polygon(vec2 v, float sides, float turned) {
    if (sides < 2.5f) return length(v);
    float seg = 6.2831853f / sides, a = turnOf(v.x, -v.y) + turned;
    return cos(floor(0.5f + a / seg) * seg - a) * length(v);
}
float star(vec2 v, float points, float turned) {
    float seg = 6.2831853f / points, a = turnOf(v.x, -v.y) + turned;
    float k = abs(a / seg - floor(a / seg + 0.5f)) * 2.0f;  // 0 on a point, 1 between two
    return length(v) * (1.0f + k * 1.4f);
}
float farthest(vec2 c, int kind, float n, float turned) {  // the same measure at the corner farthest from the centre
    float most = 0.0001f;
    for (int i = 0; i < 4; ++i) {
        vec2 v = centred(vec2(float(i % 2), float(i / 2))) - c;
        // A star's hollows reach the corners last whichever way it is turned.
        most = max(most, kind == 1 ? length(v) * 2.4f : length(v));
    }
    return most;
}
float spiral(vec2 u, float n) {
    int m = int(n), c = clamp(int(floor(u.x * n)), 0, m - 1), r = clamp(int(floor(u.y * n)), 0, m - 1);
    int ring = min(min(c, m - 1 - c), min(r, m - 1 - r)), side = m - 1 - 2 * ring, before = 4 * ring * (m - ring), at = 0;
    if (r == ring) at = c - ring;
    else if (c == m - 1 - ring) at = side + r - ring;
    else if (r == m - 1 - ring) at = 2 * side + (m - 1 - ring - c);
    else at = 3 * side + (m - 1 - ring - r);
    return float(before + at) / float(m * m);
}
float moment(int mode, vec2 u) {
    float n = max(1.0f, floor(P(2) + 0.5f)), asp = W / H, turned = P(0) * 0.0174532925f;
    vec2 c = centred(vec2(P(3), P(4))), v = centred(u) - c;
    float round_ = fract(turnOf(v.x, -v.y) / 6.2831853f - P(0) / 360.0f + 2.0f);
    if (mode == 30) return length(v) / farthest(c, 0, 0.0f, 0.0f);                              // Iris Round
    if (mode == 31) return abs((P(2) > 0.5f ? u.y : u.x) - 0.5f) * 2.0f;                          // Barn Doors
    if (mode == 0) return round_;                                                              // Clock Wipe
    if (mode == 1 || mode == 21 || mode == 22) return along(u, P(0));                         // Linear, Neon and Soft Wipe
    if (mode == 2) return polygon(v, P(2), turned) / farthest(c, 0, P(2), turned);             // Radial Wipe
    if (mode == 3) return star(v, max(3.0f, n), turned) / farthest(c, 1, n, turned);           // Star Wipe
    if (mode == 4) return max(abs(u.x - P(3)) / max(P(3), 1.0f - P(3)), abs(u.y - P(4)) / max(P(4), 1.0f - P(4)));  // Iris Box
    if (mode == 5) return min(abs(u.x - P(3)) / max(P(3), 1.0f - P(3)), abs(u.y - P(4)) / max(P(4), 1.0f - P(4)));  // Iris Cross
    if (mode == 6) return (abs(u.x - P(3)) / max(P(3), 1.0f - P(3)) + abs(u.y - P(4)) / max(P(4), 1.0f - P(4))) * 0.5f;  // Iris Diamond
    if (mode == 7) {  // Inset: from a corner, P0 which
        int k = int(floor(P(0) / 90.0f + 0.5f)) % 4;
        float x = k == 1 || k == 2 ? 1.0f - u.x : u.x, y = k >= 2 ? 1.0f - u.y : u.y;
        return max(x, y);
    }
    if (mode == 9) {  // Band Wipe
        bool down = abs(cos(turned)) < 0.7f;
        float x = down ? u.y : u.x, y = down ? u.x : u.y;
        return int(floor(y * n)) % 2 == 0 ? x : 1.0f - x;
    }
    if (mode == 10) return fract(u.x * n + (int(floor(u.y * n)) % 2 == 0 ? 0.0f : 0.5f));      // Checker Wipe
    if (mode == 11) return ((int(floor(u.x * n)) + int(floor(u.y * n))) % 2 == 0 ? 0.0f : 0.5f) + fract(u.y * n) * 0.5f;  // Checkerboard
    if (mode == 12) return fract(along(u, P(0)) * n);                                          // Louver
    if (mode == 13) return abs(turnOf(v.x, -v.y)) / 3.14159265f;                                 // Wedge Wipe
    if (mode == 14) {  // Zig-Zag Blocks
        int m = int(n), x = clamp(int(floor(u.x * n)), 0, m - 1), y = clamp(int(floor(u.y * n)), 0, m - 1);
        return float(y * m + (y % 2 == 0 ? x : m - 1 - x)) / float(m * m);
    }
    if (mode == 15) return fract(round_ * n);                                                  // Pinwheel
    if (mode == 16) return chance(int(floor(u.x * n * asp)), int(floor(u.y * n))) * 0.98f;     // Random Blocks
    if (mode == 17) return along(u, P(0)) * 0.75f + 0.25f * chance(int(floor(u.x * n * asp)), int(floor(u.y * n)));  // Random Wipe
    if (mode == 18) return spiral(u, n);                                                       // Spiral Boxes
    if (mode == 19) {  // Paint Splatter: drops that land at their own time and spread
        vec2 g = vec2(u.x * n * asp, u.y * n);
        float best = 1.0f;
        int gx = int(floor(g.x)), gy = int(floor(g.y));
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                int cx = gx + x, cy = gy + y;
                vec2 at = vec2(float(cx) + chance(cx, cy + 91), float(cy) + chance(cx + 57, cy));
                float far_ = length(g - at) * (0.85f + 0.3f * grain(vec2(g.x * 4.0f, g.y * 4.0f)));
                best = min(best, chance(cx + 7, cy + 3) * 0.5f + far_ * 0.33f);
            }
        return sat((best - 0.03f) / 0.42f);
    }
    if (mode == 20) return brightness(AE(u));                                                  // Luma Fade
    if (mode == 23) {  // Shape Dissolve: a shape grows in every cell, the cells one after another
        vec2 g = vec2(u.x * n * asp, u.y * n), cell = vec2(floor(g.x), floor(g.y)), q = vec2(g.x - cell.x - 0.5f, g.y - cell.y - 0.5f);
        int shape = int(P(7) + 0.5f);
        float r = shape == 0 ? length(q) / 0.7072f : shape == 1 ? max(abs(q.x), abs(q.y)) * 2.0f : shape == 2 ? abs(q.x) + abs(q.y) : polygon(q, 3.0f, 0.0f) / 0.7072f;
        return along(vec2((cell.x + 0.5f) / (n * asp), (cell.y + 0.5f) / n), P(0)) * 0.6f + sat(r) * 0.4f;
    }
    if (mode == 25) return along(u, P(0)) * 0.5f + fract(along(u, P(0)) * n) * 0.5f;           // Stripe
    if (mode == 26) return sat((cloud(vec2(u.x * n * asp, u.y * n)) - 0.15f) / 0.7f);          // Burn Alpha
    if (mode == 27) { float q = along(u, P(0)) * n; return floor(q) / n * 0.55f + fract(q) * 0.45f; }  // Panel Wipe
    if (mode == 28) {  // VR Iris Wipe
        vec3 d = onBall(u), e = onBall(vec2(P(3), P(4)));
        return acos(clamp(d.x * e.x + d.y * e.y + d.z * e.z, -1.0f, 1.0f)) / 3.14159265f;
    }
    if (mode == 29) {  // VR Random Blocks: about as wide at the poles as in the middle
        float row = floor(u.y * n), wide = max(1.0f, floor(n * 2.0f * sin((row + 0.5f) / n * 3.14159265f) + 0.5f));
        return chance(int(floor(u.x * wide)), int(row)) * 0.98f;
    }
    return u.x;
}
// Discs of A and B around a place, for a soft edge.
vec4 around(vec2 u, float r, float k) {
    vec4 sum = vec4(0.0f);
    for (int i = 0; i < 24; ++i) {
        float a = float(i) * 2.39996323f, q = sqrt((float(i) + 0.5f) / 24.0f) * r;
        vec2 at = vec2(u.x + cos(a) * q * H / W, u.y + sin(a) * q);
        sum = sum + mix(AE(at), BE(at), k);
    }
    return sum / 24.0f;
}
vec4 wipe(int mode, vec2 u, float t) {
    float soft = P(1);
    vec3 colour = vec3(P(8), P(9), P(10));
    if (mode == 24) {  // Shape Flow: sheets of colour go ahead of B
        vec4 c = A(u);
        for (int i = 0; i < 4; ++i) {
            float late = float(i) * 0.12f, k = ease(sat((t - late) / 0.64f)), when = 0.0f;
            int shape = int(P(7) + 0.5f);
            if (shape == 0) when = length(centred(u) - centred(vec2(P(3), P(4)))) / farthest(centred(vec2(P(3), P(4))), 0, 0.0f, 0.0f);
            else when = along(u, P(0)) + 0.08f * sin(along(u, P(0) + 90.0f) * 9.42f + float(i));
            if (shape != 0) when = (when + 0.08f) / 1.16f;
            float on = arrived(when, k, 0.0f), step_ = 1.0f - float(i) * 0.28f;
            vec4 sheet = i == 3 ? B(u) : vec4(colour.x * step_, colour.y * step_, colour.z * step_, 1.0f);
            c = mix(c, sheet, on);
        }
        return c;
    }
    float when = moment(mode, u);
    if (P(5) > 0.5f) when = 1.0f - when;
    float k = arrived(when, t, soft), front = t * (1.0f + max(soft, 1.5f / H)) - max(soft, 1.5f / H) * 0.5f, there = sat(min(t, 1.0f - t) * 12.0f);
    if (mode == 22) {  // Soft Wipe: out of focus where the two meet
        float q = (when - front) / 0.28f, r = P(6) * 0.09f * exp(-q * q) * there;
        k = arrived(when, t, max(soft, 0.2f));
        return r < 0.0008f ? mix(A(u), B(u), k) : around(u, r, k);
    }
    if (mode == 27) {  // Panel Wipe: panes of glass slide away, and what is seen through one is bent
        float q = along(u, P(0)) * max(1.0f, floor(P(2) + 0.5f)), edge = fract(q) - 0.5f, bend = edge * edge * edge * P(6) * 0.5f * there;
        float a = P(0) * 0.0174532925f;
        vec2 at = vec2(u.x + cos(a) * bend, u.y + sin(a) * bend);
        vec4 c = mix(AE(at), BE(at), k);
        float line = exp(-abs(when - front) * 90.0f) * there * 0.35f;
        return lit(mix(mix(A(u), B(u), k), c, there), vec3(line));
    }
    vec4 c = mix(A(u), B(u), k);
    if ((mode >= 4 && mode <= 18 && mode != 12) || mode >= 30) {  // the older ones may have a border
        float wide = P(7) * 0.25f, line = sat((wide * 0.5f - abs(when - front)) * H * 0.5f + 0.5f);
        if (P(7) > 0.0001f) c = mix(c, vec4(colour.x, colour.y, colour.z, 1.0f), line * there);
    }
    if (mode == 21 || mode == 25) {  // Neon Wipe, Stripe: light along the edge
        float d = abs(when - front) * (mode == 25 ? 0.5f : 1.0f), wide = 0.004f + 0.05f * P(6);
        float core = exp(-d * d / (0.25f * wide * wide * 0.02f + 0.000004f)), halo = exp(-d / wide);
        c = lit(c, (colour * (halo * 1.2f) + vec3(core)) * there);
    }
    if (mode == 26) {  // Burn Alpha: glowing at the edge, charred before it
        float d = when - front, hot = exp(-abs(d) / 0.018f), charred = d > 0.0f ? exp(-d / 0.07f) : 0.0f;
        c = shade(c, 1.0f - 0.85f * charred * there);
        c = lit(c, colour * (hot * 2.2f * there * c.w));
    }
    return c;
}
