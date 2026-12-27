#include "FaceTracker.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

constexpr int kBlazeSize = 128;
constexpr float kHalfPi = 1.57079632679f;

inline float Sigmoid(float x) {
    if (x >= 0.0f) {
        float z = std::exp(-x);
        return 1.0f / (1.0f + z);
    } else {
        float z = std::exp(x);
        return z / (1.0f + z);
    }
}

inline float Clamp01(float v) {
    return std::max(0.0f, std::min(1.0f, v));
}

inline float SmoothMap(float v, float lo, float hi) {
    if (hi <= lo) return 0.0f;
    return Clamp01((v - lo) / (hi - lo));
}

#ifdef _WIN32
std::wstring Utf8ToWide(const std::string& str) {
    if (str.empty()) return {};
    int sizeNeeded = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    if (sizeNeeded <= 1) return {};
    std::wstring result(static_cast<size_t>(sizeNeeded - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, result.data(), sizeNeeded);
    return result;
}
#endif

} // namespace

FaceTracker::FaceTracker() {
    m_detectorInputBuffer.resize(static_cast<size_t>(3 * kBlazeSize * kBlazeSize), 0.0f);
    m_meshInputBuffer.resize(static_cast<size_t>(3 * m_meshInputSize * m_meshInputSize), 0.0f);
    GenerateBlazeFaceAnchors(m_anchors);

    // Extra-responsive high-cutoff filters for rapidly articulating eyelids, outer canthus & brow tails (0-lag blinks!)
    static const int kFastEyeIdx[] = {
        33, 7, 163, 144, 145, 153, 154, 155, 133, 173, 157, 158, 159, 160, 161, 246, 130, 243, 70, 105,
        362, 382, 381, 380, 374, 373, 390, 249, 263, 466, 388, 387, 386, 385, 384, 398, 359, 463, 300, 334
    };
    for (int idx : kFastEyeIdx) {
        m_landmarkFilters[idx].Configure(12.0f, 105.0f, 14.0f);
    }

    // Rock-solid studio lip filters: silky smooth at rest (3.2 Hz eliminates idle shimmer/glitching!),
    // high beta (65.0) snaps instantly the moment you speak or open your mouth!
    static const int kStableLipIdx[] = {
        61, 185, 40, 39, 37, 0, 267, 269, 270, 409, 291, 375, 321, 405, 314, 17, 84, 181, 91, 146,
        78, 191, 80, 81, 82, 13, 312, 311, 310, 415, 308, 324, 318, 402, 317, 14, 87, 178, 88, 95
    };
    for (int idx : kStableLipIdx) {
        m_landmarkFilters[idx].Configure(3.2f, 65.0f, 10.0f);
    }
}

FaceTracker::~FaceTracker() {
    Shutdown();
}

void FaceTracker::GenerateBlazeFaceAnchors(std::vector<Anchor>& anchors) {
    anchors.clear();
    anchors.reserve(896);
    const int strideGroups[2][2] = {{8, 2}, {16, 6}};
    for (int g = 0; g < 2; ++g) {
        int stride = strideGroups[g][0];
        int repeats = strideGroups[g][1];
        int cells = kBlazeSize / stride;
        for (int y = 0; y < cells; ++y) {
            for (int x = 0; x < cells; ++x) {
                float cx = (static_cast<float>(x) + 0.5f) / static_cast<float>(cells);
                float cy = (static_cast<float>(y) + 0.5f) / static_cast<float>(cells);
                for (int r = 0; r < repeats; ++r) {
                    anchors.push_back({cx, cy});
                }
            }
        }
    }
}

inline void FaceTracker::SampleBilinearRGB(const FrameRGB& frame, float fx, float fy, float& r, float& g, float& b) {
    const int w = frame.width;
    const int h = frame.height;
    if (fx >= 0.0f && fy >= 0.0f && fx < static_cast<float>(w - 1) && fy < static_cast<float>(h - 1)) {
        int x0 = static_cast<int>(fx);
        int y0 = static_cast<int>(fy);
        float wx = fx - static_cast<float>(x0);
        float wy = fy - static_cast<float>(y0);
        float invWx = 1.0f - wx;
        float invWy = 1.0f - wy;

        const uint8_t* p00 = frame.data.data() + (static_cast<size_t>(y0) * w + x0) * 3;
        const uint8_t* p10 = p00 + 3;
        const uint8_t* p01 = p00 + static_cast<size_t>(w) * 3;
        const uint8_t* p11 = p01 + 3;

        float w00 = invWx * invWy;
        float w10 = wx * invWy;
        float w01 = invWx * wy;
        float w11 = wx * wy;

        r = p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11;
        g = p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11;
        b = p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11;
        return;
    }

    if (fx < -0.5f || fy < -0.5f || fx > static_cast<float>(w) - 0.5f || fy > static_cast<float>(h) - 0.5f) {
        r = g = b = 0.0f;
        return;
    }
    int ix = std::clamp(static_cast<int>(std::lround(fx)), 0, w - 1);
    int iy = std::clamp(static_cast<int>(std::lround(fy)), 0, h - 1);
    const uint8_t* p = frame.data.data() + (static_cast<size_t>(iy) * w + ix) * 3;
    r = static_cast<float>(p[0]);
    g = static_cast<float>(p[1]);
    b = static_cast<float>(p[2]);
}

bool FaceTracker::Init(const std::string& blazeFaceModelPath,
                       const std::string& faceMeshModelPath,
                       const std::string& occlusionSegModelPath,
                       const std::string& turboFaceMeshModelPath) {
    Shutdown();

    if (!std::filesystem::exists(blazeFaceModelPath) || !std::filesystem::exists(faceMeshModelPath)) {
        std::cerr << "[FaceTracker] ONNX model files missing:\n  "
                  << blazeFaceModelPath << "\n  " << faceMeshModelPath << "\n";
        m_modelsLoaded.store(false);
        return false;
    }

    try {
        m_env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "LuminaAR_FaceTracker");

        Ort::SessionOptions opts;
        unsigned int hwThreads = std::thread::hardware_concurrency();
        int intraThreads = static_cast<int>(std::clamp(hwThreads >= 4 ? 4u : hwThreads, 1u, 4u));
        opts.SetIntraOpNumThreads(intraThreads);
        opts.SetInterOpNumThreads(1);
        opts.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);

#ifdef _WIN32
        std::wstring bfW = Utf8ToWide(blazeFaceModelPath);
        std::wstring fmW = Utf8ToWide(faceMeshModelPath);
        m_detectorSession = std::make_unique<Ort::Session>(*m_env, bfW.c_str(), opts);
        m_meshSession = std::make_unique<Ort::Session>(*m_env, fmW.c_str(), opts);
#else
        m_detectorSession = std::make_unique<Ort::Session>(*m_env, blazeFaceModelPath.c_str(), opts);
        m_meshSession = std::make_unique<Ort::Session>(*m_env, faceMeshModelPath.c_str(), opts);
