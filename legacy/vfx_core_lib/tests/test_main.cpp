// Behavioural test suite for vfx_core_lib.
//
// Every check here asserts an observable result (a pixel value, a motion, a
// count that changes when the effect is broken), not just an output size or a
// container length: a size check passes for a black frame and for a correct
// one, which is how earlier revisions shipped broken effects.
//
// Build:  cmake -B build && cmake --build build && ctest --test-dir build

#include "vfx/vfx_core.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace vfx;

namespace {

int g_checks = 0;
int g_fails = 0;
const char* g_test = "";

void reportFail(const char* expr, int line, const std::string& detail) {
    ++g_fails;
    std::printf("    FAIL [%s] line %d: %s%s%s\n", g_test, line, expr,
                detail.empty() ? "" : "  -> ", detail.c_str());
}

void check(bool ok, const char* expr, int line) {
    ++g_checks;
    if (!ok) reportFail(expr, line, "");
}

void checkNear(double got, double want, double tol, const char* expr, int line) {
    ++g_checks;
    if (std::abs(got - want) > tol) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "got %.5f, want %.5f (tol %.5f)", got, want, tol);
        reportFail(expr, line, buf);
    }
}

#define CHECK(x) check((x), #x, __LINE__)
#define CHECK_NEAR(got, want, tol) checkNear((got), (want), (tol), #got " ~= " #want, __LINE__)

// Mean absolute difference between two same-sized images.
double meanAbsDiff(const ImageRGBAF& a, const ImageRGBAF& b) {
    if (a.width() != b.width() || a.height() != b.height()) return 1e9;
    double sum = 0.0;
    for (size_t i = 0; i < a.data().size(); ++i) {
        sum += std::abs(a.data()[i].r - b.data()[i].r) +
               std::abs(a.data()[i].g - b.data()[i].g) +
               std::abs(a.data()[i].b - b.data()[i].b);
    }
    return sum / (3.0 * static_cast<double>(a.data().size()));
}

// Intensity centroid along x, used to measure motion and stabilisation.
double centroidX(const ImageRGBAF& img) {
    double sum = 0.0, weight = 0.0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            double v = img.at(x, y).r;
            sum += x * v;
            weight += v;
        }
    }
    return weight > 1e-9 ? sum / weight : 0.0;
}

double meanAlpha(const ImageRGBAF& img) {
    double sum = 0.0;
    for (const auto& p : img.data()) sum += p.a;
    return sum / static_cast<double>(img.data().size());
}

ImageRGBAF solid(int w, int h, PixelF c) { return ImageRGBAF(w, h, c); }

// A grey frame with a bright square at (x0,y0) of the given size.
ImageRGBAF squareFrame(int w, int h, int x0, int y0, int size, PixelF bg = PixelF{0.05f, 0.05f, 0.05f, 1.0f}) {
    ImageRGBAF img(w, h, bg);
    for (int y = y0; y < y0 + size; ++y)
        for (int x = x0; x < x0 + size; ++x)
            if (x >= 0 && x < w && y >= 0 && y < h) img.at(x, y) = PixelF{0.95f, 0.95f, 0.95f, 1.0f};
    return img;
}

// ---------------------------------------------------------------- encode bridge
void testEncodeCallbackBridge() {
    g_test = "EncodeCallbackBridge";
    EventDispatcher dispatcher;
    EncodeCallbackBridge bridge(dispatcher);

    auto target = std::make_shared<EncodeSequenceTarget>();
    std::string finishedPath, errorMsg;
    bool cancelled = false;
    target->onEncodeFinished = [&](const std::string& p) { finishedPath = p; };
    target->onEncodeError = [&](const std::string& e) { errorMsg = e; };
    target->onEncodeCancelled = [&]() { cancelled = true; };

    dispatcher.dispatch(EncodeEvent{EncodeCallbackBridge::kEventEncodeFinished, target, "C:/out/render.mp4", ""});
    CHECK(finishedPath == "C:/out/render.mp4");
    CHECK(!cancelled);
    dispatcher.dispatch(EncodeEvent{EncodeCallbackBridge::kEventEncodeError, target, "", "Codec failure"});
    CHECK(errorMsg == "Codec failure");
    dispatcher.dispatch(EncodeEvent{EncodeCallbackBridge::kEventEncodeCancelled, target, "", ""});
    CHECK(cancelled);

    // A different event type must not reach the target's callbacks.
    finishedPath.clear();
    dispatcher.dispatch(EncodeEvent{"Sequence.onOtherThing", target, "should-not-arrive", ""});
    CHECK(finishedPath.empty());

    // Capture listeners run before bubble listeners, and removal takes effect.
    std::vector<int> order;
    auto captureId = dispatcher.addEventListener(
        EncodeCallbackBridge::kEventEncodeFinished, [&](const EncodeEvent&) { order.push_back(1); }, true);
    auto bubbleId = dispatcher.addEventListener(
        EncodeCallbackBridge::kEventEncodeFinished, [&](const EncodeEvent&) { order.push_back(2); }, false);
    dispatcher.dispatch(EncodeEvent{EncodeCallbackBridge::kEventEncodeFinished, target, "x", ""});
    CHECK(order.size() == 2 && order[0] == 1 && order[1] == 2);
    dispatcher.removeEventListener(bubbleId);
    order.clear();
    dispatcher.dispatch(EncodeEvent{EncodeCallbackBridge::kEventEncodeFinished, target, "x", ""});
    CHECK(order.size() == 1 && order[0] == 1);
    dispatcher.removeEventListener(captureId);

    // Destroying the bridge unsubscribes: the target stops being called.
    {
        EventDispatcher d2;
        auto t2 = std::make_shared<EncodeSequenceTarget>();
        int calls = 0;
        t2->onEncodeFinished = [&](const std::string&) { ++calls; };
        { EncodeCallbackBridge b2(d2);
          d2.dispatch(EncodeEvent{EncodeCallbackBridge::kEventEncodeFinished, t2, "a", ""}); }
        CHECK(calls == 1);
        d2.dispatch(EncodeEvent{EncodeCallbackBridge::kEventEncodeFinished, t2, "b", ""});
        CHECK(calls == 1);
    }
}

// ------------------------------------------------------------------ focus hunt
void testFocusHunting() {
    g_test = "FocusHunting";
    // Blur envelope: 0 at both ends, peak of 18px at frame 8 of the 18-frame baseline.
    const double fd = 1.0 / 30.0;
    CHECK_NEAR(FocusHuntingEffect::evaluateBlurEnvelope(0.0, 18.0 * fd, fd), 0.0, 1e-6);
    CHECK_NEAR(FocusHuntingEffect::evaluateBlurEnvelope(8.0 * fd, 18.0 * fd, fd), 18.0, 0.01);
    CHECK_NEAR(FocusHuntingEffect::evaluateBlurEnvelope(18.0 * fd, 18.0 * fd, fd), 0.0, 1e-6);
    CHECK(FocusHuntingEffect::evaluateBlurEnvelope(4.0 * fd, 18.0 * fd, fd) <
          FocusHuntingEffect::evaluateBlurEnvelope(8.0 * fd, 18.0 * fd, fd));

    // Ease: monotone, 0 at 0, 1 at 1, symmetric.
    CHECK_NEAR(FocusHuntingEffect::evaluateBezierEase(0.0, 80.0), 0.0, 1e-9);
    CHECK_NEAR(FocusHuntingEffect::evaluateBezierEase(1.0, 80.0), 1.0, 1e-9);
    CHECK_NEAR(FocusHuntingEffect::evaluateBezierEase(0.5, 80.0), 0.5, 1e-6);
    CHECK(FocusHuntingEffect::evaluateBezierEase(0.25, 80.0) <
          FocusHuntingEffect::evaluateBezierEase(0.75, 80.0));

    ZoomRackFocusParams params;
    CHECK_NEAR(FocusHuntingEffect::evaluateZoomRackFocus(0.0, params).scaleFactor, 1.0, 1e-9);
    CHECK_NEAR(FocusHuntingEffect::evaluateZoomRackFocus(1.0, params).scaleFactor, 2.0, 1e-6);
    CHECK(FocusHuntingEffect::evaluateZoomRackFocus(0.5, params).scaleFactor > 1.0);
    CHECK(FocusHuntingEffect::evaluateZoomRackFocus(0.5, params).scaleFactor < 2.0);

    // Blur must actually remove high-frequency detail: variance collapses.
    ImageRGBAF stripes(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) stripes.at(x, y) = PixelF{(x % 8 < 4) ? 1.0f : 0.0f, 0, 0, 1};
    auto variance = [](const ImageRGBAF& im) {
        double m = 0.0;
        for (const auto& p : im.data()) m += p.r;
        m /= static_cast<double>(im.data().size());
        double v = 0.0;
        for (const auto& p : im.data()) v += (p.r - m) * (p.r - m);
        return v / static_cast<double>(im.data().size());
    };
    FocusHuntingFrameState blurred;
    blurred.blurActive = true;
    blurred.blurRadius = 6.0;
    auto outBlur = FocusHuntingEffect::renderFrame(stripes, blurred, 4);
    CHECK(variance(stripes) > 0.2);
    CHECK(variance(outBlur) < 0.02);

    // Zoom must magnify: on a horizontal ramp a 2x zoom halves the slope.
    ImageRGBAF ramp(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) ramp.at(x, y) = PixelF{static_cast<float>(x) / 63.0f, 0, 0, 1};
    FocusHuntingFrameState zoomed;
    zoomed.scaleFactor = 2.0;
    auto outZoom = FocusHuntingEffect::renderFrame(ramp, zoomed, 4);
    // x -> (x - 31.5) * 0.5 + 31.5, normalised by 63.
    CHECK_NEAR(outZoom.at(16, 32).r, (16 - 31.5) * 0.5 / 63.0 + 0.5, 0.01);
    CHECK_NEAR(outZoom.at(48, 32).r, (48 - 31.5) * 0.5 / 63.0 + 0.5, 0.01);
    CHECK_NEAR(outZoom.at(48, 32).r - outZoom.at(16, 32).r, 32.0 * 0.5 / 63.0, 0.01);
}

