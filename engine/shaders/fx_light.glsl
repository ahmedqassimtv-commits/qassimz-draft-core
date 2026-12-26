// Draft Core - effects of light and colour. See fx_common.glsl.

vec3 rainbow(float v) {
    return vec3(sat(abs(fract(v) * 6.0f - 3.0f) - 1.0f), sat(2.0f - abs(fract(v) * 6.0f - 2.0f)), sat(2.0f - abs(fract(v) * 6.0f - 4.0f)));
}
float edgeAt(vec2 u, float d) {
    vec4 l = AE(atPixel(u, -d, 0.0f)), r = AE(atPixel(u, d, 0.0f)), o = AE(atPixel(u, 0.0f, -d)), n = AE(atPixel(u, 0.0f, d));
    float x = brightness(r) * r.w - brightness(l) * l.w, y = brightness(n) * n.w - brightness(o) * o.w;
    return sqrt(x * x + y * y);
}
// How near a place is to a jagged line from a to b (both centred), 1 on it. `side` parts one line from another.
float bolt(vec2 v, vec2 a, vec2 b, float wild, float thick, float t, float side) {
    vec2 d = b - a;
    float len = max(length(d), 0.0001f), s = ((v.x - a.x) * d.x + (v.y - a.y) * d.y) / (len * len), h = ((v.y - a.y) * d.x - (v.x - a.x) * d.y) / len;
    float on = sat(s), sway = (cloud(vec2(on * len * 7.0f + side * 13.0f, t + side * 31.0f)) - 0.5f) * 0.9f + (cloud(vec2(on * len * 34.0f + side * 5.0f, t * 2.0f + 9.0f)) - 0.5f) * 0.25f;
    float far = h - sway * wild * hump(on), out_ = (s - on) * len;
    return thick / max(thick + sqrt(far * far + out_ * out_), 0.000001f);
}