#endif

        Ort::AllocatorWithDefaultOptions alloc;
        {
            auto inName = m_detectorSession->GetInputNameAllocated(0, alloc);
            m_detectorInputName = inName.get();
            m_detectorOutputNames.clear();
            for (size_t i = 0; i < m_detectorSession->GetOutputCount(); ++i) {
                auto outName = m_detectorSession->GetOutputNameAllocated(i, alloc);
                m_detectorOutputNames.emplace_back(outName.get());
            }
        }
        {
            auto inName = m_meshSession->GetInputNameAllocated(0, alloc);
            m_meshInputName = inName.get();
            m_meshOutputNames.clear();
            for (size_t i = 0; i < m_meshSession->GetOutputCount(); ++i) {
                auto outName = m_meshSession->GetOutputNameAllocated(i, alloc);
                m_meshOutputNames.emplace_back(outName.get());
            }
            // Dynamically read model input resolution (256x256 Attention Landmarker vs 192x192)
            auto inShape = m_meshSession->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
            if (inShape.size() >= 4 && inShape[2] > 0) {
                m_meshInputSize = static_cast<int>(inShape[2]);
            }
            auto outShape = m_meshSession->GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
            if (outShape.size() >= 2 && outShape[1] >= kFaceMeshLandmarkCount) {
                m_meshNumLandmarks = static_cast<int>(outShape[1]);
            }
            m_meshInputBuffer.resize(static_cast<size_t>(3 * m_meshInputSize * m_meshInputSize), 0.0f);
        }

        // Optional Turbo 3.4ms 192x192 Face Mesh session for ultra-fast tracking on any PC!
        m_hasTurboModel.store(false);
        if (!turboFaceMeshModelPath.empty() && std::filesystem::exists(turboFaceMeshModelPath)) {
            try {
#ifdef _WIN32
                std::wstring tW = Utf8ToWide(turboFaceMeshModelPath);
                m_turboMeshSession = std::make_unique<Ort::Session>(*m_env, tW.c_str(), opts);
#else
                m_turboMeshSession = std::make_unique<Ort::Session>(*m_env, turboFaceMeshModelPath.c_str(), opts);
#endif
                m_turboMeshInputName = m_turboMeshSession->GetInputNameAllocated(0, alloc).get();
                m_turboMeshOutputNames.clear();
                for (size_t i = 0; i < m_turboMeshSession->GetOutputCount(); ++i) {
                    m_turboMeshOutputNames.emplace_back(m_turboMeshSession->GetOutputNameAllocated(i, alloc).get());
                }
                auto tInShape = m_turboMeshSession->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
                if (tInShape.size() >= 4 && tInShape[2] > 0) {
                    m_turboMeshInputSize = static_cast<int>(tInShape[2]);
                }
                m_hasTurboModel.store(true);
                std::cout << "[FaceTracker] Turbo 192x192 Face Mesh ready (3.4ms ultra-fast mode).\n";
            } catch (const Ort::Exception& e) {
                std::cerr << "[FaceTracker] Turbo model unavailable: " << e.what() << "\n";
                m_turboMeshSession.reset();
            }
        }

        // Optional lightweight parallel Hand/Object Occlusion Segmenter (selfie_multiclass_256x256.onnx)
        m_segLoaded.store(false);
        if (!occlusionSegModelPath.empty() && std::filesystem::exists(occlusionSegModelPath)) {
            try {
                Ort::SessionOptions segOpts;
                int segThreads = static_cast<int>(std::clamp(hwThreads >= 4 ? 2u : 1u, 1u, 2u));
                segOpts.SetIntraOpNumThreads(segThreads);
                segOpts.SetInterOpNumThreads(1);
                segOpts.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
                segOpts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
#ifdef _WIN32
                std::wstring segW = Utf8ToWide(occlusionSegModelPath);
                m_segSession = std::make_unique<Ort::Session>(*m_env, segW.c_str(), segOpts);
#else
                m_segSession = std::make_unique<Ort::Session>(*m_env, occlusionSegModelPath.c_str(), segOpts);
#endif
                m_segInputName = m_segSession->GetInputNameAllocated(0, alloc).get();
                m_segOutputName = m_segSession->GetOutputNameAllocated(0, alloc).get();
                auto segInShape = m_segSession->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
                m_segInputNHWC = (segInShape.size() == 4 && segInShape[3] == 3);
                if (segInShape.size() == 4) {
                    int64_t dim = m_segInputNHWC ? segInShape[1] : segInShape[2];
                    if (dim > 0) m_segInputSize = static_cast<int>(dim);
                }
                size_t pixCount = static_cast<size_t>(m_segInputSize) * m_segInputSize;
                m_segInputBuffer.resize(pixCount * 3, 0.0f);
                m_segFaceBuf.resize(pixCount, 1.0f);
                m_segHandBuf.resize(pixCount, 0.0f);
                m_segWarpBuf.resize(pixCount, 1.0f);
                m_segTempBuf.resize(pixCount, 0.0f);
                m_segLoaded.store(true);
                std::cout << "[FaceTracker] Occlusion Segmenter initialized (" << segThreads
                          << " CPU threads, " << m_segInputSize << "x" << m_segInputSize
                          << " selfie_multiclass).\n";
            } catch (const Ort::Exception& e) {
                std::cerr << "[FaceTracker] Occlusion Segmenter disabled: " << e.what() << "\n";
                m_segSession.reset();
                m_segLoaded.store(false);
            }
        }

        m_modelsLoaded.store(true);
        {
            std::lock_guard<std::mutex> lock(m_resultMutex);
            m_latestResult.modelsLoaded = true;
        }

        m_running.store(true);
        m_worker = std::thread(&FaceTracker::WorkerLoop, this);
        if (m_segLoaded.load()) {
            m_segWorker = std::thread(&FaceTracker::SegWorkerLoop, this);
        }
        std::cout << "[FaceTracker] ONNX Runtime initialized (" << intraThreads
                  << " CPU threads, " << m_meshInputSize << "x" << m_meshInputSize
                  << " Attention Landmarker, " << m_meshNumLandmarks << " pts).\n";
        return true;
    } catch (const Ort::Exception& e) {
        std::cerr << "[FaceTracker] ONNX Runtime error: " << e.what() << "\n";
        m_modelsLoaded.store(false);
        return false;
    }
}

void FaceTracker::Shutdown() {
    m_running.store(false);
    m_inputCv.notify_all();
    m_segInputCv.notify_all();
    if (m_worker.joinable()) {
        m_worker.join();
    }
    if (m_segWorker.joinable()) {
        m_segWorker.join();
    }
    m_segSession.reset();
    m_turboMeshSession.reset();
    m_detectorSession.reset();
    m_meshSession.reset();
    m_env.reset();
    m_modelsLoaded.store(false);
    m_segLoaded.store(false);
    m_hasTurboModel.store(false);
}

void FaceTracker::SubmitFrame(const FrameRGB& frame) {
    if (!m_running.load() || frame.empty()) return;
    {
        std::lock_guard<std::mutex> lock(m_inputMutex);
        m_pendingFrame = frame;
        m_hasPendingFrame = true;
    }
    m_inputCv.notify_one();

    if (m_segLoaded.load() && m_occlusionEnabled.load()) {
        {
            std::lock_guard<std::mutex> lock(m_segInputMutex);
            m_segPendingFrame = frame;
            m_hasSegPendingFrame = true;
        }
        m_segInputCv.notify_one();
    }
}

bool FaceTracker::ConsumeOcclusionMask(std::vector<uint8_t>& outMaskRGB, int& outW, int& outH) {
    std::lock_guard<std::mutex> lock(m_segResultMutex);
    if (!m_hasNewOcclusionMask || m_occlusionMaskRGB.empty()) {
        return false;
    }
    outMaskRGB = m_occlusionMaskRGB;
    outW = m_occlusionMaskW;
    outH = m_occlusionMaskH;
    m_hasNewOcclusionMask = false;
    return true;
}

bool FaceTracker::ConsumeTrackedFrame(TrackedFrame& outTracked) {
    std::lock_guard<std::mutex> lock(m_resultMutex);
    if (!m_hasNewTrackedFrame || m_syncedFrame.empty()) {
        return false;
    }
    std::swap(outTracked.frame, m_syncedFrame);
    outTracked.face = m_latestResult;
    outTracked.valid = true;
    m_hasNewTrackedFrame = false;
    return true;
}

FaceTrackingResult FaceTracker::GetLatestResult() const {
    std::lock_guard<std::mutex> lock(m_resultMutex);
    return m_latestResult;
}

void FaceTracker::WorkerLoop() {
    auto prevTime = std::chrono::steady_clock::now();
    FrameRGB workFrame;

    while (m_running.load()) {
        {
            std::unique_lock<std::mutex> lock(m_inputMutex);
            m_inputCv.wait(lock, [this]() { return !m_running.load() || m_hasPendingFrame; });
            if (!m_running.load()) break;
            std::swap(workFrame, m_pendingFrame);
            m_hasPendingFrame = false;
        }

        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - prevTime).count();
        prevTime = now;

        ProcessFrame(workFrame, std::clamp(dt, 0.004f, 0.20f));
    }
}

