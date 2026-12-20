#include "vfx/ai/ai_inference_onnx.hpp"
#include "vfx/inpainting.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#ifdef VFX_ENABLE_ONNXRUNTIME
#include <onnxruntime_cxx_api.h>
#ifdef VFX_ENABLE_DIRECTML
#include <dml_provider_factory.h>
#endif
#endif

namespace vfx {
namespace ai {

namespace {
inline float sigmoid(float x) {
    return 1.0f / (1.0f + std::exp(-std::max(-20.0f, std::min(20.0f, x))));
}

float boxIoU(const DetectionBox& a, const DetectionBox& b) {
    float x1 = std::max(a.x, b.x);
    float y1 = std::max(a.y, b.y);
    float x2 = std::min(a.x + a.width, b.x + b.width);
    float y2 = std::min(a.y + a.height, b.y + b.height);
    float inter = std::max(0.0f, x2 - x1) * std::max(0.0f, y2 - y1);
    float areaA = std::max(0.0f, a.width) * std::max(0.0f, a.height);
    float areaB = std::max(0.0f, b.width) * std::max(0.0f, b.height);
    float denom = areaA + areaB - inter;
    return (denom > 1e-6f) ? (inter / denom) : 0.0f;
}
} // namespace

OnnxInferenceEngine::OnnxInferenceEngine(ExecutionProvider provider) {
    requestedProvider_ = provider;
#ifdef VFX_ENABLE_ONNXRUNTIME
    info_.compiledWithOnnxRuntime = true;
    ortEnv_ = new Ort::Env(ORT_LOGGING_LEVEL_WARNING, "vfx_ai_engine");
    // No session exists yet, so no accelerator is claimed: the reported provider
    // describes what actually runs the model. loadModel() promotes it to DirectML only
    // after the execution provider has been appended successfully.
    info_.activeProvider = ExecutionProvider::CPU;
    if (provider == ExecutionProvider::CUDA) {
        // No CUDA execution provider is appended anywhere in this build (that needs a
        // CUDA-enabled ONNX Runtime and its headers). Naming CUDA here would name a
        // device that never runs a kernel, so the request is reported as the CPU
        // session it is, with the reason.
        info_.providerName = "ONNX Runtime (CPU; CUDA execution provider is not wired into this build)";
    } else if (provider == ExecutionProvider::DirectML) {
#ifdef VFX_ENABLE_DIRECTML
        info_.providerName = "ONNX Runtime (CPU; DirectML attaches when a model loads)";
#else
        info_.providerName = "ONNX Runtime (CPU; DirectML execution provider not compiled in)";
#endif
    } else if (provider == ExecutionProvider::Auto) {
#ifdef VFX_ENABLE_DIRECTML
        info_.providerName = "ONNX Runtime (CPU; DirectML attaches when a model loads if available)";
#else
        info_.providerName = "ONNX Runtime (CPU)";
#endif
    } else {
        info_.providerName = "ONNX Runtime (CPU)";
    }
#else
    (void)provider;
    info_.compiledWithOnnxRuntime = false;
    info_.activeProvider = ExecutionProvider::CPU;
    info_.providerName = "CPU Fallback (Compile with -DVFX_ENABLE_ONNXRUNTIME=ON for ONNX GPU/CPU)";
#endif
}

OnnxInferenceEngine::~OnnxInferenceEngine() {
    unloadModel();
#ifdef VFX_ENABLE_ONNXRUNTIME
    delete static_cast<Ort::Env*>(ortEnv_);
    ortEnv_ = nullptr;
#endif
}

bool OnnxInferenceEngine::loadModel(const std::string& onnxPath, std::string& outError) {
    unloadModel();
    if (onnxPath.empty()) {
        outError = "Empty ONNX model path";
        return false;
    }
#ifdef VFX_ENABLE_ONNXRUNTIME
    try {
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(4);
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
#ifdef VFX_ENABLE_DIRECTML
        const bool wantsDirectML = requestedProvider_ == ExecutionProvider::DirectML ||
                                   requestedProvider_ == ExecutionProvider::Auto;
        if (wantsDirectML) {
            opts.DisableMemPattern();
            opts.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
            // The append can fail (no DirectML-capable adapter, DirectML.dll missing).
            // The session below still loads and runs, on the CPU, so the reported
            // provider has to move with it instead of keeping a GPU label nothing backs.
            OrtStatus* dmlStatus = OrtSessionOptionsAppendExecutionProvider_DML(opts, 0);
            if (dmlStatus) {
                const std::string why = Ort::GetApi().GetErrorMessage(dmlStatus);
                Ort::GetApi().ReleaseStatus(dmlStatus);
                info_.activeProvider = ExecutionProvider::CPU;
                info_.providerName = "ONNX Runtime (CPU; DirectML unavailable: " + why + ")";
            } else {
                info_.activeProvider = ExecutionProvider::DirectML;
                info_.providerName = "ONNX Runtime + DirectML (GPU)";
            }
        }
#endif
        // Ort::Session takes ORTCHAR_T*: wide on Windows, narrow everywhere else.
#ifdef _WIN32
        std::wstring wpath(onnxPath.begin(), onnxPath.end());
        ortSession_ = new Ort::Session(*static_cast<Ort::Env*>(ortEnv_), wpath.c_str(), opts);
#else
        ortSession_ = new Ort::Session(*static_cast<Ort::Env*>(ortEnv_), onnxPath.c_str(), opts);
#endif
        loadedModelPath_ = onnxPath;
        modelLoaded_ = true;
        // Whatever was requested, the session above is what runs: the CPU unless an
        // execution provider was attached to it.
        if (info_.activeProvider != ExecutionProvider::DirectML) {
            info_.activeProvider = ExecutionProvider::CPU;
            info_.providerName = "ONNX Runtime (CPU)";
        }
        return true;
    } catch (const std::exception& ex) {
        outError = ex.what();
        return false;
    }
#else
    loadedModelPath_ = onnxPath;
    outError = "Compiled without VFX_ENABLE_ONNXRUNTIME; using deterministic CPU fallback.";
    return false;
#endif
}

void OnnxInferenceEngine::unloadModel() {
#ifdef VFX_ENABLE_ONNXRUNTIME
    delete static_cast<Ort::Session*>(ortSession_);
    ortSession_ = nullptr;
    // The session that used the accelerator is gone with it.
    info_.activeProvider = ExecutionProvider::CPU;
    info_.providerName = "ONNX Runtime (CPU; no model loaded)";
#endif
    modelLoaded_ = false;
    loadedModelPath_.clear();
}

std::vector<float> OnnxInferenceEngine::imageToNCHW(
    const ImageRGBAF& img, int targetW, int targetH, TensorNorm norm) {
    std::vector<float> out(static_cast<size_t>(3) * targetW * targetH, 0.0f);
    if (img.empty() || targetW <= 0 || targetH <= 0) return out;

    const float sx = static_cast<float>(std::max(1, img.width() - 1)) / std::max(1, targetW - 1);
    const float sy = static_cast<float>(std::max(1, img.height() - 1)) / std::max(1, targetH - 1);
    const size_t plane = static_cast<size_t>(targetW) * targetH;

    static constexpr float kMean[3] = {0.485f, 0.456f, 0.406f};
    static constexpr float kStd[3]  = {0.229f, 0.224f, 0.225f};

    for (int y = 0; y < targetH; ++y) {
        for (int x = 0; x < targetW; ++x) {
            PixelF p = img.sampleBilinear(x * sx, y * sy, false);
            float c[3] = {clamp01(p.r), clamp01(p.g), clamp01(p.b)};
            for (int ch = 0; ch < 3; ++ch) {
                if (norm == TensorNorm::ImageNet)           c[ch] = (c[ch] - kMean[ch]) / kStd[ch];
                else if (norm == TensorNorm::MinusOneToOne) c[ch] = c[ch] * 2.0f - 1.0f;
                out[ch * plane + static_cast<size_t>(y) * targetW + x] = c[ch];
            }
        }
    }
    return out;
}

std::vector<float> OnnxInferenceEngine::maskToNCHW(const ImageRGBAF& maskImg, int targetW, int targetH) {
    std::vector<float> out(static_cast<size_t>(targetW) * targetH, 0.0f);
    if (maskImg.empty() || targetW <= 0 || targetH <= 0) return out;
    const float sx = static_cast<float>(std::max(1, maskImg.width() - 1)) / std::max(1, targetW - 1);
    const float sy = static_cast<float>(std::max(1, maskImg.height() - 1)) / std::max(1, targetH - 1);
    for (int y = 0; y < targetH; ++y) {
        for (int x = 0; x < targetW; ++x) {
            out[static_cast<size_t>(y) * targetW + x] = clamp01(maskImg.sampleBilinear(x * sx, y * sy, false).a);
        }
    }
    return out;
}

ImageRGBAF OnnxInferenceEngine::maskTensorToImage(
    const std::vector<float>& tensor, int tw, int th, int outW, int outH, bool applySig) {
    ImageRGBAF low(tw, th);
    for (int y = 0; y < th; ++y) {
        for (int x = 0; x < tw; ++x) {
            size_t idx = static_cast<size_t>(y) * tw + x;
            float v = (idx < tensor.size()) ? tensor[idx] : 0.0f;
            v = applySig ? sigmoid(v) : clamp01(v);
            low.at(x, y) = PixelF{v, v, v, v};
        }
    }
    if (tw == outW && th == outH) return low;
    ImageRGBAF out(outW, outH);
    float sx = static_cast<float>(std::max(1, tw - 1)) / std::max(1, outW - 1);
    float sy = static_cast<float>(std::max(1, th - 1)) / std::max(1, outH - 1);
    for (int y = 0; y < outH; ++y)
        for (int x = 0; x < outW; ++x)
            out.at(x, y) = low.sampleBilinear(x * sx, y * sy, false);
    return out;
}

ImageRGBAF OnnxInferenceEngine::rgbTensorToImage(
    const std::vector<float>& tensor, int tw, int th, int outW, int outH) {
    ImageRGBAF low(tw, th);
    const size_t plane = static_cast<size_t>(tw) * th;
    for (int y = 0; y < th; ++y) {
        for (int x = 0; x < tw; ++x) {
            size_t i = static_cast<size_t>(y) * tw + x;
            float r = (i < tensor.size()) ? clamp01(tensor[i]) : 0.0f;
            float g = (plane + i < tensor.size()) ? clamp01(tensor[plane + i]) : 0.0f;
            float b = (2 * plane + i < tensor.size()) ? clamp01(tensor[2 * plane + i]) : 0.0f;
            low.at(x, y) = PixelF{r, g, b, 1.0f};
        }
    }
    if (tw == outW && th == outH) return low;
    ImageRGBAF out(outW, outH);
    float sx = static_cast<float>(std::max(1, tw - 1)) / std::max(1, outW - 1);
    float sy = static_cast<float>(std::max(1, th - 1)) / std::max(1, outH - 1);
    for (int y = 0; y < outH; ++y)
        for (int x = 0; x < outW; ++x)
            out.at(x, y) = low.sampleBilinear(x * sx, y * sy, false);
    return out;
}

std::vector<DetectionBox> OnnxInferenceEngine::applyNMS(std::vector<DetectionBox> boxes, float iouThreshold) {
    std::sort(boxes.begin(), boxes.end(),
              [](const DetectionBox& a, const DetectionBox& b) { return a.confidence > b.confidence; });
    std::vector<DetectionBox> kept;
    std::vector<bool> suppressed(boxes.size(), false);
    for (size_t i = 0; i < boxes.size(); ++i) {
        if (suppressed[i]) continue;
        kept.push_back(boxes[i]);
        for (size_t j = i + 1; j < boxes.size(); ++j) {
            if (!suppressed[j] && boxes[i].classId == boxes[j].classId &&
                boxIoU(boxes[i], boxes[j]) > iouThreshold) {
                suppressed[j] = true;
            }
        }
    }
    return kept;
}

ImageRGBAF OnnxInferenceEngine::runSegmentation(const ImageRGBAF& frame, int inputSize) {
    if (frame.empty()) return frame;
#ifdef VFX_ENABLE_ONNXRUNTIME
    if (modelLoaded_ && ortSession_) {
        auto* sess = static_cast<Ort::Session*>(ortSession_);
        auto inputData = imageToNCHW(frame, inputSize, inputSize, TensorNorm::ImageNet);
        std::array<int64_t, 4> shape = {1, 3, inputSize, inputSize};
        auto memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        auto inTensor = Ort::Value::CreateTensor<float>(memInfo, inputData.data(), inputData.size(), shape.data(), 4);

        Ort::AllocatorWithDefaultOptions alloc;
        auto inName = sess->GetInputNameAllocated(0, alloc);
        auto outName = sess->GetOutputNameAllocated(0, alloc);
        const char* inNames[] = {inName.get()};
        const char* outNames[] = {outName.get()};

        auto outputs = sess->Run(Ort::RunOptions{nullptr}, inNames, &inTensor, 1, outNames, 1);
        const float* outPtr = outputs[0].GetTensorData<float>();
        size_t count = outputs[0].GetTensorTypeAndShapeInfo().GetElementCount();
        int side = static_cast<int>(std::round(std::sqrt(static_cast<double>(count))));
        std::vector<float> outVec(outPtr, outPtr + count);
        // U2-Net and MODNet exports already apply the sigmoid inside the graph.
        // Applying it again squashes a good matte into a 0.5..0.73 band, so only
        // apply it when the tensor actually holds logits.
        double lo = outVec.empty() ? 0.0 : outVec[0], hi = lo;
        for (float v : outVec) {
            lo = std::min(lo, static_cast<double>(v));
            hi = std::max(hi, static_cast<double>(v));
        }
        const bool alreadyProbabilities = (lo >= 0.0 && hi <= 1.0);
        return maskTensorToImage(outVec, side, side, frame.width(), frame.height(), !alreadyProbabilities);
    }
#endif
    (void)inputSize;
    // No model, no inference. A luminance matte would look like a segmentation
    // result while being unrelated to the model this function names, so the
    // honest answer is an empty matte: nothing is segmented. Callers can check
    // info().compiledWithOnnxRuntime / isModelLoaded() to tell why it is empty.
    return ImageRGBAF(frame.width(), frame.height(), PixelF{0.0f, 0.0f, 0.0f, 0.0f});
}

ImageRGBAF OnnxInferenceEngine::runInpainting(const ImageRGBAF& frame, const ImageRGBAF& mask, int inputSize) {
    if (frame.empty() || mask.empty()) return frame;
#ifdef VFX_ENABLE_ONNXRUNTIME
    if (modelLoaded_ && ortSession_) {
        auto* sess = static_cast<Ort::Session*>(ortSession_);
        auto imgData = imageToNCHW(frame, inputSize, inputSize, TensorNorm::ZeroToOne);
        auto mskData = maskToNCHW(mask, inputSize, inputSize);
        std::array<int64_t, 4> imgShape = {1, 3, inputSize, inputSize};
        std::array<int64_t, 4> mskShape = {1, 1, inputSize, inputSize};
        auto memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value inputs[2] = {
            Ort::Value::CreateTensor<float>(memInfo, imgData.data(), imgData.size(), imgShape.data(), 4),
            Ort::Value::CreateTensor<float>(memInfo, mskData.data(), mskData.size(), mskShape.data(), 4)};

        Ort::AllocatorWithDefaultOptions alloc;
        auto in0 = sess->GetInputNameAllocated(0, alloc);
        auto in1 = sess->GetInputNameAllocated(1, alloc);
        auto out0 = sess->GetOutputNameAllocated(0, alloc);
        const char* inNames[] = {in0.get(), in1.get()};
        const char* outNames[] = {out0.get()};

        auto outputs = sess->Run(Ort::RunOptions{nullptr}, inNames, inputs, 2, outNames, 1);
        const float* outPtr = outputs[0].GetTensorData<float>();
        size_t count = outputs[0].GetTensorTypeAndShapeInfo().GetElementCount();
        std::vector<float> outVec(outPtr, outPtr + count);
        return rgbTensorToImage(outVec, inputSize, inputSize, frame.width(), frame.height());
    }
#endif
    (void)inputSize;
    return Inpainting::contentAwareFill(frame, mask);
}

std::vector<DetectionBox> OnnxInferenceEngine::runObjectDetection(
    const ImageRGBAF& frame, int inputSize, float confThreshold, float iouThreshold) {
    std::vector<DetectionBox> raw;
    if (frame.empty()) return raw;
#ifdef VFX_ENABLE_ONNXRUNTIME
    if (modelLoaded_ && ortSession_) {
        auto* sess = static_cast<Ort::Session*>(ortSession_);
        auto imgData = imageToNCHW(frame, inputSize, inputSize, TensorNorm::ZeroToOne);
        std::array<int64_t, 4> shape = {1, 3, inputSize, inputSize};
        auto memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        auto inTensor = Ort::Value::CreateTensor<float>(memInfo, imgData.data(), imgData.size(), shape.data(), 4);

        Ort::AllocatorWithDefaultOptions alloc;
        auto in0 = sess->GetInputNameAllocated(0, alloc);
        auto out0 = sess->GetOutputNameAllocated(0, alloc);
        const char* inNames[] = {in0.get()};
        const char* outNames[] = {out0.get()};

        auto outputs = sess->Run(Ort::RunOptions{nullptr}, inNames, &inTensor, 1, outNames, 1);
        auto outShape = outputs[0].GetTensorTypeAndShapeInfo().GetShape();
        const float* data = outputs[0].GetTensorData<float>();
        // Standard YOLO [1, 4+numClasses, numAnchors]
        if (outShape.size() == 3 && outShape[1] > 4) {
            int channels = static_cast<int>(outShape[1]);
            int anchors = static_cast<int>(outShape[2]);
            for (int a = 0; a < anchors; ++a) {
                float bestScore = 0.0f;
                int bestCls = -1;
                for (int c = 4; c < channels; ++c) {
                    float sc = data[c * anchors + a];
                    if (sc > bestScore) { bestScore = sc; bestCls = c - 4; }
                }
                if (bestScore >= confThreshold) {
                    float cx = data[0 * anchors + a] / inputSize;
                    float cy = data[1 * anchors + a] / inputSize;
                    float bw = data[2 * anchors + a] / inputSize;
                    float bh = data[3 * anchors + a] / inputSize;
                    raw.push_back(DetectionBox{cx - bw * 0.5f, cy - bh * 0.5f, bw, bh, bestScore, bestCls});
                }
            }
        }
        return applyNMS(std::move(raw), iouThreshold);
    }
#endif
    (void)inputSize; (void)confThreshold; (void)iouThreshold;
    return raw;
}

} // namespace ai
} // namespace vfx