// ---------------------------------------------------------------------- grain
void testAddGrain() {
    g_test = "AddGrain";
    ImageRGBAF flat(64, 64, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
    AddGrainParams p = AddGrainEffect::makePreset(FilmStockPreset::KodakVision3_500T);
    auto grained = AddGrainEffect::render(flat, p, 0.0);

    double mean = 0.0, var = 0.0;
    for (const auto& px : grained.data()) mean += px.r;
    mean /= static_cast<double>(grained.data().size());
    for (const auto& px : grained.data()) var += (px.r - mean) * (px.r - mean);
    double stddev = std::sqrt(var / static_cast<double>(grained.data().size()));
    CHECK(stddev > 0.01 && stddev < 0.25);          // grain exists, is not noise soup
    CHECK_NEAR(mean, 0.5, 0.02);                     // grain is zero-mean: tone preserved
    CHECK(grained.at(0, 0).a == 1.0f);               // alpha untouched

    // Deterministic per frame, different between frames.
    auto again = AddGrainEffect::render(flat, p, 0.0);
    auto next = AddGrainEffect::render(flat, p, 1.0);
    CHECK(meanAbsDiff(grained, again) == 0.0);
    CHECK(meanAbsDiff(grained, next) > 0.001);

    // Full mix with the original is the original.
    AddGrainParams mixed = p;
    mixed.blendWithOriginal = 1.0f;
    CHECK(meanAbsDiff(AddGrainEffect::render(flat, mixed, 0.0), flat) == 0.0);

    // Monochrome preset puts identical noise in all three channels; colour stock does not.
    auto mono = AddGrainEffect::render(flat, AddGrainEffect::makePreset(FilmStockPreset::KodakTriX_400), 0.0);
    double maxChannelSpread = 0.0;
    for (const auto& px : mono.data())
        maxChannelSpread = std::max(maxChannelSpread, static_cast<double>(std::abs(px.r - px.g)));
    CHECK(maxChannelSpread < 1e-6);
    double colourSpread = 0.0;
    for (const auto& px : grained.data())
        colourSpread = std::max(colourSpread, static_cast<double>(std::abs(px.r - px.g)));
    CHECK(colourSpread > 0.01);

    // Preview mode leaves everything outside the preview box untouched.
    AddGrainParams preview = p;
    preview.viewingMode = GrainViewingMode::Preview;
    preview.previewRegion.centerX = 0.25f;
    preview.previewRegion.centerY = 0.25f;
    preview.previewRegion.width = 16;
    preview.previewRegion.height = 16;
    preview.previewRegion.showBox = false;
    auto previewed = AddGrainEffect::render(flat, preview, 0.0);
    CHECK_NEAR(previewed.at(56, 56).r, 0.5, 1e-6);
    CHECK(std::abs(previewed.at(16, 16).r - 0.5) > 0.0);

    // Blending matte mode shows the tonal response, not the grain.
    AddGrainParams matte = p;
    matte.viewingMode = GrainViewingMode::BlendingMatte;
    auto matteImg = AddGrainEffect::render(flat, matte, 0.0);
    CHECK_NEAR(matteImg.at(32, 32).r, matteImg.at(3, 3).r, 1e-6);   // flat input, flat matte
    CHECK_NEAR(matteImg.at(32, 32).r, std::min(1.0f, p.midtonesWeight), 1e-5);  // mid grey -> midtone weight
}

// ---------------------------------------------------------------------- stereo
void testStereo3DGlasses() {
    g_test = "Stereo3DGlasses";
    ImageRGBAF left = solid(32, 32, PixelF{0.8f, 0.2f, 0.1f, 1.0f});
    ImageRGBAF right = solid(32, 32, PixelF{0.1f, 0.3f, 0.9f, 1.0f});
    const float leftLuma = luminance(left.at(0, 0));
    const float rightLuma = luminance(right.at(0, 0));

    Stereo3DParams p;
    p.viewMode = StereoViewMode::RedBlueLR;
    auto anaglyph = Stereo3DGlassesEffect::render(left, right, p);
    CHECK_NEAR(anaglyph.at(16, 16).r, leftLuma, 1e-5);    // left view -> red
    CHECK_NEAR(anaglyph.at(16, 16).b, rightLuma, 1e-5);   // right view -> blue
    CHECK(anaglyph.at(16, 16).g == 0.0f);

    p.swapLeftRight = true;
    auto swapped = Stereo3DGlassesEffect::render(left, right, p);
    CHECK_NEAR(swapped.at(16, 16).r, rightLuma, 1e-5);
    CHECK_NEAR(swapped.at(16, 16).b, leftLuma, 1e-5);

    p.swapLeftRight = false;
    p.viewMode = StereoViewMode::RedGreenLR;
    auto redGreen = Stereo3DGlassesEffect::render(left, right, p);
    CHECK_NEAR(redGreen.at(16, 16).r, leftLuma, 1e-5);
    CHECK_NEAR(redGreen.at(16, 16).g, rightLuma, 1e-5);
    CHECK(redGreen.at(16, 16).b == 0.0f);

    p.viewMode = StereoViewMode::Difference;
    auto diff = Stereo3DGlassesEffect::render(left, left, p);
    CHECK_NEAR(diff.at(16, 16).r + diff.at(16, 16).g + diff.at(16, 16).b, 0.0, 1e-6);
    auto diff2 = Stereo3DGlassesEffect::render(left, right, p);
    CHECK_NEAR(diff2.at(16, 16).r, std::abs(left.at(0, 0).r - right.at(0, 0).r), 1e-5);

    p.viewMode = StereoViewMode::StereoPairSideBySide;
    auto sbs = Stereo3DGlassesEffect::render(left, right, p);
    CHECK_NEAR(sbs.at(4, 16).r, left.at(0, 0).r, 0.02);    // left half shows the left view
    CHECK_NEAR(sbs.at(27, 16).b, right.at(0, 0).b, 0.02);  // right half shows the right view
    CHECK(sbs.at(4, 16).b < 0.2f);

    p.viewMode = StereoViewMode::BalancedColoredRedBlue;
    auto dubois = Stereo3DGlassesEffect::render(left, right, p);
    CHECK(dubois.at(16, 16).r > 0.1f && dubois.at(16, 16).b > 0.1f);
    CHECK(dubois.at(16, 16).g < dubois.at(16, 16).r);
}

// ------------------------------------------------------------- camera tracker
void testCameraTracker2D() {
    g_test = "CameraTracker2D";
    // A grid of 8x8 blocks on dark grey.
    ImageRGBAF frame(96, 96, PixelF{0.1f, 0.1f, 0.1f, 1.0f});
    for (int gy = 16; gy < 80; gy += 24)
        for (int gx = 16; gx < 80; gx += 24)
            for (int y = gy; y < gy + 8; ++y)
                for (int x = gx; x < gx + 8; ++x) frame.at(x, y) = PixelF{0.95f, 0.95f, 0.95f, 1.0f};

    auto features = CameraTracker3D::detectFeatures(frame, 60, 10);
    CHECK(features.size() >= 8);                     // corners of the grid are found
    for (const auto& f : features) {
        CHECK(f.score > 0.0);
        CHECK(f.pos.x > 4.0 && f.pos.x < 92.0);
    }

    // Lucas-Kanade must recover a known +2/+1 translation to sub-pixel accuracy.
    ImageRGBAF shifted(96, 96, PixelF{0.1f, 0.1f, 0.1f, 1.0f});
    for (int gy = 16; gy < 80; gy += 24)
        for (int gx = 16; gx < 80; gx += 24)
            for (int y = gy; y < gy + 8; ++y)
                for (int x = gx; x < gx + 8; ++x)
                    if (x + 2 < 96 && y + 1 < 96) shifted.at(x + 2, y + 1) = PixelF{0.95f, 0.95f, 0.95f, 1.0f};

    auto tracked = CameraTracker3D::trackFeaturesLK(frame, shifted, features, 5, 12);
    int valid = 0;
    double worstX = 0.0, worstY = 0.0;
    for (size_t i = 0; i < tracked.size(); ++i) {
        if (!tracked[i].valid) continue;
        ++valid;
        worstX = std::max(worstX, std::abs((tracked[i].pos.x - features[i].pos.x) - 2.0));
        worstY = std::max(worstY, std::abs((tracked[i].pos.y - features[i].pos.y) - 1.0));
    }
    CHECK(valid >= 8);
    CHECK(worstX < 0.25);
    CHECK(worstY < 0.25);

    // RANSAC must keep the consistent 20 correspondences and reject the 5 outliers.
    std::vector<Vec2> a, b;
    for (int i = 0; i < 20; ++i) {
        a.push_back(Vec2{static_cast<double>(i), static_cast<double>(i % 5)});
        b.push_back(Vec2{static_cast<double>(i) + 3.0, static_cast<double>(i % 5) - 1.0});
    }
    for (int i = 0; i < 5; ++i) {
        a.push_back(Vec2{static_cast<double>(i * 3), static_cast<double>(i)});
        b.push_back(Vec2{static_cast<double>(i * 3) + 30.0, static_cast<double>(i) + 20.0});
    }
    auto ransac = CameraTracker3D::ransacFilterMatches(a, b, 200, 1.0);
    CHECK(ransac.inlierCount == 20);
    CHECK(ransac.outlierCount == 5);
    int inlierTail = 0;
    for (size_t i = 20; i < ransac.inliers.size(); ++i) inlierTail += ransac.inliers[i] ? 1 : 0;
    CHECK(inlierTail == 0);

    // Geometry helpers.
    std::vector<Vec3> plane{{0, 0, 0}, {10, 0, 0}, {10, 0, 10}, {0, 0, 10}};
    auto fit = CameraTracker3D::fitGroundPlane(plane);
    CHECK(fit.valid);
    CHECK_NEAR(std::abs(fit.normal.y), 1.0, 1e-6);
    CameraPose pose;
    pose.position = Vec3{0, 0, -10};
    pose.focalLengthPx = 100.0;
    pose.cx = 50.0;
    pose.cy = 50.0;
    auto proj = CameraTracker3D::projectPoint(pose, Vec3{0, 0, 0});
    CHECK_NEAR(proj.x, 50.0, 1e-6);
    CHECK_NEAR(proj.y, 50.0, 1e-6);
    auto proj2 = CameraTracker3D::projectPoint(pose, Vec3{5, 0, 0});
    CHECK_NEAR(proj2.x, 100.0, 1e-6);
}

// A synthetic parallax shot with a known camera path: the solve has to recover
// each frame's rotation and the direction the camera travelled.
void testCameraTracker3DPose() {
    g_test = "CameraTracker3DPose";
    const int W = 240, H = 180;
    const double focal = 200.0;

    std::vector<Vec3> scene;
    for (int iy = -2; iy <= 2; ++iy)
        for (int ix = -3; ix <= 3; ++ix)
            for (int iz = 0; iz < 2; ++iz)
                scene.push_back(Vec3{ix * 0.9 + 0.13 * iz, iy * 0.7, 4.2 + iz * 2.4 + 0.13 * ix});

    const int nFrames = 8;
    std::vector<CameraPose> truth;
    std::vector<ImageRGBAF> frames;
    for (int i = 0; i < nFrames; ++i) {
        const double a = 0.8 * i * 3.14159265358979323846 / 180.0;
        CameraPose pose;
        pose.rotation.m[0][0] = std::cos(a);
        pose.rotation.m[0][2] = std::sin(a);
        pose.rotation.m[2][0] = -std::sin(a);
        pose.rotation.m[2][2] = std::cos(a);
        pose.position = Vec3{0.05 * i, 0.0, 0.0};
        pose.focalLengthPx = focal;
        pose.cx = W * 0.5;
        pose.cy = H * 0.5;
        pose.valid = true;
        truth.push_back(pose);

        ImageRGBAF img(W, H, PixelF{0, 0, 0, 1});
        for (const auto& X : scene) {
            const Vec2 p = CameraTracker3D::projectPoint(pose, X);
            for (int y = static_cast<int>(p.y) - 3; y <= static_cast<int>(p.y) + 3; ++y)
                for (int x = static_cast<int>(p.x) - 3; x <= static_cast<int>(p.x) + 3; ++x) {
                    if (x < 0 || y < 0 || x >= W || y >= H) continue;
                    const double dx = x - p.x, dy = y - p.y;
                    const float v = static_cast<float>(0.9 * std::exp(-(dx * dx + dy * dy) / (2.0 * 1.1 * 1.1)));
                    PixelF& px = img.at(x, y);
                    px.r = std::min(1.0f, px.r + v);
                    px.g = std::min(1.0f, px.g + v);
                    px.b = std::min(1.0f, px.b + v);
                }
        }
        frames.push_back(std::move(img));
    }

    Tracker3DParams params;
    params.focalLengthPx = focal;
    params.lkWindowRadius = 7;
    const TrackerSolveResult res = CameraTracker3D::solveSequence(frames, params);

    CHECK(res.success);
    CHECK(res.calibration == CalibrationSource::ExplicitFocalLength);
    CHECK(res.cameraPoses.size() == static_cast<size_t>(nFrames));
    CHECK(!res.trackPoints.empty());

    auto rotationErrorDeg = [](const Mat3& A, const Mat3& B) {
        double tr = 0.0;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) tr += A.m[r][c] * B.m[r][c];
        const double cosAngle = std::max(-1.0, std::min(1.0, (tr - 1.0) * 0.5));
        return std::acos(cosAngle) * 180.0 / 3.14159265358979323846;
    };
    double worstRotation = 0.0;
    for (int i = 0; i < nFrames; ++i)
        worstRotation = std::max(worstRotation,
                                 rotationErrorDeg(res.cameraPoses[i].rotation, truth[i].rotation));

    const Vec3 dEst{res.cameraPoses[nFrames - 1].position.x - res.cameraPoses[0].position.x,
                    res.cameraPoses[nFrames - 1].position.y - res.cameraPoses[0].position.y,
                    res.cameraPoses[nFrames - 1].position.z - res.cameraPoses[0].position.z};
    const Vec3 dTrue{truth[nFrames - 1].position.x - truth[0].position.x,
                     truth[nFrames - 1].position.y - truth[0].position.y,
                     truth[nFrames - 1].position.z - truth[0].position.z};
    const double nEst = std::sqrt(dEst.x * dEst.x + dEst.y * dEst.y + dEst.z * dEst.z);
    const double nTrue = std::sqrt(dTrue.x * dTrue.x + dTrue.y * dTrue.y + dTrue.z * dTrue.z);
    CHECK(nEst > 1e-6);
    const double cosDir = (dEst.x * dTrue.x + dEst.y * dTrue.y + dEst.z * dTrue.z) / (nEst * nTrue);
    const double dirErrorDeg =
        std::acos(std::max(-1.0, std::min(1.0, cosDir))) * 180.0 / 3.14159265358979323846;

    std::fprintf(stderr, "  [3DPose] worst rotation error %.3f deg, travel direction error %.3f deg, mean reprojection %.4f px\n",
                 worstRotation, dirErrorDeg, res.averageErrorPixels);
    CHECK(worstRotation < 3.0);
    CHECK(dirErrorDeg < 20.0);
    CHECK(res.averageErrorPixels < 1.5);

    // Without a focal length the solve must refuse instead of inventing one.
    const Tracker3DParams uncalibrated;
    const TrackerSolveResult refused = CameraTracker3D::solveSequence(frames, uncalibrated);
    CHECK(!refused.success);
    CHECK(refused.cameraPoses.empty());
    CHECK(refused.errorMessage.find("focal length") != std::string::npos);
}