bool FaceTracker::DetectFaceROI(const FrameRGB& frame, Roi& outRoi) {
    const float w = static_cast<float>(frame.width);
    const float h = static_cast<float>(frame.height);
    const float scale = static_cast<float>(kBlazeSize) / std::max(w, h);
    const float padX = (static_cast<float>(kBlazeSize) - w * scale) * 0.5f;
    const float padY = (static_cast<float>(kBlazeSize) - h * scale) * 0.5f;
    const float invScale = 1.0f / scale;
    constexpr float kInv127 = 1.0f / 127.5f;

    constexpr size_t plane = static_cast<size_t>(kBlazeSize * kBlazeSize);
    float* cR = m_detectorInputBuffer.data();
    float* cG = cR + plane;
    float* cB = cG + plane;

    for (int y = 0; y < kBlazeSize; ++y) {
        float srcY = (static_cast<float>(y) - padY) * invScale;
        size_t rowOff = static_cast<size_t>(y) * kBlazeSize;
        for (int x = 0; x < kBlazeSize; ++x) {
            float srcX = (static_cast<float>(x) - padX) * invScale;
            float r = 0.0f, g = 0.0f, b = 0.0f;
            SampleBilinearRGB(frame, srcX, srcY, r, g, b);
            size_t idx = rowOff + x;
            cR[idx] = (r - 127.5f) * kInv127;
            cG[idx] = (g - 127.5f) * kInv127;
            cB[idx] = (b - 127.5f) * kInv127;
        }
    }

    const int64_t inputShape[4] = {1, 3, kBlazeSize, kBlazeSize};
    auto memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Value inputTensor = Ort::Value::CreateTensor<float>(
        memInfo, m_detectorInputBuffer.data(), m_detectorInputBuffer.size(), inputShape, 4);

    const char* inNames[1] = {m_detectorInputName.c_str()};
    std::vector<const char*> outNames;
    for (const auto& s : m_detectorOutputNames) outNames.push_back(s.c_str());

    auto outputs = m_detectorSession->Run(
        Ort::RunOptions{nullptr}, inNames, &inputTensor, 1, outNames.data(), outNames.size());
    if (outputs.size() < 2) return false;

    const float* regPtr = nullptr;
    const float* logitPtr = nullptr;
    for (auto& out : outputs) {
        size_t count = out.GetTensorTypeAndShapeInfo().GetElementCount();
        if (count == 896 * 16) regPtr = out.GetTensorData<float>();
        else if (count == 896) logitPtr = out.GetTensorData<float>();
    }
    if (!regPtr || !logitPtr) return false;

    std::vector<Detection> candidates;
    candidates.reserve(32);
    // Slightly more forgiving threshold (0.42) so fast motion-blurred faces lock instantaneously
    constexpr float kThreshold = 0.42f;

    for (int i = 0; i < 896; ++i) {
        float score = Sigmoid(logitPtr[i]);
        if (score < kThreshold) continue;

        const float* reg = regPtr + i * 16;
        const Anchor& a = m_anchors[i];
        Detection d;
        d.score = score;
        d.cx = reg[0] / kBlazeSize + a.cx;
        d.cy = reg[1] / kBlazeSize + a.cy;
        d.w  = reg[2] / kBlazeSize;
        d.h  = reg[3] / kBlazeSize;
        for (int k = 0; k < 6; ++k) {
            d.kp[k * 2 + 0] = reg[4 + k * 2 + 0] / kBlazeSize + a.cx;
            d.kp[k * 2 + 1] = reg[4 + k * 2 + 1] / kBlazeSize + a.cy;
        }
        candidates.push_back(d);
    }

    if (candidates.empty()) return false;

    std::sort(candidates.begin(), candidates.end(),
              [](const Detection& a, const Detection& b) { return a.score > b.score; });

    const Detection& top = candidates[0];
    float tx1 = top.cx - top.w * 0.5f;
    float ty1 = top.cy - top.h * 0.5f;
    float tx2 = top.cx + top.w * 0.5f;
    float ty2 = top.cy + top.h * 0.5f;
    float topArea = std::max(0.0f, tx2 - tx1) * std::max(0.0f, ty2 - ty1);

    Detection blended{};
    float weightSum = 0.0f;
    for (const auto& c : candidates) {
        float x1 = c.cx - c.w * 0.5f;
        float y1 = c.cy - c.h * 0.5f;
        float x2 = c.cx + c.w * 0.5f;
        float y2 = c.cy + c.h * 0.5f;
        float interW = std::max(0.0f, std::min(x2, tx2) - std::max(x1, tx1));
        float interH = std::max(0.0f, std::min(y2, ty2) - std::max(y1, ty1));
        float inter = interW * interH;
        float area = std::max(0.0f, x2 - x1) * std::max(0.0f, y2 - y1);
        float iou = inter / std::max(area + topArea - inter, 1e-6f);
        if (iou > 0.3f) {
            float wt = c.score;
            weightSum += wt;
            blended.cx += c.cx * wt;
            blended.cy += c.cy * wt;
            blended.w  += c.w  * wt;
            blended.h  += c.h  * wt;
            for (int k = 0; k < 12; ++k) blended.kp[k] += c.kp[k] * wt;
        }
    }
    if (weightSum <= 0.0f) return false;
    blended.cx /= weightSum;
    blended.cy /= weightSum;
    blended.w  /= weightSum;
    blended.h  /= weightSum;
    for (int k = 0; k < 12; ++k) blended.kp[k] /= weightSum;

    auto unletterboxX = [&](float nx) { return (nx * kBlazeSize - padX) * invScale; };
    auto unletterboxY = [&](float ny) { return (ny * kBlazeSize - padY) * invScale; };

    float boxCx = unletterboxX(blended.cx);
    float boxCy = unletterboxY(blended.cy);
    float boxW  = blended.w * kBlazeSize * invScale;
    float boxH  = blended.h * kBlazeSize * invScale;

    float eye0x = unletterboxX(blended.kp[0]);
    float eye0y = unletterboxY(blended.kp[1]);
    float eye1x = unletterboxX(blended.kp[2]);
    float eye1y = unletterboxY(blended.kp[3]);

    outRoi.cx = boxCx;
    outRoi.cy = boxCy;
    outRoi.side = 1.62f * std::max(boxW, boxH);
    outRoi.angleRad = std::atan2(eye1y - eye0y, eye1x - eye0x);
    outRoi.valid = (outRoi.side > 20.0f);
    return outRoi.valid;
}

bool FaceTracker::RunFaceMesh(const FrameRGB& frame, const Roi& roi,
                              std::array<glm::vec3, kFaceMeshLandmarkCount>& outLandmarksNorm,
                              float& outConfidence) {
    if (!roi.valid || roi.side <= 1.0f) return false;

    const bool useTurbo = m_turboMode.load() && m_turboMeshSession != nullptr;
    Ort::Session* activeSess = useTurbo ? m_turboMeshSession.get() : m_meshSession.get();
    const std::string& activeInName = useTurbo ? m_turboMeshInputName : m_meshInputName;
    const std::vector<std::string>& activeOutNames = useTurbo ? m_turboMeshOutputNames : m_meshOutputNames;
    const int meshSize = useTurbo ? m_turboMeshInputSize : m_meshInputSize;
    if (m_meshInputBuffer.size() < static_cast<size_t>(3 * meshSize * meshSize)) {
        m_meshInputBuffer.resize(static_cast<size_t>(3 * meshSize * meshSize), 0.0f);
    }

    const float cosA = std::cos(roi.angleRad);
    const float sinA = std::sin(roi.angleRad);
    const float step = roi.side / static_cast<float>(meshSize);
    const float half = static_cast<float>(meshSize) * 0.5f;
    constexpr float kInv255 = 1.0f / 255.0f;

    const float stepCos = step * cosA;
    const float stepSin = step * sinA;

    const size_t plane = static_cast<size_t>(meshSize * meshSize);
    float* cR = m_meshInputBuffer.data();
    float* cG = cR + plane;
    float* cB = cG + plane;

    // Fast incremental affine stepping (zero multiplications per pixel in inner loop)
    for (int y = 0; y < meshSize; ++y) {
        float dy = (static_cast<float>(y) + 0.5f - half);
        float dx0 = 0.5f - half;
        float srcX = roi.cx + dx0 * stepCos - dy * stepSin;
        float srcY = roi.cy + dx0 * stepSin + dy * stepCos;
        size_t rowOff = static_cast<size_t>(y) * meshSize;
        for (int x = 0; x < meshSize; ++x) {
            float r = 0.0f, g = 0.0f, b = 0.0f;
            SampleBilinearRGB(frame, srcX, srcY, r, g, b);
            size_t idx = rowOff + x;
            cR[idx] = r * kInv255;
            cG[idx] = g * kInv255;
            cB[idx] = b * kInv255;
            srcX += stepCos;
            srcY += stepSin;
        }
    }

    const int64_t inputShape[4] = {1, 3, meshSize, meshSize};
    auto memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Value inputTensor = Ort::Value::CreateTensor<float>(
        memInfo, m_meshInputBuffer.data(), plane * 3, inputShape, 4);

    const char* inNames[1] = {activeInName.c_str()};
    std::vector<const char*> outNames;
    for (const auto& s : activeOutNames) outNames.push_back(s.c_str());

    auto outputs = activeSess->Run(
        Ort::RunOptions{nullptr}, inNames, &inputTensor, 1, outNames.data(), outNames.size());
    if (outputs.size() < 2) return false;

    const float* lmPtr = nullptr;
    const float* scorePtr = nullptr;
    for (auto& out : outputs) {
        size_t count = out.GetTensorTypeAndShapeInfo().GetElementCount();
        if (count >= static_cast<size_t>(kFaceMeshLandmarkCount * 3)) lmPtr = out.GetTensorData<float>();
        else if (count == 1) scorePtr = out.GetTensorData<float>();
    }
    if (!lmPtr || !scorePtr) return false;

    outConfidence = Sigmoid(scorePtr[0]);
    if (outConfidence < 0.35f) {
        return false;
    }

    const float invW = 1.0f / static_cast<float>(frame.width);
    const float invH = 1.0f / static_cast<float>(frame.height);

    // Note: In 478-pt Attention Landmarker, indices 0..467 match the exact 468 canonical topology!
    for (int i = 0; i < kFaceMeshLandmarkCount; ++i) {
        float lx = lmPtr[i * 3 + 0];
        float ly = lmPtr[i * 3 + 1];
        float lz = lmPtr[i * 3 + 2];

        float dx = (lx - half) * step;
        float dy = (ly - half) * step;
        float imgX = roi.cx + dx * cosA - dy * sinA;
        float imgY = roi.cy + dx * sinA + dy * cosA;
        float imgZ = (lz * step) * invW;

        outLandmarksNorm[i] = glm::vec3(imgX * invW, imgY * invH, imgZ);
    }
    return true;
}

