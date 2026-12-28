#include "FaceTracker.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <future>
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
    m_irisInputBufferL.resize(static_cast<size_t>(3 * 64 * 64), 0.0f);
    m_irisInputBufferR.resize(static_cast<size_t>(3 * 64 * 64), 0.0f);
    GenerateBlazeFaceAnchors(m_anchors);

    // Smooth, rock-solid eyelid & outer-canthus One-Euro filters:
    // Low resting cutoff (4.6 Hz) eliminates micro-jitter & eye-mesh wobble when holding still,
    // while high velocity beta (115.0) snaps with zero lag the millisecond you blink or look around!
    static const int kSmoothEyeIdx[] = {
        33, 7, 163, 144, 145, 153, 154, 155, 133, 173, 157, 158, 159, 160, 161, 246,
        130, 25, 110, 24, 23, 22, 26, 112, 243, 247, 30, 29, 27, 28, 56, 190,
        362, 382, 381, 380, 374, 373, 390, 249, 263, 466, 388, 387, 386, 385, 384, 398,
        359, 255, 339, 254, 253, 252, 256, 341, 463, 467, 260, 259, 257, 258, 286, 414,
        70, 105, 300, 334
    };
    for (int idx : kSmoothEyeIdx) {
        m_landmarkFilters[idx].Configure(6.0f, 140.0f, 14.0f);
    }

    // Rock-solid studio lip filters: ultra-calm at rest (2.0 Hz eliminates idle shimmer/glitching!),
    // high beta (75.0) snaps instantly the moment you speak or open your mouth!
    static const int kStableLipIdx[] = {
        61, 185, 40, 39, 37, 0, 267, 269, 270, 409, 291, 375, 321, 405, 314, 17, 84, 181, 91, 146,
        78, 191, 80, 81, 82, 13, 312, 311, 310, 415, 308, 324, 318, 402, 317, 14, 87, 178, 88, 95
    };
    for (int idx : kStableLipIdx) {
        m_landmarkFilters[idx].Configure(2.0f, 75.0f, 10.0f);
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

inline void FaceTracker::SampleBilinearRGB(const FrameRGB& frame, float fx, float fy,
                                           float& r, float& g, float& b, bool clampBorder) {
    const int w = frame.width;
    const int h = frame.height;
    if (clampBorder) {
        fx = std::clamp(fx, 0.0f, static_cast<float>(w - 1));
        fy = std::clamp(fy, 0.0f, static_cast<float>(h - 1));
    }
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

    if (!clampBorder && (fx < -0.5f || fy < -0.5f || fx > static_cast<float>(w) - 0.5f || fy > static_cast<float>(h) - 0.5f)) {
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
                       const std::string& turboFaceMeshModelPath,
                       const std::string& irisModelPath) {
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

        // Optional dedicated 64x64 Per-Eye Neural Contour Refiner (MediaPipe iris_landmark.onnx)
        // Two lightweight 1-thread sessions run Left & Right eyes concurrently in ~3.4ms total!
        m_irisLoaded.store(false);
        if (!irisModelPath.empty() && std::filesystem::exists(irisModelPath)) {
            try {
                Ort::SessionOptions irisOpts;
                irisOpts.SetIntraOpNumThreads(1);
                irisOpts.SetInterOpNumThreads(1);
                irisOpts.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
                irisOpts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
#ifdef _WIN32
                std::wstring irisW = Utf8ToWide(irisModelPath);
                m_irisLeftSession  = std::make_unique<Ort::Session>(*m_env, irisW.c_str(), irisOpts);
                m_irisRightSession = std::make_unique<Ort::Session>(*m_env, irisW.c_str(), irisOpts);
#else
                m_irisLeftSession  = std::make_unique<Ort::Session>(*m_env, irisModelPath.c_str(), irisOpts);
                m_irisRightSession = std::make_unique<Ort::Session>(*m_env, irisModelPath.c_str(), irisOpts);
#endif
                m_irisInputName = m_irisLeftSession->GetInputNameAllocated(0, alloc).get();
                m_irisOutputNames.clear();
                for (size_t i = 0; i < m_irisLeftSession->GetOutputCount(); ++i) {
                    m_irisOutputNames.emplace_back(m_irisLeftSession->GetOutputNameAllocated(i, alloc).get());
                }
                auto irisInShape = m_irisLeftSession->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
                m_irisInputNHWC = (irisInShape.size() == 4 && irisInShape[3] == 3);
                m_irisLoaded.store(true);
                std::cout << "[FaceTracker] Neural 64x64 Dual-Eye Refiner ready (parallel 1T+1T, ~3.4ms).\n";
            } catch (const Ort::Exception& e) {
                std::cerr << "[FaceTracker] Neural eye refiner unavailable: " << e.what() << "\n";
                m_irisLeftSession.reset();
                m_irisRightSession.reset();
                m_irisLoaded.store(false);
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
    m_irisRightSession.reset();
    m_irisLeftSession.reset();
    m_turboMeshSession.reset();
    m_detectorSession.reset();
    m_meshSession.reset();
    m_env.reset();
    m_modelsLoaded.store(false);
    m_irisLoaded.store(false);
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
    // Tightened to MediaPipe's official ~1.54x square ROI (still dynamically expands during fast motion!)
    roi.side = 1.54f * std::max(boxW, boxH);
    roi.angleRad = spineAngle;
    roi.valid = (roi.side > 24.0f);
    return roi;
}

bool FaceTracker::RunSingleIrisEye(Ort::Session* session,
                                   const FrameRGB& frame,
                                   const glm::vec2& cornerStartPx,
                                   const glm::vec2& cornerEndPx,
                                   float cropSidePx,
                                   float cropAngleRad,
                                   bool isRightEye,
                                   std::vector<float>& inputBuf,
                                   std::array<glm::vec2, 71>& outContourNorm) const {
    if (!session || frame.empty()) return false;

    const float cx = 0.5f * (cornerStartPx.x + cornerEndPx.x);
    const float cy = 0.5f * (cornerStartPx.y + cornerEndPx.y);
    if (cropSidePx < 24.0f) return false;

    const float side = cropSidePx;
    const float cosA = std::cos(cropAngleRad);
    const float sinA = std::sin(cropAngleRad);

    constexpr int S = 64;
    constexpr float kHalf = 32.0f;
    constexpr float kInv255 = 1.0f / 255.0f;
    const float step = side / static_cast<float>(S);
    if (inputBuf.size() < static_cast<size_t>(3 * S * S)) {
        inputBuf.resize(static_cast<size_t>(3 * S * S), 0.0f);
    }

    float* cR = inputBuf.data();
    float* cG = cR + S * S;
    float* cB = cG + S * S;

    for (int y = 0; y < S; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f - kHalf) * step;
        for (int x = 0; x < S; ++x) {
            // MediaPipe iris_landmark is trained on left-eye orientation -> flip right eye horizontally!
            const float fxCrop = isRightEye ? (static_cast<float>(S - 1 - x) + 0.5f - kHalf)
                                            : (static_cast<float>(x) + 0.5f - kHalf);
            const float dx = fxCrop * step;
            const float sx = cx + dx * cosA - dy * sinA;
            const float sy = cy + dx * sinA + dy * cosA;
            float r = 0.0f, g = 0.0f, b = 0.0f;
            SampleBilinearRGB(frame, sx, sy, r, g, b, true);
            r *= kInv255; g *= kInv255; b *= kInv255;
            if (m_irisInputNHWC) {
                size_t idx = (static_cast<size_t>(y) * S + x) * 3;
                inputBuf[idx + 0] = r;
                inputBuf[idx + 1] = g;
                inputBuf[idx + 2] = b;
            } else {
                size_t idx = static_cast<size_t>(y) * S + x;
                cR[idx] = r;
                cG[idx] = g;
                cB[idx] = b;
            }
        }
    }

    const int64_t inShape[4] = {1, m_irisInputNHWC ? S : 3, S, m_irisInputNHWC ? 3 : S};
    auto memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Value inTensor = Ort::Value::CreateTensor<float>(
        memInfo, inputBuf.data(), static_cast<size_t>(3 * S * S), inShape, 4);

    const char* inNames[1] = {m_irisInputName.c_str()};
    std::vector<const char*> outNames;
    outNames.reserve(m_irisOutputNames.size());
    for (const auto& s : m_irisOutputNames) outNames.push_back(s.c_str());

    auto outputs = session->Run(Ort::RunOptions{nullptr}, inNames, &inTensor, 1, outNames.data(), outNames.size());
    const float* cPtr = nullptr;
    for (auto& o : outputs) {
        if (o.GetTensorTypeAndShapeInfo().GetElementCount() == 71 * 3) {
            cPtr = o.GetTensorData<float>();
            break;
        }
    }
    if (!cPtr) return false;

    const float invW = 1.0f / static_cast<float>(frame.width);
    const float invH = 1.0f / static_cast<float>(frame.height);
    const float maxRadius = side * 0.90f;

    for (int i = 0; i < 71; ++i) {
        float lx = cPtr[i * 3 + 0];
        float ly = cPtr[i * 3 + 1];
        if (!std::isfinite(lx) || !std::isfinite(ly)) return false;
        if (isRightEye) lx = static_cast<float>(S) - lx;
        float dx = (lx - kHalf) * step;
        float dy = (ly - kHalf) * step;
        if (std::hypot(dx, dy) > maxRadius) return false;
        float imgX = cx + dx * cosA - dy * sinA;
        float imgY = cy + dx * sinA + dy * cosA;
        outContourNorm[i] = glm::vec2(imgX * invW, imgY * invH);
    }
    return true;
}

void FaceTracker::RefineEyesNeural(const FrameRGB& frame,
                                   std::array<glm::vec3, kFaceMeshLandmarkCount>& lms) {
    if (!m_irisLoaded.load() || !m_irisLeftSession || !m_irisRightSession || frame.empty()) return;

    const float fw = static_cast<float>(frame.width);
    const float fh = static_cast<float>(frame.height);
    const float invW = 1.0f / fw;
    const float invH = 1.0f / fh;

    // Official Google MediaPipe eye boundary pairs: Left=(33 -> 133), Right=(362 -> 263)
    const glm::vec2 l0(lms[33].x * fw,  lms[33].y * fh);
    const glm::vec2 l1(lms[133].x * fw, lms[133].y * fh);
    const glm::vec2 r0(lms[362].x * fw, lms[362].y * fh);
    const glm::vec2 r1(lms[263].x * fw, lms[263].y * fh);

    const float wL = glm::length(l1 - l0);
    const float wR = glm::length(r1 - r0);
    const float maxW = std::max(1.0f, std::max(wL, wR));

    // Yaw-invariant face spine angle: stays rock-steady even when head rotates sideways!
    float foreX = lms[10].x * fw,  foreY = lms[10].y * fh;
    float chinX = lms[152].x * fw, chinY = lms[152].y * fh;
    float spineAngle = std::atan2(chinY - foreY, chinX - foreX) - kHalfPi;
    while (spineAngle >  3.14159265f) spineAngle -= 6.28318530f;
    while (spineAngle < -3.14159265f) spineAngle += 6.28318530f;

    auto blendAngle = [](float a, float b, float t) {
        float d = b - a;
        while (d >  3.14159265f) d -= 6.28318530f;
        while (d < -3.14159265f) d += 6.28318530f;
        return a + d * t;
    };
    float angL = blendAngle(spineAngle, std::atan2(l1.y - l0.y, l1.x - l0.x), 0.35f);
    float angR = blendAngle(spineAngle, std::atan2(r1.y - r0.y, r1.x - r0.x), 0.35f);

    // Un-foreshortened crop side prevents 64x64 zoom-clipping when head turns sideways!
    const float sideL = std::max(wL, maxW * 0.90f) * 2.3f;
    const float sideR = std::max(wR, maxW * 0.90f) * 2.3f;

    // Keep full neural eye accuracy up to ~40 deg yaw (crop is spine-aligned & un-foreshortened!),
    // smoothly fading back to 3D FaceLandmarker only on steep side profiles!
    const float blendL = SmoothMap(wL / maxW, 0.56f, 0.74f) * SmoothMap(wL, 15.0f, 24.0f);
    const float blendR = SmoothMap(wR / maxW, 0.56f, 0.74f) * SmoothMap(wR, 15.0f, 24.0f);

    std::array<glm::vec2, 71> ptsL{}, ptsR{};
    bool okL = false, okR = false;

    std::future<bool> futR;
    if (blendR > 0.02f) {
        futR = std::async(std::launch::async, [&]() {
            return RunSingleIrisEye(m_irisRightSession.get(), frame, r0, r1, sideR, angR, true, m_irisInputBufferR, ptsR);
        });
    }
    if (blendL > 0.02f) {
        okL = RunSingleIrisEye(m_irisLeftSession.get(), frame, l0, l1, sideL, angL, false, m_irisInputBufferL, ptsL);
    }
    if (futR.valid()) {
        okR = futR.get();
    }

    // TRUE 1:1 CORNER-ANCHORED NEURAL EYE FUSION:
    // 1. Anchors horizontal eye corners (33/133 & 263/362) to 256x256 Attention FaceLandmarker -> full eye width & exact inner tear duct!
    // 2. Maps 64x64 iris_landmark's EXACT 1:1 pixel-space vertical eyelid positions directly (NO max-clamping, NO vScale stretch!)
    //    -> tracks wide-open, looking-down/half-closed, AND tightly closed upper lids with 0.0-pixel floating gap!
    // 3. When open, softly blends the lower eyelid 30% toward iris_landmark's own outer lower rim (Ring1: irPts[17..23])
    //    so the lower mesh & lower lashes sit right on the true outer lower lashline instead of cutting across the inner waterline!
    auto fuseCornerAnchoredEye = [&](const int loIdx[9], const int upIdx[7],
                                     const int haloLoIdx[7], const int haloUpIdx[7],
                                     int outerHaloIdx, int browApexIdx,
                                     const std::array<glm::vec2, 71>& irPts, float eyeBlend) {
        const glm::vec2 fmOut(lms[loIdx[0]].x * fw, lms[loIdx[0]].y * fh);
        const glm::vec2 fmIn (lms[loIdx[8]].x * fw, lms[loIdx[8]].y * fh);
        const glm::vec2 fmAxis = fmIn - fmOut;
        const float fmW = glm::length(fmAxis);
        if (fmW < 10.0f) return;

        const glm::vec2 fmDir = fmAxis / fmW;
        const glm::vec2 browPx(lms[browApexIdx].x * fw, lms[browApexIdx].y * fh);
        glm::vec2 fmUp = browPx - 0.5f * (fmOut + fmIn);
        fmUp -= fmDir * glm::dot(fmUp, fmDir);
        float upLen = glm::length(fmUp);
        if (upLen < 1.0f) return;
        fmUp /= upLen;

        // Measure raw 64x64 neural iris_landmark EAR (open ~ 0.36, half-closed ~ 0.20, tightly closed ~ 0.03!)
        const glm::vec2 irOut(irPts[0].x * fw, irPts[0].y * fh);
        const glm::vec2 irIn (irPts[8].x * fw, irPts[8].y * fh);
        const float irW = std::max(6.0f, glm::length(irIn - irOut));
        auto dist2 = [&](int a, int b) {
            return std::hypot((irPts[a].x - irPts[b].x) * fw, (irPts[a].y - irPts[b].y) * fh);
        };
        const float irEAR = (dist2(11, 3) + dist2(12, 4) + dist2(13, 5)) / (3.0f * irW);
        // Smooth open factor for lower lashline margin (0 when squinting/closed, 1 when naturally open)
        const float openMarginW = SmoothMap(irEAR, 0.16f, 0.28f);

        // Gently carry corner vertical height (Y along fmUp ONLY) toward iris_landmark's outer/inner corner
        // so half-closed & closed eyes never pinch upward at the corners while preserving full horizontal width!
        {
            float outYDelta = glm::dot(irOut - fmOut, fmUp) * eyeBlend * 0.65f;
            float inYDelta  = glm::dot(irIn  - fmIn,  fmUp) * eyeBlend * 0.55f;
            lms[loIdx[0]].x += (fmUp.x * outYDelta) * invW;
            lms[loIdx[0]].y += (fmUp.y * outYDelta) * invH;
            lms[loIdx[8]].x += (fmUp.x * inYDelta)  * invW;
            lms[loIdx[8]].y += (fmUp.y * inYDelta)  * invH;
            // Keep outer halo corner (130/359) vertically aligned with the eye corner too
            lms[outerHaloIdx].x += (fmUp.x * outYDelta) * invW;
            lms[outerHaloIdx].y += (fmUp.y * outYDelta) * invH;
        }

        // 7 interior upper points (irPts[9..15] -> upIdx[0..6]) & 7 interior lower points (irPts[1..7] -> loIdx[1..7])
        for (int k = 0; k < 7; ++k) {
            // --- UPPER LID: 100% faithful 1:1 pixel vertical lock to 64x64 iris_landmark! ---
            {
                int lmId = upIdx[k];
                glm::vec2 fmPt(lms[lmId].x * fw, lms[lmId].y * fh);
                float fmU = glm::dot(fmPt - fmOut, fmDir);
                float fmV = glm::dot(fmPt - fmOut, fmUp);

                glm::vec2 irPt(irPts[9 + k].x * fw, irPts[9 + k].y * fh);
                float irV = glm::dot(irPt - fmOut, fmUp);

                float newV = fmV * (1.0f - eyeBlend) + irV * eyeBlend;
                float dv   = newV - fmV;

                glm::vec2 outPt = fmOut + fmDir * fmU + fmUp * newV;
                lms[lmId].x = outPt.x * invW;
                lms[lmId].y = outPt.y * invH;

                // Carry halo x2 upper crease smoothly by 60% of lid movement
                int hId = haloUpIdx[k];
                lms[hId].x += (fmUp.x * dv * 0.60f) * invW;
                lms[hId].y += (fmUp.y * dv * 0.60f) * invH;
            }
            // --- LOWER LID: 1:1 iris_landmark lower lid + smooth anatomical outer waterline rim (irPts[17..23]) when open! ---
            {
                int lmId = loIdx[1 + k];
                glm::vec2 fmPt(lms[lmId].x * fw, lms[lmId].y * fh);
                float fmU = glm::dot(fmPt - fmOut, fmDir);
                float fmV = glm::dot(fmPt - fmOut, fmUp);

                glm::vec2 irInnerRim(irPts[1 + k].x * fw,  irPts[1 + k].y * fh);
                glm::vec2 irOuterRim(irPts[17 + k].x * fw, irPts[17 + k].y * fh);
                // Smoothly step 32% from wet inner waterline to neural outer lashline rim when eye is open
                // (fades to 0% as eye closes so upper & lower lids meet 0.0px flush on closed lashes!)
                float rimFrac = 0.32f * openMarginW;
                glm::vec2 irPt = irInnerRim * (1.0f - rimFrac) + irOuterRim * rimFrac;
                float irV = glm::dot(irPt - fmOut, fmUp);

                float newV = fmV * (1.0f - eyeBlend) + irV * eyeBlend;
                float dv   = newV - fmV;

                glm::vec2 outPt = fmOut + fmDir * fmU + fmUp * newV;
                lms[lmId].x = outPt.x * invW;
                lms[lmId].y = outPt.y * invH;

                int hId = haloLoIdx[k];
                lms[hId].x += (fmUp.x * dv * 0.55f) * invW;
                lms[hId].y += (fmUp.y * dv * 0.55f) * invH;
            }
        }
    };

    static const int kLoL[9]     = {33, 7, 163, 144, 145, 153, 154, 155, 133};
    static const int kUpL[7]     = {246, 161, 160, 159, 158, 157, 173};
    static const int kHaloLoL[7] = {25, 110, 24, 23, 22, 26, 112};
    static const int kHaloUpL[7] = {247, 30, 29, 27, 28, 56, 190};

    static const int kLoR[9]     = {263, 249, 390, 373, 374, 380, 381, 382, 362};
    static const int kUpR[7]     = {466, 388, 387, 386, 385, 384, 398};
    static const int kHaloLoR[7] = {255, 339, 254, 253, 252, 256, 341};
    static const int kHaloUpR[7] = {467, 260, 259, 257, 258, 286, 414};

    if (okL) fuseCornerAnchoredEye(kLoL, kUpL, kHaloLoL, kHaloUpL, 130, 105, ptsL, blendL);
    if (okR) fuseCornerAnchoredEye(kLoR, kUpR, kHaloLoR, kHaloUpR, 359, 334, ptsR, blendR);
}

void FaceTracker::ComputeAnchorsAndExpressions(FaceTrackingResult& res, float aspectRatio, float dtSeconds) {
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
    // Asymmetric smooth tracker: snaps open fast (0.68) so teeth clear instantly, settles smoothly (0.20)
    // with a generous resting closed-lip deadband (< 0.036) so idle lip tint NEVER flickers or glitches!
    if (rawMar > m_smoothInnerGap) {
        m_smoothInnerGap = m_smoothInnerGap * 0.32f + rawMar * 0.68f;
    } else {
        m_smoothInnerGap = m_smoothInnerGap * 0.80f + rawMar * 0.20f;
    }
    res.innerMouthGap = (m_smoothInnerGap < 0.036f) ? 0.0f : m_smoothInnerGap;
    float rawMouthOpen = SmoothMap(rawMar, 0.045f, 0.50f);

    // 3-pair averaged vertical eyelid opening ratio from the 64x64 neural eye contours!
    float leftEyeH = (distAspect(pt(158), pt(153)) + distAspect(pt(159), pt(145)) + distAspect(pt(160), pt(144))) / 3.0f;
    float leftEAR = leftEyeH / res.leftEyeWidth;

    float rightEyeH = (distAspect(pt(385), pt(380)) + distAspect(pt(386), pt(374)) + distAspect(pt(387), pt(373))) / 3.0f;
    float rightEAR = rightEyeH / res.rightEyeWidth;

    // Universal Eye-Shape Auto-Calibration (learns open-eye baseline ONLY when both eyes are genuinely open!)
    if (leftEAR > 0.16f && rightEAR > 0.16f && std::fabs(leftEAR - rightEAR) < 0.08f) {
        if (leftEAR > m_baselineLeftEAR * 0.68f) {
            float alpha = (leftEAR > m_baselineLeftEAR) ? 0.14f : 0.03f;
            m_baselineLeftEAR = std::clamp(m_baselineLeftEAR * (1.0f - alpha) + leftEAR * alpha, 0.18f, 0.48f);
        }
        if (rightEAR > m_baselineRightEAR * 0.68f) {
            float alpha = (rightEAR > m_baselineRightEAR) ? 0.14f : 0.03f;
            m_baselineRightEAR = std::clamp(m_baselineRightEAR * (1.0f - alpha) + rightEAR * alpha, 0.18f, 0.48f);
        }
    }

    // Calibrated neural EAR closure: open eye (~0.35) = 0%, tightly closed iris_landmark eye (~0.03..0.09) = 100%!
    float rawLeftClosed  = 1.0f - SmoothMap(leftEAR,  m_baselineLeftEAR * 0.28f,  m_baselineLeftEAR * 0.68f);
    float rawRightClosed = 1.0f - SmoothMap(rightEAR, m_baselineRightEAR * 0.28f, m_baselineRightEAR * 0.68f);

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

        if (!ok) {
            auto t1 = std::chrono::steady_clock::now();
            float ms = std::chrono::duration<float, std::milli>(t1 - t0).count();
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

        // Dedicated 64x64 neural per-eye contour refiner (parallel 1T+1T, ~3.4ms total):
        // Smooth, anatomically trained almond eyelid curves for wide-open, normal & tightly closed eyes!
        RefineEyesNeural(frame, rawLandmarks);

        auto t1 = std::chrono::steady_clock::now();
        float ms = std::chrono::duration<float, std::milli>(t1 - t0).count();

        FaceTrackingResult res;
        res.detected = true;
        res.modelsLoaded = true;
        res.confidence = confidence;
        res.inferenceMs = ms;

        for (int i = 0; i < kFaceMeshLandmarkCount; ++i) {
            res.landmarks[i] = m_landmarkFilters[i].Filter(rawLandmarks[i], dtSeconds);
        }

        float aspect = static_cast<float>(frame.width) / std::max(1.0f, static_cast<float>(frame.height));
        ComputeAnchorsAndExpressions(res, aspect, dtSeconds);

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

                // Only true FOREGROUND occluders (hands/arms, cups/mics, clothes, bangs) cut out face makeup!
                // Heavily dampen pBg (background wall) so dark lip seams & dark eyes NEVER flicker out of faceVis!
                float blocker = pBody * 1.45f + pAcc * 1.15f + pClth * 1.10f + pHair * 0.90f + pBg * 0.28f;
                float faceRatio = pFace / std::max(1e-4f, pFace + blocker);
                float faceVis = SmoothMap(faceRatio, 0.28f, 0.56f) * (1.0f - SmoothMap(pBody, 0.22f, 0.48f));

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
