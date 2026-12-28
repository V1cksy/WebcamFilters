#pragma once

#include "FaceData.h"
#include "Frame.h"
#include "OneEuroFilter.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Ort {
struct Env;
struct Session;
struct MemoryInfo;
}

// A video frame paired with the exact face tracking result computed from THAT frame.
// Rendering a TrackedFrame guarantees ZERO visual slip between your face and AR stickers!
struct TrackedFrame {
    FrameRGB frame;
    FaceTrackingResult face;
    bool valid = false;
};

// Asynchronous local ONNX Runtime face tracking engine:
// Stage 1: BlazeFace short-range detector (128x128)
// Stage 2: MediaPipe 468-point 3D Face Mesh (192x192) with velocity-predicted dynamic ROI
class FaceTracker {
public:
    FaceTracker();
    ~FaceTracker();

    FaceTracker(const FaceTracker&) = delete;
    FaceTracker& operator=(const FaceTracker&) = delete;

    bool Init(const std::string& blazeFaceModelPath,
              const std::string& faceMeshModelPath,
              const std::string& occlusionSegModelPath = "",
              const std::string& turboFaceMeshModelPath = "",
              const std::string& irisModelPath = "");
    void Shutdown();

    // Switch live between Balanced 256x256 (10ms, 478-pt) and Turbo 192x192 (3.4ms, 468-pt)!
    void SetTurboMode(bool turbo) { m_turboMode.store(turbo); }
    bool IsTurboMode() const { return m_turboMode.load(); }
    bool HasTurboModel() const { return m_hasTurboModel.load(); }

    // Non-blocking frame submission (keeps only the freshest frame so latency never queues up).
    void SubmitFrame(const FrameRGB& frame);

    // Returns true if a newly processed frame+landmarks pair is ready (zero visual slip!).
    bool ConsumeTrackedFrame(TrackedFrame& outTracked);

    // Returns true if a fresh 256x256 RGB occlusion mask (R=faceVisible, G=handBlocker) is ready.
    bool ConsumeOcclusionMask(std::vector<uint8_t>& outMaskRGB, int& outW, int& outH);

    // Enable/disable background hand & object occlusion segmentation at runtime.
    void SetOcclusionEnabled(bool enabled) { m_occlusionEnabled.store(enabled); }
    bool IsOcclusionReady() const { return m_segLoaded.load(); }

    // Returns the latest smoothed face tracking result (thread-safe).
    FaceTrackingResult GetLatestResult() const;

    bool IsReady() const { return m_modelsLoaded.load(); }

private:
    struct Anchor {
        float cx;
        float cy;
    };

    struct Roi {
        float cx = 0.0f;
        float cy = 0.0f;
        float side = 0.0f;
        float angleRad = 0.0f;
        bool valid = false;
    };

    struct Detection {
        float score = 0.0f;
        float cx = 0.0f;
        float cy = 0.0f;
        float w = 0.0f;
        float h = 0.0f;
        float kp[12]{};
    };

    void WorkerLoop();
    void SegWorkerLoop();
    void ProcessFrame(FrameRGB& frame, float dtSeconds);
    void ProcessOcclusionFrame(const FrameRGB& frame);

    bool DetectFaceROI(const FrameRGB& frame, Roi& outRoi);
    bool RunFaceMesh(const FrameRGB& frame, const Roi& roi,
                     std::array<glm::vec3, kFaceMeshLandmarkCount>& outLandmarksNorm,
                     float& outConfidence);
    bool RunSingleIrisEye(Ort::Session* session,
                          const FrameRGB& frame,
                          const glm::vec2& cornerStartPx,
                          const glm::vec2& cornerEndPx,
                          float cropSidePx,
                          float cropAngleRad,
                          bool isRightEye,
                          std::vector<float>& inputBuf,
                          std::array<glm::vec2, 71>& outContourNorm) const;
    void RefineEyesNeural(const FrameRGB& frame,
                          std::array<glm::vec3, kFaceMeshLandmarkCount>& landmarksNorm);
    void ComputeAnchorsAndExpressions(FaceTrackingResult& res, float aspectRatio, float dtSeconds);
    Roi RoiFromLandmarks(const std::array<glm::vec3, kFaceMeshLandmarkCount>& lms, int imgW, int imgH) const;