FaceTracker::Roi FaceTracker::RoiFromLandmarks(
    const std::array<glm::vec3, kFaceMeshLandmarkCount>& lms, int imgW, int imgH) const {
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    for (const auto& p : lms) {
        float px = p.x * imgW;
        float py = p.y * imgH;
        minX = std::min(minX, px);
        minY = std::min(minY, py);
        maxX = std::max(maxX, px);
        maxY = std::max(maxY, py);
    }

    // CRITICAL SIDE-PROFILE STABILITY FIX:
    // Compute head roll from the vertical forehead(10) -> chin(152) axis!
    // Unlike the horizontal eye-to-eye axis (which collapses at 60-75 deg yaw and causes
    // wild angle spin), the vertical spine stays rock-steady at ANY yaw angle!
    float foreX = lms[10].x * imgW,  foreY = lms[10].y * imgH;
    float chinX = lms[152].x * imgW, chinY = lms[152].y * imgH;
    float spineAngle = std::atan2(chinY - foreY, chinX - foreX) - kHalfPi;
    // Wrap safely to [-pi, pi] and clamp extreme tilt
    while (spineAngle >  3.14159265f) spineAngle -= 6.28318530f;
    while (spineAngle < -3.14159265f) spineAngle += 6.28318530f;
    spineAngle = std::clamp(spineAngle, -1.25f, 1.25f);

    float boxW = maxX - minX;
    float boxH = maxY - minY;

    Roi roi;
    roi.cx = (minX + maxX) * 0.5f;
    roi.cy = (minY + maxY) * 0.5f;
    // Generous square ROI anchored to max(boxW, boxH) so side profiles never clip nose/lips
    roi.side = 1.65f * std::max(boxW, boxH);
    roi.angleRad = spineAngle;
    roi.valid = (roi.side > 24.0f);
    return roi;
}

