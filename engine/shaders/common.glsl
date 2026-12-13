// Shared declarations for Draft Core compute kernels.
// Images are float RGBA (linear, premultiplied), tightly packed: index = (y*w + x)*4.
layout(std430, binding = 0) buffer B0 { float d0[]; };
layout(std430, binding = 1) readonly buffer B1 { float d1[]; };
layout(std430, binding = 2) readonly buffer B2 { float d2[]; };
layout(std430, binding = 3) readonly buffer B3 { float d3[]; };
layout(std430, binding = 4) readonly buffer B4 { float tbl[]; };

vec4 load0(int i) { return vec4(d0[i*4], d0[i*4+1], d0[i*4+2], d0[i*4+3]); }
vec4 load1(int i) { return vec4(d1[i*4], d1[i*4+1], d1[i*4+2], d1[i*4+3]); }
vec4 load2(int i) { return vec4(d2[i*4], d2[i*4+1], d2[i*4+2], d2[i*4+3]); }
vec4 load3(int i) { return vec4(d3[i*4], d3[i*4+1], d3[i*4+2], d3[i*4+3]); }
void store0(int i, vec4 c) { d0[i*4] = c.r; d0[i*4+1] = c.g; d0[i*4+2] = c.b; d0[i*4+3] = c.a; }
float luma709(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
