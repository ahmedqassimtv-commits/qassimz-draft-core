#pragma once
// The colour math of grading: what Temperature, Exposure, Contrast and the rest do to a pixel, in linear light with
// Rec.709 primaries. engine/shaders/pixel_ops.comp says the same in GLSL; the two are kept in step by a test.
//
// White balance  a chromatic adaptation (Bradford) between two whites on the black-body line. Temperature moves along
//                the line in mireds, where equal steps look equal; Tint moves across it in CIE 1960 uv.
// Exposure       stops: every channel times 2^stops.
// Tone zones     Highlights, Shadows and Whites are gains in stops chosen by how many stops a pixel is from mid grey.
//                All three channels take the same gain, so hue and saturation stay as they were.
// Contrast       a curve through black, mid grey and white, steeper at grey. The brightest and the darkest channel take
//                it and the middle one keeps its place between them, so hue stays.
// Saturation     distance from the pixel's own luminance, so brightness stays. Vibrance gives more to pale colours and
//                half as much to skin.
#include <array>

namespace qd::grade {

struct Rgb { float r = 0, g = 0, b = 0; };

struct Basic {
    float temperature = 0, tint = 0;  // -100..100, 0 as shot; warmer and more magenta upwards
    float exposure = 0;               // stops
    float contrast = 0, highlights = 0, shadows = 0, whites = 0, blacks = 0;  // -100..100
    float saturation = 100, vibrance = 0;  // 0..200 and -100..100
};

// CIE 1931 xy of a black body, 1667 to 25000 K.
std::array<double, 2> blackBody(double kelvin);
// The adaptation for a temperature and a tint, row by row, on linear Rec.709. White keeps its luminance, and the
// opposite settings are the exact inverse.
std::array<double, 9> whiteBalance(double temperature, double tint);

// The sixteen numbers the kernel takes (OpLumetriBasic).
void pack(const Basic& b, float p[16]);

// The kernel's parts, on the CPU.
Rgb basic(const float p[16], Rgb linear);
Rgb saturate(Rgb linear, float saturation, float vibrance);  // 1 and 0: as it was
// Tints for shadows, midtones and highlights (three times r, g, b in -100..100); keep: brightness does not change.
Rgb balance(const float tints[9], bool keep, Rgb linear);
float zones(float stops, float highlights, float shadows, float whites);  // stops from mid grey, in and out; -1..1
float tone(float linear, float contrast, float blacks);                   // -1..1

}  // namespace qd::grade