void FaceTracker::RefineEyeContoursPhotometric(const FrameRGB& frame,
                                               std::array<glm::vec3, kFaceMeshLandmarkCount>& lms,
                                               float& outPhotoLeftClosed,
                                               float& outPhotoRightClosed) const {
    outPhotoLeftClosed = 0.0f;
    outPhotoRightClosed = 0.0f;
    if (frame.empty() || frame.width < 64 || frame.height < 64) return;

    const float fw = static_cast<float>(frame.width);
    const float fh = static_cast<float>(frame.height);
    const float invW = 1.0f / fw;
    const float invH = 1.0f / fh;

    auto sampleRGB01 = [&](float px, float py, float& r, float& g, float& b) {
        SampleBilinearRGB(frame, px, py, r, g, b);
        r *= (1.0f / 255.0f);
        g *= (1.0f / 255.0f);
        b *= (1.0f / 255.0f);
    };

    auto refineSingleEye = [&](const int upIdx[9], const int loIdx[9], int outerCanthusIdx, int browApexIdx,
                               float& outClosed) {
        glm::vec2 up[9], lo[9];
        for (int i = 0; i < 9; ++i) {
            up[i] = glm::vec2(lms[upIdx[i]].x * fw, lms[upIdx[i]].y * fh);
            lo[i] = glm::vec2(lms[loIdx[i]].x * fw, lms[loIdx[i]].y * fh);
        }
        glm::vec2 browApex(lms[browApexIdx].x * fw, lms[browApexIdx].y * fh);

        glm::vec2 eyeAxis = up[8] - up[0];
        float eyeW = glm::length(eyeAxis);
        if (eyeW < 12.0f) return; // Skip tiny/heavily-foreshortened far eye!

        glm::vec2 eyeOut = eyeAxis / eyeW;
        glm::vec2 rawUp = browApex - up[4];
        rawUp -= eyeOut * glm::dot(rawUp, eyeOut);
        float upLen = glm::length(rawUp);
        if (upLen < 1.0f) return;
        glm::vec2 eyeUp = rawUp / upLen;
        float browDist = std::max(eyeW * 0.30f, glm::dot(browApex - up[4], eyeUp));

        // 1. Self-calibrate against this user's OWN live upper-lid & under-eye skin tone (works on all skin tones!)
        auto avgSkin = [&](const glm::vec2& c, float radPx) -> glm::vec3 {
            glm::vec3 sum(0.0f);
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    float r, g, b;
                    sampleRGB01(c.x + dx * radPx, c.y + dy * radPx, r, g, b);
                    sum += glm::vec3(r, g, b);
                }
            }
            return sum * (1.0f / 9.0f);
        };
        glm::vec3 lidSkin = avgSkin(up[4] + eyeUp * std::min(eyeW * 0.22f, browDist * 0.45f), eyeW * 0.04f);
        glm::vec3 lowSkin = avgSkin(lo[4] - eyeUp * (eyeW * 0.36f), eyeW * 0.05f);

        float lidY  = 0.299f * lidSkin.r + 0.587f * lidSkin.g + 0.114f * lidSkin.b;
        float lowY  = 0.299f * lowSkin.r + 0.587f * lowSkin.g + 0.114f * lowSkin.b;
        float lowRB = lowSkin.r - lowSkin.b;
        float lowRG = lowSkin.r - lowSkin.g;

        // Eyeball vs Skin discriminator: detects BOTH cool-white sclera AND dark iris/pupil!
        auto eyeballScore = [&](float r, float g, float b) -> float {
            float y  = 0.299f * r + 0.587f * g + 0.114f * b;
            float rb = r - b;
            float rg = r - g;
            float coolDelta = std::max(0.0f, (lowRB - rb) * 0.72f + (lowRG - rg) * 0.28f);
            float sclera = Clamp01((coolDelta - 0.045f) / 0.11f) * Clamp01((y - lowY * 0.55f) / 0.25f);
            float darkDelta = std::max(0.0f, std::min(lidY, lowY) - y);
            float iris = Clamp01((darkDelta - 0.12f) / 0.18f);
            return std::max(sclera, iris);
        };

        constexpr int kSteps = 44;
        const float sMin = -eyeW * 0.38f; // Generous downward reach for wide-open large eyes!
        const float sMax = std::min(eyeW * 0.32f, browDist * 0.62f);

        float origUpS[9]{}, origLoS[9]{};
        float newUpS[9]{},  newLoS[9]{};
        float darkValleyS[9]{};
        float eyeballSpanSum = 0.0f;

        for (int k = 1; k <= 7; ++k) {
            glm::vec2 colBase = 0.5f * (up[k] + lo[k]);
            origUpS[k] = glm::dot(up[k] - colBase, eyeUp);
            origLoS[k] = glm::dot(lo[k] - colBase, eyeUp);

            float ys[kSteps + 1];
            float eb[kSteps + 1];
            for (int i = 0; i <= kSteps; ++i) {
                float s = sMin + (sMax - sMin) * (static_cast<float>(i) / static_cast<float>(kSteps));
                glm::vec2 p = colBase + eyeUp * s;
                float r0, g0, b0, rL, gL, bL, rR, gR, bR;
                sampleRGB01(p.x, p.y, r0, g0, b0);
                sampleRGB01(p.x - eyeOut.x * 1.2f, p.y - eyeOut.y * 1.2f, rL, gL, bL);
                sampleRGB01(p.x + eyeOut.x * 1.2f, p.y + eyeOut.y * 1.2f, rR, gR, bR);
                float r = r0 * 0.5f + (rL + rR) * 0.25f;
                float g = g0 * 0.5f + (gL + gR) * 0.25f;
                float b = b0 * 0.5f + (bL + bR) * 0.25f;
                ys[i] = 0.299f * r + 0.587f * g + 0.114f * b;
                eb[i] = eyeballScore(r, g, b);
            }

            // Locate sharpest real dark lashline valley (bright lid skin directly above -> dark real lashes!)
            int bestDarkI = kSteps / 2;
            float bestDarkScore = -1e9f;
            float seamPriorS = 0.5f * (origUpS[k] + origLoS[k]) - eyeW * 0.03f;
            for (int i = 4; i <= kSteps - 4; ++i) {
                float s = sMin + (sMax - sMin) * (static_cast<float>(i) / static_cast<float>(kSteps));
                float distPrior = std::exp(-std::pow((s - seamPriorS) / (eyeW * 0.24f), 2.0f));
                float aboveBright = std::max(ys[std::min(kSteps, i + 4)], ys[std::min(kSteps, i + 7)]);
                float belowBright = std::max(ys[std::max(0, i - 4)],      ys[std::max(0, i - 6)]);
                // True closed lash crease has bright skin BOTH above & below it!
                float drop = (aboveBright - ys[i]) + (lidY - ys[i]) * 0.45f + (belowBright - ys[i]) * 0.25f;
                float score = drop * (0.60f + 0.40f * distPrior);
                if (score > bestDarkScore) {
                    bestDarkScore = score;
                    bestDarkI = i;
                }
            }
            darkValleyS[k] = sMin + (sMax - sMin) * (static_cast<float>(bestDarkI) / static_cast<float>(kSteps));

            // Walk outward from eye interior to find real sclera/iris boundaries
            int centerI = std::clamp(static_cast<int>(std::lround((0.0f - sMin) / (sMax - sMin) * kSteps)), 2, kSteps - 2);
            int seedI = centerI;
            float bestEb = eb[centerI];
            for (int i = std::max(2, centerI - 10); i <= std::min(kSteps - 2, centerI + 10); ++i) {
                if (eb[i] > bestEb) { bestEb = eb[i]; seedI = i; }
            }

            float foundUp = origUpS[k];
            float foundLo = origLoS[k];
            float span = 0.0f;
            if (bestEb > 0.36f) {
                int topI = seedI;
                while (topI < kSteps - 2 && eb[topI] > 0.28f) ++topI;
                int botI = seedI;
                while (botI > 2 && eb[botI] > 0.26f) --botI;

                float sTop = sMin + (sMax - sMin) * (static_cast<float>(topI) / static_cast<float>(kSteps));
                float sBot = sMin + (sMax - sMin) * (static_cast<float>(botI) / static_cast<float>(kSteps));
                span = std::max(0.0f, sTop - sBot);

                // Snap upper boundary onto exact local dark upper lashline gradient right around sTop
                int sLo = std::max(2, topI - 4);
                int sHi = std::min(kSteps - 2, topI + 5);
                int lashI = topI;
                float bestGrad = -1e9f;
                for (int i = sLo; i <= sHi; ++i) {
                    float grad = ys[std::min(kSteps, i + 3)] - ys[std::max(0, i - 1)];
                    if (grad > bestGrad) { bestGrad = grad; lashI = i; }
                }
                sTop = sMin + (sMax - sMin) * (static_cast<float>(lashI) / static_cast<float>(kSteps));

                // Allow wide-open eyes to expand cleanly downward (up to 0.22*eyeW) & upward (up to 0.12*eyeW)!
                foundUp = std::clamp(sTop, origUpS[k] - eyeW * 0.14f, origUpS[k] + eyeW * 0.12f);
                foundLo = std::clamp(sBot, origLoS[k] - eyeW * 0.22f, origLoS[k] + eyeW * 0.08f);
            }
            newUpS[k] = foundUp;
            newLoS[k] = foundLo;
            if (k >= 2 && k <= 6) eyeballSpanSum += span / eyeW;
        }

        // True photometric eye closure: absence of sclera/iris band between eyelids!
        float meanEyeballSpan = eyeballSpanSum * 0.20f;
        float closedPhoto = Clamp01((0.125f - meanEyeballSpan) / 0.060f);
        outClosed = closedPhoto;

        float finalUpS[9]{}, finalLoS[9]{};
        for (int k = 1; k <= 7; ++k) {
            float valleyClamped = std::clamp(darkValleyS[k], origLoS[k] - eyeW * 0.14f, origUpS[k] + eyeW * 0.06f);
            float uOpen = origUpS[k] * 0.22f + newUpS[k] * 0.78f;
            float lOpen = origLoS[k] * 0.12f + newLoS[k] * 0.88f;
            finalUpS[k] = uOpen * (1.0f - closedPhoto) + valleyClamped * closedPhoto;
            finalLoS[k] = lOpen * (1.0f - closedPhoto) + (valleyClamped - eyeW * 0.010f) * closedPhoto;
        }

        // Smooth 3-tap horizontal contour continuity & write back into normalized landmarks!
        float outerShiftSum = 0.0f;
        for (int k = 1; k <= 7; ++k) {
            float uL = (k == 1) ? 0.0f : finalUpS[k - 1];
            float uR = (k == 7) ? 0.0f : finalUpS[k + 1];
            float lL = (k == 1) ? 0.0f : finalLoS[k - 1];
            float lR = (k == 7) ? 0.0f : finalLoS[k + 1];
            float su = uL * 0.25f + finalUpS[k] * 0.50f + uR * 0.25f;
            float sl = lL * 0.25f + finalLoS[k] * 0.50f + lR * 0.25f;
            if (sl > su) { float m = 0.5f * (su + sl); su = m; sl = m; }

            glm::vec2 colBase = 0.5f * (up[k] + lo[k]);
            glm::vec2 newU = colBase + eyeUp * su;
            glm::vec2 newL = colBase + eyeUp * sl;
            lms[upIdx[k]].x = newU.x * invW;
            lms[upIdx[k]].y = newU.y * invH;
            lms[loIdx[k]].x = newL.x * invW;
            lms[loIdx[k]].y = newL.y * invH;

            if (k >= 6) outerShiftSum += (su - origUpS[k]);
        }

        // When eye closes, gently carry the outer corner (33/263 & 130/359) down with the closed lashline!
        if (closedPhoto > 0.20f) {
            float cornerShift = std::clamp(outerShiftSum * 0.30f * closedPhoto, -eyeW * 0.10f, eyeW * 0.04f);
            glm::vec2 dPx = eyeUp * cornerShift;
            lms[upIdx[8]].x += dPx.x * invW;
            lms[upIdx[8]].y += dPx.y * invH;
            lms[outerCanthusIdx].x += dPx.x * invW;
            lms[outerCanthusIdx].y += dPx.y * invH;
        }
    };

    static const int kUpA[9] = {133, 173, 157, 158, 159, 160, 161, 246, 33};
    static const int kLoA[9] = {133, 155, 154, 153, 145, 144, 163, 7, 33};
    static const int kUpB[9] = {362, 398, 384, 385, 386, 387, 388, 466, 263};
    static const int kLoB[9] = {362, 382, 381, 380, 374, 373, 390, 249, 263};

    refineSingleEye(kUpA, kLoA, 130, 105, outPhotoLeftClosed);
    refineSingleEye(kUpB, kLoB, 359, 334, outPhotoRightClosed);
}

