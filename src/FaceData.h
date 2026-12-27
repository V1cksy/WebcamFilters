#pragma once

#include <array>
#include <glm/glm.hpp>

constexpr int kFaceMeshLandmarkCount = 468;

// High-level facial tracking, head pose, and expression telemetry
// computed asynchronously by FaceTracker and consumed by FilterEngine / UI.
struct FaceTrackingResult {
    bool detected = false;
    float confidence = 0.0f;
    float inferenceMs = 0.0f;
    bool modelsLoaded = false;

    // 468 normalized 3D landmarks: x,y in [0..1] (top-left origin, unmirrored camera space), z relative depth
    std::array<glm::vec3, kFaceMeshLandmarkCount> landmarks{};

    // Precomputed facial anchor points in [0..1] camera UV space (top-left origin)
    glm::vec2 faceCenter{0.5f, 0.5f};
    glm::vec2 leftEye{0.44f, 0.44f};   // Viewer-left eye (subject's right eye when unmirrored)
    glm::vec2 rightEye{0.56f, 0.44f};  // Viewer-right eye (subject's left eye when unmirrored)
    glm::vec2 leftBrow{0.44f, 0.39f};
    glm::vec2 rightBrow{0.56f, 0.39f};
    glm::vec2 noseTip{0.5f, 0.52f};
    glm::vec2 noseBridge{0.5f, 0.44f};     // Top of nose bridge (between eyes, lm 168)
    glm::vec2 noseBridgeMid{0.5f, 0.47f};  // Anatomical bridge of nose for band-aid (lm 6 / 197)
    glm::vec2 mouthCenter{0.5f, 0.62f};
    glm::vec2 upperLip{0.5f, 0.61f};
    glm::vec2 lowerLip{0.5f, 0.63f};
    glm::vec2 mouthLeft{0.45f, 0.62f};
    glm::vec2 mouthRight{0.55f, 0.62f};
    glm::vec2 foreheadTop{0.5f, 0.30f};
    glm::vec2 leftForehead{0.40f, 0.33f};  // Upper-left forehead / hairline corner
    glm::vec2 rightForehead{0.60f, 0.33f}; // Upper-right forehead / hairline corner
    glm::vec2 chinTip{0.5f, 0.72f};
    glm::vec2 leftJaw{0.40f, 0.66f};        // Lower mandibular jaw angle
    glm::vec2 rightJaw{0.60f, 0.66f};
    glm::vec2 leftOuterCheek{0.37f, 0.54f}; // Outer cheekbone silhouette (harmonious face slimming!)
    glm::vec2 rightOuterCheek{0.63f, 0.54f};
    glm::vec2 leftCheek{0.39f, 0.55f};
    glm::vec2 rightCheek{0.61f, 0.55f};
    glm::vec2 leftTemple{0.36f, 0.40f};
    glm::vec2 rightTemple{0.64f, 0.40f};

    // Aspect-corrected normalized anatomical spans (in units of frame height)
    float faceWidth = 0.28f;
    float faceHeight = 0.38f;
    float eyeDistance = 0.12f;
    float leftEyeWidth = 0.045f;
    float rightEyeWidth = 0.045f;
    float nostrilWidth = 0.06f;
    float mouthWidth = 0.09f;

    // Approximate 3D head orientation (radians)
    float roll = 0.0f;  // Head tilt
    float yaw = 0.0f;   // Head turn left/right
    float pitch = 0.0f; // Head nod up/down

    // Continuous normalized expression intensities [0..1]
    float mouthOpen = 0.0f;
    float innerMouthGap = 0.0f; // Raw, zero-lag vertical inner lip gap / mouthWidth (prevents lipstick on teeth at 3-5% open!)
    float leftEyeClosed = 0.0f;
    float rightEyeClosed = 0.0f;
    float smile = 0.0f;
    float eyebrowRaise = 0.0f;

    // Discrete interactive gesture triggers
    bool isMouthOpen = false;
    bool isLeftWink = false;
    bool isRightWink = false;
    bool isSmiling = false;
    bool isBrowRaised = false;
};
