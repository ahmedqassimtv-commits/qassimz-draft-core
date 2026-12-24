// Draft Core - effects of softness. See fx_common.glsl.

// A disc or a many-sided opening of radius r pixels, evenly looked through. `bright` opens lights into its shape.
vec4 opening(vec2 u, float r, float sides, float turned, float bright) {
    vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
    float all_ = 0.0f;
    for (int i = 0; i < 150; ++i) {
        float a = float(i) * 2.39996323f, q = sqrt((float(i) + 0.5f) / 150.0f) * r;
        if (sides > 2.5f) {
            float part = 6.2831853f / sides, in_ = fract((a + turned) / part) * part - part * 0.5f;
            q = q * cos(part * 0.5f) / cos(in_);
        }
        vec4 c = BE(atPixel(u, cos(a) * q, sin(a) * q));
        float w = 1.0f + bright * 30.0f * pow(sat(max(c.x, max(c.y, c.z))), 5.0f);
        sum = sum + c * w;
        all_ += w;
    }
    return sum / all_;
}

vec4 blurs(int mode, vec2 u, float t) {
    float r = P(0);
    if (mode == 0) return r < 0.25f ? A(u) : opening(u, r, P(1) < 2.5f ? 0.0f : floor(P(1) + 0.5f), P(2) * 0.0174532925f, P(3));  // Bokeh Blur
    if (mode == 1) {  // Focus Blur: sharp around a place
        vec2 v = centred(u) - centred(vec2(P(1), P(2)));
        float k = smooth1(P(3) * 0.5f, P(3) * 0.5f + max(P(4), 0.001f), length(v));
        if (P(5) > 0.5f) k = 1.0f - k;
        return k <= 0.0f || r < 0.25f ? A(u) : mix(A(u), opening(u, r * k, 0.0f, 0.0f, 0.0f), sat(k * 5.0f));
    }
    if (mode == 2) {  // Compound Blur: as much as the picture is bright
        float k = sat(brightness(BE(u)));
        if (P(1) > 0.5f) k = 1.0f - k;
        return r * k < 0.25f ? A(u) : mix(A(u), opening(u, r * k, 0.0f, 0.0f, 0.0f), sat(k * 5.0f));
    }
    if (mode == 3) {  // Channel Blur
        vec4 c = AE(u), x = P(0) < 0.25f ? c : opening(u, P(0), 0.0f, 0.0f, 0.0f), y = P(1) < 0.25f ? c : opening(u, P(1), 0.0f, 0.0f, 0.0f),
             z = P(2) < 0.25f ? c : opening(u, P(2), 0.0f, 0.0f, 0.0f), w = P(3) < 0.25f ? c : opening(u, P(3), 0.0f, 0.0f, 0.0f);
        return vec4(x.x, y.y, z.z, w.w);
    }
    if (mode == 4) {  // Radial Blur: turned about a place
        vec2 c = centred(vec2(P(1), P(2))), v = centred(u) - c;
        vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < 64; ++i) sum = sum + AE(fromCentred(turn(v, ((float(i) + 0.5f) / 64.0f - 0.5f) * r * 0.0174532925f) + c));
        return sum / 64.0f;
    }
    // Reduce Interlace Flicker: lines run into the ones above and below
    vec4 sum = vec4(0.0f, 0.0f, 0.0f, 0.0f);
    for (int i = -4; i <= 4; ++i) sum = sum + AE(atPixel(u, 0.0f, float(i) * r * 0.25f)) * (5.0f - abs(float(i)));
    return sum / 25.0f;
}