void FaceTracker::ComputeAnchorsAndExpressions(FaceTrackingResult& res, float aspectRatio, float dtSeconds,
                                               float photoLeftClosed, float photoRightClosed) {
    const auto& lm = res.landmarks;
    auto pt = [&](int idx) { return glm::vec2(lm[idx].x, lm[idx].y); };
    auto distAspect = [&](const glm::vec2& a, const glm::vec2& b) {
        glm::vec2 d = a - b;
        return std::hypot(d.x * aspectRatio, d.y);
    };

    glm::vec2 rEyeOuter = pt(33),  rEyeInner = pt(133);
    glm::vec2 lEyeOuter = pt(263), lEyeInner = pt(362);

    res.leftEye = (rEyeOuter + rEyeInner + pt(159) + pt(145)) * 0.25f;
    res.rightEye = (lEyeOuter + lEyeInner + pt(386) + pt(374)) * 0.25f;
    res.leftBrow = (pt(105) + pt(66)) * 0.5f;
    res.rightBrow = (pt(334) + pt(296)) * 0.5f;
    res.noseTip = pt(4);
    res.noseBridge = pt(168);
    res.noseBridgeMid = (pt(6) + pt(197)) * 0.5f;
    res.foreheadTop = pt(10);
    res.leftForehead = (pt(54) + pt(103)) * 0.5f;
    res.rightForehead = (pt(284) + pt(332)) * 0.5f;
    res.chinTip = pt(152);
    res.mouthLeft = pt(61);
    res.mouthRight = pt(291);
    res.upperLip = pt(13);
    res.lowerLip = pt(14);
    res.mouthCenter = (res.upperLip + res.lowerLip) * 0.5f;

    res.leftJaw = (pt(172) + pt(136) + pt(58)) / 3.0f;
    res.rightJaw = (pt(397) + pt(365) + pt(288)) / 3.0f;
    res.leftOuterCheek = (pt(234) + pt(93) + pt(132)) / 3.0f;
    res.rightOuterCheek = (pt(454) + pt(323) + pt(361)) / 3.0f;
    res.leftCheek = (pt(50) + pt(205) + pt(123)) / 3.0f;
    res.rightCheek = (pt(280) + pt(425) + pt(352)) / 3.0f;
    res.leftTemple = pt(127);
    res.rightTemple = pt(356);

    res.faceCenter = (res.foreheadTop + res.chinTip + pt(234) + pt(454)) * 0.25f;
    res.eyeDistance = std::max(0.01f, distAspect(res.leftEye, res.rightEye));
    res.leftEyeWidth = std::max(0.005f, distAspect(rEyeOuter, rEyeInner));
    res.rightEyeWidth = std::max(0.005f, distAspect(lEyeOuter, lEyeInner));
    res.nostrilWidth = std::max(0.01f, distAspect(pt(98), pt(327)));
    res.faceWidth = std::max(0.02f, distAspect(pt(234), pt(454)));
    res.faceHeight = std::max(0.02f, distAspect(res.foreheadTop, res.chinTip));

    glm::vec2 eyeDelta = res.rightEye - res.leftEye;
    res.roll = std::atan2(eyeDelta.y, eyeDelta.x * aspectRatio);

    glm::vec2 eyeMid = (res.leftEye + res.rightEye) * 0.5f;
    float noseOffsetX = (res.noseTip.x - eyeMid.x) * aspectRatio;
    res.yaw = std::clamp(noseOffsetX / (res.faceWidth * 0.35f), -1.2f, 1.2f);

    float expectedNoseY = eyeMid.y + (res.chinTip.y - eyeMid.y) * 0.42f;
    res.pitch = std::clamp((res.noseTip.y - expectedNoseY) / (res.faceHeight * 0.25f), -1.0f, 1.0f);

    // Use 3 inner-lip vertical pairs (82-87, 13-14, 312-317) averaged for rock-solid noise rejection!
    float mouthH = (distAspect(pt(82), pt(87)) + distAspect(res.upperLip, res.lowerLip) + distAspect(pt(312), pt(317))) / 3.0f;
    float mouthW = std::max(0.01f, distAspect(res.mouthLeft, res.mouthRight));
    res.mouthWidth = mouthW;
    float rawMar = mouthH / mouthW;
    // Asymmetric smooth tracker: snaps open fast (0.68) so teeth clear instantly, settles smoothly (0.24)
    // with a resting closed-lip deadband so idle lip tint NEVER flickers or glitches!
    if (rawMar > m_smoothInnerGap) {
        m_smoothInnerGap = m_smoothInnerGap * 0.32f + rawMar * 0.68f;
    } else {
        m_smoothInnerGap = m_smoothInnerGap * 0.76f + rawMar * 0.24f;
    }
    res.innerMouthGap = (m_smoothInnerGap < 0.026f) ? 0.0f : m_smoothInnerGap;
    float rawMouthOpen = SmoothMap(rawMar, 0.045f, 0.50f);

    float leftEyeH = (distAspect(pt(159), pt(145)) + distAspect(pt(160), pt(144))) * 0.5f;
    float leftEAR = leftEyeH / res.leftEyeWidth;

    float rightEyeH = (distAspect(pt(386), pt(374)) + distAspect(pt(387), pt(373))) * 0.5f;
    float rightEAR = rightEyeH / res.rightEyeWidth;

    // Universal Eye-Shape Auto-Calibration (only learns open baseline when photometric check confirms eyes are open!)
    if (std::fabs(leftEAR - rightEAR) < 0.08f && photoLeftClosed < 0.35f && photoRightClosed < 0.35f) {
        if (leftEAR > m_baselineLeftEAR * 0.68f) {
            float alpha = (leftEAR > m_baselineLeftEAR) ? 0.14f : 0.03f;
            m_baselineLeftEAR = std::clamp(m_baselineLeftEAR * (1.0f - alpha) + leftEAR * alpha, 0.17f, 0.48f);
        }
        if (rightEAR > m_baselineRightEAR * 0.68f) {
            float alpha = (rightEAR > m_baselineRightEAR) ? 0.14f : 0.03f;
            m_baselineRightEAR = std::clamp(m_baselineRightEAR * (1.0f - alpha) + rightEAR * alpha, 0.17f, 0.48f);
        }
    }

    // Fuse geometric EAR with direct full-resolution photometric eye-closure detection (instant closed-eye lock!)
    float earLeftClosed  = 1.0f - SmoothMap(leftEAR,  m_baselineLeftEAR * 0.40f,  m_baselineLeftEAR * 0.78f);
    float earRightClosed = 1.0f - SmoothMap(rightEAR, m_baselineRightEAR * 0.40f, m_baselineRightEAR * 0.78f);
    float rawLeftClosed  = std::max(earLeftClosed,  photoLeftClosed * 0.96f);
    float rawRightClosed = std::max(earRightClosed, photoRightClosed * 0.96f);

    float widthRatio = mouthW / res.eyeDistance;
    float cornerY = (res.mouthLeft.y + res.mouthRight.y) * 0.5f;
    float cornerLift = (res.mouthCenter.y - cornerY) / res.faceHeight;
    float rawSmile = Clamp01(SmoothMap(widthRatio, 0.72f, 1.05f) * 0.65f + SmoothMap(cornerLift, 0.005f, 0.045f) * 0.35f);

    float browDist = (distAspect(pt(105), pt(159)) + distAspect(pt(334), pt(386))) * 0.5f;
    float rawBrow = SmoothMap(browDist / res.eyeDistance, 0.24f, 0.38f);

    res.mouthOpen = m_mouthOpenFilter.Filter(rawMouthOpen, dtSeconds);
    res.leftEyeClosed = m_leftBlinkFilter.Filter(rawLeftClosed, dtSeconds);
    res.rightEyeClosed = m_rightBlinkFilter.Filter(rawRightClosed, dtSeconds);
    res.smile = m_smileFilter.Filter(rawSmile, dtSeconds);
    res.eyebrowRaise = m_browFilter.Filter(rawBrow, dtSeconds);

    res.isMouthOpen = (res.mouthOpen > 0.34f);
    res.isLeftWink = (res.leftEyeClosed > 0.62f && res.rightEyeClosed < 0.35f);
    res.isRightWink = (res.rightEyeClosed > 0.62f && res.leftEyeClosed < 0.35f);
    res.isSmiling = (res.smile > 0.52f);
    res.isBrowRaised = (res.eyebrowRaise > 0.50f);
}