vec4 lights(int mode, vec2 u, float t) {
    vec4 c = A(u);
    vec2 v = centred(u), m = centred(vec2(P(5), P(6)));
    vec3 tone = colourA();
    float size = P(0), strength = P(1), level = P(2);
    if (mode == 0) {  // Edge Glow
        float sum = 0.0f;
        for (int i = 0; i < 48; ++i) {
            float a = float(i) * 2.39996323f, q = sqrt((float(i) + 0.5f) / 48.0f);
            sum += max(edgeAt(atPixel(u, cos(a) * q * size, sin(a) * q * size), max(P(3), 0.5f)) - level, 0.0f) * (1.0f - q * 0.8f);
        }
        return lit(P(4) > 0.5f ? shade(c, 0.0f) : c, tone * (sum / 10.0f * strength));
    }
    if (mode == 1) return lit(c, times(above(BE(u), level), tone) * strength);  // Wonder Glow
    if (mode == 2) {  // Echo Glow
        vec3 sum = vec3(0.0f, 0.0f, 0.0f);
        float k = 1.0f;
        for (int i = 1; i <= 12; ++i) {
            if (float(i) > P(3) + 0.5f) break;
            k = k * P(4);
            sum = sum + times(above(BE(fromCentred((v - m) / (1.0f + float(i) * size) + m)), level), mix(vec3(1.0f, 1.0f, 1.0f), tone, sat(float(i) / P(3)))) * k;
        }
        return lit(c, sum * strength);
    }
    if (mode == 3) {  // Volumetric Rays
        vec3 sum = vec3(0.0f, 0.0f, 0.0f);
        for (int i = 0; i < 80; ++i) {
            float s = (float(i) + 0.5f) / 80.0f;
            sum = sum + above(BE(fromCentred((v - m) * (1.0f - s * size) + m)), level) * ((1.0f - s) * (1.0f - s));
        }
        return lit(c, times(sum, tone) * (strength * 3.0f / 80.0f));
    }
    if (mode == 4) {  // Light Leaks
        float at = t * P(3), a = cloud(vec2(v.x * 1.7f / size + at * 0.9f, v.y * 1.7f / size - at * 0.3f)), b = cloud(vec2(v.x * 1.3f / size - at * 0.5f + 7.0f, v.y * 1.9f / size + 3.0f));
        float on = sat(a * 2.6f - 0.95f);
        vec3 warm = mix(tone, colourB(), sat(b * 2.0f - 0.5f));
        return lit(c, mix(warm, rainbow(b * 2.0f + at * 0.2f), P(4)) * (on * on * 2.4f * strength));
    }
    if (mode == 5) {  // Glint: arms of light from what is bright
        vec3 sum = vec3(0.0f, 0.0f, 0.0f);
        float arms = max(1.0f, floor(P(3) + 0.5f));
        for (int k = 0; k < 8; ++k) {
            if (float(k) >= arms) break;
            float a = P(4) * 0.0174532925f + 6.2831853f * float(k) / arms, x = cos(a), y = sin(a);
            for (int i = 0; i < 24; ++i) {
                float s = (float(i) + 0.5f) / 24.0f;
                sum = sum + above(BE(atPixel(u, x * s * size, y * s * size)), level) * ((1.0f - s) * (1.0f - s));
            }
        }
        return lit(c, times(sum, tone) * (strength / 6.0f));
    }
    if (mode == 6) {  // RGB Split
        float a = P(1) * 0.0174532925f;
        vec2 d = P(3) > 0.5f ? vec2(v.x * size * 2.0f, v.y * size * 2.0f) : vec2(cos(a) * size, sin(a) * size);
        vec4 r = AE(atPixel(u, d.x, d.y)), b = AE(atPixel(u, -d.x, -d.y));
        return vec4(r.x, c.y, b.z, max(c.w, max(r.w, b.w) * P(2)));
    }
    if (mode == 7) {  // Lighting Effects: one light on the picture, and the light of the room
        float kind = P(3), q = length(v - m) / max(size, 0.001f), on = 1.0f;
        if (kind < 0.5f) {  // a spot, longer one way
            vec2 w = turn(v - m, -P(4) * 0.0174532925f);
            on = 1.0f - smooth1(1.0f - P(7), 1.0f, length(vec2(w.x / max(size, 0.001f), w.y / max(size * 0.6f, 0.001f))));
        } else if (kind < 1.5f) on = 1.0f / (1.0f + q * q * 2.0f);  // all round
        vec3 k = tone * (on * strength) + vec3(level, level, level);
        return vec4(c.x * k.x, c.y * k.y, c.z * k.z, c.w);
    }
    if (mode == 8) {  // Lightning
        vec2 a = centred(vec2(P(5), P(6))), b = centred(vec2(P(14), P(15)));
        float at = t * P(7) * 6.0f, thick = size / H, k = bolt(v, a, b, P(3), thick, at, 0.0f);
        for (int i = 1; i <= 5; ++i) {
            if (float(i) > P(4) + 0.5f) break;
            float s = 0.15f + 0.6f * chance(i, 3), w = (chance(i, 7) - 0.5f) * 1.3f;
            vec2 from = a + (b - a) * s, d = turn((b - a) * (0.35f + 0.3f * chance(i, 11)), w);
            k = max(k, bolt(v, from, from + d, P(3) * 0.7f, thick * 0.45f, at, float(i)) * 0.8f);
        }
        float core = pow(k, 6.0f), glow = pow(k, 1.7f);
        return lit(c, (tone * glow + vec3(core, core, core)) * strength);
    }
    if (mode == 9) {  // Gradient
        float k = along(u, P(1)), kind = P(2);
        if (kind > 0.5f && kind < 1.5f) k = length(v - m) / max(size, 0.001f);
        else if (kind > 1.5f && kind < 2.5f) k = turnOf(v.y - m.y, v.x - m.x) / 6.2831853f + 0.5f;
        else if (kind > 2.5f) k = (abs(v.x - m.x) + abs(v.y - m.y)) / max(size, 0.001f);
        else k = (k - 0.5f) / max(size, 0.001f) + 0.5f;
        vec3 g = decoded(mix(coded(tone), coded(colourB()), sat(k)));
        return mix(c, vec4(g.x, g.y, g.z, 1.0f), P(3));
    }
    vec3 p = plain(c);
    if (mode == 10) {  // ASC CDL
        vec3 x = coded(p);
        x = vec3(pow(max(x.x * P(0) + P(3), 0.0f), P(6)), pow(max(x.y * P(1) + P(4), 0.0f), P(7)), pow(max(x.z * P(2) + P(5), 0.0f), P(8)));
        x = vec3(min(x.x, 8.0f), min(x.y, 8.0f), min(x.z, 8.0f));  // far beyond white already
        float g = light1(x);
        return inked(decoded(mix(vec3(g, g, g), x, P(9))), c.w);
    }
    if (mode == 11) {  // Color Replace: a colour and what is like it; its light stays
        vec3 x = coded(p), a = coded(tone), b = coded(colourB());
        float gx = light1(x), ga = light1(a), d = length(vec2((x.x - gx) - (a.x - ga), (x.z - gx) - (a.z - ga))) + abs((x.y - gx) - (a.y - ga));
        float k = 1.0f - smooth1(size * 0.8f, size * 0.8f + 0.02f + size * 0.4f, d + abs(gx - ga) * 0.25f);
        vec3 to = P(3) > 0.5f ? b : vec3(sat(b.x + gx - ga), sat(b.y + gx - ga), sat(b.z + gx - ga));
        return inked(decoded(mix(x, to, k)), c.w);
    }
    if (mode == 12) {  // SDR Conform: light beyond white is bent back under it
        float g = most(p) * strength, knee = 1.0f - level * 0.9f, k = g;
        if (g > knee) k = knee + (1.0f - knee) * (1.0f - exp(-(g - knee) / max(1.0f - knee, 0.001f)));
        vec3 x = coded(p * (g > 0.00001f ? k * strength / g : strength));
        return inked(decoded(vec3((x.x - 0.5f) * size + 0.5f, (x.y - 0.5f) * size + 0.5f, (x.z - 0.5f) * size + 0.5f)), c.w);
    }
    if (mode == 16) return vec4(0.0f, 0.0f, 0.0f, 0.0f);  // Opacity Mask: clear, and the masks lay the picture back over it
    if (mode == 15) {  // Video Limiter: no part of the picture under the least or over the most
        vec3 x = coded(p);
        float lo = strength, hi = max(size, strength + 0.01f), y = dot(x, vec3(0.2126f, 0.7152f, 0.0722f)), t = clamp(y, lo, hi);
        x = vec3(x.x - y, x.y - y, x.z - y);
        // The light goes to where it may be, and the colour is drawn in until every part of it is inside too.
        float up = max(max(x.x, x.y), x.z), down = min(min(x.x, x.y), x.z), k = 1.0f;
        if (t + up > hi) k = min(k, (hi - t) / max(up, 0.0001f));
        if (t + down < lo) k = min(k, (t - lo) / max(-down, 0.0001f));
        return inked(decoded(vec3(t + x.x * k, t + x.y * k, t + x.z * k)), c.w);
    }
    if (mode == 13) {  // Color Key
        vec3 x = coded(p), a = coded(tone);
        float d = sqrt(dot(x - a, x - a)), k = smooth1(size, size + max(strength, 0.004f), d);
        return P(3) > 0.5f ? c * (1.0f - k) : c * k;
    }
    // Alpha Adjust
    float a = P(1) > 0.5f ? 1.0f : c.w;
    if (P(2) > 0.5f) a = 1.0f - a;
    a = a * size;
    return P(3) > 0.5f ? vec4(a, a, a, 1.0f) : inked(p, a);
}
