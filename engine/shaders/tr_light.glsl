// Draft Core - transitions made of blur, light and damage. See tr_common.glsl.
// P0 angle, P1 amount 0..1, P2 count or size, P3 P4 centre 0..1, P5 how much colour 0..1, P8..10 a colour.

vec4 between(vec2 u, float k) { return mix(AE(u), BE(u), k); }
vec4 mirrored(vec2 u, float k) { return mix(AM(u), BM(u), k); }
vec4 split3(vec2 u, vec2 d, float k) {  // red one way, blue the other
    vec4 r = mirrored(u + d, k), g = mirrored(u, k), b = mirrored(u - d, k);
    return vec4(r.x, g.y, b.z, g.w);
}
vec3 glowOf(vec4 c, float over_) { return vec3(max(c.x - over_, 0.0f), max(c.y - over_, 0.0f), max(c.z - over_, 0.0f)); }
vec3 rainbow(float v) {
    return vec3(sat(abs(fract(v) * 6.0f - 3.0f) - 1.0f), sat(2.0f - abs(fract(v) * 6.0f - 2.0f)), sat(2.0f - abs(fract(v) * 6.0f - 4.0f)));
}
// Colours of light that drift over the frame.
vec3 leak(vec2 v, float t, float many) {
    float a = cloud(vec2(v.x * 1.7f + t * 1.9f, v.y * 1.7f - t * 0.7f)), b = cloud(vec2(v.x * 1.3f - t * 1.1f + 7.0f, v.y * 1.9f + 3.0f));
    float on = sat(a * 2.6f - 0.95f);
    vec3 warm = mix(vec3(1.0f, 0.22f, 0.04f), vec3(1.0f, 0.72f, 0.28f), sat(b * 2.0f - 0.5f)), all_ = rainbow(b * 2.0f + t * 0.5f);
    return mix(warm, all_, many) * (on * on * 2.4f);
}
vec4 disc(vec2 u, float r, float k, float bright) {  // out of focus; bright: lights open into discs
    vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
    float all_ = 0.0f;
    for (int i = 0; i < 48; ++i) {
        float a = float(i) * 2.39996323f, q = sqrt((float(i) + 0.5f) / 48.0f) * r;
        vec4 c = mirrored(vec2(u.x + cos(a) * q * H / W, u.y + sin(a) * q), k);
        float w = 1.0f + bright * 24.0f * pow(sat(max(c.x, max(c.y, c.z))), 4.0f);
        sum = sum + c * w;
        all_ += w;
    }
    return sum / all_;
}