void testCameraTrackerAsync() {
    g_test = "CameraTrackerAsync";
    std::vector<ImageRGBAF> frames;
    for (int f = 0; f < 4; ++f) {
        ImageRGBAF img(96, 96, PixelF{0.1f, 0.1f, 0.1f, 1.0f});
        for (int gy = 16; gy < 80; gy += 24)
            for (int gx = 16; gx < 80; gx += 24)
                for (int y = gy + f; y < gy + f + 8; ++y)
                    for (int x = gx + f * 2; x < gx + f * 2 + 8; ++x)
                        if (x < 96 && y < 96) img.at(x, y) = PixelF{0.95f, 0.95f, 0.95f, 1.0f};
        frames.push_back(std::move(img));
    }

    Tracker3DParams asyncParams;
    asyncParams.focalLengthPx = 100.0;   // a calibration must be supplied, never guessed
    AsyncTrackerJobManager mgr;
    auto id = mgr.createJob(frames, asyncParams);
    TrackingJobStatus st;
    for (int i = 0; i < 500; ++i) {
        st = mgr.getJobStatus(id);
        if (st.state == TrackingJobState::Completed || st.state == TrackingJobState::Failed ||
            st.state == TrackingJobState::Cancelled) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(st.state == TrackingJobState::Completed);

    TrackerSolveResult res;
    CHECK(mgr.getJobResult(id, res));
    CHECK(res.success);
    CHECK(res.cameraPoses.size() == frames.size());
    for (const auto& p : res.cameraPoses) CHECK(p.valid);
    CHECK(res.calibration == CalibrationSource::ExplicitFocalLength);
    CHECK_NEAR(res.focalLengthPx, 100.0, 1e-9);
    // These frames are a 2D shift of the pattern, which a rotation model only
    // explains approximately, so the residual is small but not sub-pixel.
    CHECK(res.averageErrorPixels < 5.0);
    // A pure pan must be classified and solved as a rotation: position stays put.
    CHECK(res.methodUsed == SolveMethod::TripodPan);
    for (const auto& p : res.cameraPoses) CHECK_NEAR(p.position.x, 0.0, 1e-9);
    // A rotation carries no depth, so no 3D points are invented for it.
    CHECK(res.trackPoints.empty());
    bool explainedDepth = false;
    for (const auto& note : res.assumptions)
        if (note.find("depth") != std::string::npos) explainedDepth = true;
    CHECK(explainedDepth);

    // Cancel path and unknown ids.
    auto id2 = mgr.createJob(frames, asyncParams);
    CHECK(mgr.cancelJob(id2));
    TrackerSolveResult unused;
    CHECK(!mgr.getJobResult(9999, unused));
    CHECK(mgr.getJobStatus(9999).state == TrackingJobState::Failed);
}

// -------------------------------------------------- core CPU effects + GPU API
void testCoreEffects() {
    g_test = "CoreEffects";
    ImageRGBAF src = GenerateTransitions::fourColorGradient(
        64, 64, PixelF{1, 0, 0, 1}, PixelF{0, 1, 0, 1}, PixelF{0, 0, 1, 1}, PixelF{1, 1, 1, 1});

    auto inv = ColorCorrection::invert(src);
    CHECK_NEAR(inv.at(0, 0).r, 0.0, 1e-4);
    CHECK_NEAR(inv.at(0, 0).g, 1.0, 1e-4);

    // Gaussian blur must lower local contrast; a flat frame must stay flat.
    auto flat = solid(64, 64, PixelF{0.3f, 0.3f, 0.3f, 1.0f});
    CHECK(meanAbsDiff(BlurSharpen::gaussianBlur(flat, 3.0f, 3.0f), flat) < 1e-6);
    auto checkerBig = GenerateTransitions::checkerboard(64, 64, 8);
    auto gb = BlurSharpen::gaussianBlur(checkerBig, 3.0f, 3.0f);
    CHECK(meanAbsDiff(gb, checkerBig) > 0.01);
    CHECK(meanAbsDiff(BlurSharpen::fastBoxBlur(checkerBig, 4.0f, 3), checkerBig) > 0.01);
    // Blurring a checkerboard pulls edge pixels toward the average of both colours.
    CHECK(std::abs(gb.at(4, 4).r - checkerBig.at(4, 4).r) > 0.1);

    // Glow spreads energy out of the bright core.
    auto spot = squareFrame(64, 64, 28, 28, 8, PixelF{0, 0, 0, 1});
    auto glow = Stylize::glow(spot, GlowParams{});
    CHECK(glow.at(20, 32).r > 0.01f);
    CHECK(glow.at(32, 32).r >= spot.at(32, 32).r);
    CHECK(glow.at(2, 2).r < 0.01f);

    // Posterize collapses a ramp onto the requested number of levels.
    auto ramp = GenerateTransitions::gradientRamp(64, 1, 0, 0, PixelF{0, 0, 0, 1}, 1, 0, PixelF{1, 1, 1, 1});
    auto post = Stylize::posterize(ramp, 4);
    CHECK_NEAR(post.at(15, 0).r, post.at(25, 0).r, 1e-6);          // same quantisation step
    CHECK(std::abs(post.at(10, 0).r - post.at(50, 0).r) > 0.5);    // different steps

    // Wave warp must move content (it samples off-grid).
    auto wrp = Distort::waveWarp(src, WaveWarpParams{});
    CHECK(meanAbsDiff(wrp, src) > 0.002);

    // Linear wipe: alpha ramps across the frame and is monotone.
    auto lw = GenerateTransitions::linearWipe(src, 0.5f, 0.0f, 2.0f);
    CHECK(lw.at(0, 32).a < 0.1f);
    CHECK(lw.at(63, 32).a > 0.9f);
    CHECK(lw.at(20, 32).a <= lw.at(40, 32).a);
    auto lwFull = GenerateTransitions::linearWipe(src, 1.0f, 0.0f, 0.0f);
    CHECK(lwFull.at(63, 32).a > 0.99f);
    auto lwNone = GenerateTransitions::linearWipe(src, 0.0f, 0.0f, 0.0f);
    CHECK_NEAR(lwNone.at(0, 32).a, 1.0, 1e-6);        // completion 0 reveals everything
    auto lwDone = GenerateTransitions::linearWipe(src, 1.0f, 0.0f, 0.0f);
    CHECK(lwDone.at(0, 32).a < 0.01f);

    // Chroma key: green screen goes transparent, the subject stays.
    auto keyedGreen = Keying::chromaKey(solid(16, 16, PixelF{0.05f, 0.95f, 0.05f, 1.0f}), ChromaKeyParams{});
    CHECK(keyedGreen.at(8, 8).a < 0.05f);
    auto keyedRed = Keying::chromaKey(solid(16, 16, PixelF{0.9f, 0.2f, 0.2f, 1.0f}), ChromaKeyParams{});
    CHECK(keyedRed.at(8, 8).a > 0.95f);

    // Transition generators produce the pattern they name.
    auto checker = GenerateTransitions::checkerboard(8, 8, 4);
    CHECK(checker.at(0, 0).r != checker.at(4, 0).r);
    auto noise = GenerateTransitions::fractalNoise(32, 32, 8.0f, 4, 0.5f, 42);
    double nmin = 1.0, nmax = 0.0;
    for (const auto& p : noise.data()) { nmin = std::min(nmin, (double)p.r); nmax = std::max(nmax, (double)p.r); }
    CHECK(nmin < 0.3 && nmax > 0.7);
}

void testGpuPipeline() {
    g_test = "GpuPipeline";
    gpu::GpuContext ctx(gpu::GpuBackend::Auto);
    // Honest reporting: no kernel in this library runs on a GPU, whatever is detected.
    CHECK(ctx.activeBackend() == gpu::GpuBackend::CpuFallback);
    CHECK(!ctx.deviceInfo().deviceName.empty());
    CHECK(ctx.initialize(gpu::GpuBackend::CUDA));
    CHECK(ctx.activeBackend() == gpu::GpuBackend::CpuFallback);

    gpu::GpuEffectsPipeline pipe(ctx);
    ImageRGBAF src = GenerateTransitions::fourColorGradient(
        64, 64, PixelF{1, 0, 0, 1}, PixelF{0, 1, 0, 1}, PixelF{0, 0, 1, 1}, PixelF{1, 1, 1, 1});
    gpu::GpuTexture2D inTex, outTex;
    inTex.uploadFrom(src);

    // Identity homography is a byte-for-byte no-op.
    gpu::StabilizerWarpGpuParams swParams;
    pipe.runStabilizerWarp(inTex, outTex, swParams);
    CHECK(meanAbsDiff(outTex.downloadToHost(), src) == 0.0);

    // A -4px x translation in the inverse map moves content 4px right.
    gpu::StabilizerWarpGpuParams shift;
    shift.invHomography = {1, 0, -4, 0, 1, 0, 0, 0, 1};
    ImageRGBAF edge(32, 8, PixelF{0, 0, 0, 1});
    for (int y = 0; y < 8; ++y)
        for (int x = 8; x < 32; ++x) edge.at(x, y) = PixelF{1, 1, 1, 1};
    inTex.uploadFrom(edge);
    pipe.runStabilizerWarp(inTex, outTex, shift);
    auto warped = outTex.downloadToHost();
    CHECK(warped.at(11, 4).r < 0.5f);
    CHECK(warped.at(12, 4).r > 0.5f);

    // Ultra key removes a green screen and keeps the alpha of a subject.
    inTex.uploadFrom(solid(32, 32, PixelF{0.05f, 0.95f, 0.05f, 1.0f}));
    pipe.runUltraKey(inTex, outTex, gpu::UltraKeyGpuParams{});
    CHECK(outTex.downloadToHost().at(16, 16).a < 0.05f);
    inTex.uploadFrom(solid(32, 32, PixelF{0.9f, 0.2f, 0.2f, 1.0f}));
    pipe.runUltraKey(inTex, outTex, gpu::UltraKeyGpuParams{});
    CHECK(outTex.downloadToHost().at(16, 16).a > 0.95f);
    // Alpha view mode shows the matte in RGB.
    gpu::UltraKeyGpuParams alphaView;
    alphaView.viewMode = gpu::UltraKeyViewMode::AlphaChannel;
    inTex.uploadFrom(solid(32, 32, PixelF{0.05f, 0.95f, 0.05f, 1.0f}));
    pipe.runUltraKey(inTex, outTex, alphaView);
    CHECK(outTex.downloadToHost().at(16, 16).r < 0.05f);

    // Tone map: full desaturation must leave every pixel neutral.
    inTex.uploadFrom(src);
    gpu::ColorWheelsToneMapParams cwParams;
    cwParams.saturation = 0.0f;
    cwParams.toneMap = gpu::ToneMapMode::None;
    pipe.runColorWheelsToneMap(inTex, outTex, cwParams);
    auto neutral = outTex.downloadToHost();
    double maxSpread = 0.0;
    for (const auto& p : neutral.data())
        maxSpread = std::max(maxSpread, (double)std::max({p.r, p.g, p.b}) - std::min({p.r, p.g, p.b}));
    CHECK(maxSpread < 1e-6);
    // Gain of 2 brightens.
    gpu::ColorWheelsToneMapParams gain;
    gain.toneMap = gpu::ToneMapMode::None;
    gain.gainR = gain.gainG = gain.gainB = 2.0f;
    pipe.runColorWheelsToneMap(inTex, outTex, gain);
    CHECK(outTex.downloadToHost().at(8, 8).r > src.at(8, 8).r);

    // VR sphere: zero rotation is an exact identity, and a rotation round-trips.
    inTex.uploadFrom(src);
    gpu::VRRotateSphereParams none{0.0f, 0.0f, 0.0f};
    pipe.runVRRotateSphere(inTex, outTex, none);
    CHECK(meanAbsDiff(outTex.downloadToHost(), src) < 1e-6);
    gpu::VRRotateSphereParams yaw45{45.0f, 0.0f, 0.0f};
    pipe.runVRRotateSphere(inTex, outTex, yaw45);
    CHECK(meanAbsDiff(outTex.downloadToHost(), src) > 0.01);
    gpu::GpuTexture2D midTex;
    pipe.runVRRotateSphere(inTex, midTex, yaw45);
    gpu::VRRotateSphereParams back{-45.0f, 0.0f, 0.0f};
    pipe.runVRRotateSphere(midTex, outTex, back);
    CHECK(meanAbsDiff(outTex.downloadToHost(), src) < 0.05);
}

void testGpuBackend() {
    g_test = "GpuBackend";

    // DirectX 12 asked for by name. The context must either hold a real D3D12 device or
    // say that the CPU runs the work; it may never name a device it does not hold.
    gpu::GpuContext d3d(gpu::GpuBackend::DirectX12);
    const gpu::GpuDeviceInfo& info = d3d.deviceInfo();
#ifdef VFX_ENABLE_D3D12
    CHECK(info.deviceName.rfind("DirectX 12:", 0) == 0); // names the adapter it found
    CHECK(info.dedicatedVramBytes > 0);
#else
    CHECK(info.deviceName.rfind("DirectX 12:", 0) != 0); // compiled out: no such claim
    CHECK(info.dedicatedVramBytes == 0);
#endif
    CHECK(d3d.activeBackend() == gpu::GpuBackend::CpuFallback);
    CHECK(info.deviceName.find("CPU") != std::string::npos); // the name says what runs

    // dispatch2D must visit every pixel exactly once on the threaded path. A row split
    // that drops or repeats a row shows up here as a missed or a doubled pixel, which a
    // "returns true" check would pass.
    {
        const int w = 64, h = 40;
        std::vector<int> hits(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
        const bool ok = d3d.dispatch2D("coverage", w, h, {}, [&](int x, int y) {
            if (x >= 0 && x < w && y >= 0 && y < h)
                hits[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]++;
        });
        CHECK(ok);
        int missed = 0, doubled = 0;
        for (int c : hits) {
            if (c == 0) ++missed;
            else if (c > 1) ++doubled;
        }
        CHECK(missed == 0);
        CHECK(doubled == 0);
    }
    // The short-frame path (height < 32, single threaded) is exhaustive too.
    {
        const int w = 7, h = 5;
        std::vector<int> hits(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
        CHECK(d3d.dispatch2D("short", w, h, {}, [&](int x, int y) {
            hits[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]++;
        }));
        int bad = 0;
        for (int c : hits)
            if (c != 1) ++bad;
        CHECK(bad == 0);
    }
    // A dispatch with nothing to run, or no pixels, is refused instead of reported done.
    CHECK(!d3d.dispatch2D("nofn", 16, 16, {}, nullptr));
    CHECK(!d3d.dispatch2D("nopixels", 0, 16, {}, [](int, int) {}));
    CHECK(!d3d.dispatch2D("negative", 16, -1, {}, [](int, int) {}));

    // A texture keeps only the staging mirror this build writes: a handle left over from
    // an earlier upload must not survive the next one.
    gpu::GpuTexture2D tex(4, 4);
    int fakeResource = 0;
    tex.setNativeResource(&fakeResource);
    tex.uploadFrom(solid(4, 4, PixelF{1.0f, 0.0f, 0.0f, 1.0f}));
    CHECK(tex.nativeResource() == nullptr);
    CHECK_NEAR(tex.downloadToHost().at(2, 2).r, 1.0, 1e-6);

    // Asking for a backend that is not compiled in still leaves a context that works.
    CHECK(d3d.initialize(gpu::GpuBackend::CUDA));
    CHECK(d3d.initialize(gpu::GpuBackend::OpenCL));
    CHECK(d3d.activeBackend() == gpu::GpuBackend::CpuFallback);
    gpu::GpuEffectsPipeline pipe(d3d);
    gpu::GpuTexture2D inTex, outTex;
    inTex.uploadFrom(solid(8, 8, PixelF{0.25f, 0.5f, 0.75f, 1.0f}));
    pipe.runStabilizerWarp(inTex, outTex, gpu::StabilizerWarpGpuParams{});
    CHECK(meanAbsDiff(outTex.downloadToHost(), inTex.downloadToHost()) == 0.0);
}

// ------------------------------------- compositor / keyframes / MFR / color
void testCompositor() {
    g_test = "Compositor";
    CompLayer bg{"BG", solid(64, 64, PixelF{0.2f, 0.2f, 0.8f, 1.0f}), {}, BlendMode::Normal, {}, -1, true};
    CompLayer fg{"FG", solid(64, 64, PixelF{0.9f, 0.1f, 0.1f, 1.0f}), {}, BlendMode::Add, {}, -1, true};
    fg.masks.push_back(LayerMask{MaskShapeType::Ellipse, MaskOp::Add, 0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 1.0f, false});

    ImageRGBAF comp = Compositor::renderComposition(64, 64, {bg, fg});
    CHECK(comp.at(32, 32).r > 0.95f);   // mask centre: red added to the background
    CHECK(comp.at(2, 2).r < 0.3f);      // outside the ellipse: background only
    CHECK(comp.at(2, 2).b > 0.7f);

    // Subtract removes the masked area instead of adding it.
    CompLayer cut{"CUT", solid(64, 64, PixelF{1, 1, 1, 1}), {}, BlendMode::Normal, {}, -1, true};
    cut.masks.push_back(LayerMask{MaskShapeType::Rectangle, MaskOp::Subtract, 0.5f, 0.5f, 1.0f, 1.0f, 0.0f, 1.0f, false});
    ImageRGBAF cutComp = Compositor::renderComposition(64, 64, {bg, cut});
    CHECK_NEAR(cutComp.at(32, 32).r, 0.2, 1e-5);

    // Layer opacity scales the result.
    CompLayer half{"HALF", solid(64, 64, PixelF{1, 1, 1, 1}), {}, BlendMode::Normal, {}, -1, true};
    half.transform.opacity = 0.5f;
    ImageRGBAF halfComp = Compositor::renderComposition(64, 64, {bg, half});
    CHECK_NEAR(halfComp.at(32, 32).r, 0.2 * 0.5 + 1.0 * 0.5, 1e-5);

    // Disabled layers and zero alpha contribute nothing.
    CompLayer off{"OFF", solid(64, 64, PixelF{1, 0, 1, 1}), {}, BlendMode::Normal, {}, -1, true};
    off.enabled = false;
    CHECK(meanAbsDiff(Compositor::renderComposition(64, 64, {bg, off}), Compositor::renderComposition(64, 64, {bg})) == 0.0);

    // A child layer inherits its parent's offset: moving the parent moves the child.
    CompLayer parent{"P", solid(64, 64, PixelF{0, 0, 0, 0}), {}, BlendMode::Normal, {}, -1, true};
    CompLayer child{"C", solid(16, 16, PixelF{1, 1, 1, 1}), {}, BlendMode::Normal, {}, 0, true};
    child.transform.posX = 0.25f;
    ImageRGBAF parented = Compositor::renderComposition(64, 64, {parent, child}, PixelF{0, 0, 0, 1});
    parent.transform.posX = 0.75f;
    ImageRGBAF parentedMoved = Compositor::renderComposition(64, 64, {parent, child}, PixelF{0, 0, 0, 1});
    CHECK(centroidX(parented) < 20.0);
    CHECK_NEAR(centroidX(parentedMoved) - centroidX(parented), 0.25 * 64.0, 1.0);

    // Blend modes are the ones they claim to be.
    PixelF dst{0.5f, 0.5f, 0.5f, 1.0f};
    PixelF src{0.25f, 0.25f, 0.25f, 1.0f};
    CHECK_NEAR(Compositor::blendPixels(dst, src, BlendMode::Multiply).r, 0.125, 1e-6);
    CHECK_NEAR(Compositor::blendPixels(dst, src, BlendMode::Screen).r, 0.625, 1e-6);
    CHECK_NEAR(Compositor::blendPixels(dst, src, BlendMode::Darken).r, 0.25, 1e-6);
    CHECK_NEAR(Compositor::blendPixels(dst, src, BlendMode::Lighten).r, 0.5, 1e-6);
    CHECK_NEAR(Compositor::blendPixels(dst, src, BlendMode::Difference).r, 0.25, 1e-6);
    CHECK_NEAR(Compositor::blendPixels(dst, src, BlendMode::Normal).r, 0.25, 1e-6);
    PixelF transparent{1, 1, 1, 0};
    CHECK_NEAR(Compositor::blendPixels(dst, transparent, BlendMode::Normal).r, 0.5, 1e-6);
}

void testKeyframeEngine() {
    g_test = "KeyframeEngine";
    AnimatedProperty lin;
    lin.addKey(PropertyKey{0.0, 0.0, InterpType::Linear});
    lin.addKey(PropertyKey{1.0, 100.0, InterpType::Linear});
    CHECK_NEAR(lin.evaluate(0.5), 50.0, 1e-9);
    CHECK_NEAR(lin.evaluate(-1.0), 0.0, 1e-9);    // clamped before the first key
    CHECK_NEAR(lin.evaluate(2.0), 100.0, 1e-9);   // clamped after the last key
    CHECK_NEAR(lin.velocity(0.5), 100.0, 1.0);

    AnimatedProperty hold;
    hold.addKey(PropertyKey{0.0, 10.0, InterpType::Hold});
    hold.addKey(PropertyKey{1.0, 20.0, InterpType::Hold});
    CHECK_NEAR(hold.evaluate(0.5), 10.0, 1e-9);

    AnimatedProperty bez;
    bez.addKey(PropertyKey{0.0, 0.0, InterpType::Bezier, 80.0, 80.0});
    bez.addKey(PropertyKey{1.0, 100.0, InterpType::Bezier, 80.0, 80.0});
    CHECK_NEAR(bez.evaluate(0.5), 50.0, 1.0);
    CHECK(bez.evaluate(0.1) < 10.0);              // eased in, slower than linear at the start
    CHECK(bez.evaluate(0.9) > 90.0);              // eased out

    // Loop modes.
    CHECK_NEAR(lin.evaluate(1.25, LoopMode::Cycle), 25.0, 1e-6);
    CHECK_NEAR(lin.evaluate(1.25, LoopMode::PingPong), 75.0, 1e-6);
    CHECK_NEAR(lin.evaluate(2.5, LoopMode::PingPong), 50.0, 1e-6);
    CHECK(lin.evaluate(1.5, LoopMode::Continue) > 100.0);

    // Expressions.
    CHECK(Expressions::wiggle(0.0, 0.3, 1.0, 1.0) == Expressions::wiggle(0.0, 0.3, 1.0, 1.0));
    CHECK(Expressions::wiggle(0.0, 0.3, 1.0, 1.0) != Expressions::wiggle(0.0, 0.3, 1.0, 2.0));
    CHECK_NEAR(Expressions::linearRemap(0.25, 0.0, 1.0, 0.0, 10.0), 2.5, 1e-9);
    CHECK(Expressions::easeRemap(0.25, 0.0, 1.0, 0.0, 10.0) < 2.5);
}

void testMultiFrameRenderer() {
    g_test = "MultiFrameRenderer";
    MultiFrameRenderer mfr(4, 8);
    int calls = 0;
    std::atomic<int> maxProgress{0};
    auto seq = mfr.renderRange(0, 7,
        [&](int idx) { ++calls; return ImageRGBAF(4, 4, PixelF{idx / 10.0f, 0.0f, 0.0f, 1.0f}); },
        [&](int completed, int) { maxProgress.store(std::max(maxProgress.load(), completed)); });
    CHECK(seq.size() == 8);
    CHECK(calls == 8);
    CHECK(maxProgress.load() == 8);
    CHECK(mfr.cache().size() == 8);
    // Frames come back in order, carrying their own content.
    for (int i = 0; i < 8; ++i) CHECK_NEAR(seq[i].at(0, 0).r, i / 10.0, 1e-6);

    // A second pass is served from the cache: no extra render calls.
    auto seq2 = mfr.renderRange(0, 7, [&](int idx) { ++calls; return ImageRGBAF(4, 4, PixelF{9.0f, 0, 0, 1}); });
    CHECK(calls == 8);
    CHECK_NEAR(seq2[3].at(0, 0).r, 0.3, 1e-6);

    // Cancellation stops early instead of rendering the whole range.
    std::atomic<bool> cancel{true};
    int cancelledCalls = 0;
    auto cancelled = mfr.renderRange(100, 199,
        [&](int) { ++cancelledCalls; return ImageRGBAF(2, 2, PixelF{0, 0, 0, 1}); }, nullptr, &cancel);
    CHECK(cancelledCalls == 0);
    CHECK(cancelled.size() == 100);

    // An empty range is handled.
    CHECK(mfr.renderRange(5, 4, [](int) { return ImageRGBAF(2, 2, PixelF{}); }).empty());
}

void testColorManagement() {
    g_test = "ColorManagement";
    ImageRGBAF srgb(8, 8, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
    auto lin = ColorManagement::convertColorSpace(srgb, ColorSpace::sRGB, ColorSpace::Linear);
    CHECK(lin.at(0, 0).r < 0.3f);                 // 0.5 sRGB is ~0.21 linear
    CHECK_NEAR(lin.at(0, 0).r, 0.2140, 0.002);
    auto back = ColorManagement::convertColorSpace(lin, ColorSpace::Linear, ColorSpace::sRGB);
    CHECK_NEAR(back.at(0, 0).r, 0.5, 1e-3);
    // Linear is a no-op; PQ and HLG round-trip.
    CHECK_NEAR(ColorManagement::convertColorSpace(srgb, ColorSpace::Linear, ColorSpace::Linear).at(0, 0).r, 0.5, 1e-6);
    for (ColorSpace cs : {ColorSpace::PQ_ST2084, ColorSpace::HLG, ColorSpace::ACEScg}) {
        auto there = ColorManagement::convertColorSpace(srgb, ColorSpace::sRGB, cs);
        auto home = ColorManagement::convertColorSpace(there, cs, ColorSpace::sRGB);
        CHECK_NEAR(home.at(0, 0).r, 0.5, 2e-3);
    }

    // .cube: a 2^3 identity LUT must return the input colour.
    std::string cube = "TITLE \"identity\"\nLUT_3D_SIZE 2\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n";
    for (int b = 0; b < 2; ++b)
        for (int g = 0; g < 2; ++g)
            for (int r = 0; r < 2; ++r) {
                char line[32];
                std::snprintf(line, sizeof(line), "%d %d %d\n", r, g, b);
                cube += line;
            }
    CubeLut3D lut;
    CHECK(lut.loadFromString(cube));
    CHECK(lut.gridSize() == 2);
    auto px = lut.sampleTrilinear(PixelF{0.25f, 0.75f, 0.5f, 1.0f});
    CHECK_NEAR(px.r, 0.25, 1e-5);
    CHECK_NEAR(px.g, 0.75, 1e-5);
    CHECK_NEAR(px.b, 0.5, 1e-5);
    CHECK(!lut.loadFromString("LUT_3D_SIZE 2\n0 0 0\n"));   // truncated table is invalid
}

// ------------------------------------------------------------- rotoscope
void testRotoscope() {
    g_test = "Rotoscope";
    ImageRGBAF scene = solid(64, 64, PixelF{0.1f, 0.6f, 0.1f, 1.0f});
    for (int y = 20; y < 44; ++y)
        for (int x = 20; x < 44; ++x) scene.at(x, y) = PixelF{0.9f, 0.15f, 0.15f, 1.0f};

    std::vector<RotoStrokePoint> strokes = {
        {32, 32, 6, RotoStrokeType::Foreground},
        {5, 5, 5, RotoStrokeType::Background},
        {58, 58, 5, RotoStrokeType::Background}};
    ImageRGBAF matte = RotoscopeEngine::segmentFromStrokes(scene, strokes);
    CHECK(matte.at(32, 32).a > 0.8f);      // painted foreground
    CHECK(matte.at(4, 4).a < 0.2f);        // painted background
    CHECK(matte.at(34, 34).a > 0.5f);      // the rest of the object is picked up by the colour model
    CHECK(matte.at(2, 60).a < 0.2f);       // untouched background stays out

    ImageRGBAF applied = RotoscopeEngine::applyMatte(scene, matte, 0.4f);
    CHECK(applied.at(32, 32).a > 0.8f);
    CHECK(applied.at(4, 4).a < 0.2f);
    CHECK_NEAR(applied.at(32, 32).r, scene.at(32, 32).r, 0.2);

    // The object moved right by 4px; the propagated matte must follow it.
    ImageRGBAF next = solid(64, 64, PixelF{0.1f, 0.6f, 0.1f, 1.0f});
    for (int y = 20; y < 44; ++y)
        for (int x = 24; x < 48; ++x) next.at(x, y) = PixelF{0.9f, 0.15f, 0.15f, 1.0f};
    ImageRGBAF propagated = RotoscopeEngine::propagateMask(scene, next, matte);
    CHECK(propagated.at(46, 32).a > 0.35f);   // new object area is picked up
    CHECK(propagated.at(4, 4).a < 0.2f);      // background stays out
}

// ---------------------------------------------------------- planar tracker
void testPlanarTracker() {
    g_test = "PlanarTracker";
    std::array<Vec2, 4> srcPts{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
    std::array<Vec2, 4> dstPts{{{10, 10}, {20, 10}, {20, 20}, {10, 20}}};
    std::array<double, 9> H{};
    CHECK(PlanarTracker::computeHomography4Pt(srcPts, dstPts, H));
    Vec2 mid = PlanarTracker::applyHomography(H, Vec2{0.5, 0.5});
    CHECK_NEAR(mid.x, 15.0, 1e-9);
    CHECK_NEAR(mid.y, 15.0, 1e-9);
    Vec2 corner = PlanarTracker::applyHomography(H, Vec2{1.0, 0.0});
    CHECK_NEAR(corner.x, 20.0, 1e-9);

    // Degenerate (collinear) input must be rejected, not silently accepted.
    std::array<Vec2, 4> line{{{0, 0}, {1, 1}, {2, 2}, {3, 3}}};
    std::array<double, 9> bad{};
    CHECK(!PlanarTracker::computeHomography4Pt(line, dstPts, bad));

    // Corner pin paints the quad and leaves everything else alone.
    ImageRGBAF base = solid(64, 64, PixelF{0.2f, 0.2f, 0.2f, 1.0f});
    ImageRGBAF insert = solid(16, 16, PixelF{1.0f, 1.0f, 0.0f, 1.0f});
    Quad2D quad{{16, 16}, {48, 16}, {48, 48}, {16, 48}};
    ImageRGBAF pinned = PlanarTracker::renderCornerPin(base, insert, quad);
    CHECK(pinned.at(32, 32).r > 0.9f && pinned.at(32, 32).g > 0.9f);
    CHECK_NEAR(pinned.at(4, 4).r, 0.2, 1e-5);
    CHECK_NEAR(pinned.at(60, 60).r, 0.2, 1e-5);

    // Tracking a static sequence keeps the quad where it is.
    std::vector<ImageRGBAF> frames{base, base, base};
    auto quads = PlanarTracker::trackPlanarQuad(frames, quad);
    CHECK(quads.size() == 3);
    CHECK_NEAR(quads.back().tl.x, 16.0, 1.0);

    // A planar surface that rotates and scales in the plane is a homography,
    // not a shift. Warp a textured frame with a known rotate+scale about the
    // quad centre and check the tracker recovers the true corner positions.
    {
        ImageRGBAF tex(96, 96, PixelF{0.05f, 0.05f, 0.05f, 1.0f});
        for (int y = 8; y < 88; y += 12)
            for (int x = 8; x < 88; x += 12) {
                const float v = 0.35f + 0.05f * static_cast<float>((x / 12 + y / 12) % 5);
                for (int dy = 0; dy < 7; ++dy)
                    for (int dx = 0; dx < 7; ++dx)
                        tex.at(x + dx, y + dy) = PixelF{v, 1.0f - v, 0.6f, 1.0f};
            }

        const double cx = 48.0, cy = 48.0;
        const double ang = 20.0 * 3.14159265358979323846 / 180.0;
        const double sc = 1.25;
        const int steps = 6;
        auto makeH = [&](double a, double s) {
            const double ca = std::cos(a) * s, sa = std::sin(a) * s;
            return std::array<double, 9>{ca, -sa, cx - ca * cx + sa * cy,
                                         sa,  ca, cy - sa * cx - ca * cy,
                                         0.0, 0.0, 1.0};
        };
        // The sequence turns and grows in small steps, the way consecutive
        // video frames do, so tracking has a chance at each step.
        std::vector<ImageRGBAF> seq{tex};
        for (int k = 1; k <= steps; ++k) {
            const std::array<double, 9> Hf = makeH(ang * k / steps, std::pow(sc, 1.0 * k / steps));
            const double det = Hf[0] * Hf[4] - Hf[1] * Hf[3];
            std::array<double, 9> Hi{ Hf[4] / det, -Hf[1] / det,
                                      (Hf[1] * Hf[5] - Hf[4] * Hf[2]) / det,
                                      -Hf[3] / det, Hf[0] / det,
                                      (Hf[3] * Hf[2] - Hf[0] * Hf[5]) / det,
                                      0.0, 0.0, 1.0};
            ImageRGBAF moved(96, 96, PixelF{0.05f, 0.05f, 0.05f, 1.0f});
            for (int y = 0; y < 96; ++y)
                for (int x = 0; x < 96; ++x) {
                    Vec2 p = PlanarTracker::applyHomography(
                        Hi, Vec2{static_cast<double>(x), static_cast<double>(y)});
                    if (p.x < 0 || p.y < 0 || p.x >= 96 || p.y >= 96) continue;
                    moved.at(x, y) = tex.sampleBilinear(static_cast<float>(p.x), static_cast<float>(p.y), true);
                }
            seq.push_back(std::move(moved));
        }
        const std::array<double, 9> Hf = makeH(ang, sc);

        Quad2D q0{{24, 24}, {72, 24}, {72, 72}, {24, 72}};
        Quad2D expect;
        expect.tl = PlanarTracker::applyHomography(Hf, q0.tl);
        expect.tr = PlanarTracker::applyHomography(Hf, q0.tr);
        expect.br = PlanarTracker::applyHomography(Hf, q0.br);
        expect.bl = PlanarTracker::applyHomography(Hf, q0.bl);

        auto tracked = PlanarTracker::trackPlanarQuad(seq, q0);
        CHECK(tracked.size() == seq.size());
        const Quad2D got = tracked.back();
        double err = 0.0;
        err = std::max(err, std::hypot(got.tl.x - expect.tl.x, got.tl.y - expect.tl.y));
        err = std::max(err, std::hypot(got.tr.x - expect.tr.x, got.tr.y - expect.tr.y));
        err = std::max(err, std::hypot(got.br.x - expect.br.x, got.br.y - expect.br.y));
        err = std::max(err, std::hypot(got.bl.x - expect.bl.x, got.bl.y - expect.bl.y));
        CHECK_NEAR(err, 0.0, 2.0);

        // A shift-only estimate cannot follow this motion, so the tolerance
        // above is a real test of rotation and scale rather than of tracking.
        double shiftOnly = 0.0;
        shiftOnly = std::max(shiftOnly, std::hypot(q0.tl.x - expect.tl.x, q0.tl.y - expect.tl.y));
        shiftOnly = std::max(shiftOnly, std::hypot(q0.tr.x - expect.tr.x, q0.tr.y - expect.tr.y));
        shiftOnly = std::max(shiftOnly, std::hypot(q0.br.x - expect.br.x, q0.br.y - expect.br.y));
        shiftOnly = std::max(shiftOnly, std::hypot(q0.bl.x - expect.bl.x, q0.bl.y - expect.bl.y));
        CHECK(shiftOnly > 8.0);
    }
}

// --------------------------------------------------------------- inpainting
void testInpainting() {
    g_test = "Inpainting";
    ImageRGBAF scene = solid(64, 64, PixelF{0.1f, 0.6f, 0.1f, 1.0f});
    for (int y = 24; y < 40; ++y)
        for (int x = 24; x < 40; ++x) scene.at(x, y) = PixelF{0.9f, 0.1f, 0.1f, 1.0f};
    ImageRGBAF mask = solid(64, 64, PixelF{0, 0, 0, 0});
    for (int y = 24; y < 40; ++y)
        for (int x = 24; x < 40; ++x) mask.at(x, y) = PixelF{1, 1, 1, 1};

    ImageRGBAF filled = Inpainting::contentAwareFill(scene, mask);
    // The removed object is gone and the hole is reconstructed from its surroundings.
    CHECK(filled.at(32, 32).r < 0.3f);
    CHECK_NEAR(filled.at(32, 32).g, 0.6, 0.06);
    CHECK_NEAR(filled.at(28, 28).g, 0.6, 0.06);
    // Pixels outside the mask are untouched.
    CHECK_NEAR(filled.at(2, 2).r, 0.1, 1e-6);
    CHECK_NEAR(filled.at(50, 50).g, 0.6, 1e-6);
    // An empty mask changes nothing.
    CHECK(meanAbsDiff(Inpainting::contentAwareFill(scene, solid(64, 64, PixelF{0, 0, 0, 0})), scene) == 0.0);
}

// ---------------------------------------------------------------- stabiliser
// Orientation of the bright marker, from the image's second-order moments.
double markerAngleDeg(const ImageRGBAF& img) {
    double m00 = 0.0, mx = 0.0, my = 0.0;
    auto weight = [](const PixelF& p) {
        return std::max(0.0, static_cast<double>(p.r + p.g + p.b) / 3.0 - 0.02);
    };
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const double w = weight(img.at(x, y));
            m00 += w; mx += w * x; my += w * y;
        }
    if (m00 <= 1e-9) return 0.0;
    const double cx = mx / m00, cy = my / m00;
    double u20 = 0.0, u02 = 0.0, u11 = 0.0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const double w = weight(img.at(x, y));
            const double dx = x - cx, dy = y - cy;
            u20 += w * dx * dx; u02 += w * dy * dy; u11 += w * dx * dy;
        }
    return 0.5 * std::atan2(2.0 * u11, u20 - u02) * 180.0 / 3.14159265358979323846;
}

void testStabilizer() {
    g_test = "Stabilizer";
    // Six frames of the same object with +-3px horizontal shake.
    const int jitter[6] = {0, 3, 0, -3, 0, 3};
    std::vector<ImageRGBAF> frames;
    for (int f = 0; f < 6; ++f)
        frames.push_back(squareFrame(64, 64, 24 + jitter[f], 24, 16, PixelF{0, 0, 0, 1}));

    auto stabilized = VideoStabilizer::stabilizeSequence(frames);
    CHECK(stabilized.size() == frames.size());
    double before = 0.0, after = 0.0;
    double meanBefore = 0.0, meanAfter = 0.0;
    for (size_t i = 0; i < frames.size(); ++i) {
        meanBefore += centroidX(frames[i]);
        meanAfter += centroidX(stabilized[i]);
    }
    meanBefore /= 6.0;
    meanAfter /= 6.0;
    for (size_t i = 0; i < frames.size(); ++i) {
        before = std::max(before, std::abs(centroidX(frames[i]) - meanBefore));
        after = std::max(after, std::abs(centroidX(stabilized[i]) - meanAfter));
    }
    CHECK(before > 2.0);            // the input really shakes
    CHECK(after < before * 0.5);    // and the output shakes less
    CHECK(stabilized[0].width() == 64 && stabilized[0].height() == 64);

    // A camera that rolls but does not move: the stabiliser has to correct the
    // angle. The marker is a bar centred in the frame, so a pure rotation moves
    // no centroid and only the orientation can show the fix.
    {
        // Three soft blobs in a triangle: corner-like content that survives
        // resampling, so the tracker measures the roll and not the interpolator.
        const double blobX[3] = {20.0, 32.0, 44.0};
        const double blobY[3] = {34.0, 24.0, 34.0};
        const double blobA[3] = {1.0, 0.9, 0.85};
        ImageRGBAF base(64, 64, PixelF{0, 0, 0, 1});
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                double v = 0.0;
                for (int k = 0; k < 3; ++k) {
                    const double dx = x - blobX[k], dy = y - blobY[k];
                    v += blobA[k] * std::exp(-(dx * dx + dy * dy) / (2.0 * 2.5 * 2.5));
                }
                v = std::min(0.98, v);
                base.at(x, y) = PixelF{static_cast<float>(v), static_cast<float>(v),
                                       static_cast<float>(v), 1.0f};
            }

        const double angles[9] = {0, 3, 6, 3, 0, -3, -6, -3, 0};
        std::vector<ImageRGBAF> rolled;
        for (int f = 0; f < 9; ++f) {
            Transform2DParams tp;
            tp.anchorX = 0.5f; tp.anchorY = 0.5f;
            tp.positionX = 0.5f; tp.positionY = 0.5f;
            tp.rotationDeg = static_cast<float>(angles[f]);
            rolled.push_back(Distort::transform2D(base, tp));
        }

        auto fixed = VideoStabilizer::stabilizeSequence(rolled);
        CHECK(fixed.size() == rolled.size());

        auto rangeOf = [](const std::vector<ImageRGBAF>& seq) {
            double lo = 1e9, hi = -1e9;
            for (const auto& img : seq) {
                const double a = markerAngleDeg(img);
                lo = std::min(lo, a); hi = std::max(hi, a);
            }
            return hi - lo;
        };
        const double inRange = rangeOf(rolled);
        const double outRange = rangeOf(fixed);
        CHECK(inRange > 10.0);          // the input really rolls
        CHECK(outRange < inRange * 0.4); // and the roll is mostly taken out
    }
}

// -------------------------------------------------------------- optical flow
void testOpticalFlow() {
    g_test = "OpticalFlow";
    // A smooth pattern shifted 4px right: the estimated flow must point that way.
    const int W = 96, H = 96;
    const double period = 24.0, shift = 4.0;
    ImageRGBAF a(W, H), b(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            a.at(x, y) = PixelF{static_cast<float>(0.5 + 0.45 * std::sin(2 * M_PI * x / period)), 0.5f, 0.5f, 1};
            b.at(x, y) = PixelF{static_cast<float>(0.5 + 0.45 * std::sin(2 * M_PI * (x - shift) / period)), 0.5f, 0.5f, 1};
        }
    auto flow = OpticalFlow::computeDenseFlow(a, b, 0.05f, 40);
    CHECK(flow.width == W && flow.height == H);
    double meanU = 0.0, meanV = 0.0;
    int n = 0;
    for (int y = 10; y < H - 10; ++y)
        for (int x = 10; x < W - 10; ++x) { meanU += flow.at(x, y).u; meanV += flow.at(x, y).v; ++n; }
    meanU /= n; meanV /= n;
    CHECK(meanU > 2.0 && meanU < 6.0);   // right direction, right magnitude (true value 4)
    CHECK(std::abs(meanV) < 0.5);        // no vertical motion

    // Endpoints of the interpolation are the source frames.
    CHECK(meanAbsDiff(OpticalFlow::interpolateFrame(a, b, 0.0f, 12), a) < 1e-6);
    CHECK(meanAbsDiff(OpticalFlow::interpolateFrame(a, b, 1.0f, 12), b) < 1e-6);

    // The midpoint must be a warp, not a cross-dissolve: it has to be closer to
    // the true half-shifted pattern than a 50/50 blend of the two frames is.
    auto mid = OpticalFlow::interpolateFrame(a, b, 0.5f, 24);
    double warpErr = 0.0, blendErr = 0.0;
    int count = 0;
    for (int y = 10; y < H - 10; ++y)
        for (int x = 10; x < W - 10; ++x) {
            double ideal = 0.5 + 0.45 * std::sin(2 * M_PI * (x - shift * 0.5) / period);
            warpErr += std::abs(mid.at(x, y).r - ideal);
            blendErr += std::abs(0.5 * (a.at(x, y).r + b.at(x, y).r) - ideal);
            ++count;
        }
    warpErr /= count;
    blendErr /= count;
    CHECK(blendErr > 0.02);              // a dissolve really is wrong here
    CHECK(warpErr < blendErr * 0.4);     // and the flow warp fixes most of it

    // Motion blur along the flow smears a static frame only when there is flow.
    auto blurred = OpticalFlow::applyPixelMotionBlur(a, flow, 1.0f, 9);
    CHECK(meanAbsDiff(blurred, a) > 0.001);
    FlowField2D zeroFlow;
    zeroFlow.width = W;
    zeroFlow.height = H;
    zeroFlow.data.assign(static_cast<size_t>(W) * H, FlowVec{});
    CHECK(meanAbsDiff(OpticalFlow::applyPixelMotionBlur(a, zeroFlow, 1.0f, 9), a) < 1e-6);
    // A mismatched flow field is refused rather than read out of bounds.
    FlowField2D wrong;
    wrong.width = 8;
    wrong.height = 8;
    wrong.data.assign(64, FlowVec{});
    CHECK(meanAbsDiff(OpticalFlow::applyPixelMotionBlur(a, wrong, 1.0f, 9), a) < 1e-6);
}

// ---------------------------------------------------------------- particles
void testParticles() {
    g_test = "Particles";
    ParticleEmitterParams params;
    params.originX = 0.5f;
    params.originY = 0.5f;
    ParticleSystem ps(params);
    CHECK(ps.activeCount() == 0);
    ImageRGBAF transparentBg = solid(64, 64, PixelF{0, 0, 0, 0});
    ImageRGBAF empty = ps.render(64, 64, &transparentBg);
    CHECK(meanAlpha(empty) < 1e-6);

    for (int i = 0; i < 10; ++i) ps.step(0.05f, 64, 64);
    CHECK(ps.activeCount() > 0);

    // Regression: the rendered layer must carry coverage in alpha. Without it a
    // particle pass over a transparent frame is invisible to any compositor.
    ImageRGBAF frame = ps.render(64, 64, &transparentBg);
    CHECK(meanAlpha(frame) > 0.01);
    CHECK(frame.at(32, 32).a > 0.1f);     // emitter centre is covered
    CHECK(frame.at(1, 1).a < 0.05f);      // far corner is not
    double meanR = 0.0, meanB = 0.0;
    for (const auto& px : frame.data()) { meanR += px.r; meanB += px.b; }
    CHECK(meanR > meanB * 2.0);   // warm start colour survives the additive blend

    // Opaque background stays opaque.
    ImageRGBAF onBlack = ps.render(64, 64, nullptr);
    CHECK_NEAR(meanAlpha(onBlack), 1.0, 1e-6);

    // Additive and normal blending give different pictures.
    ParticleEmitterParams normalParams = params;
    normalParams.additiveBlend = false;
    ParticleSystem normal(normalParams);
    for (int i = 0; i < 10; ++i) normal.step(0.05f, 64, 64);
    CHECK(meanAbsDiff(normal.render(64, 64, &transparentBg), frame) > 0.001);

    // Same seed, same result; particles age out.
    ParticleSystem repeat(params);
    for (int i = 0; i < 10; ++i) repeat.step(0.05f, 64, 64);
    CHECK(meanAbsDiff(repeat.render(64, 64, &transparentBg), frame) < 1e-6);
    for (int i = 0; i < 200; ++i) repeat.step(0.05f, 64, 64);
    CHECK(repeat.activeCount() > 0);   // steady state: births replace deaths

    // Gravity pulls a zero-speed emitter downwards.
    ParticleEmitterParams falling = params;
    falling.speedPxPerSec = 0.0f;
    falling.gravityPxPerSec2 = 400.0f;
    ParticleSystem drop(falling);
    for (int i = 0; i < 6; ++i) drop.step(0.05f, 64, 64);
    ImageRGBAF dropFrame = drop.render(64, 64, &transparentBg);
    double sumY = 0.0, weight = 0.0;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) { sumY += y * dropFrame.at(x, y).a; weight += dropFrame.at(x, y).a; }
    CHECK(weight > 0.0);
    CHECK(sumY / weight > 32.0);
}

// -------------------------------------------------------------------- audio
void testAudioDsp() {
    g_test = "AudioDsp";
    AudioBufferF tone = AudioDSP::generateSineTone(48000, 2, 0.2f, 440.0f, 0.5f);
    CHECK(tone.frameCount() == 9600);
    CHECK(tone.samples.size() == 19200);
    CHECK_NEAR(tone.samples[0], 0.0, 1e-6);
    CHECK_NEAR(tone.samples[1], 0.0, 1e-6);              // interleaved channels match
    float peak = 0.0f;
    for (float v : tone.samples) peak = std::max(peak, std::abs(v));
    CHECK_NEAR(peak, 0.5, 1e-4);

    auto tailPeak = [](const AudioBufferF& b) {
        float p = 0.0f;
        for (size_t i = b.samples.size() / 2; i < b.samples.size(); ++i) p = std::max(p, std::abs(b.samples[i]));
        return p;
    };
    // A 150 Hz low-pass must mostly remove a 440 Hz tone; a 4 kHz high-pass too.
    auto lowPass = AudioDSP::applyBiquadFilter(tone, BiquadType::LowPass, 150.0f, 0.707f);
    CHECK(tailPeak(lowPass) < 0.15f);
    auto highPass = AudioDSP::applyBiquadFilter(tone, BiquadType::HighPass, 4000.0f, 0.707f);
    CHECK(tailPeak(highPass) < 0.15f);
    // A peaking EQ at the tone frequency with 0 dB gain leaves it alone.
    auto unity = AudioDSP::applyBiquadFilter(tone, BiquadType::PeakingEQ, 440.0f, 1.0f, 0.0f);
    CHECK_NEAR(tailPeak(unity), 0.5, 0.02);
    CHECK(lowPass.frameCount() == tone.frameCount());

    // Delay: a 1 ms echo at 48 kHz lands 48 frames later.
    AudioBufferF impulse;
    impulse.sampleRate = 48000;
    impulse.channels = 1;
    impulse.samples.assign(2000, 0.0f);
    impulse.samples[0] = 1.0f;
    auto delayed = AudioDSP::applyDelay(impulse, 1.0f, 0.5f, 1.0f);
    int firstEcho = -1;
    for (size_t i = 1; i < delayed.samples.size(); ++i)
        if (std::abs(delayed.samples[i]) > 1e-4f) { firstEcho = static_cast<int>(i); break; }
    CHECK(firstEcho == 48);
    CHECK_NEAR(delayed.samples[48], 1.0, 1e-3);

    // Reverb and flanger keep length and change the signal.
    auto reverb = AudioDSP::applyReverb(tone, 0.5f, 0.4f, 0.2f);
    CHECK(reverb.frameCount() == tone.frameCount());
    CHECK(tailPeak(reverb) > 0.01f);
    auto flanger = AudioDSP::applyFlanger(tone, 0.5f, 3.0f, 0.5f);
    CHECK(flanger.frameCount() == tone.frameCount());

    // Compressor: a hot signal comes out below the threshold-plus-ratio level.
    AudioBufferF loud = AudioDSP::generateSineTone(48000, 1, 0.05f, 440.0f, 0.9f);
    auto compressed = AudioDSP::applyCompressor(loud, -12.0f, 4.0f, 0.0f);
    float compressedPeak = 0.0f;
    for (float v : compressed.samples) compressedPeak = std::max(compressedPeak, std::abs(v));
    CHECK(compressedPeak < 0.45f);
    CHECK(compressedPeak > 0.2f);
    // A quiet signal below the threshold is untouched.
    AudioBufferF quiet = AudioDSP::generateSineTone(48000, 1, 0.05f, 440.0f, 0.1f);
    auto quietOut = AudioDSP::applyCompressor(quiet, -12.0f, 4.0f, 0.0f);
    CHECK_NEAR(quietOut.samples[100], quiet.samples[100], 1e-4);

    // Reverse flips the buffer.
    auto reversed = AudioDSP::reverse(tone);
    CHECK(reversed.samples.front() == tone.samples[tone.samples.size() - 2]);
    CHECK(reversed.samples[1] == tone.samples[tone.samples.size() - 1]);
}

// ------------------------------------------------------------ extended FX
void testExtendedEffects() {
    g_test = "ExtendedEffects";
    ImageRGBAF grey = solid(32, 32, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
    auto curved = ExtendedEffects::curves(grey, {{0.0f, 0.0f}, {0.5f, 0.65f}, {1.0f, 1.0f}});
    CHECK_NEAR(curved.at(0, 0).r, 0.65, 1e-5);
    auto flatCurve = ExtendedEffects::curves(grey, {{0.0f, 0.0f}, {1.0f, 1.0f}});
    CHECK_NEAR(flatCurve.at(0, 0).r, 0.5, 0.01);

    // A neutral displacement map (0.5) is a no-op.
    ImageRGBAF neutralMap = solid(32, 32, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
    CHECK(meanAbsDiff(ExtendedEffects::displacementMap(grey, neutralMap, 8.0f, 8.0f), grey) < 1e-6);

    // Chromatic aberration with zero shift is a no-op; with shift it splits channels.
    CHECK(meanAbsDiff(ExtendedEffects::chromaticAberration(grey, 0.0f, 0.0f), grey) < 1e-6);
    ImageRGBAF edges = GenerateTransitions::checkerboard(32, 32, 4);
    auto ca = ExtendedEffects::chromaticAberration(edges, 2.0f, -2.0f);
    CHECK(meanAbsDiff(ca, edges) > 0.001);

    // Halation bleeds red glow around a bright source.
    ImageRGBAF spot = solid(32, 32, PixelF{0, 0, 0, 1});
    for (int y = 14; y < 18; ++y)
        for (int x = 14; x < 18; ++x) spot.at(x, y) = PixelF{1, 1, 1, 1};
    auto halo = ExtendedEffects::halation(spot, 0.75f, 4.0f, 0.5f);
    CHECK(halo.at(20, 16).r > 0.01f);
    CHECK(halo.at(20, 16).r > halo.at(20, 16).g);   // the glow is red
    CHECK_NEAR(halo.at(2, 2).r, 0.0, 1e-6);

    // Drop shadow lands offset from the matte and keeps the subject intact.
    ImageRGBAF sprite = solid(32, 32, PixelF{1, 1, 1, 0});
    for (int y = 12; y < 20; ++y)
        for (int x = 12; x < 20; ++x) sprite.at(x, y) = PixelF{1, 1, 1, 1};
    DropShadowParams shadowParams;
    auto shadowed = ExtendedEffects::dropShadow(sprite, shadowParams);
    CHECK(shadowed.at(21, 21).a > 0.05f);   // offset by (8,8) from the sprite corner
    CHECK(shadowed.at(15, 15).a > 0.99f);   // the subject is still solid
    CHECK_NEAR(shadowed.at(2, 2).a, 0.0, 1e-6);

    // Channel mixer identity, minimax dilation, light sweep.
    std::array<float, 9> identity = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    CHECK(meanAbsDiff(ExtendedEffects::channelMixer(edges, identity), edges) < 1e-6);
    auto dilated = ExtendedEffects::minimax(spot, 3, true);
    CHECK(dilated.at(12, 16).r > 0.9f);
    auto eroded = ExtendedEffects::minimax(spot, 3, false);
    CHECK(eroded.at(14, 14).r < 0.1f);
    auto sweep = ExtendedEffects::lightSweep(grey, LightSweepParams{});
    CHECK(sweep.at(16, 16).r > grey.at(16, 16).r);
    // Bilateral blur leaves a flat field alone and keeps an edge.
    CHECK(meanAbsDiff(ExtendedEffects::bilateralBlur(grey, 2, 2.0f, 0.1f), grey) < 1e-3);
}

// ------------------------------------------------------------------ AI/ONNX
void testOnnxModule() {
    g_test = "OnnxModule";
    ai::OnnxInferenceEngine engine(ai::ExecutionProvider::Auto);
    // No ONNX Runtime in this build: the module must say so, not pretend.
#ifdef VFX_ENABLE_ONNXRUNTIME
    CHECK(engine.info().compiledWithOnnxRuntime);

    // With the runtime compiled in, the model that ships in the repository has
    // to actually segment. A bright ellipse on a dark background: the matte must
    // be near 1 inside it and near 0 outside, which a broken pipeline cannot
    // fake because the background is where a double sigmoid lands at 0.5.
    {
        ai::OnnxInferenceEngine seg(ai::ExecutionProvider::CPU);
        std::string err;
        const std::string modelPath = std::string(VFX_SOURCE_DIR) + "/models/u2netp.onnx";
        const bool loaded = seg.loadModel(modelPath, err);
        CHECK(loaded);
        if (loaded) {
            ImageRGBAF frame(320, 320, PixelF{0.05f, 0.05f, 0.08f, 1.0f});
            for (int y = 0; y < 320; ++y)
                for (int x = 0; x < 320; ++x) {
                    const double dx = x - 160.0, dy = y - 130.0;
                    if (dx * dx / (60.0 * 60.0) + dy * dy / (85.0 * 85.0) < 1.0)
                        frame.at(x, y) = PixelF{0.90f, 0.55f, 0.35f, 1.0f};
                }
            const ImageRGBAF matte = seg.runSegmentation(frame, 320);
            CHECK(matte.width() == 320 && matte.height() == 320);
            double inside = 0.0, outside = 0.0;
            int nInside = 0, nOutside = 0;
            for (int y = 0; y < 320; ++y)
                for (int x = 0; x < 320; ++x) {
                    const double dx = x - 160.0, dy = y - 130.0;
                    const double a = matte.at(x, y).a;
                    if (dx * dx / (60.0 * 60.0) + dy * dy / (85.0 * 85.0) < 1.0) {
                        inside += a;
                        ++nInside;
                    } else {
                        outside += a;
                        ++nOutside;
                    }
                }
            const double meanInside = inside / nInside;
            const double meanOutside = outside / nOutside;
            std::fprintf(stderr, "  [Onnx] model matte: mean alpha inside %.4f, outside %.4f\n",
                         meanInside, meanOutside);
            CHECK(meanInside > 0.9);
            CHECK(meanOutside < 0.1);
        }
    }
#else
    CHECK(!engine.info().compiledWithOnnxRuntime);
#endif
    CHECK(!engine.isModelLoaded());
    // A provider label is a statement about what runs the model: no build may claim a
    // GPU provider while the CPU is what executes, and asking for CUDA must not relabel
    // an engine that never attaches it.
    CHECK(!(engine.info().providerName.find("(GPU)") != std::string::npos &&
            engine.info().activeProvider == ai::ExecutionProvider::CPU));
#ifdef VFX_ENABLE_ONNXRUNTIME
    {
        ai::OnnxInferenceEngine cuda(ai::ExecutionProvider::CUDA);
        CHECK(cuda.info().activeProvider == ai::ExecutionProvider::CPU);
        CHECK(cuda.info().providerName.find("(GPU)") == std::string::npos);
        CHECK(cuda.info().providerName.find("CUDA") != std::string::npos);
    }
#endif
    std::string error;
    CHECK(!engine.loadModel("/nonexistent/model.onnx", error));
    CHECK(!error.empty());

    // NCHW conversion is a real tensor, in the documented layout and normalisation.
    ImageRGBAF white = solid(8, 8, PixelF{1, 1, 1, 1});
    auto imagenet = ai::OnnxInferenceEngine::imageToNCHW(white, 8, 8, ai::TensorNorm::ImageNet);
    CHECK(imagenet.size() == 3u * 8u * 8u);
    CHECK_NEAR(imagenet[0], (1.0 - 0.485) / 0.229, 1e-4);                 // R plane
    CHECK_NEAR(imagenet[64], (1.0 - 0.456) / 0.224, 1e-4);                // G plane follows
    auto zeroOne = ai::OnnxInferenceEngine::imageToNCHW(white, 4, 4, ai::TensorNorm::ZeroToOne);
    CHECK_NEAR(zeroOne[0], 1.0, 1e-6);
    auto minusOne = ai::OnnxInferenceEngine::imageToNCHW(white, 4, 4, ai::TensorNorm::MinusOneToOne);
    CHECK_NEAR(minusOne[0], 1.0, 1e-6);

    // Mask tensor I/O round-trips alpha.
    ImageRGBAF mask = solid(8, 8, PixelF{0, 0, 0, 1.0f});
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) mask.at(x, y).a = 0.0f;
    auto maskTensor = ai::OnnxInferenceEngine::maskToNCHW(mask, 8, 8);
    CHECK_NEAR(maskTensor[0], 0.0, 1e-6);
    CHECK_NEAR(maskTensor[8 * 7 + 7], 1.0, 1e-6);
    auto back = ai::OnnxInferenceEngine::maskTensorToImage(maskTensor, 8, 8, 8, 8, false);
    CHECK_NEAR(back.at(1, 1).a, 0.0, 1e-6);
    CHECK_NEAR(back.at(6, 6).a, 1.0, 1e-6);

    // NMS keeps the strongest of two overlapping boxes and a separate one.
    std::vector<ai::DetectionBox> boxes = {
        {0.1f, 0.1f, 0.4f, 0.4f, 0.92f, 0},
        {0.12f, 0.12f, 0.38f, 0.38f, 0.75f, 0},   // overlaps the first -> suppressed
        {0.6f, 0.6f, 0.2f, 0.2f, 0.88f, 1}};      // different class, kept
    auto kept = ai::OnnxInferenceEngine::applyNMS(boxes, 0.45f);
    CHECK(kept.size() == 2);
    CHECK_NEAR(kept[0].confidence, 0.92, 1e-6);
    CHECK_NEAR(kept[1].confidence, 0.88, 1e-6);
    // Boxes of the same class that do not overlap are both kept.
    std::vector<ai::DetectionBox> apart = {
        {0.0f, 0.0f, 0.1f, 0.1f, 0.9f, 0}, {0.5f, 0.5f, 0.1f, 0.1f, 0.8f, 0}};
    CHECK(ai::OnnxInferenceEngine::applyNMS(apart, 0.45f).size() == 2);

    // With no model loaded there is no inference: an empty matte, no detections.
    ImageRGBAF frame = solid(32, 32, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
    auto matte = engine.runSegmentation(frame, 32);
    CHECK(matte.width() == 32 && matte.height() == 32);
    CHECK(meanAlpha(matte) < 1e-6);          // nothing claimed as segmented
    CHECK(engine.runObjectDetection(frame, 64).empty());

    // Inpainting falls back to the non-ML diffusion fill, which does fill.
    ImageRGBAF scene = solid(32, 32, PixelF{0.1f, 0.6f, 0.1f, 1.0f});
    for (int y = 12; y < 20; ++y)
        for (int x = 12; x < 20; ++x) scene.at(x, y) = PixelF{0.9f, 0.1f, 0.1f, 1.0f};
    ImageRGBAF holeMask = solid(32, 32, PixelF{0, 0, 0, 0});
    for (int y = 12; y < 20; ++y)
        for (int x = 12; x < 20; ++x) holeMask.at(x, y) = PixelF{1, 1, 1, 1};
    auto filled = engine.runInpainting(scene, holeMask, 32);
    CHECK(filled.at(16, 16).r < 0.3f);
    CHECK_NEAR(filled.at(16, 16).g, 0.6, 0.06);
}

// ---- Point motion tracker -------------------------------------------------
// Pseudo-random texture with no repeating period: a periodic pattern lets a
// patch match a different part of the frame and the tracker looks accurate
// while it is following the wrong structure.
ImageRGBAF trackerTexture(int w, int h) {
    ImageRGBAF noise(w, h);
    unsigned int seed = 12345u;
    for (auto& p : noise.data()) {
        seed = seed * 1664525u + 1013904223u;
        const float v = static_cast<float>((seed >> 8) & 0xFFFFu) / 65535.0f;
        p = PixelF{v, v, v, 1.0f};
    }
    ImageRGBAF smooth = ImageRGBAF::fastBoxBlur(noise, 1.0f, 1.0f, 2);
    float lo = 1.0f, hi = 0.0f;
    for (const auto& p : smooth.data()) {
        lo = std::min(lo, p.r);
        hi = std::max(hi, p.r);
    }
    const float inv = (hi > lo) ? 1.0f / (hi - lo) : 1.0f;
    for (auto& p : smooth.data()) {
        const float v = (p.r - lo) * inv;
        p = PixelF{0.1f + 0.85f * v, 0.1f + 0.5f * v, 0.1f + 0.85f * (1.0f - v), 1.0f};
    }
    return smooth;
}

// Forward similarity about the frame centre: rotate, scale, then translate.
Vec2 similarityForward(const Vec2& p, double cx, double cy, double angle, double scale, const Vec2& t) {
    const double dx = p.x - cx;
    const double dy = p.y - cy;
    const double c = std::cos(angle) * scale;
    const double s = std::sin(angle) * scale;
    return Vec2{cx + c * dx - s * dy + t.x, cy + s * dx + c * dy + t.y};
}

// Renders the frame a camera would see when the plane moves by the given
// similarity: inverse-warp the texture, so the motion is known exactly.
ImageRGBAF warpSimilarity(const ImageRGBAF& src, double cx, double cy, double angle, double scale,
                          const Vec2& t) {
    ImageRGBAF out(src.width(), src.height(), PixelF{0.02f, 0.02f, 0.02f, 1.0f});
    const double invScale = 1.0 / scale;
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            const double dx = static_cast<double>(x) - cx - t.x;
            const double dy = static_cast<double>(y) - cy - t.y;
            const double c = std::cos(-angle) * invScale;
            const double s = std::sin(-angle) * invScale;
            const double sx = cx + c * dx - s * dy;
            const double sy = cy + s * dx + c * dy;
            if (sx < 0.0 || sy < 0.0 || sx > src.width() - 1 || sy > src.height() - 1) continue;
            out.at(x, y) = src.sampleBilinear(static_cast<float>(sx), static_cast<float>(sy), true);
        }
    }
    return out;
}

void testPointTracker() {
    g_test = "PointTracker";
    const int W = 160, H = 160;
    const ImageRGBAF tex = trackerTexture(W, H);
    const double cx = W * 0.5, cy = H * 0.5;
    const int frames = 13;

    // Known motion: 1.6 deg of rotation, 1.5% of growth and (1.4, 0.9) px of
    // travel per frame. A pure shift cannot follow it, which is what makes the
    // tolerances below a test of tracking rather than of a lucky average.
    auto angleAt = [](int k) { return 1.6 * k * 3.14159265358979323846 / 180.0; };
    auto scaleAt = [](int k) { return std::pow(1.015, k); };
    auto shiftAt = [](int k) { return Vec2{1.4 * k, 0.9 * k}; };

    std::vector<ImageRGBAF> seq;
    for (int k = 0; k < frames; ++k) {
        seq.push_back(warpSimilarity(tex, cx, cy, angleAt(k), scaleAt(k), shiftAt(k)));
    }

    // Region-limited picking keeps points where the caller asked for them.
    const TrackRegion region{32, 32, 96, 96};
    auto detected = PointTracker::detectPoints(tex, region, 6, 12);
    CHECK(detected.size() >= 4);
    for (const auto& p : detected) CHECK(region.contains(p.x, p.y));
    CHECK(PointTracker::detectPoints(tex, TrackRegion{}, 10, 12).size() == 10);
    CHECK(PointTracker::detectPoints(ImageRGBAF(64, 64, PixelF{0.5f, 0.5f, 0.5f, 1.0f}),
                                     TrackRegion{}, 4, 8).empty());

    std::vector<Vec2> picked;
    for (int gy = 0; gy < 3; ++gy) {
        for (int gx = 0; gx < 3; ++gx) {
            picked.push_back(Vec2{46.0 + 34.0 * gx, 46.0 + 34.0 * gy});
        }
    }

    PointTrackerParams params;
    params.referenceFrame = 0;
    auto result = PointTracker::trackSequence(seq, picked, params);
    CHECK(result.frameCount == frames);
    CHECK(result.referenceFrame == 0);
    CHECK(result.tracks.size() == picked.size());
    CHECK(result.validTrackCount() == static_cast<int>(picked.size()));

    double worstErr = 0.0, sumErr = 0.0, worstScale = 0.0, worstRot = 0.0;
    int compared = 0;
    bool allValid = true;
    for (const auto& track : result.tracks) {
        for (int k = 1; k < frames; ++k) {
            const auto& s = track.samples[static_cast<size_t>(k)];
            if (!s.valid) {
                allValid = false;
                continue;
            }
            const Vec2 truth = similarityForward(track.referencePos, cx, cy, angleAt(k), scaleAt(k), shiftAt(k));
            const double err = std::hypot(s.pos.x - truth.x, s.pos.y - truth.y);
            worstErr = std::max(worstErr, err);
            sumErr += err;
            worstScale = std::max(worstScale, std::abs(s.scale - scaleAt(k)));
            const double rotErr = std::abs(s.rotationRad - angleAt(k)) * 180.0 / 3.14159265358979323846;
            worstRot = std::max(worstRot, rotErr);
            ++compared;
        }
    }
    CHECK(allValid);
    CHECK(compared == static_cast<int>(picked.size()) * (frames - 1));
    const double meanErr = compared > 0 ? sumErr / compared : 1e9;
    std::printf("  [PointTracker] worst position error %.3f px, mean %.3f px, scale error %.3f%%, rotation error %.3f deg\n",
                worstErr, meanErr, worstScale * 100.0, worstRot);
    CHECK(worstErr < 0.35);
    CHECK(meanErr < 0.15);
    // Scale is the least constrained of the four channels: it is read off a
    // 13x13 patch, and the bounds here are the measured worst case (1.4%) with
    // room, not a round number.
    CHECK(worstScale < 0.020);
    CHECK(worstRot < 0.8);

    // The reference positions alone are off by tens of pixels at the last frame,
    // so the bounds above cannot be satisfied by standing still.
    double standStill = 0.0;
    for (const auto& track : result.tracks) {
        const Vec2 truth = similarityForward(track.referencePos, cx, cy, angleAt(frames - 1),
                                             scaleAt(frames - 1), shiftAt(frames - 1));
        standStill = std::max(standStill, std::hypot(track.referencePos.x - truth.x, track.referencePos.y - truth.y));
    }
    CHECK(standStill > 20.0);

    // Tracking backwards from the last frame has to land on the first frame.
    // The picks belong to the frame they are given for, so the same physical
    // points are picked where they are at the end of the move.
    std::vector<Vec2> pickedAtEnd;
    for (const auto& p : picked) {
        pickedAtEnd.push_back(similarityForward(p, cx, cy, angleAt(frames - 1), scaleAt(frames - 1),
                                                shiftAt(frames - 1)));
    }
    PointTrackerParams backward = params;
    backward.referenceFrame = frames - 1;
    auto backwardResult = PointTracker::trackSequence(seq, pickedAtEnd, backward);
    CHECK(backwardResult.referenceFrame == frames - 1);
    double worstBack = 0.0;
    for (size_t i = 0; i < backwardResult.tracks.size(); ++i) {
        const auto& s = backwardResult.tracks[i].samples[0];
        if (!s.valid) {
            worstBack = 1e9;
            continue;
        }
        worstBack = std::max(worstBack, std::hypot(s.pos.x - picked[i].x, s.pos.y - picked[i].y));
    }
    std::printf("  [PointTracker] worst error after tracking back to the first frame %.3f px\n", worstBack);
    CHECK(worstBack < 0.35);

    // Keyframes: every frame by default, and a tolerance that provably collapses
    // a straight path to its two ends without leaving the tolerance.
    KeyframeTrackOptions everyFrame;
    everyFrame.fps = 24.0;
    auto keysAll = PointTracker::toKeyframeTracks(result, everyFrame);
    CHECK(keysAll.size() == result.tracks.size());
    CHECK(keysAll.front().keyFrames.size() == static_cast<size_t>(frames));
    CHECK(keysAll.front().x.keyCount() == static_cast<size_t>(frames));

    std::vector<ImageRGBAF> linear;
    for (int k = 0; k < frames; ++k) {
        linear.push_back(warpSimilarity(tex, cx, cy, 0.0, 1.0, Vec2{2.0 * k, 1.0 * k}));
    }
    auto linearResult = PointTracker::trackSequence(linear, picked, params);
    KeyframeTrackOptions reduced;
    reduced.fps = 24.0;
    reduced.positionTolerancePx = 0.12;
    auto keysReduced = PointTracker::toKeyframeTracks(linearResult, reduced);
    CHECK(keysReduced.size() == picked.size());
    CHECK(keysReduced.front().keyFrames.size() == 2);
    double worstKeyErr = 0.0;
    for (int k = 0; k < frames; ++k) {
        const Vec2 got = keysReduced.front().positionAt(static_cast<double>(k) / 24.0);
        const auto& s = linearResult.tracks.front().samples[static_cast<size_t>(k)];
        worstKeyErr = std::max(worstKeyErr, std::hypot(got.x - s.pos.x, got.y - s.pos.y));
    }
    CHECK(worstKeyErr < 0.12);
    // The channels share the frame-to-seconds time base, so the last key lands
    // on the last tracked sample.
    const Vec2 lastKeyPos = keysReduced.front().positionAt(static_cast<double>(frames - 1) / 24.0);
    const auto& lastSample = linearResult.tracks.front().samples[static_cast<size_t>(frames - 1)];
    CHECK_NEAR(lastKeyPos.x, lastSample.pos.x, 0.05);
    CHECK_NEAR(lastKeyPos.y, lastSample.pos.y, 0.05);

    // A target pinned to a track follows position, scale and rotation, not just
    // the point: the anchor is off the tracked point and the quad has to turn.
    TrackerTarget target;
    target.anchor = Vec2{picked[4].x + 22.0, picked[4].y - 16.0};
    target.width = 30.0;
    target.height = 18.0;
    auto attachment = PointTracker::attachTarget(result, 4, target);
    CHECK(attachment.samples.size() == static_cast<size_t>(frames));
    const TargetSample& last = attachment.samples[static_cast<size_t>(frames - 1)];
    CHECK(last.valid);
    const Vec2 truthCentre = similarityForward(target.anchor, cx, cy, angleAt(frames - 1),
                                               scaleAt(frames - 1), shiftAt(frames - 1));
    CHECK(std::hypot(last.center.x - truthCentre.x, last.center.y - truthCentre.y) < 0.5);
    const double edge = std::hypot(last.quad.tr.x - last.quad.tl.x, last.quad.tr.y - last.quad.tl.y);
    CHECK_NEAR(edge, target.width * scaleAt(frames - 1), 0.5);
    const double quadAngle = std::atan2(last.quad.tr.y - last.quad.tl.y, last.quad.tr.x - last.quad.tl.x);
    CHECK_NEAR(quadAngle * 180.0 / 3.14159265358979323846,
               angleAt(frames - 1) * 180.0 / 3.14159265358979323846, 0.6);

    // Rendering through the quad puts the insert where the target is and leaves
    // the rest of the frame alone.
    ImageRGBAF insert(16, 16, PixelF{1.0f, 0.9f, 0.1f, 1.0f});
    const ImageRGBAF composited = PointTracker::renderAttachedTarget(seq.back(), insert, last);
    const int px = static_cast<int>(std::lround(last.center.x));
    const int py = static_cast<int>(std::lround(last.center.y));
    CHECK(composited.at(px, py).r > 0.9f && composited.at(px, py).g > 0.8f && composited.at(px, py).b < 0.2f);
    CHECK_NEAR(composited.at(3, 3).r, seq.back().at(3, 3).r, 1e-6);
    // An invalid sample must not paint anything.
    TargetSample invalidSample = last;
    invalidSample.valid = false;
    const ImageRGBAF untouched = PointTracker::renderAttachedTarget(seq.back(), insert, invalidSample);
    CHECK_NEAR(untouched.at(px, py).r, seq.back().at(px, py).r, 1e-6);

    // Occlusion is reported, not smoothed over: cover one point for the last
    // three frames and its samples there have to go invalid while the earlier
    // ones stay good.
    {
        std::vector<ImageRGBAF> covered = seq;
        for (int k = frames - 3; k < frames; ++k) {
            const Vec2 truth = similarityForward(picked[0], cx, cy, angleAt(k), scaleAt(k), shiftAt(k));
            for (int y = static_cast<int>(truth.y) - 14; y <= static_cast<int>(truth.y) + 14; ++y) {
                for (int x = static_cast<int>(truth.x) - 14; x <= static_cast<int>(truth.x) + 14; ++x) {
                    if (x < 0 || y < 0 || x >= W || y >= H) continue;
                    covered[static_cast<size_t>(k)].at(x, y) = PixelF{0.35f, 0.35f, 0.35f, 1.0f};
                }
            }
        }
        auto occluded = PointTracker::trackSequence(covered, std::vector<Vec2>{picked[0]}, params);
        CHECK(occluded.tracks.size() == 1);
        CHECK(occluded.tracks.front().samples[3].valid);
        CHECK(!occluded.tracks.front().samples[frames - 1].valid);
        CHECK(!occluded.tracks.front().samples[frames - 2].valid);
    }

    // A flat frame has no gradient to solve against, so a point on it is refused
    // rather than tracked at a confident zero.
    {
        std::vector<ImageRGBAF> flat(3, ImageRGBAF(64, 64, PixelF{0.5f, 0.5f, 0.5f, 1.0f}));
        auto flatResult = PointTracker::trackSequence(flat, std::vector<Vec2>{Vec2{32.0, 32.0}}, params);
        CHECK(flatResult.tracks.size() == 1);
        CHECK(flatResult.tracks.front().samples[2].valid == false);
    }

    // A single frame is a valid sequence: the reference sample is the only one.
    {
        std::vector<ImageRGBAF> one{tex};
        auto oneResult = PointTracker::trackSequence(one, picked, params);
        CHECK(oneResult.frameCount == 1);
        CHECK(oneResult.tracks.front().samples[0].valid);
        CHECK(oneResult.tracks.front().validCount == 1);
    }
}

struct TestCase { const char* name; void (*fn)(); };

}  // namespace