    static void GenerateBlazeFaceAnchors(std::vector<Anchor>& anchors);
    static void SampleBilinearRGB(const FrameRGB& frame, float fx, float fy, float& r, float& g, float& b, bool clampBorder = false);

    // ONNX Runtime objects
    std::unique_ptr<Ort::Env> m_env;
    std::unique_ptr<Ort::Session> m_detectorSession;
    std::unique_ptr<Ort::Session> m_meshSession;
    std::unique_ptr<Ort::Session> m_turboMeshSession;
    std::unique_ptr<Ort::Session> m_irisLeftSession;
    std::unique_ptr<Ort::Session> m_irisRightSession;
    std::unique_ptr<Ort::Session> m_segSession;
    std::string m_detectorInputName;
    std::vector<std::string> m_detectorOutputNames;
    std::string m_meshInputName;
    std::vector<std::string> m_meshOutputNames;
    std::string m_turboMeshInputName;
    std::vector<std::string> m_turboMeshOutputNames;
    std::string m_irisInputName;
    std::vector<std::string> m_irisOutputNames;
    bool m_irisInputNHWC = false;
    std::atomic<bool> m_irisLoaded{false};
    std::string m_segInputName;
    std::string m_segOutputName;
    bool m_segInputNHWC = true;
    int m_segInputSize = 256;

    // Dynamic model geometry (supports both 256x256 Attention Face Landmarker 478-pt and 192x192 Turbo 468-pt)
    int m_meshInputSize = 256;
    int m_turboMeshInputSize = 192;
    int m_meshNumLandmarks = 478;
    std::atomic<bool> m_turboMode{false};
    std::atomic<bool> m_hasTurboModel{false};

    // Preallocated inference buffers (zero heap allocation inside tracking loop)
    std::vector<Anchor> m_anchors;
    std::vector<float> m_detectorInputBuffer;
    std::vector<float> m_meshInputBuffer;
    std::vector<float> m_irisInputBufferL;
    std::vector<float> m_irisInputBufferR;
    std::vector<float> m_segInputBuffer;
    std::vector<float> m_segFaceBuf;
    std::vector<float> m_segHandBuf;
    std::vector<float> m_segWarpBuf;
    std::vector<float> m_segTempBuf;

    // Temporal smoothing calibrated for zero-lag fast motion & crisp blinks/speech!
    std::array<OneEuroFilterVec3, kFaceMeshLandmarkCount> m_landmarkFilters;
    OneEuroFilter1D m_mouthOpenFilter{10.0f, 35.0f, 12.0f};
    OneEuroFilter1D m_leftBlinkFilter{10.0f, 55.0f, 14.0f};
    OneEuroFilter1D m_rightBlinkFilter{10.0f, 55.0f, 14.0f};
    OneEuroFilter1D m_smileFilter{6.0f, 20.0f, 8.0f};
    OneEuroFilter1D m_browFilter{7.0f, 22.0f, 8.0f};

    // Velocity-predicted tracking state & universal self-calibrating eye-shape baselines
    Roi m_trackedRoi;
    float m_velX = 0.0f;
    float m_velY = 0.0f;
    bool m_hasPrevCenter = false;
    int m_framesSinceDetect = 0;
    int m_lostFrames = 0;
    float m_baselineLeftEAR = 0.34f;
    float m_baselineRightEAR = 0.34f;
    float m_smoothInnerGap = 0.0f;

    // Threading (Face Landmarker + parallel Hand/Object Occlusion Segmenter)
    std::thread m_worker;
    std::thread m_segWorker;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_modelsLoaded{false};
    std::atomic<bool> m_segLoaded{false};
    std::atomic<bool> m_occlusionEnabled{true};

    mutable std::mutex m_inputMutex;
    std::condition_variable m_inputCv;
    FrameRGB m_pendingFrame;
    bool m_hasPendingFrame = false;

    mutable std::mutex m_segInputMutex;
    std::condition_variable m_segInputCv;
    FrameRGB m_segPendingFrame;
    bool m_hasSegPendingFrame = false;

    mutable std::mutex m_segResultMutex;
    std::vector<uint8_t> m_occlusionMaskRGB;
    int m_occlusionMaskW = 256;
    int m_occlusionMaskH = 256;
    bool m_hasNewOcclusionMask = false;

    mutable std::mutex m_resultMutex;
    FaceTrackingResult m_latestResult;
    FrameRGB m_syncedFrame;
    bool m_hasNewTrackedFrame = false;
};
