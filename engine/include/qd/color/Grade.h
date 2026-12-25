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
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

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

// The temperature and tint that make a linear colour grey, as near as the two can.
void balanceFor(Rgb colour, float& temperature, float& tint);

// The sixteen numbers the kernel takes (OpLumetriBasic).
void pack(const Basic& b, float p[16]);

// The kernel's parts, on the CPU.
Rgb basic(const float p[16], Rgb linear);
Rgb saturate(Rgb linear, float saturation, float vibrance);  // 1 and 0: as it was
// Tints for shadows, midtones and highlights (three times r, g, b in -100..100); keep: brightness does not change.
// lights: the three ranges lighter or darker, -100..100, each by up to a stop and a half.
Rgb balance(const float tints[9], bool keep, Rgb linear, const float lights[3] = nullptr);
float zones(float stops, float highlights, float shadows, float whites);  // stops from mid grey, in and out; -1..1
float tone(float linear, float contrast, float blacks);                   // -1..1

// ---- curves
// Points "x,y;x,y;..." from 0 to 1 on both axes. RGB curves read and write code values; the five colour curves are flat
// at 0.5 when nothing is changed.
struct CurvePoint { float x = 0, y = 0; };
std::vector<CurvePoint> curvePoints(std::string_view text);  // in x order, inside 0..1; nothing from a broken text
std::string curveText(const std::vector<CurvePoint>& points);
// A smooth line through the points that never passes above or below two neighbours (Fritsch-Carlson). wrap: hue, where
// the right edge is the left one. Without points: the diagonal, or 0.5 throughout when wrap or flat.
constexpr std::size_t kCurveSize = 1024, kCurveCount = 9;
void curveSamples(const std::vector<CurvePoint>& points, bool wrap, bool flat, float* out, std::size_t count = kCurveSize);
enum Curve { Master, Red, Green, Blue, HueSat, HueHue, HueLuma, LumaSat, SatSat };
// The kernel OpGradeCurves: kCurveCount tables one after the other. The colour curves read the colour as it comes out
// of the RGB curves, all from the same one.
Rgb curves(const float* tables, Rgb linear);

// ---- the look over the correction (OpCreative)
// Faded Film lifts black and lets white down, the way a print ages. The two tints push the dark and the light tones towards
// a place on a colour wheel (red at the top, then yellow, green, cyan, blue and magenta round to the left) and leave the
// brightness alone; the balance moves the tone where one gives way to the other.
struct Creative {
    float faded = 0, vibrance = 0, saturation = 100;  // 0..100, -100..100, 0..200
    float shadow[2] = {0, 0}, highlight[2] = {0, 0};  // -1..1 to the right and up
    float balance = 0;                                // -100..100
    bool rests() const;
};
void pack(const Creative& c, float p[16]);
Rgb creative(const float p[16], Rgb linear);
// A place on that wheel as how much each channel gets, -1..1.
Rgb wheel(float x, float y);

// ---- vignette (OpLensVignette)
// How many stops a point is changed by: nothing inside the midpoint, all of it past the feather. x, y in 0..1 of the frame.
struct Vignette { float amount = 0, midpoint = 50, roundness = 0, feather = 50; };  // stops -5..5, 0..100, -100..100, 0..100
void pack(const Vignette& v, float p[16]);
float vignette(const float p[16], float x, float y, float aspect);

// ---- one colour of the picture (OpHslSecondary)
struct Key {
    float hue = 0, hueRange = 180, hueSoft = 10;            // degrees; 180 either way is every hue
    float satLow = 0, satHigh = 100, satSoft = 10;          // percent
    float lumaLow = 0, lumaHigh = 100, lumaSoft = 10;
    bool invert = false;
};
void pack(const Key& k, int show, float p[16]);  // show: 0 the picture, 1 colour on grey, 2 colour on black, 3 the key itself, 4 the key as light
float key(const float p[16], Rgb linear);        // how much of a pixel is chosen, 0..1
// The correction: kSecondarySize numbers - the sixteen of Basic, then what balance takes (nine tints, keep, three lights).
constexpr std::size_t kSecondarySize = 29;
Rgb correct(const float* correction, Rgb linear);
Rgb secondary(const float p[16], const float* correction, Rgb linear);

// ---- Color Mode (OpColorMode)
// One grade in four places, each on what the one before made: the whole picture, its shadows, its highlights, and a
// range of brightness of the user's own. At rest each is exactly nothing.
struct ModePart {
    float temperature = 0, tint = 0;    // -100..100
    float balanceX = 0, balanceY = 0;   // -1..1: a push of the colour towards a point of the vectorscope; brightness stays
    float exposure = 0;                 // stops
    float contrast = 1, pivot = 0;      // 0..3 about a level; the level's distance from mid grey in code values
    float black = 0;                    // -1..1: the darkest tones up or down
    float saturation = 1;               // 0..3
    float low = 0, high = 1, soft = 0.1f;  // the fourth part's range, in code values
    bool rests() const;
};
constexpr std::size_t kModeParts = 4, kModeSize = 20;
void pack(const ModePart (&parts)[kModeParts], float* table);  // kModeParts * kModeSize numbers
Rgb mode(const float* table, Rgb linear);
// The push towards a point of the vectorscope (x to blue, y to red, as Cb and Cr lie) as gains of the three channels.
Rgb push(float x, float y);

// Up to eight colours of the picture, each moved on its own: more or less of it, another hue, lighter or darker (all
// -1..1; a hue moves by up to 60 degrees). As the points of the three hue curves.
struct Shift { float hue = 0, sat = 0, turn = 0, luma = 0; };
void shiftCurves(const std::vector<Shift>& shifts, std::vector<CurvePoint> (&out)[3]);
// The colours a picture is made of, strongest first, at least 25 degrees apart: where a panel offers to shift them.
std::vector<float> mainHues(const std::vector<Rgb>& pixels, std::size_t most = 6);

// What the wheels and the saturation take to make one picture look like another: the tones where the other has them, the
// tint of its shadows, midtones and highlights, and as much colour. As balance reads them, and a percentage.
struct Match { float tints[9] = {}, lights[3] = {}, saturation = 100; };
Match match(const std::vector<Rgb>& from, const std::vector<Rgb>& to);

// Settings that open a shot up: black and white at the ends of the range, the middle where it reads, neutrals neutral.
// pixels: linear Rec.709, opaque.
Basic autoTone(const std::vector<Rgb>& pixels);

}  // namespace qd::grade