int main() {
    const TestCase tests[] = {
        {"EncodeCallbackBridge", testEncodeCallbackBridge},
        {"FocusHunting", testFocusHunting},
        {"AddGrain", testAddGrain},
        {"Stereo3DGlasses", testStereo3DGlasses},
        {"CameraTracker2D", testCameraTracker2D},
        {"CameraTrackerAsync", testCameraTrackerAsync},
        {"CameraTracker3DPose", testCameraTracker3DPose},
        {"CoreEffects", testCoreEffects},
        {"GpuPipeline", testGpuPipeline},
        {"GpuBackend", testGpuBackend},
        {"Compositor", testCompositor},
        {"KeyframeEngine", testKeyframeEngine},
        {"MultiFrameRenderer", testMultiFrameRenderer},
        {"ColorManagement", testColorManagement},
        {"Rotoscope", testRotoscope},
        {"PlanarTracker", testPlanarTracker},
        {"Inpainting", testInpainting},
        {"Stabilizer", testStabilizer},
        {"OpticalFlow", testOpticalFlow},
        {"Particles", testParticles},
        {"AudioDsp", testAudioDsp},
        {"ExtendedEffects", testExtendedEffects},
        {"OnnxModule", testOnnxModule},
        {"PointTracker", testPointTracker},
    };

    for (const auto& t : tests) {
        int failsBefore = g_fails;
        int checksBefore = g_checks;
        t.fn();
        std::printf("%s %-22s (%d checks)\n", g_fails == failsBefore ? "[PASS]" : "[FAIL]", t.name,
                    g_checks - checksBefore);
    }
    std::printf("\n%d checks, %d failures\n", g_checks, g_fails);
    std::printf("%s\n", g_fails == 0 ? "All vfx_core_lib behavioural tests passed." : "TESTS FAILED");
    return g_fails == 0 ? 0 : 1;
}

