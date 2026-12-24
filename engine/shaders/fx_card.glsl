// Draft Core - the two pictures and the numbers of a picture effect on the graphics card. The processor has its own (PictureEffects.cpp).
layout(push_constant) uniform Numbers {
    int w, h, mode, seed;
    float t;
    float p[20];
} pc;
#define W float(pc.w)
#define H float(pc.h)
#define P(i) pc.p[i]
#define SEED pc.seed
#define OUT2(name) out vec2 name

vec4 pointA(int x, int y) { return x < 0 || y < 0 || x >= pc.w || y >= pc.h ? vec4(0.0) : load1(y * pc.w + x); }
vec4 pointB(int x, int y) { return x < 0 || y < 0 || x >= pc.w || y >= pc.h ? vec4(0.0) : load2(y * pc.w + x); }
vec4 pictureA(float x, float y) {
    float fx = floor(x - 0.5), fy = floor(y - 0.5), a = x - 0.5 - fx, b = y - 0.5 - fy;
    int ix = int(clamp(fx, -9.0, 100000.0)), iy = int(clamp(fy, -9.0, 100000.0));
    return mix(mix(pointA(ix, iy), pointA(ix + 1, iy), a), mix(pointA(ix, iy + 1), pointA(ix + 1, iy + 1), a), b);
}
vec4 pictureB(float x, float y) {
    float fx = floor(x - 0.5), fy = floor(y - 0.5), a = x - 0.5 - fx, b = y - 0.5 - fy;
    int ix = int(clamp(fx, -9.0, 100000.0)), iy = int(clamp(fy, -9.0, 100000.0));
    return mix(mix(pointB(ix, iy), pointB(ix + 1, iy), a), mix(pointB(ix, iy + 1), pointB(ix + 1, iy + 1), a), b);
}