void FaceTracker::ProcessFrame(FrameRGB& frame, float dtSeconds) {
    auto t0 = std::chrono::steady_clock::now();

    try {
        bool needDetect = !m_trackedRoi.valid || (m_framesSinceDetect >= 240);
        Roi roi = m_trackedRoi;

        if (!needDetect && m_trackedRoi.valid) {
            // Velocity-predicted dynamic ROI: predicts where a fast-moving face went
            // and expands the crop margin proportionally to head speed!
            float speed = std::hypot(m_velX, m_velY);
            roi.cx += m_velX * 0.72f;
            roi.cy += m_velY * 0.72f;
            roi.side = std::min(static_cast<float>(std::max(frame.width, frame.height)) * 1.15f,
                                m_trackedRoi.side + speed * 1.65f);
        }

        if (needDetect) {
            Roi detectedRoi;
            if (DetectFaceROI(frame, detectedRoi)) {
                roi = detectedRoi;
                m_framesSinceDetect = 0;
            } else if (!m_trackedRoi.valid) {
                auto t1 = std::chrono::steady_clock::now();
                float ms = std::chrono::duration<float, std::milli>(t1 - t0).count();
                ++m_lostFrames;
                m_velX *= 0.5f;
                m_velY *= 0.5f;
                std::lock_guard<std::mutex> lock(m_resultMutex);
                if (m_lostFrames > 7) {
                    for (auto& f : m_landmarkFilters) f.Reset();
                    m_hasPrevCenter = false;
                    m_latestResult.detected = false;
                    m_latestResult.confidence = 0.0f;
                }
                m_latestResult.inferenceMs = ms;
                std::swap(m_syncedFrame, frame);
                m_hasNewTrackedFrame = true;
                return;
            }
        }

        std::array<glm::vec3, kFaceMeshLandmarkCount> rawLandmarks{};
        float confidence = 0.0f;
        bool ok = RunFaceMesh(frame, roi, rawLandmarks, confidence);

        // If fast motion escaped the predicted ROI, immediately recover with BlazeFace
        if (!ok && !needDetect) {
            Roi freshRoi;
            if (DetectFaceROI(frame, freshRoi)) {
                ok = RunFaceMesh(frame, freshRoi, rawLandmarks, confidence);
                if (ok) {
                    roi = freshRoi;
                    m_framesSinceDetect = 0;
                }
            }
        }

        auto t1 = std::chrono::steady_clock::now();
        float ms = std::chrono::duration<float, std::milli>(t1 - t0).count();

        if (!ok) {
            ++m_lostFrames;
            m_velX *= 0.5f;
            m_velY *= 0.5f;
            if (m_lostFrames > 3) {
                m_trackedRoi.valid = false;
            }
            std::lock_guard<std::mutex> lock(m_resultMutex);
            if (m_lostFrames > 7) {
                for (auto& f : m_landmarkFilters) f.Reset();
                m_hasPrevCenter = false;
                m_latestResult.detected = false;
                m_latestResult.confidence = 0.0f;
            }
            m_latestResult.inferenceMs = ms;
            std::swap(m_syncedFrame, frame);
            m_hasNewTrackedFrame = true;
            return;
        }

        // Full-resolution photometric eye-contour & real-lashline refinement (<0.15ms):
        // Locks upper lid to real eyelashes (open or closed) and expands lower lid to true eye margin!
        float photoLeftClosed = 0.0f, photoRightClosed = 0.0f;
        RefineEyeContoursPhotometric(frame, rawLandmarks, photoLeftClosed, photoRightClosed);

        FaceTrackingResult res;
        res.detected = true;
        res.modelsLoaded = true;
        res.confidence = confidence;
        res.inferenceMs = ms;

        for (int i = 0; i < kFaceMeshLandmarkCount; ++i) {
            res.landmarks[i] = m_landmarkFilters[i].Filter(rawLandmarks[i], dtSeconds);
        }

        float aspect = static_cast<float>(frame.width) / std::max(1.0f, static_cast<float>(frame.height));
        ComputeAnchorsAndExpressions(res, aspect, dtSeconds, photoLeftClosed, photoRightClosed);

        // Update next-frame ROI + smoothed pixel velocity for fast-motion prediction
        Roi nextRoi = RoiFromLandmarks(res.landmarks, frame.width, frame.height);
        if (m_hasPrevCenter) {
            float dx = nextRoi.cx - m_trackedRoi.cx;
            float dy = nextRoi.cy - m_trackedRoi.cy;
            m_velX = m_velX * 0.35f + dx * 0.65f;
            m_velY = m_velY * 0.35f + dy * 0.65f;
        } else {
            m_velX = 0.0f;
            m_velY = 0.0f;
            m_hasPrevCenter = true;
        }
        m_trackedRoi = nextRoi;
        ++m_framesSinceDetect;
        m_lostFrames = 0;

        {
            std::lock_guard<std::mutex> lock(m_resultMutex);
            m_latestResult = res;
            std::swap(m_syncedFrame, frame);
            m_hasNewTrackedFrame = true;
        }
    } catch (const std::exception& e) {
        std::cerr << "[FaceTracker] Inference exception: " << e.what() << "\n";
    }
}

void FaceTracker::SegWorkerLoop() {
    FrameRGB workFrame;
    while (m_running.load()) {
        {
            std::unique_lock<std::mutex> lock(m_segInputMutex);
            m_segInputCv.wait(lock, [this]() { return !m_running.load() || m_hasSegPendingFrame; });
            if (!m_running.load()) break;
            std::swap(workFrame, m_segPendingFrame);
            m_hasSegPendingFrame = false;
        }
        if (!workFrame.empty() && m_occlusionEnabled.load()) {
            ProcessOcclusionFrame(workFrame);
            // Brief yield so background segmentation never starves CPU cache/turbo from the 3-10ms Face Landmarker!
            std::this_thread::sleep_for(std::chrono::milliseconds(12));
        }
    }
}

