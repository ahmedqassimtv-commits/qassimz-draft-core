#pragma once

#include "vfx/image.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace vfx {
namespace ai {

enum class ExecutionProvider {
    Auto,
    DirectML,
    CUDA,
    CPU
};

enum class TensorNorm {
    ZeroToOne,     // [0..1]
    ImageNet,      // (x - mean) / std
    MinusOneToOne  // [-1..1]
};

struct DetectionBox {
    float x = 0.0f;      // normalized [0..1]
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float confidence = 0.0f;
    int classId = -1;
};

struct OnnxRuntimeInfo {
    bool compiledWithOnnxRuntime = false;
    ExecutionProvider activeProvider = ExecutionProvider::CPU;
    std::string providerName = "CPU Fallback (ONNX Runtime disabled at compile time)";
};

class OnnxInferenceEngine {
public:
    explicit OnnxInferenceEngine(ExecutionProvider provider = ExecutionProvider::Auto);
    ~OnnxInferenceEngine();

    OnnxInferenceEngine(const OnnxInferenceEngine&) = delete;
    OnnxInferenceEngine& operator=(const OnnxInferenceEngine&) = delete;

    const OnnxRuntimeInfo& info() const { return info_; }

    // Loads an open-source .onnx model file (e.g., MODNet, MobileSAM, LaMa, YOLO11)
    bool loadModel(const std::string& onnxPath, std::string& outError);
    void unloadModel();
    bool isModelLoaded() const { return modelLoaded_; }

    // Image <-> NCHW float32 tensor utilities
    static std::vector<float> imageToNCHW(
        const ImageRGBAF& img, int targetW, int targetH, TensorNorm norm = TensorNorm::ZeroToOne);

    static std::vector<float> maskToNCHW(
        const ImageRGBAF& maskImg, int targetW, int targetH);

    static ImageRGBAF maskTensorToImage(
        const std::vector<float>& tensor, int tensorW, int tensorH,
        int outW, int outH, bool applySigmoid = true);

    static ImageRGBAF rgbTensorToImage(
        const std::vector<float>& tensor, int tensorW, int tensorH, int outW, int outH);

    // Non-Maximum Suppression for object detection boxes (YOLO / RT-DETR)
    static std::vector<DetectionBox> applyNMS(
        std::vector<DetectionBox> boxes, float iouThreshold = 0.45f);

    // High-level open-source ONNX pipelines. Without ONNX Runtime compiled in
    // (info().compiledWithOnnxRuntime == false) or without a loaded model, no
    // inference happens: runSegmentation returns an empty matte, runInpainting
    // falls back to the non-ML diffusion fill in vfx/inpainting.hpp, and
    // runObjectDetection returns no boxes. Check info()/isModelLoaded() first.
    //
    // 1. Portrait / Subject Segmentation (MODNet / U2Net / MobileSAM: 512x512 NCHW -> alpha matte)
    ImageRGBAF runSegmentation(const ImageRGBAF& frame, int inputSize = 512);

    // 2. Object Removal / Inpainting (LaMa: 512x512 RGB + 1ch mask -> RGB; falls back to diffusion if no model)
    ImageRGBAF runInpainting(const ImageRGBAF& frame, const ImageRGBAF& mask, int inputSize = 512);

    // 3. Object Detection (YOLO11 / YOLOv8: 640x640 NCHW -> DetectionBox list with NMS)
    std::vector<DetectionBox> runObjectDetection(
        const ImageRGBAF& frame, int inputSize = 640, float confThreshold = 0.25f, float iouThreshold = 0.45f);

private:
    OnnxRuntimeInfo info_;
    // The provider the caller asked for. Kept so loadModel() can try to attach it and
    // then report what the session actually got, instead of what was requested.
    ExecutionProvider requestedProvider_ = ExecutionProvider::Auto;
    bool modelLoaded_ = false;
    std::string loadedModelPath_;
    void* ortEnv_ = nullptr;
    void* ortSession_ = nullptr;
};

} // namespace ai
} // namespace vfx
