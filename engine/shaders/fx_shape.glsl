// Draft Core - effects of shape, place and surface. See fx_common.glsl.

// How deep inside a box with round corners a place is, in pixels; below 0 outside. The box as its edges, in pixels.
float inBox(float x, float y, float left, float top, float right, float bottom, float round_) {
    float hw = max((right - left) * 0.5f, 0.0f), hh = max((bottom - top) * 0.5f, 0.0f), r = min(round_, min(hw, hh));
    float qx = abs(x - (left + right) * 0.5f) - hw + r, qy = abs(y - (top + bottom) * 0.5f) - hh + r;
    return r - (length(vec2(max(qx, 0.0f), max(qy, 0.0f))) + min(max(qx, qy), 0.0f));
}

vec4 shapes(int mode, vec2 u, float t) {
    float x = u.x * W, y = u.y * H, asp = W / H;
    vec2 v = centred(u), m = centred(vec2(P(5), P(6)));
    vec3 tone = colourA();
    if (mode == 0) {  // Rounded Crop
        // The box is moved, turned and sized about its own middle; with Zoom to Crop it fills the frame instead.
        bool even = P(17) > 0.5f;  // the right as the left, the bottom as the top
        float x0 = P(0) * W, y0 = P(1) * H, x1 = W - (even ? P(0) : P(2)) * W, y1 = H - (even ? P(1) : P(3)) * H, mx = (x0 + x1) * 0.5f, my = (y0 + y1) * 0.5f;
        float grow = max(P(14), 0.01f), turn = P(13) * 0.0174532925f, cs = cos(turn), sn = sin(turn);
        if (P(15) > 0.5f) {
            float fit = min(W / max(x1 - x0, 1.0f), H / max(y1 - y0, 1.0f));
            x = mx + (x - W * 0.5f) / fit, y = my + (y - H * 0.5f) / fit;
            u = vec2((x + 0.5f) / W, (y + 0.5f) / H);
        }
        float qx = x - mx - P(11), qy = y - my - P(12), bx = mx + (qx * cs + qy * sn) / grow, by = my + (qy * cs - qx * sn) / grow;
        float corner = P(4);
        if (P(18) > 0.5f) corner = by < my ? (bx < mx ? P(19) : P(20)) : (bx < mx ? P(21) : P(22));
        float d = inBox(bx, by, x0, y0, x1, y1, corner) * grow, soft = max(P(7), 1.0f), k = sat(d / soft + 0.5f), edge = P(5);
        vec4 c = A(u);
        if (P(16) > 0.5f) return c * (1.0f - k);
        if (edge > 0.01f) c = mix(inked(tone, 1.0f), c, sat(d - edge + 0.5f));
        return c * k;
    }
    if (mode == 1) {  // Edge Feather
        float d = min(min(x, W - x), min(y, H - y)), k = P(0) < 0.5f ? 1.0f : ease(sat(d / P(0)));
        return A(u) * k;
    }
    if (mode == 2) {  // Motion Tile
        vec2 q = vec2((u.x - P(5)) / max(P(0), 0.001f) + 0.5f, (u.y - P(6)) / max(P(1), 0.001f) + 0.5f);
        if (abs(u.x - 0.5f) > P(2) * 0.5f || abs(u.y - 0.5f) > P(3) * 0.5f) return vec4(0.0f, 0.0f, 0.0f, 0.0f);
        float across = floor(q.x), down = floor(q.y), odd = across - 2.0f * floor(across * 0.5f);
        if (odd > 0.5f) q.y = q.y + P(7) / 360.0f;
        return P(4) > 0.5f ? AM(q) : AE(vec2(fract(q.x), fract(q.y)));
    }
    if (mode == 3) {  // Clone
        vec4 sum = A(u);
        float k = 1.0f, big = 1.0f, turned = 0.0f;
        for (int i = 1; i <= 30; ++i) {
            if (float(i) > P(0) + 0.5f) break;
            k = k * P(5);
            big = big * P(3);
            turned = turned + P(4) * 0.0174532925f;
            vec2 q = turn(v - vec2(P(1) * float(i) / H, P(2) * float(i) / H), -turned) / max(big, 0.001f);
            vec4 c = A(fromCentred(q)) * k;
            sum = P(6) > 0.5f ? over(c, sum) : over(sum, c);
        }
        return sum;
    }
    if (mode == 4) {  // Long Shadow
        float a = P(0) * 0.0174532925f, dx = cos(a), dy = sin(a), k = 0.0f;
        for (int i = 1; i <= 120; ++i) {
            float s = float(i) / 120.0f;
            k = max(k, A(atPixel(u, -dx * s * P(1), -dy * s * P(1))).w * (1.0f - s * P(3)));
        }
        return over(A(u), inked(tone, k * P(2)));
    }
    if (mode == 5) {  // Stroke
        float k = 0.0f, inner = 1.0f, soft = max(P(1), 1.0f);
        for (int j = 1; j <= 5; ++j)
            for (int i = 0; i < 32; ++i) {
                float a = 6.2831853f * (float(i) + 0.2f * float(j)) / 32.0f, r = P(0) * float(j) / 5.0f, w = A(atPixel(u, cos(a) * r, sin(a) * r)).w;
                k = max(k, w * sat((P(0) - r) / soft + 1.0f));
                inner = min(inner, w);
            }
        vec4 c = A(u);
        if (P(3) > 0.5f) return over(inked(tone, sat(c.w - inner) * P(2)), c);  // inside the edge
        return over(P(4) > 0.5f ? c * 0.0f : c, inked(tone, k * P(2) * (P(4) > 0.5f ? 1.0f - c.w : 1.0f)));
    }
    if (mode == 6) {  // Magnify
        vec2 d = v - m;
        float r = P(0) / H, far = P(3) > 0.5f ? max(abs(d.x), abs(d.y)) : length(d), soft = max(P(2), 1.0f) / H, k = sat((r - far) / soft + 0.5f), rim = P(4) / H;
        vec4 c = AE(fromCentred(d / max(P(1), 0.01f) + m));
        if (rim > 0.0001f) c = mix(c, inked(tone, 1.0f), sat((far - r + rim) * H + 0.5f));
        return mix(A(u), c, k * P(7));
    }
    if (mode == 7) {  // Turbulent Displace
        float k = H / max(P(1), 1.0f), at = P(2) * 0.0174532925f + t * P(3);
        float a = cloud(vec2(v.x * k + at * 0.7f + 11.0f, v.y * k + 5.0f)) - 0.5f, b = cloud(vec2(v.x * k + 41.0f, v.y * k + at * 0.7f + 23.0f)) - 0.5f;
        float held = P(4) > 0.5f ? sat(min(min(x, W - x), min(y, H - y)) / max(P(0), 1.0f)) : 1.0f;
        return AE(atPixel(u, a * 2.0f * P(0) * held, b * 2.0f * P(0) * held));
    }
    if (mode == 8) {  // Block Dissolve
        float when = chance(int(floor(x / max(P(1), 1.0f))), int(floor(y / max(P(2), 1.0f)))), soft = max(P(3), 0.0001f);
        return A(u) * (1.0f - sat((P(0) * (1.0f + soft) - when) / soft));
    }
    if (mode == 9) {  // Roughen Edges
        float k = H / max(P(2), 1.0f), n = cloud(vec2(v.x * k + 3.0f, v.y * k + P(3) * 0.0174532925f + 7.0f)), a = BE(u).w, cut = sat((a - 0.5f - (n - 0.25f) * 0.9f * sat((1.0f - a) * 5.0f)) * P(1) + 0.5f);
        vec4 c = A(u);
        return P(0) < 0.25f ? c : c * cut;
    }
    if (mode == 10) {  // Camera Shake
        float f = t * P(1), a = (cloud(vec2(f, 1.5f)) - 0.5f) * 2.0f, b = (cloud(vec2(f, 7.5f)) - 0.5f) * 2.0f, c = (cloud(vec2(f, 13.5f)) - 0.5f) * 2.0f;
        vec2 q = turn(v - vec2(a * P(0) / H, b * P(0) / H), -c * P(2) * 0.0174532925f) / max(P(3), 0.01f);
        return AM(fromCentred(q));
    }
    if (mode == 11) {  // Color Emboss
        float a = P(0) * 0.0174532925f, dx = cos(a) * P(1), dy = sin(a) * P(1);
        vec4 c = AE(u), one = AE(atPixel(u, -dx, -dy)), two = AE(atPixel(u, dx, dy));
        float k = (brightness(two) - brightness(one)) * P(2);
        vec3 p = coded(plain(c));
        return mix(c, inked(decoded(vec3(sat(p.x + k), sat(p.y + k), sat(p.z + k))), c.w), P(3));
    }
    // Brush Strokes: of the four corners around a place, the one that is most alike paints it
    vec4 best = AE(u);
    float least = 1000.0f, a = P(1) * 0.0174532925f;
    for (int k = 0; k < 4; ++k) {
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        float one = 0.0f, two = 0.0f;
        for (int j = 0; j < 5; ++j)
            for (int i = 0; i < 5; ++i) {
                vec2 d = turn(vec2(float(i) * P(0) * 0.25f * P(2) * (k == 0 || k == 3 ? 1.0f : -1.0f), float(j) * P(0) * 0.25f * (k < 2 ? 1.0f : -1.0f)), a);
                vec4 c = AE(atPixel(u, d.x, d.y));
                float g = brightness(c);
                sum = sum + c;
                one += g;
                two += g * g;
            }
        float wild = two / 25.0f - one * one / 625.0f;
        if (wild < least - 0.00001f) {
            least = wild;
            best = sum / 25.0f;
        }
    }
    return mix(best, A(u), P(3));
}