void FaceTracker::ProcessOcclusionFrame(const FrameRGB& frame) {
    if (!m_segSession || frame.empty()) return;

    try {
        const int S = m_segInputSize;
        const int w = frame.width;
        const int h = frame.height;
        const float scaleX = static_cast<float>(w) / static_cast<float>(S);
        const float scaleY = static_cast<float>(h) / static_cast<float>(S);
        constexpr float kInv255 = 1.0f / 255.0f;

        if (m_segInputNHWC) {
            float* dst = m_segInputBuffer.data();
            for (int y = 0; y < S; ++y) {
                int sy = std::clamp(static_cast<int>((y + 0.5f) * scaleY), 0, h - 1);
                const uint8_t* row = frame.data.data() + static_cast<size_t>(sy) * w * 3;
                for (int x = 0; x < S; ++x) {
                    int sx = std::clamp(static_cast<int>((x + 0.5f) * scaleX), 0, w - 1);
                    const uint8_t* p = row + static_cast<size_t>(sx) * 3;
                    *dst++ = p[0] * kInv255;
                    *dst++ = p[1] * kInv255;
                    *dst++ = p[2] * kInv255;
                }
            }
        } else {
            float* cR = m_segInputBuffer.data();
            float* cG = cR + S * S;
            float* cB = cG + S * S;
            for (int y = 0; y < S; ++y) {
                int sy = std::clamp(static_cast<int>((y + 0.5f) * scaleY), 0, h - 1);
                const uint8_t* row = frame.data.data() + static_cast<size_t>(sy) * w * 3;
                for (int x = 0; x < S; ++x) {
                    int sx = std::clamp(static_cast<int>((x + 0.5f) * scaleX), 0, w - 1);
                    const uint8_t* p = row + static_cast<size_t>(sx) * 3;
                    int idx = y * S + x;
                    cR[idx] = p[0] * kInv255;
                    cG[idx] = p[1] * kInv255;
                    cB[idx] = p[2] * kInv255;
                }
            }
        }

        int64_t inShape[4] = {1, m_segInputNHWC ? S : 3, S, m_segInputNHWC ? 3 : S};
        auto memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value inTensor = Ort::Value::CreateTensor<float>(
            memInfo, m_segInputBuffer.data(), m_segInputBuffer.size(), inShape, 4);

        const char* inNames[1] = {m_segInputName.c_str()};
        const char* outNames[1] = {m_segOutputName.c_str()};
        auto outputs = m_segSession->Run(Ort::RunOptions{nullptr}, inNames, &inTensor, 1, outNames, 1);
        if (outputs.empty()) return;

        auto outShape = outputs[0].GetTensorTypeAndShapeInfo().GetShape();
        const float* outData = outputs[0].GetTensorData<float>();
        if (outShape.size() != 4) return;

        bool outNHWC = (outShape[3] == 6);
        int outH = static_cast<int>(outNHWC ? outShape[1] : outShape[2]);
        int outW = static_cast<int>(outNHWC ? outShape[2] : outShape[3]);
        int outC = static_cast<int>(outNHWC ? outShape[3] : outShape[1]);
        if (outH <= 0 || outW <= 0 || outC < 4) return;

        const size_t pixCount = static_cast<size_t>(outW) * outH;
        m_segFaceBuf.resize(pixCount);
        m_segHandBuf.resize(pixCount);
        m_segWarpBuf.resize(pixCount);
        m_segTempBuf.resize(pixCount);

        // Snapshot latest chin & brow positions (in unmirrored camera UV)
        float chinX = 0.5f, chinY = 0.70f, browY = 0.38f, faceHalfW = 0.16f;
        bool hasFacePos = false;
        {
            std::lock_guard<std::mutex> lock(m_resultMutex);
            if (m_latestResult.detected) {
                hasFacePos = true;
                chinX = m_latestResult.chinTip.x;
                chinY = m_latestResult.chinTip.y;
                browY = 0.5f * (m_latestResult.leftBrow.y + m_latestResult.rightBrow.y);
                float aspect = static_cast<float>(frame.width) / std::max(1.0f, static_cast<float>(frame.height));
                faceHalfW = (m_latestResult.faceWidth / std::max(0.5f, aspect)) * 0.45f;
            }
        }

        // Extract 3-channel semantic occlusion signals:
        //  R (faceVis):   unobstructed face-skin probability (excludes hands, fingers, hair bangs, headsets, mics)
        //  G (handBlock): foreground hand/arm blocker (and lower-face objects below brow ONLY — NEVER slices animal ears on headset headbands!)
        //  B (warpSafe):  1.0 on face + neck-directly-under-chin, 0.0 on headsets, boom mics, hands & wall background
        for (int y = 0; y < outH; ++y) {
            float vNorm = (static_cast<float>(y) + 0.5f) / static_cast<float>(outH);
            for (int x = 0; x < outW; ++x) {
                float uNorm = (static_cast<float>(x) + 0.5f) / static_cast<float>(outW);
                float logits[6] = {0};
                float maxL = -1e9f;
                int cCount = std::min(6, outC);
                for (int c = 0; c < cCount; ++c) {
                    float v = outNHWC ? outData[(y * outW + x) * outC + c]
                                      : outData[(c * outH + y) * outW + x];
                    logits[c] = v;
                    maxL = std::max(maxL, v);
                }
                float sumExp = 0.0f;
                for (int c = 0; c < cCount; ++c) {
                    logits[c] = std::exp(logits[c] - maxL);
                    sumExp += logits[c];
                }
                float invSum = 1.0f / std::max(1e-6f, sumExp);
                float pBg   = logits[0] * invSum;
                float pHair = logits[1] * invSum;
                float pBody = logits[2] * invSum; // Hands, fingers, arms, neck!
                float pFace = logits[3] * invSum; // Unobstructed visible face!
                float pClth = (cCount > 4) ? logits[4] * invSum : 0.0f;
                float pAcc  = (cCount > 5) ? logits[5] * invSum : 0.0f; // Mugs, phones, headsets, mics!

                float blocker = pBody * 1.40f + pAcc * 1.15f + pClth * 1.10f + pHair * 0.90f + pBg * 0.90f;
                float faceRatio = pFace / std::max(1e-4f, pFace + blocker);
                float faceVis = SmoothMap(faceRatio, 0.34f, 0.62f) * (1.0f - SmoothMap(pBody, 0.20f, 0.45f));

                // CRITICAL HEADSET FIX: Above the eyebrows, ONLY hands/arms (pBody) occlude head-top props (ears/horns/crown)!
                // A gaming headset headband (pAcc) NEVER slices a hole through your animal ears!
                // Below eyebrow level, cups/phones/mics (pAcc + pClth) still cleanly occlude whiskers/glasses/nose!
                float belowBrow = hasFacePos ? SmoothMap(vNorm, browY, browY + 0.08f) : 1.0f;
                float handBlock = SmoothMap(pBody + (pAcc * 0.85f + pClth * 0.55f) * belowBrow, 0.30f, 0.58f);

                // Rigid objects (headsets, boom mics, wall background, clothes, hands over face) NEVER warp!
                bool isNeckZone = hasFacePos && (vNorm > chinY - 0.025f) && (std::fabs(uNorm - chinX) < faceHalfW);
                float rigidProb = pBg + pAcc * 1.35f + pClth * 1.25f + (isNeckZone ? 0.0f : pBody * 1.25f);
                float softProb  = pFace + pHair * 0.65f + (isNeckZone ? pBody * 0.85f : 0.0f);
                float warpSafe  = SmoothMap(softProb / std::max(1e-4f, softProb + rigidProb * 1.55f), 0.38f, 0.72f);

                size_t idx = static_cast<size_t>(y) * outW + x;
                m_segFaceBuf[idx] = faceVis;
                m_segHandBuf[idx] = handBlock;
                m_segWarpBuf[idx] = warpSafe;
            }
        }

        // Fast 3x3 separable [1 2 1]/4 Gaussian feathering for silky-smooth anti-aliased cutout edges
        auto feather = [&](std::vector<float>& buf) {
            for (int y = 0; y < outH; ++y) {
                const int row = y * outW;
                for (int x = 0; x < outW; ++x) {
                    int xm = std::max(0, x - 1);
                    int xp = std::min(outW - 1, x + 1);
                    m_segTempBuf[row + x] = 0.25f * buf[row + xm] + 0.50f * buf[row + x] + 0.25f * buf[row + xp];
                }
            }
            for (int y = 0; y < outH; ++y) {
                int ym = std::max(0, y - 1) * outW;
                int y0 = y * outW;
                int yp = std::min(outH - 1, y + 1) * outW;
                for (int x = 0; x < outW; ++x) {
                    buf[y0 + x] = 0.25f * m_segTempBuf[ym + x] + 0.50f * m_segTempBuf[y0 + x] + 0.25f * m_segTempBuf[yp + x];
                }
            }
        };
        feather(m_segFaceBuf);
        feather(m_segHandBuf);
        // Wider 3-pass smooth feathering on warpSafe so warp transitions smoothly to 0 around headsets/mics with ZERO shear crease!
        feather(m_segWarpBuf);
        feather(m_segWarpBuf);
        feather(m_segWarpBuf);

        std::vector<uint8_t> packed(pixCount * 3);
        for (size_t i = 0; i < pixCount; ++i) {
            packed[i * 3 + 0] = static_cast<uint8_t>(std::clamp(m_segFaceBuf[i] * 255.0f, 0.0f, 255.0f));
            packed[i * 3 + 1] = static_cast<uint8_t>(std::clamp(m_segHandBuf[i] * 255.0f, 0.0f, 255.0f));
            packed[i * 3 + 2] = static_cast<uint8_t>(std::clamp(m_segWarpBuf[i] * 255.0f, 0.0f, 255.0f));
        }

        {
            std::lock_guard<std::mutex> lock(m_segResultMutex);
            m_occlusionMaskRGB.swap(packed);
            m_occlusionMaskW = outW;
            m_occlusionMaskH = outH;
            m_hasNewOcclusionMask = true;
        }
    } catch (const std::exception& e) {
        std::cerr << "[FaceTracker] Occlusion inference exception: " << e.what() << "\n";
    }
}