vec4 light(int mode, vec2 u, float t) {
    if (t <= 0.0f) return A(u);
    if (t >= 1.0f) return B(u);
    float m = hump(t), k = ease(sat(t * 2.5f - 0.75f)), n = max(1.0f, floor(P(2) + 0.5f)), asp = W / H, amount = P(1), ang = P(0) * 0.0174532925f;
    float cut = t < 0.5f ? 0.0f : 1.0f, there = sat(min(t, 1.0f - t) * 10.0f);
    vec2 c = centred(vec2(P(3), P(4))), v = centred(u) - c, d = vec2(cos(ang) * H / W, sin(ang));
    vec3 colour = vec3(P(8), P(9), P(10));
    int when = int(floor(t * 24.0f));  // what jumps does so a couple of dozen times, whatever the length

    if (mode == 0) return disc(u, 0.09f * amount * m, k, 0.0f);          // Blur Dissolve
    if (mode == 1) return disc(u, 0.12f * amount * m, k, 1.0f);          // Lens Blur
    if (mode == 2 || mode == 3 || mode == 4) {                            // Directional, Radial and Zoom Blur
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < 40; ++i) {
            float s = (float(i) + 0.5f) / 40.0f - 0.5f;
            vec2 q = u;
            if (mode == 2) q = u + d * (s * 0.7f * amount * m);
            else if (mode == 3) q = fromCentred(turn(v, s * 1.6f * amount * m) + c);
            else q = fromCentred(v * (1.0f + s * 1.3f * amount * m) + c);
            sum = sum + mirrored(q, k);
        }
        return sum / 40.0f;
    }
    if (mode == 5) {  // Burn Chroma
        float when_ = sat((cloud(vec2(u.x * n * asp, u.y * n)) - 0.15f) / 0.7f) * 0.7f + along(u, P(0)) * 0.3f, soft = 0.12f, on = arrived(when_, t, soft), e = (when_ - t * (1.0f + soft) + soft * 0.5f);
        float edge = exp(-abs(e) / 0.05f) * there;
        vec4 p = split3(u, d * (0.03f * amount * edge), on);
        p = mix(mix(A(u), B(u), on), p, there);
        return lit(p, rainbow(when_ * 3.0f + t) * (edge * 1.1f * amount) + vec3(exp(-abs(e) / 0.012f) * there * 0.8f));
    }
    if (mode == 6) return lit(split3(u, d * (0.012f * m * amount), k), leak(vec2(u.x * asp, u.y), t, 1.0f) * (m * amount * 1.5f));  // Chroma Leaks
    if (mode == 7) return lit(between(u, k), leak(vec2(u.x * asp, u.y), t, 0.0f) * (m * amount * 1.6f));                              // Light Leak
    if (mode == 8) {  // Flare: a light crosses the frame with its reflections
        vec2 at = vec2(mix(-0.75f, 0.75f, t) * asp, -0.18f), s = centred(u), q = s - at;
        float r = length(q), core = 0.012f / (r * r + 0.004f), streak = exp(-abs(q.y) * 60.0f) * exp(-abs(q.x) * 2.2f), ghosts = 0.0f;
        for (int i = 1; i < 5; ++i) {
            float f = float(i) * 0.42f - 0.3f, g = length(s + at * f), size = 0.04f + 0.03f * float(i % 3);
            ghosts += sat((size - g) * 30.0f) * 0.12f;
        }
        return lit(between(u, k), (colour * (core + ghosts) + mix(colour, vec3(0.4f, 0.6f, 1.0f), 0.6f) * (streak * 1.5f)) * (m * m * amount * 1.4f));
    }
    if (mode == 9) {  // Flash
        float f = pow(m, 6.0f) * amount;
        vec4 p = between(u, cut);
        return lit(vec4(p.x * (1.0f + 5.0f * f), p.y * (1.0f + 5.0f * f), p.z * (1.0f + 5.0f * f), p.w), colour * (f * 1.6f));
    }
    if (mode == 10) {  // Glow
        vec4 p = between(u, k), sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < 48; ++i) {
            float a = float(i) * 2.39996323f, q = sqrt((float(i) + 0.5f) / 48.0f) * 0.13f;
            sum = sum + mirrored(vec2(u.x + cos(a) * q * H / W, u.y + sin(a) * q), k);
        }
        return lit(p, glowOf(sum / 48.0f, 0.05f) * (m * amount * 3.5f));
    }
    if (mode == 11) {  // Light Sweep
        float a = along(u, P(0)), q = a - mix(-0.3f, 1.3f, t), beam = exp(-q * q / 0.012f), hot = exp(-q * q / 0.0006f);
        vec4 p = mix(A(u), B(u), arrived(sat((a + 0.3f) / 1.6f), t, 0.06f));
        return lit(p, (colour * beam + vec3(hot)) * (1.3f * amount * there));
    }
    if (mode == 12) {  // Phosphor: what was bright stays a while, green
        vec4 a = A(u), b = B(u), p = mix(a, b, ease(sat(t * 1.5f)));
        float left = brightness(a) * exp(-t * 2.2f) * ease(sat(t * 5.0f)) * (1.0f - t);
        return lit(p, colour * (left * left * 1.8f * amount * a.w));
    }
    if (mode == 13) {  // Ray: light streams from the centre out of the bright places
        vec4 p = between(u, k), sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        float turned = turnOf(v.y, v.x) * n / 6.2831853f, beams = 0.55f + 0.9f * grain(vec2(turned * 2.0f + 64.0f, t * 2.0f));
        for (int i = 0; i < 32; ++i) sum = sum + mirrored(fromCentred(v * (1.0f - float(i) / 32.0f * 0.85f) + c), k) * (1.0f - float(i) / 32.0f);
        return lit(p, (glowOf(sum / 16.0f, 0.08f) + colour * (0.12f / (length(v) + 0.25f))) * (m * m * amount * beams * 2.2f));
    }
    if (mode == 14) {  // Solarize
        vec4 p = between(u, k);
        float w = max(p.w, 0.00001f), x = 1.0f - abs(2.0f * pow(sat(p.x / w), 0.4545f) - 1.0f), y = 1.0f - abs(2.0f * pow(sat(p.y / w), 0.4545f) - 1.0f), z = 1.0f - abs(2.0f * pow(sat(p.z / w), 0.4545f) - 1.0f);
        return mix(p, vec4(pow(x, 2.2f) * p.w, pow(y, 2.2f) * p.w, pow(z, 2.2f) * p.w, p.w), m * amount);
    }
    if (mode == 15) {  // Chaos: pieces scatter and gather
        vec2 g = vec2(u.x * n * asp, u.y * n);
        int x = int(floor(g.x)), y = int(floor(g.y));
        float a = chance(x, y) * 6.2831853f, r = chance(x + 31, y + 17) * 0.6f * amount * m * m;
        vec2 q = vec2(u.x + cos(a) * r, u.y + sin(a) * r);
        return split3(q, vec2(0.01f * m * amount, 0.0f), arrived(chance(x + 5, y + 71) * 0.5f + 0.25f, t, 0.1f));
    }
    if (mode == 16) {  // Earthquake
        float f = t * 14.0f, sx = grain(vec2(f, 3.0f)) - 0.5f, sy = grain(vec2(f, 47.0f)) - 0.5f, r = (grain(vec2(f, 91.0f)) - 0.5f) * 0.22f * amount * m;
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < 12; ++i) {
            float g = 1.0f + (float(i) + 0.5f) / 12.0f * 0.25f;
            sum = sum + mirrored(fromCentred(turn(centred(u), r * g)) + vec2(sx * g, sy * g) * (0.32f * amount * m), cut);
        }
        return sum / 12.0f;
    }
    if (mode == 17) {  // Flicker
        float on = chance(when, 5), f = m * amount;
        vec4 p = split3(u, vec2((chance(when, 9) - 0.5f) * 0.03f * f, 0.0f), chance(when, 13) < k ? 1.0f : 0.0f);
        float g = mix(1.0f, 0.15f + 2.6f * on * on, f);
        return lit(vec4(p.x * g, p.y * g, p.z * g, p.w), colour * (sat(on * 4.0f - 3.0f) * 0.5f * f));
    }
    if (mode == 18) {  // Glass: seen through blocks of glass
        vec2 g = vec2(u.x * n * asp, u.y * n), q = vec2(fract(g.x) - 0.5f, fract(g.y) - 0.5f);
        float when_ = along(vec2((floor(g.x) + 0.5f) / (n * asp), (floor(g.y) + 0.5f) / n), P(0)), on = ease(sat((t * 1.8f - when_ * 0.8f)));
        float h = hump(on), rim = max(abs(q.x), abs(q.y));
        vec2 bend = vec2(q.x * (0.4f + rim) * 0.55f * H / W, q.y * (0.4f + rim) * 0.55f) * (h * amount);
        return lit(split3(u - bend, bend * 0.06f, on), vec3(sat(rim * 12.0f - 5.4f) * h * 0.12f));
    }
    if (mode == 19) {  // Glitch
        float row = floor(u.y * (8.0f + 22.0f * chance(when, 1))), f = m * amount;
        float off = (chance(int(row), when) - 0.5f) * (chance(int(row) + 9, when) > 0.55f ? 0.35f : 0.02f) * f;
        int bx = int(floor(u.x * 12.0f)), by = int(floor(u.y * 10.0f));
        bool block = chance(bx + when * 31, by) > 1.0f - 0.18f * f;
        float side = block ? 1.0f - cut : (chance(int(row) + 77, when) < k ? 1.0f : 0.0f);
        vec4 p = split3(vec2(u.x + off, u.y), vec2((0.012f + 0.02f * chance(when, 21)) * f, 0.0f), side);
        return shade(p, 1.0f - 0.25f * f * sat(H / 270.0f - 1.0f) * (int(floor(u.y * 270.0f)) % 2 == 0 ? 1.0f : 0.0f));
    }
    if (mode == 20) {  // Grunge: worn film
        float f = m * amount, dirt = cloud(vec2(u.x * asp * 9.0f + float(when % 7) * 5.0f, u.y * 9.0f)), line = grain(vec2(u.x * asp * 90.0f, float(when)));
        vec4 p = between(vec2(u.x, u.y + (chance(when, 3) - 0.5f) * 0.03f * f), chance(when, 13) < k ? 1.0f : 0.0f);
        p = shade(p, mix(1.0f, 0.55f + 0.9f * chance(when, 8), f));
        p = shade(p, 1.0f - f * sat(dirt * 6.0f - 3.4f));
        return lit(p, vec3(0.9f, 0.82f, 0.65f) * (f * (sat(line * 16.0f - 14.4f) * 0.7f + sat(2.0f - dirt * 8.0f) * 0.8f)));
    }
    if (mode == 21) {  // Kaleidoscope
        float r = length(v), a = turnOf(v.y, v.x) + t * 3.14159265f * amount, seg = 6.2831853f / max(3.0f, n), q = abs(a / seg - floor(a / seg + 0.5f)) * seg;
        vec2 s = vec2(cos(q) * r, sin(q) * r) * (1.0f - 0.35f * m);
        vec4 p = mirrored(fromCentred(s + c), k);
        return mix(between(u, k), p, ease(sat(m * 2.2f * amount)));
    }
    if (mode == 22) {  // Liquid Distortion
        float s = 2.2f + n * 0.5f;
        vec2 q = vec2(cloud(vec2(u.x * asp * s + t * 1.5f, u.y * s)) - 0.5f, cloud(vec2(u.x * asp * s + 20.0f, u.y * s - t * 1.5f)) - 0.5f);
        return mirrored(u + q * (0.75f * amount * m), arrived(sat(cloud(vec2(u.x * asp * 1.5f + 3.0f, u.y * 1.5f)) * 1.4f - 0.2f), t, 0.45f));
    }
    if (mode == 23) {  // TV Power: off to a line and a dot, and on again
        float q = t < 0.5f ? t * 2.0f : 2.0f - t * 2.0f, tall = max(1.0f - ease(sat(q * 1.7f)), 0.004f), wide = max(1.0f - ease(sat(q * 2.4f - 1.4f)), 0.002f);
        vec2 s = vec2((u.x - 0.5f) / wide + 0.5f, (u.y - 0.5f) / tall + 0.5f);
        vec4 p = vec4(0.0f, 0.0f, 0.0f, 1.0f);
        if (s.x >= 0.0f && s.x <= 1.0f && s.y >= 0.0f && s.y <= 1.0f) p = between(s, cut);
        float hot = sat(q * 1.8f - 0.5f), near_ = max(abs(u.x - 0.5f) - wide * 0.5f, 0.0f) * asp + max(abs(u.y - 0.5f) - tall * 0.5f, 0.0f);
        return lit(p, (vec3(0.75f, 0.88f, 1.0f) * (exp(-near_ * 45.0f) * hot * 1.2f)) * (sat(4.0f - q * 3.4f) * amount));
    }
    if (mode == 24) {  // VHS Damage
        float f = m * amount, slip = grain(vec2(t * 5.0f, 2.0f)) * f * 0.6f * sat(m * 3.0f - 1.6f), y = fract(u.y + slip), noise_ = chance(int(u.x * 320.0f), int(u.y * 240.0f) + when * 57);
        float bend = (grain(vec2(u.y * 22.0f, t * 30.0f)) - 0.5f) * 0.03f * f + sat(1.0f - abs(u.y - 0.92f) * 14.0f) * 0.1f * f;
        vec4 p = split3(vec2(u.x + bend, y), vec2(0.012f * f, 0.0f), chance(when, 13) < k ? 1.0f : 0.0f);
        float grey = 0.2126f * p.x + 0.7152f * p.y + 0.0722f * p.z, snow = sat(sat(1.0f - abs(u.y - 0.92f) * 9.0f) + chance(when, int(u.y * 40.0f)) * 1.6f - 1.45f);
        p = mix(p, vec4(grey * 1.05f, grey, grey * 0.95f, p.w), 0.6f * f);
        return lit(p, vec3(noise_ * noise_ * (0.04f + snow) * f));
    }
    if (mode == 25) {  // Mosaic
        float s = max(1.0f / H, mix(1.0f / H, 0.16f * amount, m * m)), x = (floor((u.x - 0.5f) * asp / s + 0.5f)) * s / asp + 0.5f, y = floor((u.y - 0.5f) / s + 0.5f) * s + 0.5f;
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i) sum = sum + between(vec2(x + (float(i) - 1.5f) * 0.25f * s / asp, y + (float(j) - 1.5f) * 0.25f * s), k);
        return mix(between(u, k), sum / 16.0f, there);
    }
    if (mode == 26) {  // Non-Additive Dissolve: of the two, the brighter
        vec4 a = A(u) * sat(2.0f - 2.0f * t), b = B(u) * sat(2.0f * t);
        return brightness(a) * max(a.w, 0.00001f) >= brightness(b) * max(b.w, 0.00001f) ? over(a, b * (1.0f - a.w)) : over(b, a * (1.0f - b.w));
    }
    if (mode == 27 || mode == 28 || mode == 29) {  // VR Chroma Leaks, Light Leaks, Light Rays: round the ball, no seam
        vec3 b = onBall(u);
        float q = ballCloud(vec3(b.x + t, b.y - t * 0.6f, b.z + t * 0.3f), 1.6f), w = ballCloud(vec3(b.z, b.x + t, b.y), 1.2f), on = sat(q * 3.2f - 1.25f);
        vec3 l = mode == 27 ? rainbow(w * 3.0f + t) : mix(vec3(1.0f, 0.25f, 0.05f), vec3(1.0f, 0.75f, 0.3f), sat(w * 3.0f - 1.0f));
        if (mode == 29) {
            vec3 at = onBall(vec2(fract(P(3) + (t - 0.5f) * 0.6f + 1.0f), P(4)));
            float near_ = b.x * at.x + b.y * at.y + b.z * at.z;
            on = pow(sat(near_ * 0.5f + 0.5f), 14.0f) * (0.6f + 0.8f * ballCloud(b, 5.0f)) + pow(sat(near_ * 0.5f + 0.5f), 160.0f) * 2.0f;
            l = colour;
        }
        return lit(between(u, k), l * (on * m * amount * 1.9f));
    }
    if (mode == 30) {  // VR Mobius Zoom: a hole opens on the ball
        vec3 b = onBall(u), at = onBall(vec2(P(3), P(4)));
        float g = clamp(b.x * at.x + b.y * at.y + b.z * at.z, -1.0f, 1.0f), a = acos(g), z = exp(mix(3.6f, -3.6f, ease(t))), q = 2.0f * turnOf(tan(min(a, 3.1400f) * 0.5f) * z, 1.0f);
        // Inside the hole is B, drawn together towards it; outside, A drawn away from it.
        float zb = exp(mix(3.6f, 0.0f, ease(t))), za = exp(mix(0.0f, -3.6f, ease(t))), into = 2.0f * turnOf(tan(min(a, 3.1400f) * 0.5f) * (q < 1.5707963f ? zb : za), 1.0f);
        vec3 side = b - at * g;
        float long_ = max(sqrt(side.x * side.x + side.y * side.y + side.z * side.z), 0.00001f);
        vec3 p = at * cos(into) + side * (sin(into) / long_);
        vec2 s = fromBall(p);
        return mix(AE(s), BE(s), sat((1.5707963f - q) * 12.0f + 0.5f));
    }
    if (mode == 31) {  // VR Spherical Blur
        vec3 b = onBall(u), up = abs(b.y) > 0.9f ? vec3(1.0f, 0.0f, 0.0f) : vec3(0.0f, 1.0f, 0.0f), x = normalize(cross(up, b)), y = cross(b, x);
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < 48; ++i) {
            float a = float(i) * 2.39996323f, q = sqrt((float(i) + 0.5f) / 48.0f) * 0.5f * amount * m;
            sum = sum + between(fromBall(normalize(b + x * (cos(a) * q) + y * (sin(a) * q))), k);
        }
        return sum / 48.0f;
    }
    if (mode == 32) {  // Dip to Color, with a blur
        vec4 p = amount > 0.001f ? disc(u, 0.09f * amount * m, cut, 0.0f) : between(u, cut);
        return mix(p, vec4(colour.x, colour.y, colour.z, 1.0f), ease(1.0f - abs(2.0f * t - 1.0f)));
    }
    return mix(A(u), B(u), t);
}
