#include "OverlayRenderer.h"
#include "FilterEngine.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <unordered_set>

namespace {
constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;

const int kFaceOval[] = {
    10, 338, 297, 332, 284, 251, 389, 356, 454, 323, 361, 288,
    397, 365, 379, 378, 400, 377, 152, 148, 176, 149, 150, 136,
    172, 58, 132, 93, 234, 127, 162, 21, 54, 103, 67, 109, 10
};
const int kLeftEyeLoop[] = {
    33, 7, 163, 144, 145, 153, 154, 155, 133, 173, 157, 158, 159, 160, 161, 246, 33
};
const int kRightEyeLoop[] = {
    362, 382, 381, 380, 374, 373, 390, 249, 263, 466, 388, 387, 386, 385, 384, 398, 362
};
const int kLeftBrow[] = {70, 63, 105, 66, 107};
const int kRightBrow[] = {336, 296, 334, 293, 300};
const int kNoseBridge[] = {168, 6, 197, 195, 5, 4};
const int kOuterLips[] = {
    61, 185, 40, 39, 37, 0, 267, 269, 270, 409, 291,
    375, 321, 405, 314, 17, 84, 181, 91, 146, 61
};
const int kInnerLips[] = {
    78, 191, 80, 81, 82, 13, 312, 311, 310, 415, 308,
    324, 318, 402, 317, 14, 87, 178, 88, 95, 78
};
} // namespace

OverlayRenderer::~OverlayRenderer() {
    for (auto& kv : m_stickers) {
        if (kv.second.id) glDeleteTextures(1, &kv.second.id);
    }
    if (m_makeupAtlasTex) glDeleteTextures(1, &m_makeupAtlasTex);
    if (m_eyelashMapTex) glDeleteTextures(1, &m_eyelashMapTex);
    if (m_animeUpperLashTex) glDeleteTextures(1, &m_animeUpperLashTex);
    if (m_animeLowerLashTex) glDeleteTextures(1, &m_animeLowerLashTex);
    if (m_glasses3DVbo) gl::DeleteBuffers(1, &m_glasses3DVbo);
    if (m_glasses3DVao) gl::DeleteVertexArrays(1, &m_glasses3DVao);
    if (m_grainVbo) gl::DeleteBuffers(1, &m_grainVbo);
    if (m_grainVao) gl::DeleteVertexArrays(1, &m_grainVao);
    if (m_eyelinerVbo) gl::DeleteBuffers(1, &m_eyelinerVbo);
    if (m_eyelinerVao) gl::DeleteVertexArrays(1, &m_eyelinerVao);
    if (m_faceUVVbo) gl::DeleteBuffers(1, &m_faceUVVbo);
    if (m_faceUVVao) gl::DeleteVertexArrays(1, &m_faceUVVao);
    if (m_spriteVbo) gl::DeleteBuffers(1, &m_spriteVbo);
    if (m_spriteVao) gl::DeleteVertexArrays(1, &m_spriteVao);
    if (m_vecVbo) gl::DeleteBuffers(1, &m_vecVbo);
    if (m_vecVao) gl::DeleteVertexArrays(1, &m_vecVao);
}

bool OverlayRenderer::LoadSticker(const std::string& key, const std::string& filePath) {
    if (!std::filesystem::exists(filePath)) {
        std::cerr << "[OverlayRenderer] Sticker not found: " << filePath << "\n";
        return false;
    }

    int w = 0, h = 0, ch = 0;
    stbi_set_flip_vertically_on_load(0);
    unsigned char* pixels = stbi_load(filePath.c_str(), &w, &h, &ch, 4);
    if (!pixels || w <= 0 || h <= 0) {
        std::cerr << "[OverlayRenderer] Failed to decode PNG: " << filePath << "\n";
        return false;
    }

    GLuint texId = 0;
    glGenTextures(1, &texId);
    glBindTexture(GL_TEXTURE_2D, texId);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glBindTexture(GL_TEXTURE_2D, 0);

    stbi_image_free(pixels);

    SpriteTexture st;
    st.id = texId;
    st.width = w;
    st.height = h;
    st.aspect = static_cast<float>(w) / static_cast<float>(h);
    m_stickers[key] = st;
    return true;
}

const OverlayRenderer::SpriteTexture* OverlayRenderer::GetSticker(const std::string& key) const {
    auto it = m_stickers.find(key);
    if (it == m_stickers.end() || it->second.id == 0) return nullptr;
    return &it->second;
}

GLuint OverlayRenderer::GetStickerTextureId(const std::string& key, float* outAspect) const {
    const SpriteTexture* st = GetSticker(key);
    if (!st) return 0;
    if (outAspect) *outAspect = st->aspect;
    return st->id;
}

bool OverlayRenderer::LoadCanonicalFaceMesh(const std::string& objPath) {
    std::ifstream file(objPath);
    if (!file.is_open()) {
        std::cerr << "[OverlayRenderer] Canonical face mesh OBJ not found: " << objPath << "\n";
        return false;
    }

    m_canonicalUVs.clear();
    m_canonicalTris.clear();
    m_mouthCavityTris.clear();
    m_occluderTris.clear();

    // MediaPipe inner mouth cavity & eye-opening vertex rings:
    // Triangles strictly inside these rings span the open mouth/teeth or eyeballs,
    // so we exclude them from makeup rendering (m_canonicalTris) while keeping them
    // in m_occluderTris so the 3D head depth occluder stays watertight!
    static const std::unordered_set<int> kMouthInnerSet = {
        78, 191, 80, 81, 82, 13, 312, 311, 310, 415, 308,
        324, 318, 402, 317, 14, 87, 178, 88, 95
    };
    static const std::unordered_set<int> kEyeLeftSet = {
        33, 7, 163, 144, 145, 153, 154, 155, 133, 173, 157, 158, 159, 160, 161, 246
    };
    static const std::unordered_set<int> kEyeRightSet = {
        362, 382, 381, 380, 374, 373, 390, 249, 263, 466, 388, 387, 386, 385, 384, 398
    };

    std::string line;
    while (std::getline(file, line)) {
        if (line.size() < 3) continue;
        if (line[0] == 'v' && line[1] == 't' && line[2] == ' ') {
            std::istringstream iss(line.substr(3));
            float u = 0.0f, v = 0.0f;
            if (iss >> u >> v) {
                m_canonicalUVs.emplace_back(u, v);
            }
        } else if (line[0] == 'f' && line[1] == ' ') {
            std::istringstream iss(line.substr(2));
            std::string tok[3];
            if (iss >> tok[0] >> tok[1] >> tok[2]) {
                CanonicalTri tri{};
                bool valid = true;
                for (int k = 0; k < 3; ++k) {
                    size_t slash = tok[k].find('/');
                    if (slash == std::string::npos) { valid = false; break; }
                    int vi = std::stoi(tok[k].substr(0, slash)) - 1;
                    size_t slash2 = tok[k].find('/', slash + 1);
                    int ti = std::stoi(tok[k].substr(slash + 1, slash2 == std::string::npos ? std::string::npos : slash2 - slash - 1)) - 1;
                    if (vi < 0 || vi >= kFaceMeshLandmarkCount || ti < 0) { valid = false; break; }
                    tri.lmIdx[k] = vi;
                    tri.vtIdx[k] = ti;
                }
                if (valid) {
                    m_occluderTris.push_back(tri);
                    bool inMouth = kMouthInnerSet.count(tri.lmIdx[0]) && kMouthInnerSet.count(tri.lmIdx[1]) && kMouthInnerSet.count(tri.lmIdx[2]);
                    bool inEyeL  = kEyeLeftSet.count(tri.lmIdx[0])    && kEyeLeftSet.count(tri.lmIdx[1])    && kEyeLeftSet.count(tri.lmIdx[2]);
                    bool inEyeR  = kEyeRightSet.count(tri.lmIdx[0])   && kEyeRightSet.count(tri.lmIdx[1])   && kEyeRightSet.count(tri.lmIdx[2]);
                    if (inMouth) {
                        m_mouthCavityTris.push_back(tri);
                    } else if (!inEyeL && !inEyeR) {
                        m_canonicalTris.push_back(tri);
                    }
                }
            }
        }
    }

    m_faceUVVerts.reserve(m_occluderTris.size() * 3);
    std::cout << "[OverlayRenderer] Loaded canonical 3D UV mesh ("
              << m_canonicalTris.size() << " makeup tris, "
              << m_mouthCavityTris.size() << " closed-lip seam tris, "
              << m_occluderTris.size() << " watertight 3D occluder tris).\n";
    return !m_canonicalTris.empty() && !m_canonicalUVs.empty();
}

void OverlayRenderer::RenderFaceDepthOccluder(const FaceTrackingResult& face, float aspect, float meanZ, float zScale) {
    if (!m_faceUVShader.IsValid() || m_occluderTris.empty() || !face.detected) return;

    m_faceUVVerts.clear();
    for (const auto& tri : m_occluderTris) {
        for (int k = 0; k < 3; ++k) {
            const glm::vec3& lm = face.landmarks[tri.lmIdx[k]];
            // Map relative 3D landmark depth to OpenGL NDC [-0.85..+0.85] (smaller z = closer to camera)
            float ndcZ = std::clamp((lm.z - meanZ) * zScale, -0.85f, 0.85f);
            m_faceUVVerts.push_back({
                glm::vec3(lm.x, lm.y, ndcZ),
                glm::vec2(0.0f),
                1.0f
            });
        }
    }
    if (m_faceUVVerts.empty()) return;

    // Write invisible 3D head/nose geometry strictly into the 24-bit Depth Buffer
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);

    m_faceUVShader.Use();
    m_faceUVShader.SetInt("uPass", -1);

    gl::BindVertexArray(m_faceUVVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_faceUVVbo);
    gl::BufferData(GL_ARRAY_BUFFER,
                   static_cast<GLsizeiptr>(m_faceUVVerts.size() * sizeof(FaceUVVertex)),
                   m_faceUVVerts.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_faceUVVerts.size()));
    gl::BindVertexArray(0);

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);
    glDisable(GL_DEPTH_TEST); // CRITICAL: restore disabled depth test so front stickers (Heart Glasses, Cyber Visor, etc.) never clip!
    (void)aspect;
}

void OverlayRenderer::DrawCanonicalFaceUV(const FaceTrackingResult& face, const FilterParams& params,
                                          int pass, float timeSec,
                                          float aspect, float meanZ, float zScale) {
    if (!m_faceUVShader.IsValid() || m_canonicalTris.empty() || !face.detected) return;

    // Determine consistent front-facing winding sign across the whole face shell (mirror-invariant!)
    float triWindSum = 0.0f;
    for (const auto& t : m_canonicalTris) {
        const glm::vec3& p0 = face.landmarks[t.lmIdx[0]];
        const glm::vec3& p1 = face.landmarks[t.lmIdx[1]];
        const glm::vec3& p2 = face.landmarks[t.lmIdx[2]];
        glm::vec3 e1((p1.x - p0.x) * aspect, p1.y - p0.y, (p1.z - p0.z) * aspect);
        glm::vec3 e2((p2.x - p0.x) * aspect, p2.y - p0.y, (p2.z - p0.z) * aspect);
        triWindSum += glm::cross(e1, e2).z;
    }
    float frontSign = (triWindSum >= 0.0f) ? 1.0f : -1.0f;

    static const std::unordered_set<int> kMouthInnerSet = {
        78, 191, 80, 81, 82, 13, 312, 311, 310, 415, 308,
        324, 318, 402, 317, 14, 87, 178, 88, 95
    };
    static const std::unordered_set<int> kMouthAllSet = {
        61, 185, 40, 39, 37, 0, 267, 269, 270, 409, 291, 375, 321, 405, 314, 17, 84, 181, 91, 146,
        78, 191, 80, 81, 82, 13, 312, 311, 310, 415, 308, 324, 318, 402, 317, 14, 87, 178, 88, 95
    };
    const float mouthYawVis = std::clamp(std::cos(face.yaw * 1.15f), 0.0f, 1.0f);

    m_faceUVVerts.clear();
    const int uvCount = static_cast<int>(m_canonicalUVs.size());
    for (const auto& tri : m_canonicalTris) {
        const glm::vec3& p0 = face.landmarks[tri.lmIdx[0]];
        const glm::vec3& p1 = face.landmarks[tri.lmIdx[1]];
        const glm::vec3& p2 = face.landmarks[tri.lmIdx[2]];

        // True 3D surface normal facing factor: smoothly fades grazing/back-facing cheek/lip triangles!
        glm::vec3 e1((p1.x - p0.x) * aspect, p1.y - p0.y, (p1.z - p0.z) * aspect);
        glm::vec3 e2((p2.x - p0.x) * aspect, p2.y - p0.y, (p2.z - p0.z) * aspect);
        glm::vec3 n = glm::cross(e1, e2);
        float nLen = glm::length(n);
        float facing = (nLen > 1e-6f) ? std::clamp((n.z / nLen) * frontSign, 0.0f, 1.0f) : 0.0f;

        bool touchesInnerLip = kMouthInnerSet.count(tri.lmIdx[0]) ||
                               kMouthInnerSet.count(tri.lmIdx[1]) ||
                               kMouthInnerSet.count(tri.lmIdx[2]);
        bool touchesAnyLip   = touchesInnerLip ||
                               kMouthAllSet.count(tri.lmIdx[0]) ||
                               kMouthAllSet.count(tri.lmIdx[1]) ||
                               kMouthAllSet.count(tri.lmIdx[2]);
        if (touchesInnerLip) {
            facing = std::max(facing, 0.90f * mouthYawVis);
        }

        if (facing <= 0.02f) continue; // Skip back-facing triangles cleanly!

        // Lip triangles curl sharply in 3D: give them a clean -0.042 forward lift so they NEVER Z-fight
        // against their own convex lip roll in m_occluderTris while still occluding behind nose/cheeks on profile turns!
        const float zLift = touchesAnyLip ? 0.042f : 0.008f;

        for (int k = 0; k < 3; ++k) {
            int li = tri.lmIdx[k];
            int ti = tri.vtIdx[k];
            if (ti >= uvCount) continue;
            const glm::vec3& lm = face.landmarks[li];
            float ndcZ = std::clamp((lm.z - meanZ) * zScale - zLift, -0.92f, 0.92f);
            m_faceUVVerts.push_back({
                glm::vec3(lm.x, lm.y, ndcZ),
                m_canonicalUVs[ti],
                facing
            });
        }
    }

    // Seal the closed-mouth lip slit rock-steadily while lips rest shut (innerMouthGap < 0.040);
    // smoothly drops to 0.0 over [0.040..0.062] the instant lips part to show teeth -> ZERO idle flicker & ZERO lipstick on teeth!
    float closedLipSeal = (pass == 0) ? std::clamp((0.062f - face.innerMouthGap) / 0.022f, 0.0f, 1.0f) : 0.0f;
    if (closedLipSeal > 0.01f && !m_mouthCavityTris.empty()) {
        float sealFacing = 0.92f * mouthYawVis * closedLipSeal;
        for (const auto& tri : m_mouthCavityTris) {
            for (int k = 0; k < 3; ++k) {
                int li = tri.lmIdx[k];
                int ti = tri.vtIdx[k];
                if (ti >= uvCount) continue;
                const glm::vec3& lm = face.landmarks[li];
                float ndcZ = std::clamp((lm.z - meanZ) * zScale - 0.042f, -0.92f, 0.92f);
                m_faceUVVerts.push_back({
                    glm::vec3(lm.x, lm.y, ndcZ),
                    m_canonicalUVs[ti],
                    sealFacing
                });
            }
        }
    }
    if (m_faceUVVerts.empty()) return;

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // 1-PASS HARDWARE STENCIL ON MAKEUP (Pass 0): guarantees every pixel on lips & cheeks is shaded
    // EXACTLY ONCE -> mathematically eliminates all closed-lip triangle-overlap flashing & double-blending!
    if (pass == 0) {
        glEnable(GL_STENCIL_TEST);
        glStencilMask(0xFF);
        glClearStencil(0);
        glClear(GL_STENCIL_BUFFER_BIT);
        glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    }

    m_faceUVShader.Use();
    if (m_activeMaskTex) {
        gl::ActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, m_activeMaskTex);
    }
    if (m_activeSceneTex) {
        gl::ActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, m_activeSceneTex);
    }
    if (m_makeupAtlasTex) {
        gl::ActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, m_makeupAtlasTex);
    }
    // Pass 1 with NoseBandAid binds nose_bandaid.png to TEXTURE4 so the band-aid wraps 100% in 3D on the real nose mesh!
    float bandAidAspect = 2.4f;
    GLuint tex4 = m_eyelashMapTex;
    if (pass == 1 && params.accessory == AccessoryType::NoseBandAid) {
        if (const SpriteTexture* st = GetSticker("nose_bandaid")) {
            tex4 = st->id;
            bandAidAspect = st->aspect;
        }
    }
    if (tex4) {
        gl::ActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, tex4);
    }
    gl::ActiveTexture(GL_TEXTURE0);

    m_faceUVShader.SetInt("uFaceMask", 1);
    m_faceUVShader.SetInt("uSceneTex", 2);
    m_faceUVShader.SetInt("uMakeupAtlas", 3);
    m_faceUVShader.SetInt("uEyelashMap", 4);
    m_faceUVShader.SetInt("uMirrorX", m_activeMirrorX);
    m_faceUVShader.SetInt("uPass", pass);
    m_faceUVShader.SetInt("uMakeupStyle", static_cast<int>(params.makeupStyle));
    m_faceUVShader.SetInt("uAccessoryType", static_cast<int>(params.accessory));
    m_faceUVShader.SetFloat("uAccessoryScale", params.accessoryScale);
    m_faceUVShader.SetFloat("uBandAidAspect", bandAidAspect);
    m_faceUVShader.SetFloat("uTime", timeSec);
    m_faceUVShader.SetFloat("uSmile", face.smile);
    m_faceUVShader.SetFloat("uMouthOpen", face.mouthOpen);
    m_faceUVShader.SetFloat("uInnerMouthGap", face.innerMouthGap);
    m_faceUVShader.SetFloat("uWinkActive", (face.isLeftWink || face.isRightWink) ? 1.0f : 0.0f);
    m_faceUVShader.SetFloat("uHeadYaw", face.yaw);
    m_faceUVShader.SetFloat("uHeadPitch", face.pitch);
    m_faceUVShader.SetFloat("uMakeupBlush", params.makeupBlush);
    m_faceUVShader.SetFloat("uMakeupNoseBlush", params.makeupNoseBlush);
    m_faceUVShader.SetFloat("uMakeupLip", params.makeupLip);
    m_faceUVShader.SetFloat("uMakeupLipGloss", params.makeupLipGloss);
    m_faceUVShader.SetFloat("uMakeupShadow", params.makeupEyeshadow);
    m_faceUVShader.SetFloat("uMakeupLashes", params.makeupLashes);
    m_faceUVShader.SetFloat("uMakeupShimmer", params.makeupShimmer);
    m_faceUVShader.SetFloat("uMakeupFreckles", params.makeupFreckles);
    m_faceUVShader.SetVec3("uCustomLipColor", params.customLipColor);
    m_faceUVShader.SetVec3("uCustomShadowColor", params.customShadowColor);
    m_faceUVShader.SetVec3("uCustomAegyoColor", params.customAegyoColor);
    m_faceUVShader.SetVec3("uCustomBlushColor", params.customBlushColor);
    m_faceUVShader.SetVec3("uCustomFreckleColor", params.customFreckleColor);

    gl::BindVertexArray(m_faceUVVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_faceUVVbo);
    gl::BufferData(GL_ARRAY_BUFFER,
                   static_cast<GLsizeiptr>(m_faceUVVerts.size() * sizeof(FaceUVVertex)),
                   m_faceUVVerts.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_faceUVVerts.size()));
    gl::BindVertexArray(0);

    if (pass == 0) {
        glDisable(GL_STENCIL_TEST);
    }
    glDisable(GL_DEPTH_TEST);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void OverlayRenderer::DrawRealisticEyeliner(const FaceTrackingResult& face, const FilterParams& params,
                                            EyelinerStyle style, float invAspect, float meanZ, float zScale) {
    if (!m_eyelinerShader.IsValid() || !face.detected) return;
    if (params.makeupLiner <= 0.01f && params.makeupInnerLowerLiner <= 0.01f) return;

    const float aspect = 1.0f / std::max(0.1f, invAspect);
    auto toMetric = [&](const glm::vec2& uv) { return glm::vec2(uv.x * aspect, uv.y); };
    auto toUV     = [&](const glm::vec2& m)  { return glm::vec2(m.x * invAspect, m.y); };

    auto evalCR2 = [](const glm::vec2& p0, const glm::vec2& p1,
                      const glm::vec2& p2, const glm::vec2& p3, float t) -> glm::vec2 {
        float t2 = t * t, t3 = t2 * t;
        return 0.5f * ((2.0f * p1) + (-p0 + p2) * t
                       + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                       + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
    };
    auto evalCR1 = [](float p0, float p1, float p2, float p3, float t) -> float {
        float t2 = t * t, t3 = t2 * t;
        return 0.5f * ((2.0f * p1) + (-p0 + p2) * t
                       + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                       + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
    };

    // Full 10-point upper & lower eye contours ending at TRUE outer lateral canthus (130 / 359)!
    static const int kUpperEyeA[10] = {133, 173, 157, 158, 159, 160, 161, 246, 33, 130};
    static const int kUpperEyeB[10] = {362, 398, 384, 385, 386, 387, 388, 466, 263, 359};
    static const int kLowerEyeA[10] = {133, 155, 154, 153, 145, 144, 163, 7, 33, 130};
    static const int kLowerEyeB[10] = {362, 382, 381, 380, 374, 373, 390, 249, 263, 359};
    static const int kBrowApexA = 105, kBrowTailA = 70;
    static const int kBrowApexB = 334, kBrowTailB = 300;

    glm::vec3 linerCol(0.06f, 0.045f, 0.055f);
    float smudge = 0.14f;
    float opacityScale = 0.90f;
    if (params.makeupStyle == MakeupStyle::Custom) {
        linerCol = params.customLinerColor;
        smudge = 0.14f;
        opacityScale = 0.92f;
    } else if (params.makeupStyle == MakeupStyle::CoquettePink) {
        linerCol = glm::vec3(0.18f, 0.10f, 0.12f); // Soft warm rose-espresso coquette liner
        smudge = 0.18f;
        opacityScale = 0.86f;
    } else if (style == EyelinerStyle::DouyinDelicate) {
        linerCol = glm::vec3(0.09f, 0.06f, 0.075f);
        smudge = 0.18f;
        opacityScale = 0.86f;
    } else if (style == EyelinerStyle::GothCatEye) {
        linerCol = glm::vec3(0.035f, 0.025f, 0.040f);
        smudge = 0.10f;
        opacityScale = 0.94f;
    }

    float wA = glm::length(toMetric(glm::vec2(face.landmarks[130].x, face.landmarks[130].y)) -
                           toMetric(glm::vec2(face.landmarks[133].x, face.landmarks[133].y)));
    float wB = glm::length(toMetric(glm::vec2(face.landmarks[359].x, face.landmarks[359].y)) -
                           toMetric(glm::vec2(face.landmarks[362].x, face.landmarks[362].y)));
    float maxEyeW = std::max(0.01f, std::max(wA, wB));
    const float wingParam  = std::clamp(params.makeupWing, 0.0f, 1.45f);
    const float angleParam = std::clamp(params.makeupWingAngle, -0.65f, 1.05f);
    const float thickParam = std::clamp(params.makeupLinerThick, 0.30f, 1.65f);
    const EyelinerShape shape = params.eyelinerShape;

    auto drawRibbon = [&](const std::vector<glm::vec2>& botC,
                          const std::vector<glm::vec2>& topC,
                          const std::vector<float>& botZC,
                          const std::vector<float>& topZC,
                          float eyeVis, const glm::vec3& col, float op, float sm) {
        const size_t N = botC.size();
        if (N < 2 || op <= 0.005f) return;
        m_eyelinerVerts.clear();
        m_eyelinerVerts.reserve(N * 2);
        for (size_t i = 0; i < N; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(N - 1);
            // Local per-vertex depth with clean -0.072 NDC lift: immune to head rotation & NEVER slices inner corners,
            // while STILL occluding cleanly behind the 3D nose bridge on steep side-profile turns!
            float botNdcZ = std::clamp((botZC[i] - meanZ) * zScale - 0.072f, -0.92f, 0.92f);
            float topNdcZ = std::clamp((topZC[i] - meanZ) * zScale - 0.072f, -0.92f, 0.92f);
            m_eyelinerVerts.push_back({glm::vec3(toUV(botC[i]), botNdcZ), glm::vec2(t, -1.0f), eyeVis});
            m_eyelinerVerts.push_back({glm::vec3(toUV(topC[i]), topNdcZ), glm::vec2(t,  1.0f), eyeVis});
        }

        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        m_eyelinerShader.Use();
        if (m_activeMaskTex) {
            gl::ActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m_activeMaskTex);
        }
        if (m_activeSceneTex) {
            gl::ActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, m_activeSceneTex);
        }
        gl::ActiveTexture(GL_TEXTURE0);
        m_eyelinerShader.SetInt("uFaceMask", 1);
        m_eyelinerShader.SetInt("uSceneTex", 2);
        m_eyelinerShader.SetInt("uMirrorX", m_activeMirrorX);
        m_eyelinerShader.SetVec3("uLinerColor", col);
        m_eyelinerShader.SetFloat("uOpacity", std::clamp(op, 0.0f, 0.94f));
        m_eyelinerShader.SetFloat("uSmudge", sm);

        gl::BindVertexArray(m_eyelinerVao);
        gl::BindBuffer(GL_ARRAY_BUFFER, m_eyelinerVbo);
        gl::BufferData(GL_ARRAY_BUFFER,
                       static_cast<GLsizeiptr>(m_eyelinerVerts.size() * sizeof(EyelinerVertex)),
                       m_eyelinerVerts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, static_cast<GLsizei>(m_eyelinerVerts.size()));
        gl::BindVertexArray(0);
        glDisable(GL_DEPTH_TEST);
    };

    auto renderOneEye = [&](const int* upIdx, const int* loIdx, int browApexIdx, int browTailIdx) {
        glm::vec2 upPts[10], loPts[10];
        float upZ[10], loZ[10];
        for (int i = 0; i < 10; ++i) {
            const glm::vec3& uLm = face.landmarks[upIdx[i]];
            const glm::vec3& lLm = face.landmarks[loIdx[i]];
            upPts[i] = toMetric(glm::vec2(uLm.x, uLm.y)); upZ[i] = uLm.z;
            loPts[i] = toMetric(glm::vec2(lLm.x, lLm.y)); loZ[i] = lLm.z;
        }

        glm::vec2 pInner    = upPts[0];
        glm::vec2 pApex     = upPts[4];
        glm::vec2 pOuter    = upPts[9]; // True outer lateral canthus (130 / 359)!
        glm::vec2 pBrowApex = toMetric(glm::vec2(face.landmarks[browApexIdx].x, face.landmarks[browApexIdx].y));
        glm::vec2 pBrowTail = toMetric(glm::vec2(face.landmarks[browTailIdx].x, face.landmarks[browTailIdx].y));

        glm::vec2 eyeAxis = pOuter - pInner;
        float eyeW = glm::length(eyeAxis);
        if (eyeW < 0.008f) return;

        // Smoothly fade far-side rotated eye BEFORE extreme 3D foreshortening twists wing geometry!
        float eyeRatio = eyeW / maxEyeW;
        float eyeVis = std::clamp((eyeRatio - 0.36f) / 0.34f, 0.0f, 1.0f);
        if (eyeVis <= 0.02f) return;

        bool isDisplayLeft = (face.landmarks[upIdx[4]].x < face.noseTip.x);
        float closedAmt = std::clamp(isDisplayLeft ? face.leftEyeClosed : face.rightEyeClosed, 0.0f, 1.0f);

        glm::vec2 eyeOut = eyeAxis / eyeW;
        // Stable vertical eyeUp anchored to head vertical spine (forehead->chin) blended with brow axis
        // -> stays 100% immune to yaw foreshortening distortion when rotating your face!
        glm::vec2 headSpine = toMetric(face.foreheadTop) - toMetric(face.chinTip);
        float spLen = glm::length(headSpine);
        glm::vec2 spineUp = (spLen > 1e-4f) ? (headSpine / spLen) : glm::vec2(0.0f, -1.0f);
        glm::vec2 browUp = pBrowApex - pApex;
        float bLen = glm::length(browUp);
        glm::vec2 rawUp = (bLen > 1e-4f) ? glm::normalize((browUp / bLen) * 0.55f + spineUp * 0.45f) : spineUp;
        rawUp -= eyeOut * glm::dot(rawUp, eyeOut);
        float upLen = glm::length(rawUp);
        glm::vec2 eyeUp = (upLen > 1e-4f) ? (rawUp / upLen) : spineUp;

        auto sampleUpper = [&](float t, float& outZ) -> glm::vec2 {
            float f = std::clamp(t, 0.0f, 1.0f) * 9.0f;
            int s = std::clamp(static_cast<int>(f), 0, 8);
            float lt = f - static_cast<float>(s);
            int i0 = std::max(0, s - 1), i1 = s, i2 = s + 1, i3 = std::min(9, s + 2);
            outZ = evalCR1(upZ[i0], upZ[i1], upZ[i2], upZ[i3], lt);
            glm::vec2 pt = evalCR2(upPts[i0], upPts[i1], upPts[i2], upPts[i3], lt);
            // OPEN eye: lift base cleanly +0.018*eyeW onto outer lash root so eyeliner NEVER overlaps the eyeball or shrinks eyes!
            // CLOSED eye: kiss gently -0.010*eyeW into the closed lashline so liner & closed lashes fuse seamlessly!
            float midEnv = std::sin(std::clamp(t, 0.0f, 1.0f) * kPi);
            float openLift = eyeW * 0.018f * (1.0f - closedAmt) * midEnv;
            float closeDip = eyeW * 0.010f * closedAmt * midEnv;
            return pt + eyeUp * (openLift - closeDip);
        };
        auto sampleLower = [&](float t, float& outZ) -> glm::vec2 {
            float f = std::clamp(t, 0.0f, 1.0f) * 9.0f;
            int s = std::clamp(static_cast<int>(f), 0, 8);
            float lt = f - static_cast<float>(s);
            int i0 = std::max(0, s - 1), i1 = s, i2 = s + 1, i3 = std::min(9, s + 2);
            outZ = evalCR1(loZ[i0], loZ[i1], loZ[i2], loZ[i3], lt);
            return evalCR2(loPts[i0], loPts[i1], loPts[i2], loPts[i3], lt);
        };

        // -----------------------------------------------------------------
        // PART 1: FLEXIBLE MULTI-SHAPE EYELINER (CatWing / Puppy / FoxSiren / Tightline / Graphic)
        // + Live Wing Length, Wing Angle & Thickness controls! Stays visible when eyes close & rock-solid on head rotation!
        // -----------------------------------------------------------------
        if (params.makeupLiner > 0.01f) {
            // Shape-specific curve parameters modulated smoothly by user's live Angle, Length & Thickness sliders!
            float shapeSmudge = smudge;
            float shapeLenMul = 1.0f;
            float shapeThickMul = 1.0f;
            float baseJoin = 0.60f;
            float curveSag = 0.016f; // + = concave sweep (Cat/Siren), - = rounded convex dome (Puppy)

            if (shape == EyelinerShape::Puppy) {
                shapeSmudge = std::max(smudge, 0.26f); // Soft dreamy K-beauty edge
                shapeLenMul = 0.96f;
                shapeThickMul = 0.95f;
                baseJoin = 0.62f;
                curveSag = -0.026f; // Rounded cute descending upper curve!
            } else if (shape == EyelinerShape::FoxSiren) {
                shapeSmudge = 0.08f; // Ultra-razor siren ink
                shapeLenMul = 1.18f;
                shapeThickMul = 0.88f;
                baseJoin = 0.56f;
                curveSag = 0.024f;
            } else if (shape == EyelinerShape::Tightline) {
                shapeSmudge = 0.24f;
                shapeLenMul = 0.42f;
                shapeThickMul = 0.52f;
                baseJoin = 0.76f;
                curveSag = 0.004f;
            } else if (shape == EyelinerShape::Graphic) {
                shapeSmudge = 0.06f;
                shapeLenMul = 1.24f;
                shapeThickMul = 1.38f;
                baseJoin = 0.46f;
                curveSag = 0.020f;
            }

            // Compute wing direction cleanly in the yaw-stable (eyeOut, eyeUp) eye plane!
            // angleParam in [-0.60 .. +1.00] smoothly maps from downward Puppy (-0.28) to sharp Siren (+0.62)!
            float targetUp = std::clamp(angleParam * 0.54f + 0.14f, -0.32f, 0.64f);
            // When closing eyes, gently soften extreme upward flick slightly so it follows the closed lid naturally
            if (targetUp > 0.10f) targetUp = glm::mix(targetUp, targetUp * 0.78f, closedAmt);
            float outComp = std::sqrt(std::max(0.08f, 1.0f - targetUp * targetUp));
            glm::vec2 wingDir = eyeOut * outComp + eyeUp * targetUp;

            // Foreshorten wing length naturally by eyeRatio^1.2 on side-profile turns so rotated wings NEVER poke out unnaturally!
            float wingLen = eyeW * (0.02f + 0.30f * wingParam * shapeLenMul) * std::pow(eyeRatio, 0.45f) * eyeVis;
            glm::vec2 wingTip = pOuter + wingDir * wingLen;
            // Puppy liner starts wing slightly lower at outer corner; Cat/Siren starts flush at pOuter
            if (shape == EyelinerShape::Puppy && targetUp < 0.05f) {
                wingTip -= eyeUp * (eyeW * 0.018f);
            }

            float zOuter = upZ[9];
            float zBrowTail = face.landmarks[browTailIdx].z;
            float toTailLen = std::max(0.01f, glm::length(pBrowTail - pOuter));
            float wingTipZ = glm::mix(zOuter, zBrowTail, std::clamp(wingLen / toTailLen, 0.0f, 0.65f));

            // Connect-back join point along upper eyelid arch
            float tJoin = std::clamp(baseJoin - 0.10f * std::clamp(wingParam, 0.0f, 1.0f) - 0.07f * closedAmt, 0.36f, 0.84f);
            float lidThick = eyeW * (0.040f + 0.024f * std::min(wingParam, 1.1f)) * thickParam * shapeThickMul * (1.0f + 0.16f * closedAmt);
            auto lidHeightAt = [&](float t) -> float {
                // Full smooth inner-corner reach right down to t=0.0 (no sudden gap near tear duct!)
                float ramp = std::clamp(t / 0.22f, 0.0f, 1.0f);
                float minT = eyeW * 0.015f * std::clamp(thickParam, 0.6f, 1.3f);
                return minT + (lidThick - minT) * std::pow(ramp, 0.75f);
            };

            float zJoin = zOuter;
            glm::vec2 pJoinBot = sampleUpper(tJoin, zJoin);
            glm::vec2 pJoinTop = pJoinBot + eyeUp * lidHeightAt(tJoin);

            glm::vec2 straightMid = glm::mix(pJoinTop, wingTip, 0.50f);
            glm::vec2 topCtrl = straightMid - eyeUp * (eyeW * curveSag * std::clamp(wingParam, 0.0f, 1.2f));
            auto evalTopWing = [&](float u) -> glm::vec2 {
                float iu = 1.0f - u;
                return pJoinTop * (iu * iu) + topCtrl * (2.0f * iu * u) + wingTip * (u * u);
            };

            std::vector<glm::vec2> botC, topC;
            std::vector<float> botZC, topZC;
            botC.reserve(56); topC.reserve(56); botZC.reserve(56); topZC.reserve(56);

            // STRICTLY LOCAL outer-lid depth for wing bridge (NEVER borrows browApex.z across the eye -> 0 rotation bugs!)
            float zOuterLidFront = std::min({upZ[6], upZ[7], upZ[8], upZ[9]});

            // Section 1: Inner corner (t=0.0) -> upper arch (tJoin), strictly local Z per vertex!
            constexpr int kInnerSegs = 20;
            for (int i = 0; i <= kInnerSegs; ++i) {
                float t = tJoin * (static_cast<float>(i) / static_cast<float>(kInnerSegs));
                float pz = zOuter;
                glm::vec2 b = sampleUpper(t, pz);
                botC.push_back(b);
                topC.push_back(b + eyeUp * lidHeightAt(t));
                botZC.push_back(pz);
                topZC.push_back(pz);
            }

            // Section 2: Joined outer triangle (bridges smoothly over outer eyelid to pOuter — 100% SOLID FILLED!)
            float joinProj  = glm::dot(pJoinTop - pInner, eyeOut);
            float outerProj = glm::dot(pOuter   - pInner, eyeOut);
            float tipProj   = glm::dot(wingTip  - pInner, eyeOut);
            float uMid = std::clamp((outerProj - joinProj) / std::max(1e-4f, tipProj - joinProj), 0.35f, 0.72f);

            constexpr int kBridgeSegs = 16;
            for (int i = 1; i <= kBridgeSegs; ++i) {
                float f = static_cast<float>(i) / static_cast<float>(kBridgeSegs);
                float t = tJoin + (1.0f - tJoin) * f;
                float pz = zOuter;
                glm::vec2 b = sampleUpper(t, pz);
                glm::vec2 tp = evalTopWing(uMid * f);
                float minBridge = eyeW * 0.022f * std::clamp(thickParam, 0.5f, 1.4f);
                if (glm::dot(tp - b, eyeUp) < minBridge) {
                    tp = b + eyeUp * minBridge;
                }
                botC.push_back(b);
                topC.push_back(tp);
                float frontZ = std::min(pz, zOuterLidFront);
                botZC.push_back(frontZ);
                topZC.push_back(frontZ);
            }

            // Section 3: Crisp outer wing blade (pOuter -> razor-sharp wingTip!)
            constexpr int kTipSegs = 14;
            for (int i = 1; i <= kTipSegs; ++i) {
                float f = static_cast<float>(i) / static_cast<float>(kTipSegs);
                glm::vec2 b = glm::mix(pOuter, wingTip, f);
                glm::vec2 tp = evalTopWing(uMid + (1.0f - uMid) * f);
                float pz = std::min(glm::mix(zOuter, wingTipZ, f), zOuterLidFront);
                botC.push_back(b);
                topC.push_back(tp);
                botZC.push_back(pz);
                topZC.push_back(pz);
            }

            drawRibbon(botC, topC, botZC, topZC, eyeVis, linerCol, params.makeupLiner * opacityScale, shapeSmudge);
        }

        // -----------------------------------------------------------------
        // PART 2 (SEPARATE): ANIME INNER CORNER ('<') & SMOKY OUTER-LOWER SHADOW-LINER
        // -----------------------------------------------------------------
        if (params.makeupInnerLowerLiner > 0.01f) {
            const float ilAmt = std::clamp(params.makeupInnerLowerLiner, 0.0f, 1.2f);
            const float foxMul = (shape == EyelinerShape::FoxSiren) ? 1.35f : 1.0f;

            // 2a. Soft smoky espresso-plum outer-lower shadow-liner (offset cleanly below lower waterline!)
            {
                std::vector<glm::vec2> lb, lt;
                std::vector<float> lz;
                constexpr int kLoSegs = 16;
                for (int i = 0; i <= kLoSegs; ++i) {
                    float f = static_cast<float>(i) / static_cast<float>(kLoSegs);
                    float t = 0.50f + 0.50f * f;
                    float pz = loZ[9];
                    glm::vec2 base = sampleLower(t, pz) - eyeUp * (eyeW * 0.012f);
                    float bell = std::sin(f * kPi * 0.90f);
                    float wThick = eyeW * 0.048f * bell;
                    lt.push_back(base + eyeUp * (eyeW * 0.004f * bell));
                    lb.push_back(base - eyeUp * wThick);
                    lz.push_back(pz);
                }
                float lowerVis = eyeVis * (1.0f - 0.70f * closedAmt);
                drawRibbon(lb, lt, lz, lz, lowerVis, glm::vec3(0.18f, 0.11f, 0.13f), ilAmt * 0.46f, 0.84f);
            }

            // 2b. Dainty anime / fox inner corner point ('<') hugging the true tear duct!
            {
                glm::vec2 innerTip = pInner - eyeOut * (eyeW * 0.056f * foxMul * std::min(ilAmt, 1.15f)) - eyeUp * (eyeW * 0.016f);
                std::vector<glm::vec2> ib, it;
                std::vector<float> iz;
                for (int i = 0; i <= 10; ++i) {
                    float f = static_cast<float>(i) / 10.0f;
                    float pz = upZ[0];
                    glm::vec2 p = (f < 0.32f) ? glm::mix(innerTip, pInner, f / 0.32f)
                                              : sampleUpper((f - 0.32f) / 0.68f * 0.24f, pz);
                    float h = eyeW * 0.022f * std::sin(f * kPi);
                    ib.push_back(p);
                    it.push_back(p + eyeUp * h);
                    iz.push_back(pz);
                }
                drawRibbon(ib, it, iz, iz, eyeVis, linerCol, ilAmt * 0.80f, 0.22f);

                ib.clear(); it.clear(); iz.clear();
                for (int i = 0; i <= 8; ++i) {
                    float f = static_cast<float>(i) / 8.0f;
                    float pz = loZ[0];
                    glm::vec2 p = (f < 0.36f) ? glm::mix(innerTip, pInner, f / 0.36f)
                                              : sampleLower((f - 0.36f) / 0.64f * 0.20f, pz);
                    float h = eyeW * 0.015f * std::sin(f * kPi);
                    it.push_back(p);
                    ib.push_back(p - eyeUp * h);
                    iz.push_back(pz);
                }
                drawRibbon(ib, it, iz, iz, eyeVis, glm::mix(linerCol, glm::vec3(0.12f, 0.08f, 0.09f), 0.5f), ilAmt * 0.56f, 0.38f);
            }
        }
    };

    renderOneEye(kUpperEyeA, kLowerEyeA, kBrowApexA, kBrowTailA);
    renderOneEye(kUpperEyeB, kLowerEyeB, kBrowApexB, kBrowTailB);
}

void OverlayRenderer::Draw3DEyelashes(const FaceTrackingResult& face, const FilterParams& params,
                                      float invAspect, float meanZ, float zScale) {
    // True 3D Curved Textured Feathery Manga/Anime Eyelash Strips (SEPARATE Upper & Lower Lashes!)
    // - Upper Lashes (1024x512 anime_lashes_upper.png): lush outward-sweeping soft manga clusters
    //   that lock flush onto all 10 upper eye landmarks, lift off in 3D profile, and pitch down cleanly on blink!
    // - Lower Lashes (1024x256 anime_lashes_lower.png): dainty whisper-soft anime lower wisps
    //   sitting just outside the lower waterline, gently curving downward & outward!
    if (!m_spriteShader.IsValid() || !face.detected) return;
    const bool drawUpper = (m_animeUpperLashTex != 0 && params.makeupLashes > 0.01f);
    const bool drawLower = (m_animeLowerLashTex != 0 && params.makeupLowerLashes > 0.01f);
    if (!drawUpper && !drawLower) return;

    const float aspect = 1.0f / std::max(0.1f, invAspect);
    auto p3D = [&](int idx) -> glm::vec3 {
        const glm::vec3& lm = face.landmarks[idx];
        return glm::vec3(lm.x * aspect, lm.y, lm.z * aspect);
    };

    glm::vec3 templeA = p3D(127);
    glm::vec3 templeB = p3D(356);
    glm::vec3 rightVec = templeB - templeA;
    if (rightVec.x < 0.0f) {
        std::swap(templeA, templeB);
        rightVec = templeB - templeA;
    }
    float headW3D = glm::length(rightVec);
    if (headW3D < 0.03f) return;
    glm::vec3 Right = rightVec / headW3D;

    glm::vec3 rawUp = p3D(10) - p3D(152);
    rawUp -= Right * glm::dot(rawUp, Right);
    float upLen = glm::length(rawUp);
    glm::vec3 Up = (upLen > 1e-4f) ? (rawUp / upLen) : glm::vec3(0.0f, -1.0f, 0.0f);

    glm::vec3 Forward = glm::normalize(glm::cross(Right, Up));
    glm::vec3 noseOut = p3D(4) - 0.5f * (templeA + templeB);
    if (glm::dot(Forward, noseOut) < 0.0f) Forward = -Forward;

    auto projectWorld = [&](const glm::vec3& w) -> glm::vec3 {
        float zNorm = w.z * invAspect;
        // -0.055 lift clears upper eyelid/brow crease completely while STILL occluding behind 3D nose bridge!
        float ndcZ = std::clamp((zNorm - meanZ) * zScale - 0.055f, -0.94f, 0.94f);
        return glm::vec3(w.x * invAspect, w.y, ndcZ);
    };

    auto evalCR3 = [](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, float t) -> glm::vec3 {
        float t2 = t * t, t3 = t2 * t;
        return 0.5f * ((2.0f * b) + (-a + c) * t + (2.0f * a - 5.0f * b + 4.0f * c - d) * t2 + (-a + 3.0f * b - 3.0f * c + d) * t3);
    };

    static const int kUpperEyeA[10] = {133, 173, 157, 158, 159, 160, 161, 246, 33, 130};
    static const int kUpperEyeB[10] = {362, 398, 384, 385, 386, 387, 388, 466, 263, 359};
    static const int kLowerEyeA[10] = {133, 155, 154, 153, 145, 144, 163, 7, 33, 130};
    static const int kLowerEyeB[10] = {362, 382, 381, 380, 374, 373, 390, 249, 263, 359};

    auto flushLashMesh = [&](GLuint texId, const std::vector<SpriteVertex>& verts) {
        if (!texId || verts.empty()) return;
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        m_spriteShader.Use();
        gl::ActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texId);
        if (m_activeMaskTex) {
            gl::ActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m_activeMaskTex);
        }
        if (m_activeSceneTex) {
            gl::ActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, m_activeSceneTex);
        }
        gl::ActiveTexture(GL_TEXTURE0);
        m_spriteShader.SetInt("uSpriteTex", 0);
        m_spriteShader.SetInt("uFaceMask", 1);
        m_spriteShader.SetInt("uSceneTex", 2);
        m_spriteShader.SetInt("uMirrorX", m_activeMirrorX);
        m_spriteShader.SetInt("uOcclusionMode", 2);
        m_spriteShader.SetFloat("uShadowMode", 0.0f);
        m_spriteShader.SetInt("uCosmeticInk", 1); // Camera-matched velvet ink!

        gl::BindVertexArray(m_spriteVao);
        gl::BindBuffer(GL_ARRAY_BUFFER, m_spriteVbo);
        gl::BufferData(GL_ARRAY_BUFFER,
                       static_cast<GLsizeiptr>(verts.size() * sizeof(SpriteVertex)),
                       verts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(verts.size()));
        gl::BindVertexArray(0);
        glDisable(GL_DEPTH_TEST);
    };

    // Compute 2D projected eye widths for smooth side-profile far-eye occlusion fade!
    float w2DA = glm::length(glm::vec2((face.landmarks[130].x - face.landmarks[133].x) * aspect,
                                       face.landmarks[130].y - face.landmarks[133].y));
    float w2DB = glm::length(glm::vec2((face.landmarks[359].x - face.landmarks[362].x) * aspect,
                                       face.landmarks[359].y - face.landmarks[362].y));
    float maxEyeW2D = std::max(0.01f, std::max(w2DA, w2DB));

    // --- 1. UPPER 3D HIGH D-CURL MANGA CLUSTER LASHES ---
    if (drawUpper) {
        const float lashStrength = std::clamp(params.makeupLashes, 0.0f, 1.55f);
        std::vector<SpriteVertex> verts;
        verts.reserve(2 * 20 * 2 * 6);

        auto emitUpperRibbon = [&](const int* indices, int browApexIdx) {
            glm::vec3 lid3D[10];
            for (int i = 0; i < 10; ++i) lid3D[i] = p3D(indices[i]);
            glm::vec3 eyeVec = lid3D[9] - lid3D[0];
            float eyeW3D = glm::length(eyeVec);
            if (eyeW3D < 0.012f) return;
            glm::vec3 eyeOut = eyeVec / eyeW3D;

            float w2D = glm::length(glm::vec2((face.landmarks[indices[9]].x - face.landmarks[indices[0]].x) * aspect,
                                              face.landmarks[indices[9]].y - face.landmarks[indices[0]].y));
            float profileVis = std::clamp((w2D / maxEyeW2D - 0.36f) / 0.32f, 0.0f, 1.0f);
            if (profileVis <= 0.02f) return;

            bool isDisplayLeft = (face.landmarks[indices[4]].x < face.noseTip.x);
            float closedAmt = std::clamp(isDisplayLeft ? face.leftEyeClosed : face.rightEyeClosed, 0.0f, 1.0f);

            // Brow-aware safety ceiling so even maximum doll lashes curl gracefully WITHOUT crossing eyebrows!
            float browGap3D = std::max(eyeW3D * 0.36f, glm::dot(p3D(browApexIdx) - lid3D[4], Up));

            constexpr int kCols = 20;
            glm::vec3 rowRoot[kCols + 1], rowMid[kCols + 1], rowTip[kCols + 1];
            // Balanced D-curl proportion: lush & clearly visible straight-on at 0.85, dramatic big doll lashes at 1.50!
            float desiredH = eyeW3D * (0.23f + 0.22f * lashStrength);
            const float lashHeight3D = std::min(desiredH, browGap3D * (0.76f + 0.16f * closedAmt));

            for (int c = 0; c <= kCols; ++c) {
                float u = static_cast<float>(c) / static_cast<float>(kCols);
                glm::vec3 root;
                if (u <= 0.92f) {
                    float fIdx = (u / 0.92f) * 9.0f;
                    int s = std::clamp(static_cast<int>(fIdx), 0, 8);
                    float lt = fIdx - static_cast<float>(s);
                    root = evalCR3(lid3D[std::max(0, s - 1)], lid3D[s], lid3D[s + 1], lid3D[std::min(9, s + 2)], lt);
                } else {
                    float wf = (u - 0.92f) / 0.08f;
                    root = lid3D[9] + (eyeOut * 0.92f + Up * 0.36f) * (eyeW3D * 0.08f * wf);
                }
                // Sit cleanly on outer lashline root when open (never shrinking eyes!), fuse flush when closed!
                float openLift = std::sin(u * kPi) * 0.015f * (1.0f - closedAmt);
                root += Forward * (0.016f * eyeW3D) + Up * (openLift * eyeW3D);

                // TRUE HIGH D-CURL 3D GEOMETRY:
                // Open eye looking straight ahead: curls gracefully forward (0.42) & boldly upward (0.91..0.97)
                // so >90% of the sculpted manga spikes show clearly straight-on, lift in 3D on side turns,
                // and sweep luxuriously downward on blink/closed eyes!
                float fanOut = -0.06f + 0.56f * u;
                glm::vec3 midDir = glm::normalize(Forward * (0.42f + 0.30f * closedAmt)
                                                  + eyeOut * (fanOut * 0.38f)
                                                  + Up * (0.91f - 1.28f * closedAmt));
                glm::vec3 tipDir = glm::normalize(Forward * (0.24f + 0.44f * closedAmt)
                                                  + eyeOut * (fanOut * 0.58f)
                                                  + Up * (0.97f - 1.38f * closedAmt));

                float localH = lashHeight3D * (0.92f + 0.08f * std::sin(u * kPi));
                glm::vec3 mid = root + midDir * (localH * 0.50f);
                glm::vec3 tip = root + tipDir * localH;

                rowRoot[c] = projectWorld(root);
                rowMid[c]  = projectWorld(mid);
                rowTip[c]  = projectWorld(tip);
            }

            float alpha = std::clamp(0.48f + 0.52f * std::min(lashStrength, 1.0f), 0.0f, 0.98f) * profileVis;
            glm::vec4 tint(1.0f, 1.0f, 1.0f, alpha);
            for (int c = 0; c < kCols; ++c) {
                float u0 = static_cast<float>(c) / static_cast<float>(kCols);
                float u1 = static_cast<float>(c + 1) / static_cast<float>(kCols);
                verts.push_back({rowMid[c],      {u0, 0.5f}, tint});
                verts.push_back({rowRoot[c],     {u0, 1.0f}, tint});
                verts.push_back({rowRoot[c + 1], {u1, 1.0f}, tint});
                verts.push_back({rowMid[c],      {u0, 0.5f}, tint});
                verts.push_back({rowRoot[c + 1], {u1, 1.0f}, tint});
                verts.push_back({rowMid[c + 1],  {u1, 0.5f}, tint});

                verts.push_back({rowTip[c],      {u0, 0.0f}, tint});
                verts.push_back({rowMid[c],      {u0, 0.5f}, tint});
                verts.push_back({rowMid[c + 1],  {u1, 0.5f}, tint});
                verts.push_back({rowTip[c],      {u0, 0.0f}, tint});
                verts.push_back({rowMid[c + 1],  {u1, 0.5f}, tint});
                verts.push_back({rowTip[c + 1],  {u1, 0.0f}, tint});
            }
        };

        emitUpperRibbon(kUpperEyeA, 105);
        emitUpperRibbon(kUpperEyeB, 334);
        flushLashMesh(m_animeUpperLashTex, verts);
    }

    // --- 2. LOWER 3D ANIME LASHES (SEPARATE!) ---
    if (drawLower) {
        const float lowStrength = std::clamp(params.makeupLowerLashes, 0.0f, 1.55f);
        std::vector<SpriteVertex> verts;
        verts.reserve(2 * 16 * 2 * 6);

        auto emitLowerRibbon = [&](const int* indices) {
            glm::vec3 lid3D[10];
            for (int i = 0; i < 10; ++i) lid3D[i] = p3D(indices[i]);
            glm::vec3 eyeVec = lid3D[9] - lid3D[0];
            float eyeW3D = glm::length(eyeVec);
            if (eyeW3D < 0.012f) return;
            glm::vec3 eyeOut = eyeVec / eyeW3D;

            bool isDisplayLeft = (face.landmarks[indices[4]].x < face.noseTip.x);
            float closedAmt = std::clamp(isDisplayLeft ? face.leftEyeClosed : face.rightEyeClosed, 0.0f, 1.0f);
            float w2D = glm::length(glm::vec2((face.landmarks[indices[9]].x - face.landmarks[indices[0]].x) * aspect,
                                              face.landmarks[indices[9]].y - face.landmarks[indices[0]].y));
            float profileVis = std::clamp((w2D / maxEyeW2D - 0.36f) / 0.32f, 0.0f, 1.0f);
            float blinkVis = (1.0f - std::clamp((closedAmt - 0.35f) / 0.45f, 0.0f, 1.0f)) * profileVis;
            if (blinkVis <= 0.02f) return;

            constexpr int kCols = 16;
            glm::vec3 rowRoot[kCols + 1], rowMid[kCols + 1], rowTip[kCols + 1];
            const float lashH = eyeW3D * (0.13f + 0.095f * lowStrength);

            for (int c = 0; c <= kCols; ++c) {
                float u = static_cast<float>(c) / static_cast<float>(kCols);
                float fIdx = u * 9.0f;
                int s = std::clamp(static_cast<int>(fIdx), 0, 8);
                float lt = fIdx - static_cast<float>(s);
                glm::vec3 root = evalCR3(lid3D[std::max(0, s - 1)], lid3D[s], lid3D[s + 1], lid3D[std::min(9, s + 2)], lt);
                // Sit cleanly outside the lower waterline so lower wisps widen eyes instead of covering sclera!
                root += Forward * (0.014f * eyeW3D) - Up * (0.020f * eyeW3D);

                float fanOut = -0.06f + 0.46f * u;
                glm::vec3 midDir = glm::normalize(Forward * 0.38f + eyeOut * (fanOut * 0.34f) - Up * 0.92f);
                glm::vec3 tipDir = glm::normalize(Forward * 0.22f + eyeOut * (fanOut * 0.52f) - Up * 0.97f);

                glm::vec3 mid = root + midDir * (lashH * 0.52f);
                glm::vec3 tip = root + tipDir * lashH;
                rowRoot[c] = projectWorld(root);
                rowMid[c]  = projectWorld(mid);
                rowTip[c]  = projectWorld(tip);
            }

            float alpha = std::clamp(0.18f + 0.62f * lowStrength, 0.0f, 0.85f) * blinkVis;
            glm::vec4 tint(1.0f, 1.0f, 1.0f, alpha);
            for (int c = 0; c < kCols; ++c) {
                float u0 = static_cast<float>(c) / static_cast<float>(kCols);
                float u1 = static_cast<float>(c + 1) / static_cast<float>(kCols);
                // Lower texture has root at v=0.0 (top) and tips at v=1.0 (bottom)!
                verts.push_back({rowRoot[c],     {u0, 0.0f}, tint});
                verts.push_back({rowMid[c],      {u0, 0.5f}, tint});
                verts.push_back({rowMid[c + 1],  {u1, 0.5f}, tint});
                verts.push_back({rowRoot[c],     {u0, 0.0f}, tint});
                verts.push_back({rowMid[c + 1],  {u1, 0.5f}, tint});
                verts.push_back({rowRoot[c + 1], {u1, 0.0f}, tint});

                verts.push_back({rowMid[c],      {u0, 0.5f}, tint});
                verts.push_back({rowTip[c],      {u0, 1.0f}, tint});
                verts.push_back({rowTip[c + 1],  {u1, 1.0f}, tint});
                verts.push_back({rowMid[c],      {u0, 0.5f}, tint});
                verts.push_back({rowTip[c + 1],  {u1, 1.0f}, tint});
                verts.push_back({rowMid[c + 1],  {u1, 0.5f}, tint});
            }
        };

        emitLowerRibbon(kLowerEyeA);
        emitLowerRibbon(kLowerEyeB);
        flushLashMesh(m_animeLowerLashTex, verts);
    }
}

void OverlayRenderer::DrawFilmGrainPass(float grainAmount, int width, int height, float timeSec) {
    if (!m_grainShader.IsValid() || grainAmount <= 0.001f) return;

    // Hardware Soft-Light / 2x Multiply blend: Out = 2.0 * Dest * Src
    // (Src = 0.5 -> unchanged; Src = 0.5 + grain -> seamless 35mm photographic grain over skin + makeup!)
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);

    m_grainShader.Use();
    m_grainShader.SetVec2("uResolution", glm::vec2(static_cast<float>(width), static_cast<float>(height)));
    m_grainShader.SetFloat("uTime", timeSec);
    m_grainShader.SetFloat("uGrainAmount", grainAmount);

    gl::BindVertexArray(m_grainVao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    gl::BindVertexArray(0);

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

bool OverlayRenderer::Init(const std::string& shaderDir, const std::string& assetsDir) {
    std::filesystem::path sDir(shaderDir);
    if (!m_vecShader.LoadFromFiles((sDir / "overlay.vert").string(), (sDir / "overlay.frag").string())) {
        return false;
    }
    if (!m_spriteShader.LoadFromFiles((sDir / "sprite.vert").string(), (sDir / "sprite.frag").string())) {
        return false;
    }
    m_faceUVShader.LoadFromFiles((sDir / "facemesh_uv.vert").string(), (sDir / "facemesh_uv.frag").string());
    m_eyelinerShader.LoadFromFiles((sDir / "eyeliner.vert").string(), (sDir / "eyeliner.frag").string());
    m_grainShader.LoadFromFiles((sDir / "filmgrain.vert").string(), (sDir / "filmgrain.frag").string());
    m_glasses3DShader.LoadFromFiles((sDir / "glasses3d.vert").string(), (sDir / "glasses3d.frag").string());

    // 3D Modeled Glasses VAO/VBO (depth-tested rims, curved bridge, temple arms & translucent lenses)
    gl::GenVertexArrays(1, &m_glasses3DVao);
    gl::GenBuffers(1, &m_glasses3DVbo);
    gl::BindVertexArray(m_glasses3DVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_glasses3DVbo);
    gl::BufferData(GL_ARRAY_BUFFER, 2048 * sizeof(Glasses3DVertex), nullptr, GL_DYNAMIC_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Glasses3DVertex), reinterpret_cast<void*>(offsetof(Glasses3DVertex, posUVZ)));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Glasses3DVertex), reinterpret_cast<void*>(offsetof(Glasses3DVertex, color)));
    gl::EnableVertexAttribArray(2);
    gl::VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Glasses3DVertex), reinterpret_cast<void*>(offsetof(Glasses3DVertex, local)));
    gl::BindVertexArray(0);

    // Full-screen quad for 35mm film grain post-composite pass
    const float grainQuad[] = {
        -1.0f,  1.0f, -1.0f, -1.0f,  1.0f, -1.0f,
        -1.0f,  1.0f,  1.0f, -1.0f,  1.0f,  1.0f
    };
    gl::GenVertexArrays(1, &m_grainVao);
    gl::GenBuffers(1, &m_grainVbo);
    gl::BindVertexArray(m_grainVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_grainVbo);
    gl::BufferData(GL_ARRAY_BUFFER, sizeof(grainQuad), grainQuad, GL_STATIC_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), reinterpret_cast<void*>(0));
    gl::BindVertexArray(0);

    // Canonical 468-vertex 3D UV Face Mesh VAO/VBO (with 3D Z-depth & surface facing)
    gl::GenVertexArrays(1, &m_faceUVVao);
    gl::GenBuffers(1, &m_faceUVVbo);
    gl::BindVertexArray(m_faceUVVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_faceUVVbo);
    gl::BufferData(GL_ARRAY_BUFFER, 3000 * sizeof(FaceUVVertex), nullptr, GL_DYNAMIC_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(FaceUVVertex), reinterpret_cast<void*>(offsetof(FaceUVVertex, posUVZ)));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(FaceUVVertex), reinterpret_cast<void*>(offsetof(FaceUVVertex, canonUV)));
    gl::EnableVertexAttribArray(2);
    gl::VertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(FaceUVVertex), reinterpret_cast<void*>(offsetof(FaceUVVertex, facing)));
    gl::BindVertexArray(0);

    // Catmull-Rom Spline Eyeliner Ribbon VAO/VBO (with 3D Z-depth & profile visibility)
    gl::GenVertexArrays(1, &m_eyelinerVao);
    gl::GenBuffers(1, &m_eyelinerVbo);
    gl::BindVertexArray(m_eyelinerVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_eyelinerVbo);
    gl::BufferData(GL_ARRAY_BUFFER, 256 * sizeof(EyelinerVertex), nullptr, GL_DYNAMIC_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(EyelinerVertex), reinterpret_cast<void*>(offsetof(EyelinerVertex, posUVZ)));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(EyelinerVertex), reinterpret_cast<void*>(offsetof(EyelinerVertex, strokeUV)));
    gl::EnableVertexAttribArray(2);
    gl::VertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(EyelinerVertex), reinterpret_cast<void*>(offsetof(EyelinerVertex, vis)));
    gl::BindVertexArray(0);

    LoadCanonicalFaceMesh((std::filesystem::path(assetsDir) / "canonical_face_model.obj").string());

    // Load 512x512 Gaussian-airbrushed canonical UV makeup atlas & wispy curved eyelash map!
    auto loadRawTexRGBA = [](const std::string& path) -> GLuint {
        if (!std::filesystem::exists(path)) {
            std::cerr << "[OverlayRenderer] UV makeup map missing: " << path << "\n";
            return 0;
        }
        int w = 0, h = 0, ch = 0;
        stbi_set_flip_vertically_on_load(0);
        unsigned char* px = stbi_load(path.c_str(), &w, &h, &ch, 4);
        if (!px || w <= 0 || h <= 0) return 0;
        GLuint id = 0;
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        glBindTexture(GL_TEXTURE_2D, 0);
        stbi_image_free(px);
        return id;
    };
    m_makeupAtlasTex    = loadRawTexRGBA((std::filesystem::path(assetsDir) / "makeup_uv_atlas.png").string());
    m_eyelashMapTex     = loadRawTexRGBA((std::filesystem::path(assetsDir) / "eyelash_uv_map.png").string());
    m_animeUpperLashTex = loadRawTexRGBA((std::filesystem::path(assetsDir) / "anime_lashes_upper.png").string());
    m_animeLowerLashTex = loadRawTexRGBA((std::filesystem::path(assetsDir) / "anime_lashes_lower.png").string());

    // Vector VAO/VBO
    gl::GenVertexArrays(1, &m_vecVao);
    gl::GenBuffers(1, &m_vecVbo);
    gl::BindVertexArray(m_vecVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_vecVbo);
    gl::BufferData(GL_ARRAY_BUFFER, 1024 * sizeof(Vertex), nullptr, GL_DYNAMIC_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, uv)));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, color)));
    gl::BindVertexArray(0);

    // Textured sprite VAO/VBO (supports 2D quads & 3D curved depth-tested meshes like Nose Band-Aid!)
    gl::GenVertexArrays(1, &m_spriteVao);
    gl::GenBuffers(1, &m_spriteVbo);
    gl::BindVertexArray(m_spriteVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_spriteVbo);
    gl::BufferData(GL_ARRAY_BUFFER, 128 * sizeof(SpriteVertex), nullptr, GL_DYNAMIC_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SpriteVertex), reinterpret_cast<void*>(offsetof(SpriteVertex, posUVZ)));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(SpriteVertex), reinterpret_cast<void*>(offsetof(SpriteVertex, texUV)));
    gl::EnableVertexAttribArray(2);
    gl::VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(SpriteVertex), reinterpret_cast<void*>(offsetof(SpriteVertex, tint)));
    gl::BindVertexArray(0);

    // Load studio RGBA stickers from assets/stickers/
    std::filesystem::path stickerDir = std::filesystem::path(assetsDir) / "stickers";
    LoadSticker("puppy_ear",         (stickerDir / "puppy_ear_left.png").string());
    LoadSticker("puppy_nose",        (stickerDir / "puppy_nose.png").string());
    LoadSticker("puppy_tongue",      (stickerDir / "puppy_tongue.png").string());
    LoadSticker("nose_bandaid",      (stickerDir / "nose_bandaid.png").string());
    LoadSticker("cat_ear",           (stickerDir / "cat_ear_left.png").string());
    LoadSticker("cat_nose_whiskers", (stickerDir / "cat_nose_whiskers.png").string());
    LoadSticker("heart_glasses",     (stickerDir / "heart_glasses.png").string());
    LoadSticker("cyber_visor",       (stickerDir / "cyber_visor.png").string());
    LoadSticker("devil_horn",        (stickerDir / "devil_horn_left.png").string());
    LoadSticker("bunny_ear",         (stickerDir / "bunny_ear_left.png").string());
    LoadSticker("bear_ear",          (stickerDir / "bear_ear_left.png").string());
    LoadSticker("butterfly",         (stickerDir / "butterfly.png").string());

    m_triVerts.reserve(4096);
    m_lineVerts.reserve(1024);
    m_particles.reserve(180);
    return true;
}

float OverlayRenderer::RandFloat(float lo, float hi) {
    m_rngState ^= m_rngState << 13;
    m_rngState ^= m_rngState >> 17;
    m_rngState ^= m_rngState << 5;
    float u = static_cast<float>(m_rngState & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    return lo + u * (hi - lo);
}

glm::vec2 OverlayRenderer::LocalOffset(const glm::vec2& origin, float lx, float ly, float roll, float invAspect) const {
    float c = std::cos(roll);
    float s = std::sin(roll);
    float rx = lx * c - ly * s;
    float ry = lx * s + ly * c;
    return glm::vec2(origin.x + rx * invAspect, origin.y + ry);
}

void OverlayRenderer::DrawSticker(const std::string& key,
                                  const glm::vec2& anchorUV,
                                  float widthH,
                                  float roll,
                                  float yaw,
                                  float invAspect,
                                  bool flipX,
                                  const glm::vec4& tint,
                                  bool castShadow,
                                  float shadowOffsetY,
                                  float shadowAlpha,
                                  float pivotX,
                                  float pivotY,
                                  float stretchY) {
    const SpriteTexture* st = GetSticker(key);
    if (!st) return;

    // Preserve natural texture aspect ratio + subtle 3D yaw foreshortening
    float yawClamped = std::clamp(yaw, -0.85f, 0.85f);
    float yawCompress = std::max(0.55f, std::cos(yawClamped * 0.72f));
    float effW = widthH * yawCompress;
    float effH = (widthH / std::max(0.1f, st->aspect)) * stretchY;

    // Perspective trapezoid factor when head turns left/right
    float leftScaleY  = 1.0f - yawClamped * 0.12f;
    float rightScaleY = 1.0f + yawClamped * 0.12f;

    float xL = -pivotX * effW;
    float xR = (1.0f - pivotX) * effW;
    float yT = -pivotY * effH;
    float yB = (1.0f - pivotY) * effH;

    float u0 = flipX ? 1.0f : 0.0f;
    float u1 = flipX ? 0.0f : 1.0f;

    auto emitPass = [&](const glm::vec2& origin, const glm::vec4& col, float shadowMode) {
        glm::vec2 tl = LocalOffset(origin, xL, yT * leftScaleY,  roll, invAspect);
        glm::vec2 tr = LocalOffset(origin, xR, yT * rightScaleY, roll, invAspect);
        glm::vec2 br = LocalOffset(origin, xR, yB * rightScaleY, roll, invAspect);
        glm::vec2 bl = LocalOffset(origin, xL, yB * leftScaleY,  roll, invAspect);

        SpriteVertex verts[6] = {
            {glm::vec3(tl, 0.0f), {u0, 0.0f}, col},
            {glm::vec3(bl, 0.0f), {u0, 1.0f}, col},
            {glm::vec3(br, 0.0f), {u1, 1.0f}, col},
            {glm::vec3(tl, 0.0f), {u0, 0.0f}, col},
            {glm::vec3(br, 0.0f), {u1, 1.0f}, col},
            {glm::vec3(tr, 0.0f), {u1, 0.0f}, col}
        };

        m_spriteShader.Use();
        gl::ActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, st->id);
        if (m_activeMaskTex) {
            gl::ActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m_activeMaskTex);
            gl::ActiveTexture(GL_TEXTURE0);
        }
        m_spriteShader.SetInt("uSpriteTex", 0);
        m_spriteShader.SetInt("uFaceMask", 1);
        m_spriteShader.SetInt("uMirrorX", m_activeMirrorX);
        m_spriteShader.SetInt("uOcclusionMode", 2); // Hide behind foreground hands/objects, never clip on hair!
        m_spriteShader.SetFloat("uShadowMode", shadowMode);
        m_spriteShader.SetInt("uCosmeticInk", 0);

        gl::BindVertexArray(m_spriteVao);
        gl::BindBuffer(GL_ARRAY_BUFFER, m_spriteVbo);
        gl::BufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        gl::BindVertexArray(0);
    };

    if (castShadow && shadowAlpha > 0.01f) {
        glm::vec2 shadowOrigin = LocalOffset(anchorUV, 0.0f, shadowOffsetY, roll, invAspect);
        emitPass(shadowOrigin, glm::vec4(1.0f, 1.0f, 1.0f, shadowAlpha * tint.a), 1.0f);
    }
    emitPass(anchorUV, tint, 0.0f);
}

void OverlayRenderer::AddTriangle(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c, const glm::vec4& col) {
    m_triVerts.push_back({a, col});
    m_triVerts.push_back({b, col});
    m_triVerts.push_back({c, col});
}

void OverlayRenderer::AddQuad(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c, const glm::vec2& d, const glm::vec4& col) {
    AddTriangle(a, b, c, col);
    AddTriangle(a, c, d, col);
}

void OverlayRenderer::AddLine(const glm::vec2& a, const glm::vec2& b, const glm::vec4& col) {
    m_lineVerts.push_back({a, col});
    m_lineVerts.push_back({b, col});
}

void OverlayRenderer::AddEllipse(const glm::vec2& center, float rx, float ry, float roll, float invAspect,
                                 const glm::vec4& centerCol, const glm::vec4& edgeCol, int segments) {
    for (int i = 0; i < segments; ++i) {
        float a0 = kTwoPi * static_cast<float>(i) / static_cast<float>(segments);
        float a1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(segments);
        glm::vec2 p0 = LocalOffset(center, std::cos(a0) * rx, std::sin(a0) * ry, roll, invAspect);
        glm::vec2 p1 = LocalOffset(center, std::cos(a1) * rx, std::sin(a1) * ry, roll, invAspect);
        m_triVerts.push_back({center, centerCol});
        m_triVerts.push_back({p0, edgeCol});
        m_triVerts.push_back({p1, edgeCol});
    }
}

void OverlayRenderer::AddSparkle(const glm::vec2& center, float size, float rot, float invAspect, const glm::vec4& col) {
    float inner = size * 0.22f;
    glm::vec4 tipCol(col.r, col.g, col.b, col.a * 0.25f);
    for (int i = 0; i < 4; ++i) {
        float a = rot + i * (kPi * 0.5f);
        float aPrev = a - kPi * 0.25f;
        float aNext = a + kPi * 0.25f;
        glm::vec2 tip = LocalOffset(center, std::cos(a) * size, std::sin(a) * size, 0.0f, invAspect);
        glm::vec2 p0 = LocalOffset(center, std::cos(aPrev) * inner, std::sin(aPrev) * inner, 0.0f, invAspect);
        glm::vec2 p1 = LocalOffset(center, std::cos(aNext) * inner, std::sin(aNext) * inner, 0.0f, invAspect);
        m_triVerts.push_back({center, col});
        m_triVerts.push_back({p0, col});
        m_triVerts.push_back({tip, tipCol});

        m_triVerts.push_back({center, col});
        m_triVerts.push_back({tip, tipCol});
        m_triVerts.push_back({p1, col});
    }
}

void OverlayRenderer::AddHeart(const glm::vec2& center, float size, float rot, float invAspect, const glm::vec4& col) {
    constexpr int kSegs = 22;
    float s = size / 16.0f;
    glm::vec2 prev{};
    for (int i = 0; i <= kSegs; ++i) {
        float t = kTwoPi * static_cast<float>(i) / static_cast<float>(kSegs);
        float hx = 16.0f * std::pow(std::sin(t), 3.0f) * s;
        float hy = -(13.0f * std::cos(t) - 5.0f * std::cos(2.0f * t) - 2.0f * std::cos(3.0f * t) - std::cos(4.0f * t)) * s;
        glm::vec2 curr = LocalOffset(center, hx, hy, rot, invAspect);
        if (i > 0) {
            AddTriangle(center, prev, curr, col);
        }
        prev = curr;
    }
}

void OverlayRenderer::UpdateParticlesAndAnimations(const FaceTrackingResult& face, const FilterParams& params, float timeSec, float dtSec) {
    const AccessoryType acc = params.accessory;
    // Smooth tongue animation for Golden Puppy
    float targetTongue = (face.detected && acc == AccessoryType::GoldenPuppy && face.mouthOpen > 0.22f)
                             ? std::clamp((face.mouthOpen - 0.18f) / 0.42f, 0.0f, 1.0f)
                             : 0.0f;
    m_tongueAnim += (targetTongue - m_tongueAnim) * std::min(1.0f, dtSec * 15.0f);

    // Smooth eyebrow-raise playful bounce (Cat ears, Heart glasses, Devil horns, Bunny ears)
    float targetBounce = (face.detected) ? face.eyebrowRaise : 0.0f;
    m_browBounce += (targetBounce - m_browBounce) * std::min(1.0f, dtSec * 12.0f);

    // Advance particles
    for (auto& p : m_particles) {
        p.life += dtSec;
        p.pos += p.vel * dtSec;
        p.rotation += p.rotSpeed * dtSec;
        if (p.shape == 2)      p.vel.y += 0.36f * dtSec;
        else if (p.shape == 3) { p.vel.y -= 0.12f * dtSec; p.size *= (1.0f + 0.55f * dtSec); }
        else if (p.shape == 4) p.vel.y += 0.24f * dtSec;
        else                   p.vel.y -= 0.06f * dtSec;
    }
    m_particles.erase(
        std::remove_if(m_particles.begin(), m_particles.end(),
                       [](const Particle& p) { return p.life >= p.maxLife; }),
        m_particles.end());

    if (!face.detected || m_particles.size() >= 160) return;
    m_spawnAccum += dtSec;

    auto spawnHeartOrSparkle = [&](const glm::vec2& origin, bool pinkHeavy) {
        Particle p;
        p.pos = origin + glm::vec2(RandFloat(-0.025f, 0.025f), RandFloat(-0.015f, 0.015f));
        p.vel = glm::vec2(RandFloat(-0.08f, 0.08f), RandFloat(-0.20f, -0.09f));
        p.size = RandFloat(0.014f, 0.028f);
        p.maxLife = RandFloat(0.75f, 1.35f);
        p.rotation = RandFloat(-0.35f, 0.35f);
        p.rotSpeed = RandFloat(-1.4f, 1.4f);
        p.shape = (RandFloat(0.0f, 1.0f) < (pinkHeavy ? 0.65f : 0.45f)) ? 1 : 0;
        p.color = (p.shape == 1)
                      ? glm::vec4(1.0f, RandFloat(0.38f, 0.60f), RandFloat(0.65f, 0.82f), 0.92f)
                      : glm::vec4(1.0f, 0.95f, 0.68f, 0.95f);
        m_particles.push_back(p);
    };

    // 1. Smile & wink sparkle/heart triggers on cute & animal props
    if (acc == AccessoryType::NoseBandAid ||
        acc == AccessoryType::StarFreckles ||
        acc == AccessoryType::FluffyNeko ||
        acc == AccessoryType::StrawberryBunny ||
        acc == AccessoryType::TeddyBear ||
        acc == AccessoryType::ButterflyFairy ||
        acc == AccessoryType::HeartGlasses3D ||
        acc == AccessoryType::HeartCrown ||
        acc == AccessoryType::AngelHalo) {
        if ((face.isSmiling || face.isLeftWink || face.isRightWink) && m_spawnAccum >= 0.055f) {
            m_spawnAccum = 0.0f;
            glm::vec2 origin = face.isLeftWink ? face.leftEye
                               : (face.isRightWink ? face.rightEye
                                                   : (RandFloat(0.0f, 1.0f) < 0.5f ? face.leftCheek : face.rightCheek));
            spawnHeartOrSparkle(origin, acc != AccessoryType::FluffyNeko && acc != AccessoryType::TeddyBear);
        }
    }

    // 2. Angel Halo open-mouth rainbow sparkle stream
    if (acc == AccessoryType::AngelHalo && face.isMouthOpen) {
        for (int k = 0; k < 2 && m_particles.size() < 160; ++k) {
            float hue = std::fmod(timeSec * 1.4f + RandFloat(0.0f, 0.35f), 1.0f);
            float r = std::clamp(std::fabs(hue * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);
            float g = std::clamp(2.0f - std::fabs(hue * 6.0f - 2.0f), 0.0f, 1.0f);
            float b = std::clamp(2.0f - std::fabs(hue * 6.0f - 4.0f), 0.0f, 1.0f);

            Particle p;
            p.pos = face.mouthCenter + glm::vec2(RandFloat(-0.02f, 0.02f), 0.01f);
            p.vel = glm::vec2(RandFloat(-0.12f, 0.12f), RandFloat(0.18f, 0.38f));
            p.size = RandFloat(0.014f, 0.026f);
            p.maxLife = RandFloat(0.55f, 0.95f);
            p.rotation = RandFloat(0.0f, kTwoPi);
            p.rotSpeed = RandFloat(-4.0f, 4.0f);
            p.shape = 2;
            p.color = glm::vec4(0.28f + 0.72f * r, 0.28f + 0.72f * g, 0.28f + 0.72f * b, 0.92f);
            m_particles.push_back(p);
        }
    }

    // 3. Devil Horns open-mouth roaring fire breath
    if (acc == AccessoryType::DevilFire && face.isMouthOpen) {
        for (int k = 0; k < 4 && m_particles.size() < 160; ++k) {
            float heat = RandFloat(0.0f, 1.0f);
            Particle p;
            p.pos = face.mouthCenter + glm::vec2(RandFloat(-0.018f, 0.018f), RandFloat(-0.01f, 0.015f));
            p.vel = glm::vec2(RandFloat(-0.18f, 0.18f) + face.yaw * 0.22f, RandFloat(0.14f, 0.42f));
            p.size = RandFloat(0.020f, 0.042f) * (0.7f + 0.6f * face.mouthOpen);
            p.maxLife = RandFloat(0.32f, 0.68f);
            p.rotation = RandFloat(0.0f, kTwoPi);
            p.rotSpeed = RandFloat(-5.0f, 5.0f);
            p.shape = 3;
            if (heat < 0.35f)      p.color = glm::vec4(1.0f, 0.96f, 0.55f, 0.90f);
            else if (heat < 0.75f) p.color = glm::vec4(1.0f, 0.48f, 0.08f, 0.85f);
            else                   p.color = glm::vec4(0.95f, 0.14f, 0.08f, 0.78f);
            m_particles.push_back(p);
        }
    }

    // 4. Cyber Visor wink -> electric cyan/magenta sparks
    if (acc == AccessoryType::CyberVisor && (face.isLeftWink || face.isRightWink) && m_spawnAccum >= 0.04f) {
        m_spawnAccum = 0.0f;
        glm::vec2 eyePos = face.isLeftWink ? face.leftEye : face.rightEye;
        for (int k = 0; k < 3 && m_particles.size() < 160; ++k) {
            float ang = RandFloat(0.0f, kTwoPi);
            float spd = RandFloat(0.12f, 0.34f);
            Particle p;
            p.pos = eyePos;
            p.vel = glm::vec2(std::cos(ang) * spd, std::sin(ang) * spd);
            p.size = RandFloat(0.012f, 0.024f);
            p.maxLife = RandFloat(0.35f, 0.65f);
            p.rotation = ang;
            p.rotSpeed = RandFloat(-6.0f, 6.0f);
            p.shape = 0;
            bool cyan = (k % 2 == 0);
            p.color = cyan ? glm::vec4(0.15f, 0.95f, 1.0f, 0.95f) : glm::vec4(1.0f, 0.20f, 0.78f, 0.95f);
            m_particles.push_back(p);
        }
    }
    m_prevBlink = (face.leftEyeClosed > 0.58f || face.rightEyeClosed > 0.58f);
}

void OverlayRenderer::DrawNoseBandAidAR(const FaceTrackingResult& face, float intensity, float timeSec,
                                        float invAspect, float meanZ, float zScale) {
    const SpriteTexture* st = GetSticker("nose_bandaid");
    if (!st || !face.detected) return;

    const float aspect = 1.0f / std::max(0.1f, invAspect);
    auto p3D = [&](int idx) -> glm::vec3 {
        const glm::vec3& lm = face.landmarks[idx];
        return glm::vec3(lm.x * aspect, lm.y, lm.z * aspect);
    };

    // Build true orthonormal 3D Head Coordinate Basis (Right, Up, Forward) from live 3D landmarks
    glm::vec3 templeA = p3D(127);
    glm::vec3 templeB = p3D(356);
    glm::vec3 rightVec = templeB - templeA;
    if (rightVec.x < 0.0f) {
        std::swap(templeA, templeB);
        rightVec = templeB - templeA;
    }
    float headW3D = glm::length(rightVec);
    if (headW3D < 0.03f) return;
    glm::vec3 Right = rightVec / headW3D;

    glm::vec3 rawUp = p3D(10) - p3D(152);
    rawUp -= Right * glm::dot(rawUp, Right);
    float upLen = glm::length(rawUp);
    glm::vec3 Up = (upLen > 1e-4f) ? (rawUp / upLen) : glm::vec3(0.0f, -1.0f, 0.0f);

    glm::vec3 Forward = glm::normalize(glm::cross(Right, Up));
    glm::vec3 noseOut = p3D(4) - 0.5f * (templeA + templeB);
    if (glm::dot(Forward, noseOut) < 0.0f) {
        Forward = -Forward;
    }

    // Anchor LOWER on the nose bridge (between mid-bridge lm 197 and lower bridge lm 5 -> right over lm 195!)
    glm::vec3 origin = glm::mix(p3D(197), p3D(5), 0.48f);

    // Adapt 3D saddle wrap depth to the user's real live nose protrusion so tips sit snugly on cheeks without clipping!
    glm::vec3 cheekMid = 0.5f * (p3D(100) + p3D(329));
    float measuredDrop = glm::dot(origin - cheekMid, Forward);
    float edgeDrop = std::clamp(measuredDrop - 0.012f * headW3D, 0.032f * headW3D, 0.125f * headW3D);

    float S = headW3D;
    float halfW = S * (0.205f + 0.042f * std::clamp(intensity - 0.5f, 0.0f, 1.0f));
    float halfH = halfW / std::max(0.25f, st->aspect);

    // Slight cute diagonal tilt across the lower nose bridge
    const float tilt = -0.065f;
    float cT = std::cos(tilt), sT = std::sin(tilt);
    glm::vec3 BandRight = Right * cT + Up * sT;
    glm::vec3 BandUp    = -Right * sT + Up * cT;

    auto projectWorld = [&](const glm::vec3& w) -> glm::vec3 {
        float zNorm = w.z * invAspect;
        float ndcZ = std::clamp((zNorm - meanZ) * zScale, -0.94f, 0.94f);
        return glm::vec3(w.x * invAspect, w.y, ndcZ);
    };

    constexpr int kSegs = 16;
    std::vector<SpriteVertex> verts;
    verts.reserve(kSegs * 6);

    auto renderCurvedPass = [&](float zLift, float downOff, float shadowMode, const glm::vec4& baseTint) {
        verts.clear();
        for (int i = 0; i < kSegs; ++i) {
            float u0 = static_cast<float>(i) / static_cast<float>(kSegs);
            float u1 = static_cast<float>(i + 1) / static_cast<float>(kSegs);
            float s0 = u0 * 2.0f - 1.0f;
            float s1 = u1 * 2.0f - 1.0f;

            // Smooth 3D nose-ridge arch: peaks over ridge at s=0, wraps snugly down both sides onto cheeks!
            float drop0 = edgeDrop * (0.22f * std::abs(s0) + 0.78f * s0 * s0);
            float drop1 = edgeDrop * (0.22f * std::abs(s1) + 0.78f * s1 * s1);
            float lz0 = zLift - drop0;
            float lz1 = zLift - drop1;

            // Subtle 3D curved lighting: slightly brighter on nose ridge, gently shaded along wrapped sides
            float shade0 = (shadowMode > 0.5f) ? 1.0f : (0.86f + 0.14f * (1.0f - s0 * s0));
            float shade1 = (shadowMode > 0.5f) ? 1.0f : (0.86f + 0.14f * (1.0f - s1 * s1));
            glm::vec4 col0(baseTint.r * shade0, baseTint.g * shade0, baseTint.b * shade0, baseTint.a);
            glm::vec4 col1(baseTint.r * shade1, baseTint.g * shade1, baseTint.b * shade1, baseTint.a);

            glm::vec3 c0 = origin + BandRight * (s0 * halfW) - BandUp * downOff + Forward * lz0;
            glm::vec3 c1 = origin + BandRight * (s1 * halfW) - BandUp * downOff + Forward * lz1;

            glm::vec3 tl = projectWorld(c0 + BandUp * halfH);
            glm::vec3 bl = projectWorld(c0 - BandUp * halfH);
            glm::vec3 tr = projectWorld(c1 + BandUp * halfH);
            glm::vec3 br = projectWorld(c1 - BandUp * halfH);

            verts.push_back({tl, {u0, 0.0f}, col0});
            verts.push_back({bl, {u0, 1.0f}, col0});
            verts.push_back({br, {u1, 1.0f}, col1});
            verts.push_back({tl, {u0, 0.0f}, col0});
            verts.push_back({br, {u1, 1.0f}, col1});
            verts.push_back({tr, {u1, 0.0f}, col1});
        }

        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        m_spriteShader.Use();
        gl::ActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, st->id);
        if (m_activeMaskTex) {
            gl::ActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m_activeMaskTex);
            gl::ActiveTexture(GL_TEXTURE0);
        }
        m_spriteShader.SetInt("uSpriteTex", 0);
        m_spriteShader.SetInt("uFaceMask", 1);
        m_spriteShader.SetInt("uMirrorX", m_activeMirrorX);
        m_spriteShader.SetInt("uOcclusionMode", 1); // Sits directly on nose skin -> hide behind hands/fingers/objects!
        m_spriteShader.SetFloat("uShadowMode", shadowMode);
        m_spriteShader.SetInt("uCosmeticInk", 0);

        gl::BindVertexArray(m_spriteVao);
        gl::BindBuffer(GL_ARRAY_BUFFER, m_spriteVbo);
        gl::BufferData(GL_ARRAY_BUFFER,
                       static_cast<GLsizeiptr>(verts.size() * sizeof(SpriteVertex)),
                       verts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(verts.size()));
        gl::BindVertexArray(0);
        glDisable(GL_DEPTH_TEST);
    };

    // Pass 1: Soft contact shadow hugging the 3D nose contour right beneath the band-aid
    renderCurvedPass(0.013f * S, 0.011f * S, 1.0f, glm::vec4(1.0f, 1.0f, 1.0f, 0.22f));
    // Pass 2: True 3D curved band-aid wrapping seamlessly over the lower nose bridge (self-occludes on side turn!)
    renderCurvedPass(0.019f * S, 0.0f, 0.0f, glm::vec4(1.0f, 0.99f, 0.98f, 0.97f));

    // Subtle cute twinkling sparkle next to the band-aid when smiling!
    if (face.smile > 0.35f) {
        float twinkle = 0.7f + 0.3f * std::sin(timeSec * 6.5f);
        glm::vec3 sp3D = origin + BandRight * (halfW * 1.15f) + BandUp * (halfH * 0.95f) + Forward * (0.015f * S);
        glm::vec2 spPos(sp3D.x * invAspect, sp3D.y);
        AddSparkle(spPos, halfW * 0.32f * twinkle, timeSec * 1.5f, invAspect,
                   glm::vec4(1.0f, 0.96f, 0.78f, 0.85f * face.smile));
    }
}

void OverlayRenderer::DrawPuppyAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect) {
    float scaleMul = 0.82f + 0.24f * intensity;
    float earW = face.faceWidth * 0.62f * scaleMul;
    float wiggle = std::sin(timeSec * 4.2f) * 0.045f * (0.35f + face.mouthOpen + m_browBounce * 0.8f);

    // 1. Floppy golden puppy ears anchored precisely to upper forehead/temple corners
    //    (with 3D yaw parallax shift so ears feel attached to the sides of the head)
    glm::vec2 leftAnchor = LocalOffset(face.leftForehead,
                                       -face.faceWidth * 0.16f,
                                       -face.faceHeight * 0.10f - m_browBounce * face.faceHeight * 0.04f,
                                       face.roll, invAspect);
    glm::vec2 rightAnchor = LocalOffset(face.rightForehead,
                                        face.faceWidth * 0.16f,
                                        -face.faceHeight * 0.10f - m_browBounce * face.faceHeight * 0.04f,
                                        face.roll, invAspect);

    // Left floppy ear (pivot near top-right inner attachment corner)
    DrawSticker("puppy_ear", leftAnchor, earW, face.roll - wiggle, face.yaw * 0.45f, invAspect,
                false, glm::vec4(1.0f), true, earW * 0.045f, 0.22f, 0.74f, 0.22f);
    // Right floppy ear (mirrored cleanly, pivot near top-left inner attachment corner)
    DrawSticker("puppy_ear", rightAnchor, earW, face.roll + wiggle, face.yaw * 0.45f, invAspect,
                true, glm::vec4(1.0f), true, earW * 0.045f, 0.22f, 0.26f, 0.22f);

    // 2. Glossy puppy nose anchored accurately to noseTip & scaled to real nostril span!
    float noseW = std::max(face.nostrilWidth * 1.48f, face.faceWidth * 0.27f) * scaleMul;
    glm::vec2 nosePos = LocalOffset(face.noseTip, 0.0f, -noseW * 0.04f, face.roll, invAspect);
    DrawSticker("puppy_nose", nosePos, noseW, face.roll, face.yaw * 0.85f, invAspect,
                false, glm::vec4(1.0f), true, noseW * 0.07f, 0.26f, 0.5f, 0.52f);

    // 3. Animated panting dog tongue emerging strictly from inside the lower lip!
    if (m_tongueAnim > 0.03f) {
        float tongueW = std::max(face.mouthWidth * 0.62f, face.faceWidth * 0.22f) * scaleMul;
        float wag = std::sin(timeSec * 13.0f) * 0.13f * m_tongueAnim;
        float stretchY = 0.25f + 0.85f * m_tongueAnim;
        glm::vec2 tongueRoot = glm::mix(face.mouthCenter, face.lowerLip, 0.35f);
        DrawSticker("puppy_tongue", tongueRoot, tongueW, face.roll + wag, face.yaw * 0.7f, invAspect,
                    false, glm::vec4(1.0f, 1.0f, 1.0f, std::min(1.0f, m_tongueAnim * 1.6f)),
                    true, tongueW * 0.08f, 0.22f, 0.5f, 0.12f, stretchY);
    }
}

void OverlayRenderer::DrawCatNekoAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect) {
    float scaleMul = 0.82f + 0.24f * intensity;
    float earW = face.faceWidth * 0.52f * scaleMul;
    // Adorable twitch when you raise your eyebrows!
    float twitch = (m_browBounce * 0.18f) + std::sin(timeSec * 3.5f) * 0.02f;

    glm::vec2 leftAnchor = LocalOffset(face.leftForehead,
                                       -face.faceWidth * 0.04f,
                                       -face.faceHeight * 0.06f,
                                       face.roll, invAspect);
    glm::vec2 rightAnchor = LocalOffset(face.rightForehead,
                                        face.faceWidth * 0.04f,
                                        -face.faceHeight * 0.06f,
                                        face.roll, invAspect);

    DrawSticker("cat_ear", leftAnchor, earW, face.roll - twitch, face.yaw * 0.45f, invAspect,
                false, glm::vec4(1.0f), true, earW * 0.04f, 0.18f, 0.72f, 0.82f);
    DrawSticker("cat_ear", rightAnchor, earW, face.roll + twitch, face.yaw * 0.45f, invAspect,
                true, glm::vec4(1.0f), true, earW * 0.04f, 0.18f, 0.28f, 0.82f);

    // Cute pink heart cat nose + delicate tapered whiskers sweeping across cheeks
    float whiskerW = face.faceWidth * 1.05f * scaleMul;
    DrawSticker("cat_nose_whiskers", face.noseTip, whiskerW, face.roll, face.yaw * 0.90f, invAspect,
                false, glm::vec4(1.0f), true, whiskerW * 0.02f, 0.16f, 0.5f, 0.48f);
}

void OverlayRenderer::DrawStrawberryBunnyAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect) {
    float scaleMul = 0.85f + 0.22f * intensity;
    float earW = face.faceWidth * 0.52f * scaleMul;
    // Playful ear flop/bounce when raising eyebrows or tilting head!
    float bounce = m_browBounce * 0.16f + std::sin(timeSec * 3.8f) * 0.03f;

    glm::vec2 leftAnchor = LocalOffset(face.leftForehead,
                                       -face.faceWidth * 0.02f,
                                       -face.faceHeight * 0.09f,
                                       face.roll, invAspect);
    glm::vec2 rightAnchor = LocalOffset(face.rightForehead,
                                        face.faceWidth * 0.02f,
                                        -face.faceHeight * 0.09f,
                                        face.roll, invAspect);

    DrawSticker("bunny_ear", leftAnchor, earW, face.roll - bounce, face.yaw * 0.40f, invAspect,
                false, glm::vec4(1.0f), true, earW * 0.04f, 0.18f, 0.65f, 0.88f);
    DrawSticker("bunny_ear", rightAnchor, earW, face.roll + bounce, face.yaw * 0.40f, invAspect,
                true, glm::vec4(1.0f), true, earW * 0.04f, 0.18f, 0.35f, 0.88f);
}

void OverlayRenderer::DrawTeddyBearAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect) {
    // Exact SNOW Image 7 Look: neat plush round dark-brown ears along upper hairline,
    // tiny cute dark-chocolate heart/triangle nose tip, and 2 hair-fine tapered whiskers per cheek!
    float scaleMul = 0.84f + 0.20f * intensity;
    float earW = face.faceWidth * 0.40f * scaleMul;
    float wiggle = m_browBounce * 0.07f + std::sin(timeSec * 3.0f) * 0.018f;

    // Seat ears neatly along the inner-upper hairline (just like SNOW Image 7 — avoids overlapping headset bands!)
    glm::vec2 leftAnchor = LocalOffset(face.leftForehead,
                                       -face.faceWidth * 0.01f,
                                       -face.faceHeight * 0.05f,
                                       face.roll, invAspect);
    glm::vec2 rightAnchor = LocalOffset(face.rightForehead,
                                        face.faceWidth * 0.01f,
                                        -face.faceHeight * 0.05f,
                                        face.roll, invAspect);

    // Soft rich espresso-chocolate plush tint matching SNOW Image 7
    const glm::vec4 plushTint(0.84f, 0.72f, 0.64f, 0.96f);
    DrawSticker("bear_ear", leftAnchor, earW, face.roll - 0.16f - wiggle, face.yaw * 0.45f, invAspect,
                false, plushTint, true, earW * 0.035f, 0.18f, 0.66f, 0.76f);
    DrawSticker("bear_ear", rightAnchor, earW, face.roll + 0.16f + wiggle, face.yaw * 0.45f, invAspect,
                true, plushTint, true, earW * 0.035f, 0.18f, 0.34f, 0.76f);

    // 1. Exact SNOW Image 7 tiny rounded dark-chocolate heart/triangle nose tip right on face.noseTip!
    float noseR = std::max(face.nostrilWidth * 0.28f, face.faceWidth * 0.058f) * scaleMul;
    glm::vec2 nC = LocalOffset(face.noseTip, 0.0f, noseR * 0.10f, face.roll, invAspect);
    // Soft shadow halo under nose tip
    AddEllipse(nC, noseR * 1.25f, noseR * 0.92f, face.roll, invAspect,
               glm::vec4(0.14f, 0.07f, 0.06f, 0.36f), glm::vec4(0.14f, 0.07f, 0.06f, 0.0f), 16);
    // Cute rounded inverted-triangle nose shape
    const glm::vec4 noseDark(0.18f, 0.09f, 0.07f, 0.90f);
    const glm::vec4 noseEdge(0.24f, 0.12f, 0.10f, 0.72f);
    glm::vec2 nTopL = LocalOffset(nC, -noseR * 0.92f, -noseR * 0.32f, face.roll, invAspect);
    glm::vec2 nTopR = LocalOffset(nC,  noseR * 0.92f, -noseR * 0.32f, face.roll, invAspect);
    glm::vec2 nBot  = LocalOffset(nC,  0.0f,           noseR * 0.68f, face.roll, invAspect);
    AddTriangle(nTopL, nTopR, nBot, noseDark);
    AddEllipse(LocalOffset(nC, 0.0f, -noseR * 0.20f, face.roll, invAspect),
               noseR * 0.92f, noseR * 0.46f, face.roll, invAspect, noseDark, noseEdge, 16);
    AddEllipse(LocalOffset(nC, 0.0f,  noseR * 0.28f, face.roll, invAspect),
               noseR * 0.50f, noseR * 0.40f, face.roll, invAspect, noseDark, noseEdge, 14);
    // Delicate specular catchlight across top of nose tip
    AddEllipse(LocalOffset(nC, -noseR * 0.16f, -noseR * 0.32f, face.roll, invAspect),
               noseR * 0.38f, noseR * 0.15f, face.roll, invAspect,
               glm::vec4(0.76f, 0.60f, 0.56f, 0.58f), glm::vec4(0.76f, 0.60f, 0.56f, 0.0f), 12);

    // 2. Exact SNOW Image 7 two ultra-thin, gracefully curved hair-fine tapered whiskers per cheek!
    auto drawFineWhisker = [&](float side, float startX, float startY, float len, float archY, float endDropY) {
        constexpr int kSegs = 12;
        float yawCompress = std::max(0.45f, 1.0f - side * face.yaw * 0.45f);
        float effLen = len * yawCompress;
        float baseThick = face.faceWidth * 0.0052f;
        glm::vec2 prevPt{};
        for (int i = 0; i <= kSegs; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kSegs);
            float lx = side * (startX + effLen * t);
            float ly = startY + endDropY * (t * t) - archY * std::sin(t * kPi);
            glm::vec2 curPt = LocalOffset(face.noseTip, lx, ly, face.roll, invAspect);
            if (i > 0) {
                float tm = (static_cast<float>(i) - 0.5f) / static_cast<float>(kSegs);
                float alpha = std::sin(tm * kPi) * 0.62f; // Smoothly fades to 0 at both root & tip!
                float thick = baseThick * (0.45f + 0.55f * std::sin(tm * kPi));
                glm::vec2 d((curPt.x - prevPt.x) / invAspect, curPt.y - prevPt.y);
                float dl = glm::length(d);
                if (dl > 1e-5f) {
                    glm::vec2 perp(-d.y / dl, d.x / dl);
                    glm::vec2 off(perp.x * thick * invAspect, perp.y * thick);
                    glm::vec4 col(0.22f, 0.12f, 0.09f, alpha);
                    AddQuad(prevPt - off, curPt - off, curPt + off, prevPt + off, col);
                }
            }
            prevPt = curPt;
        }
    };

    float wLen1 = face.faceWidth * 0.34f * scaleMul;
    float wLen2 = face.faceWidth * 0.31f * scaleMul;
    for (float side : {-1.0f, 1.0f}) {
        // Upper graceful whisker
        drawFineWhisker(side, face.faceWidth * 0.24f, face.faceHeight * 0.018f, wLen1, face.faceHeight * 0.012f, face.faceHeight * 0.025f);
        // Lower gently drooping whisker
        drawFineWhisker(side, face.faceWidth * 0.22f, face.faceHeight * 0.052f, wLen2, face.faceHeight * 0.010f, face.faceHeight * 0.072f);
    }
}

void OverlayRenderer::DrawSnowHeartCrownAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect) {
    // Exact SNOW Image 6 Look: Translucent glowing hot-pink & rose bokeh hearts
    // floating in a soft curved halo crown around the forehead/hairline!
    float S = face.faceWidth * (0.94f + 0.14f * std::clamp(intensity - 0.5f, 0.0f, 1.0f));
    glm::vec2 crownCenter = LocalOffset(face.foreheadTop, 0.0f, S * 0.04f, face.roll, invAspect);

    struct CrownHeart {
        float lx;      // Horizontal offset around forehead (-0.65..+0.65 * S)
        float ly;      // Vertical arch height
        float size;    // Heart radius relative to S
        float tilt;    // Cute natural tilt angle (radians)
        float blur;    // 0.0 = crisp foreground hot-pink, 1.0 = soft bokeh out-of-focus background!
        float phase;   // Gentle floating bob phase
        float pinkMix; // 0 = magenta-hot-pink, 1 = soft rose-berry
    };

    // Organic asymmetrical SNOW Image 6 layout (dense glowing cluster sweeping across upper forehead & sides!)
    static const CrownHeart kHearts[] = {
        // Back soft-bokeh diffused hearts (drawn first!)
        {-0.68f,  0.14f, 0.135f, -0.32f, 0.92f, 0.4f, 0.85f},
        {-0.52f, -0.10f, 0.145f, -0.22f, 0.85f, 1.2f, 0.78f},
        {-0.26f, -0.24f, 0.140f, -0.10f, 0.80f, 2.1f, 0.75f},
        { 0.34f, -0.22f, 0.155f,  0.16f, 0.88f, 0.9f, 0.82f},
        { 0.56f, -0.06f, 0.145f,  0.24f, 0.85f, 3.0f, 0.78f},
        // Mid & crisp foreground vibrant glowing fuchsia-pink hearts!
        {-0.42f,  0.00f, 0.118f, -0.20f, 0.22f, 1.6f, 0.12f},
        {-0.18f, -0.08f, 0.068f, -0.08f, 0.15f, 2.7f, 0.05f},
        { 0.12f, -0.14f, 0.138f,  0.08f, 0.28f, 0.3f, 0.32f},
        { 0.26f,  0.02f, 0.062f,  0.18f, 0.12f, 3.8f, 0.08f},
        { 0.48f,  0.08f, 0.128f,  0.22f, 0.25f, 1.9f, 0.18f},
        { 0.68f,  0.16f, 0.112f,  0.30f, 0.32f, 2.4f, 0.25f},
        {-0.56f,  0.34f, 0.036f, -0.18f, 0.10f, 4.1f, 0.05f},
    };

    for (const auto& h : kHearts) {
        float bob = std::sin(timeSec * 2.1f + h.phase) * S * 0.018f;
        // Subtle 3D crown parallax shift when turning head
        float depthParallax = (0.5f - h.blur) * face.yaw * S * 0.12f;
        glm::vec2 pos = LocalOffset(crownCenter,
                                    h.lx * S + depthParallax,
                                    h.ly * S + bob - m_browBounce * S * 0.04f,
                                    face.roll, invAspect);
        float sz = h.size * S;
        float rot = face.roll + h.tilt + std::sin(timeSec * 1.5f + h.phase) * 0.05f;

        glm::vec3 baseRgb = glm::mix(glm::vec3(0.98f, 0.14f, 0.52f), glm::vec3(0.84f, 0.22f, 0.50f), h.pinkMix);
        // Simulate soft photographic lens bokeh via layered feathered translucent hearts!
        float outerSpread = 1.0f + h.blur * 0.45f;
        float baseAlpha = (0.76f - 0.44f * h.blur) * std::clamp(intensity, 0.35f, 1.15f);

        AddHeart(pos, sz * (outerSpread * 1.24f), rot, invAspect, glm::vec4(baseRgb, baseAlpha * 0.18f));
        AddHeart(pos, sz * (outerSpread * 1.08f), rot, invAspect, glm::vec4(baseRgb, baseAlpha * 0.32f));
        AddHeart(pos, sz * 0.94f,                 rot, invAspect, glm::vec4(glm::mix(baseRgb, glm::vec3(1.0f, 0.45f, 0.72f), 0.28f), baseAlpha * 0.72f));
        if (h.blur < 0.45f) {
            // Subtle glossy specular heart highlight on foreground hearts
            glm::vec2 hiPos = LocalOffset(pos, -sz * 0.22f, -sz * 0.16f, rot, invAspect);
            AddEllipse(hiPos, sz * 0.24f, sz * 0.16f, rot - 0.4f, invAspect,
                       glm::vec4(1.0f, 0.78f, 0.90f, baseAlpha * 0.36f),
                       glm::vec4(1.0f, 0.78f, 0.90f, 0.0f), 10);
        }
    }
}

void OverlayRenderer::DrawButterflyFairyAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect) {
    float scaleMul = 0.85f + 0.22f * intensity;
    // Gentle butterfly wing flutter (subtle horizontal scale pulse, amplified when smiling!)
    float flutter = 0.90f + 0.10f * std::sin(timeSec * (5.5f + 4.5f * face.smile));
    float mainW = face.faceWidth * 0.36f * scaleMul * flutter;

    // Main iridescent butterfly perched gracefully on right cheekbone
    glm::vec2 cheekPos = LocalOffset(face.rightCheek, face.faceWidth * 0.08f, -face.faceHeight * 0.04f, face.roll, invAspect);
    DrawSticker("butterfly", cheekPos, mainW, face.roll - 0.22f, face.yaw * 0.85f, invAspect,
                false, glm::vec4(1.0f, 1.0f, 1.0f, 0.94f), true, mainW * 0.05f, 0.22f, 0.5f, 0.5f);

    // Smaller companion butterfly floating gently near left temple/forehead!
    float bob = std::sin(timeSec * 2.8f) * face.faceHeight * 0.025f;
    glm::vec2 miniPos = LocalOffset(face.leftForehead, -face.faceWidth * 0.14f, -face.faceHeight * 0.08f + bob, face.roll, invAspect);
    float miniW = face.faceWidth * 0.24f * scaleMul * (0.88f + 0.12f * std::cos(timeSec * 6.5f));
    DrawSticker("butterfly", miniPos, miniW, face.roll + 0.26f, face.yaw * 0.6f, invAspect,
                true, glm::vec4(1.0f, 0.98f, 1.0f, 0.90f), true, miniW * 0.05f, 0.16f, 0.5f, 0.5f);
}

void OverlayRenderer::DrawHeartGlassesAR(const FaceTrackingResult& face, float intensity, float timeSec,
                                         float invAspect, float meanZ, float zScale) {
    if (!m_glasses3DShader.IsValid() || !face.detected) return;

    const float aspect = 1.0f / std::max(0.1f, invAspect);
    auto p3D = [&](int idx) -> glm::vec3 {
        const glm::vec3& lm = face.landmarks[idx];
        return glm::vec3(lm.x * aspect, lm.y, lm.z * aspect);
    };

    // Build true orthonormal 3D Head Coordinate Basis (Right, Up, Forward) from live 3D landmarks!
    // Using 3D Euclidean temple-to-temple width guarantees glasses NEVER shrink on side profiles!
    glm::vec3 templeA = p3D(127);
    glm::vec3 templeB = p3D(356);
    glm::vec3 rightVec = templeB - templeA;
    // Align Right consistently with display +X (viewer's right)
    if (rightVec.x < 0.0f) {
        std::swap(templeA, templeB);
        rightVec = templeB - templeA;
    }
    float headW3D = glm::length(rightVec);
    if (headW3D < 0.03f) return;
    glm::vec3 Right = rightVec / headW3D;

    // Up points toward forehead (lm 10 minus chin lm 152, orthogonalized against Right)
    glm::vec3 rawUp = p3D(10) - p3D(152);
    rawUp -= Right * glm::dot(rawUp, Right);
    float upLen = glm::length(rawUp);
    glm::vec3 Up = (upLen > 1e-4f) ? (rawUp / upLen) : glm::vec3(0.0f, -1.0f, 0.0f);

    // Forward points straight OUT of the face toward the camera (aligned with noseTip - templeMid)
    glm::vec3 Forward = glm::normalize(glm::cross(Right, Up));
    glm::vec3 noseOut = p3D(4) - 0.5f * (templeA + templeB);
    if (glm::dot(Forward, noseOut) < 0.0f) {
        Forward = -Forward;
    }

    // Seat glasses LOWER and naturally on the 3D nose bridge saddle (between lm 168 & lm 6), well below eyebrows!
    float S = headW3D * (0.94f + 0.14f * std::clamp(intensity - 0.5f, 0.0f, 1.0f));
    glm::vec3 origin = glm::mix(p3D(168), p3D(6), 0.65f) + Up * (m_browBounce * 0.038f * S - 0.012f * S);

    // Project any local 3D eyewear coordinate (lx=right, ly=up, lz=forward) to display UV + GPU NDC depth
    auto project3D = [&](float lx, float ly, float lz) -> glm::vec3 {
        glm::vec3 w = origin + Right * (lx * S) + Up * (ly * S) + Forward * (lz * S);
        float zNorm = w.z * invAspect;
        float ndcZ = std::clamp((zNorm - meanZ) * zScale, -0.94f, 0.94f);
        return glm::vec3(w.x * invAspect, w.y, ndcZ);
    };

    auto pushTri3D = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                         const glm::vec4& col, const glm::vec2& la, const glm::vec2& lb, const glm::vec2& lc) {
        m_glasses3DVerts.push_back({a, col, la});
        m_glasses3DVerts.push_back({b, col, lb});
        m_glasses3DVerts.push_back({c, col, lc});
    };

    // Helper: push a 3D ribbon segment between two 3D local points with screen-perpendicular half-width
    auto push3DSegment = [&](glm::vec3 p0Local, glm::vec3 p1Local, float halfThick, const glm::vec4& col) {
        glm::vec3 a = project3D(p0Local.x, p0Local.y, p0Local.z);
        glm::vec3 b = project3D(p1Local.x, p1Local.y, p1Local.z);
        glm::vec2 d((b.x - a.x) * aspect, b.y - a.y);
        float len = glm::length(d);
        if (len < 1e-5f) return;
        glm::vec2 perp(-d.y / len, d.x / len);
        glm::vec2 off(perp.x * halfThick * S * invAspect, perp.y * halfThick * S);

        glm::vec3 a0(a.x - off.x, a.y - off.y, a.z);
        glm::vec3 a1(a.x + off.x, a.y + off.y, a.z);
        glm::vec3 b0(b.x - off.x, b.y - off.y, b.z);
        glm::vec3 b1(b.x + off.x, b.y + off.y, b.z);

        pushTri3D(a0, b0, b1, col, glm::vec2(0, -1), glm::vec2(1, -1), glm::vec2(1, 1));
        pushTri3D(a0, b1, a1, col, glm::vec2(0, -1), glm::vec2(1, 1),  glm::vec2(0, 1));
    };

    auto flushGlasses = [&](float isLensGlass) {
        if (m_glasses3DVerts.empty()) return;
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        m_glasses3DShader.Use();
        if (m_activeMaskTex) {
            gl::ActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m_activeMaskTex);
            gl::ActiveTexture(GL_TEXTURE0);
        }
        m_glasses3DShader.SetInt("uFaceMask", 1);
        m_glasses3DShader.SetInt("uMirrorX", m_activeMirrorX);
        m_glasses3DShader.SetFloat("uIsLensGlass", isLensGlass);
        m_glasses3DShader.SetFloat("uYaw", face.yaw);

        gl::BindVertexArray(m_glasses3DVao);
        gl::BindBuffer(GL_ARRAY_BUFFER, m_glasses3DVbo);
        gl::BufferData(GL_ARRAY_BUFFER,
                       static_cast<GLsizeiptr>(m_glasses3DVerts.size() * sizeof(Glasses3DVertex)),
                       m_glasses3DVerts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_glasses3DVerts.size()));
        gl::BindVertexArray(0);
        glDisable(GL_DEPTH_TEST);
        m_glasses3DVerts.clear();
    };

    // Parametric heart curve in local lens coordinates (normalized ~[-1..+1])
    auto heartPoint = [](float t) -> glm::vec2 {
        float st = std::sin(t);
        float hx = (16.0f * st * st * st) / 16.0f;
        float hy = (13.0f * std::cos(t) - 5.0f * std::cos(2.0f * t) - 2.0f * std::cos(3.0f * t) - std::cos(4.0f * t)) / 16.0f;
        return glm::vec2(hx, hy + 0.14f);
    };

    const float lensCenterX = 0.255f;
    const float lensCenterY = -0.052f;
    const float lensRadius  = 0.215f;
    const float frontZ      = 0.145f; // Sits naturally in front of eyelids & nose bridge!
    constexpr int kHeartSegs = 40;

    // -------------------------------------------------------------------------
    // PASS 1: TRANSLUCENT ROSE-TINTED HEART GLASS LENSES (Real eyes visible!)
    // -------------------------------------------------------------------------
    m_glasses3DVerts.clear();
    const glm::vec4 glassTint(0.98f, 0.56f, 0.74f, 0.23f); // Light sheer rose glass (clearly see eyes!)

    for (float side : {-1.0f, 1.0f}) {
        float cx = side * lensCenterX;
        float cy = lensCenterY;
        float cz = frontZ - 0.025f;
        glm::vec3 centerProj = project3D(cx, cy, cz);

        for (int i = 0; i < kHeartSegs; ++i) {
            float t0 = kTwoPi * static_cast<float>(i) / static_cast<float>(kHeartSegs);
            float t1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(kHeartSegs);
            glm::vec2 h0 = heartPoint(t0);
            glm::vec2 h1 = heartPoint(t1);

            float x0 = cx + h0.x * lensRadius;
            float y0 = cy + h0.y * lensRadius;
            float z0 = frontZ - 0.14f * (x0 * x0); // Subtle real wraparound lens curvature!

            float x1 = cx + h1.x * lensRadius;
            float y1 = cy + h1.y * lensRadius;
            float z1 = frontZ - 0.14f * (x1 * x1);

            pushTri3D(centerProj, project3D(x0, y0, z0), project3D(x1, y1, z1),
                      glassTint, glm::vec2(0.0f), h0, h1);
        }
    }
    flushGlasses(1.0f);

    // -------------------------------------------------------------------------
    // PASS 2: SLEEK ROSE-GOLD METALLIC RIMS, CURVED NOSE BRIDGE & 3D TEMPLE ARMS!
    // -------------------------------------------------------------------------
    m_glasses3DVerts.clear();
    const glm::vec4 roseGoldFrame(0.92f, 0.64f, 0.72f, 0.96f);
    const glm::vec4 metalGold(0.88f, 0.72f, 0.64f, 0.96f);
    const float rimThick = 0.015f;

    // 1. Delicate sculpted heart frame rims
    for (float side : {-1.0f, 1.0f}) {
        float cx = side * lensCenterX;
        float cy = lensCenterY;
        for (int i = 0; i < kHeartSegs; ++i) {
            float t0 = kTwoPi * static_cast<float>(i) / static_cast<float>(kHeartSegs);
            float t1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(kHeartSegs);
            glm::vec2 h0 = heartPoint(t0);
            glm::vec2 h1 = heartPoint(t1);
            float x0 = cx + h0.x * lensRadius, y0 = cy + h0.y * lensRadius;
            float x1 = cx + h1.x * lensRadius, y1 = cy + h1.y * lensRadius;
            glm::vec3 p0(x0, y0, frontZ - 0.14f * (x0 * x0) + 0.004f);
            glm::vec3 p1(x1, y1, frontZ - 0.14f * (x1 * x1) + 0.004f);
            push3DSegment(p0, p1, rimThick, roseGoldFrame);
        }
    }

    // 2. Curved metallic nose bridge arching cleanly over lm[168]
    constexpr int kBridgeSegs = 8;
    for (int i = 0; i < kBridgeSegs; ++i) {
        float u0 = static_cast<float>(i) / static_cast<float>(kBridgeSegs);
        float u1 = static_cast<float>(i + 1) / static_cast<float>(kBridgeSegs);
        float bx0 = -0.068f + u0 * 0.136f;
        float bx1 = -0.068f + u1 * 0.136f;
        float arch0 = std::sin(u0 * kPi) * 0.028f;
        float arch1 = std::sin(u1 * kPi) * 0.028f;
        glm::vec3 bp0(bx0, lensCenterY + 0.045f + arch0, frontZ + 0.012f);
        glm::vec3 bp1(bx1, lensCenterY + 0.045f + arch1, frontZ + 0.012f);
        push3DSegment(bp0, bp1, 0.012f, metalGold);
    }

    // 3. REAL 3D METALLIC TEMPLE ARMS extending back along the temples to the ears!
    //    (When head turns sideways, near temple arm sweeps cleanly to ear while far arm hides behind head!)
    for (float side : {-1.0f, 1.0f}) {
        float outerX = side * (lensCenterX + lensRadius * 0.96f);
        float hingeY = lensCenterY + 0.055f;
        float hingeZ = frontZ - 0.14f * (outerX * outerX);

        // Short horizontal hinge lug protruding outward slightly
        glm::vec3 lugStart(outerX, hingeY, hingeZ);
        glm::vec3 lugEnd(outerX + side * 0.045f, hingeY, hingeZ - 0.015f);
        push3DSegment(lugStart, lugEnd, 0.014f, metalGold);

        // Sleek tapered 3D temple arm receding back along -Forward to behind the ear!
        constexpr int kArmSegs = 10;
        glm::vec3 prev = lugEnd;
        for (int i = 1; i <= kArmSegs; ++i) {
            float u = static_cast<float>(i) / static_cast<float>(kArmSegs);
            float ax = lugEnd.x + side * (0.032f * std::sin(u * kPi * 0.65f));
            float ay = hingeY - 0.015f * u - (u > 0.78f ? (u - 0.78f) * 0.18f : 0.0f); // Slight ear hook at tip
            float az = lugEnd.z - u * 0.62f; // Recedes naturally back toward ear/headphones!
            glm::vec3 curr(ax, ay, az);
            push3DSegment(prev, curr, 0.012f * (1.0f - 0.18f * u), metalGold);
            prev = curr;
        }
    }
    flushGlasses(0.0f);

    // Subtle sparkle glint on wink
    if (face.isLeftWink || face.isRightWink) {
        glm::vec2 glintPos = face.isLeftWink ? face.leftEye : face.rightEye;
        AddSparkle(glintPos, face.eyeDistance * 0.30f, timeSec * 4.0f, invAspect,
                   glm::vec4(1.0f, 0.96f, 0.99f, 0.92f));
    }
}

void OverlayRenderer::DrawCyberVisorAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect) {
    glm::vec2 eyeMid = (face.leftEye + face.rightEye) * 0.5f;
    float visorW = face.eyeDistance * (2.42f + 0.16f * intensity);
    glm::vec2 pos = LocalOffset(eyeMid, 0.0f, face.eyeDistance * 0.04f, face.roll, invAspect);

    bool winking = (face.isLeftWink || face.isRightWink);
    float pulse = 0.94f + 0.06f * std::sin(timeSec * 7.0f);
    glm::vec4 tint = winking ? glm::vec4(1.15f, 0.88f, 1.15f, 0.96f) : glm::vec4(pulse, 1.0f, 1.05f, 0.94f);

    DrawSticker("cyber_visor", pos, visorW, face.roll, face.yaw * 0.95f, invAspect,
                false, tint, true, visorW * 0.032f, 0.30f, 0.5f, 0.48f);
}

void OverlayRenderer::DrawDevilFireAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect) {
    float scaleMul = 0.84f + 0.24f * intensity;
    float hornW = face.faceWidth * 0.38f * scaleMul;
    float glow = 1.0f + 0.16f * m_browBounce + 0.12f * face.mouthOpen;
    glm::vec4 tint(std::min(1.2f, glow), 0.95f, 0.95f, 0.98f);

    glm::vec2 leftAnchor = LocalOffset(face.leftForehead,
                                       -face.faceWidth * 0.02f,
                                       -face.faceHeight * 0.06f,
                                       face.roll, invAspect);
    glm::vec2 rightAnchor = LocalOffset(face.rightForehead,
                                        face.faceWidth * 0.02f,
                                        -face.faceHeight * 0.06f,
                                        face.roll, invAspect);

    DrawSticker("devil_horn", leftAnchor, hornW, face.roll - 0.05f, face.yaw * 0.5f, invAspect,
                false, tint, true, hornW * 0.05f, 0.25f, 0.58f, 0.90f);
    DrawSticker("devil_horn", rightAnchor, hornW, face.roll + 0.05f, face.yaw * 0.5f, invAspect,
                true, tint, true, hornW * 0.05f, 0.25f, 0.42f, 0.90f);

    // Subtle fiery mouth glow when breathing fire!
    if (face.mouthOpen > 0.25f) {
        float pulse = 0.85f + 0.15f * std::sin(timeSec * 18.0f);
        float glowR = face.mouthWidth * (0.75f * face.mouthOpen) * pulse;
        AddEllipse(face.mouthCenter, glowR, glowR * 0.85f, face.roll, invAspect,
                   glm::vec4(1.0f, 0.85f, 0.25f, 0.55f * face.mouthOpen),
                   glm::vec4(1.0f, 0.25f, 0.02f, 0.0f), 20);
    }
}

void OverlayRenderer::DrawAngelHaloAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect) {
    float scale = face.faceWidth * (0.95f + 0.20f * intensity);
    float bob = std::sin(timeSec * 3.0f) * scale * 0.04f;
    glm::vec2 haloCenter = LocalOffset(face.foreheadTop, 0.0f, -scale * 0.46f + bob, face.roll, invAspect);

    float rx = scale * 0.54f;
    float ry = scale * 0.14f;

    // Soft outer golden aura glow
    AddEllipse(haloCenter, rx * 1.24f, ry * 1.75f, face.roll, invAspect,
               glm::vec4(1.0f, 0.92f, 0.42f, 0.30f),
               glm::vec4(1.0f, 0.85f, 0.25f, 0.0f), 32);

    // Smooth glowing golden halo ring
    constexpr int kSegs = 40;
    float thick = scale * 0.038f;
    for (int i = 0; i < kSegs; ++i) {
        float a0 = kTwoPi * static_cast<float>(i) / static_cast<float>(kSegs);
        float a1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(kSegs);

        glm::vec2 o0 = LocalOffset(haloCenter, std::cos(a0) * (rx + thick), std::sin(a0) * (ry + thick * 0.72f), face.roll, invAspect);
        glm::vec2 i0 = LocalOffset(haloCenter, std::cos(a0) * (rx - thick), std::sin(a0) * (ry - thick * 0.72f), face.roll, invAspect);
        glm::vec2 o1 = LocalOffset(haloCenter, std::cos(a1) * (rx + thick), std::sin(a1) * (ry + thick * 0.72f), face.roll, invAspect);
        glm::vec2 i1 = LocalOffset(haloCenter, std::cos(a1) * (rx - thick), std::sin(a1) * (ry - thick * 0.72f), face.roll, invAspect);

        float shimmer = 0.84f + 0.16f * std::sin(a0 * 3.0f + timeSec * 4.5f);
        glm::vec4 gold(1.0f, 0.94f * shimmer, 0.48f, 0.94f);
        AddQuad(o0, o1, i1, i0, gold);
    }

    // Orbiting mini-sparkles around halo
    for (int k = 0; k < 3; ++k) {
        float ang = timeSec * 1.6f + k * (kTwoPi / 3.0f);
        glm::vec2 sp = LocalOffset(haloCenter, std::cos(ang) * rx * 1.12f, std::sin(ang) * ry * 1.35f, face.roll, invAspect);
        float sz = scale * (0.085f + 0.025f * std::sin(timeSec * 6.0f + k));
        AddSparkle(sp, sz, timeSec * 2.0f + k, invAspect, glm::vec4(1.0f, 0.98f, 0.78f, 0.95f));
    }

    // Soft pink cheek hearts pulsing brighter when smiling
    float heartAlpha = 0.55f + 0.40f * face.smile;
    float heartSize = scale * (0.085f + 0.038f * face.smile);
    glm::vec4 cheekHeart(1.0f, 0.42f, 0.68f, heartAlpha);
    AddHeart(face.leftCheek, heartSize, face.roll - 0.18f, invAspect, cheekHeart);
    AddHeart(face.rightCheek, heartSize, face.roll + 0.18f, invAspect, cheekHeart);
}

void OverlayRenderer::DrawAnimeEyeGlints(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect) {
    float twinkle = 0.85f + 0.15f * std::sin(timeSec * 5.0f);

    float leftOpen = std::clamp(1.0f - face.leftEyeClosed * 1.5f, 0.0f, 1.0f);
    if (leftOpen > 0.05f) {
        float r = face.leftEyeWidth * (0.28f + 0.08f * intensity);
        glm::vec2 g1 = LocalOffset(face.leftEye, -r * 0.42f, -r * 0.36f, face.roll, invAspect);
        glm::vec2 g2 = LocalOffset(face.leftEye,  r * 0.35f,  r * 0.32f, face.roll, invAspect);
        AddSparkle(g1, r * 0.95f * twinkle, face.roll, invAspect, glm::vec4(1.0f, 1.0f, 1.0f, 0.88f * leftOpen));
        AddEllipse(g2, r * 0.32f, r * 0.32f, face.roll, invAspect,
                   glm::vec4(1.0f, 0.95f, 1.0f, 0.72f * leftOpen), glm::vec4(1.0f, 0.95f, 1.0f, 0.0f), 12);
    }

    float rightOpen = std::clamp(1.0f - face.rightEyeClosed * 1.5f, 0.0f, 1.0f);
    if (rightOpen > 0.05f) {
        float r = face.rightEyeWidth * (0.28f + 0.08f * intensity);
        glm::vec2 g1 = LocalOffset(face.rightEye, -r * 0.42f, -r * 0.36f, face.roll, invAspect);
        glm::vec2 g2 = LocalOffset(face.rightEye,  r * 0.35f,  r * 0.32f, face.roll, invAspect);
        AddSparkle(g1, r * 0.95f * twinkle, face.roll, invAspect, glm::vec4(1.0f, 1.0f, 1.0f, 0.88f * rightOpen));
        AddEllipse(g2, r * 0.32f, r * 0.32f, face.roll, invAspect,
                   glm::vec4(1.0f, 0.95f, 1.0f, 0.72f * rightOpen), glm::vec4(1.0f, 0.95f, 1.0f, 0.0f), 12);
    }
}

void OverlayRenderer::DrawFaceMeshHUD(const FaceTrackingResult& face, float invAspect) {
    auto drawLoop = [&](const int* indices, int count, const glm::vec4& col) {
        for (int i = 0; i + 1 < count; ++i) {
            glm::vec2 a(face.landmarks[indices[i]].x, face.landmarks[indices[i]].y);
            glm::vec2 b(face.landmarks[indices[i + 1]].x, face.landmarks[indices[i + 1]].y);
            AddLine(a, b, col);
        }
    };

    const glm::vec4 cyan(0.15f, 0.92f, 1.0f, 0.78f);
    const glm::vec4 mint(0.35f, 1.0f, 0.68f, 0.85f);
    const glm::vec4 amber(1.0f, 0.78f, 0.22f, 0.90f);
    const glm::vec4 pink(1.0f, 0.38f, 0.68f, 0.88f);

    drawLoop(kFaceOval, static_cast<int>(std::size(kFaceOval)), cyan);
    drawLoop(kLeftEyeLoop, static_cast<int>(std::size(kLeftEyeLoop)), mint);
    drawLoop(kRightEyeLoop, static_cast<int>(std::size(kRightEyeLoop)), mint);
    drawLoop(kLeftBrow, static_cast<int>(std::size(kLeftBrow)), amber);
    drawLoop(kRightBrow, static_cast<int>(std::size(kRightBrow)), amber);
    drawLoop(kNoseBridge, static_cast<int>(std::size(kNoseBridge)), amber);
    drawLoop(kOuterLips, static_cast<int>(std::size(kOuterLips)), pink);
    drawLoop(kInnerLips, static_cast<int>(std::size(kInnerLips)), pink);

    const glm::vec2 anchors[] = {
        face.leftEye, face.rightEye, face.noseBridgeMid, face.noseTip, face.mouthCenter, face.foreheadTop, face.chinTip
    };
    for (const auto& pt : anchors) {
        AddEllipse(pt, 0.0055f, 0.0055f, 0.0f, invAspect, amber, glm::vec4(amber.r, amber.g, amber.b, 0.0f), 10);
    }
}

void OverlayRenderer::FlushTriangles() {
    if (m_triVerts.empty()) return;
    m_vecShader.Use();
    gl::BindVertexArray(m_vecVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_vecVbo);
    gl::BufferData(GL_ARRAY_BUFFER,
                   static_cast<GLsizeiptr>(m_triVerts.size() * sizeof(Vertex)),
                   m_triVerts.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_triVerts.size()));
    gl::BindVertexArray(0);
    m_triVerts.clear();
}

void OverlayRenderer::FlushLines() {
    if (m_lineVerts.empty()) return;
    m_vecShader.Use();
    gl::BindVertexArray(m_vecVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_vecVbo);
    gl::BufferData(GL_ARRAY_BUFFER,
                   static_cast<GLsizeiptr>(m_lineVerts.size() * sizeof(Vertex)),
                   m_lineVerts.data(), GL_DYNAMIC_DRAW);
    glLineWidth(2.0f);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(m_lineVerts.size()));
    gl::BindVertexArray(0);
    m_lineVerts.clear();
}

void OverlayRenderer::Render(const FaceTrackingResult& displayFace,
                             const FilterParams& params,
                             int width,
                             int height,
                             float timeSeconds,
                             float dtSeconds,
                             GLuint occlusionMaskTex,
                             GLuint sceneCopyTex) {
    if (!m_vecShader.IsValid() || !m_spriteShader.IsValid() || width <= 0 || height <= 0) return;

    m_activeMaskTex = occlusionMaskTex;
    m_activeSceneTex = sceneCopyTex;
    m_activeMirrorX = params.mirrorHorizontal ? 1 : 0;

    float invAspect = static_cast<float>(height) / static_cast<float>(width);
    const float propScale = params.accessoryScale;

    UpdateParticlesAndAnimations(displayFace, params, timeSeconds, std::clamp(dtSeconds, 0.001f, 0.1f));

    m_triVerts.clear();
    m_lineVerts.clear();

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if (displayFace.detected) {
        const float aspect = static_cast<float>(width) / static_cast<float>(height);
        float minZ = 1e9f, maxZ = -1e9f;
        for (const auto& lm : displayFace.landmarks) {
            minZ = std::min(minZ, lm.z);
            maxZ = std::max(maxZ, lm.z);
        }
        float meanZ = 0.5f * (minZ + maxZ);
        float zSpan = std::max(0.02f, maxZ - minZ);
        float zScale = 1.40f / zSpan;

        // Write watertight 3D face/nose surface into 24-bit GPU Depth Buffer first!
        RenderFaceDepthOccluder(displayFace, aspect, meanZ, zScale);

        // ---------------------------------------------------------------------
        // LAYER 2 (INDEPENDENT): MODULAR MAKEUP + JOINED WINGED LINER + 3D UPPER/LOWER MANGA LASHES
        // Every individual piece works even standalone over Bare Face!
        // ---------------------------------------------------------------------
        bool anySkinMakeup = (params.makeupStyle != MakeupStyle::None)
                             || params.makeupBlush > 0.005f
                             || params.makeupNoseBlush > 0.005f
                             || params.makeupLip > 0.005f
                             || params.makeupLipGloss > 0.005f
                             || params.makeupEyeshadow > 0.005f
                             || params.makeupShimmer > 0.005f
                             || params.makeupFreckles > 0.005f;
        if (anySkinMakeup) {
            DrawCanonicalFaceUV(displayFace, params, 0, timeSeconds, aspect, meanZ, zScale);
        }
        if (params.makeupLiner > 0.01f || params.makeupInnerLowerLiner > 0.01f) {
            EyelinerStyle lStyle = EyelinerStyle::KBeautyPuppy;
            if (params.makeupStyle == MakeupStyle::GothGlam)      lStyle = EyelinerStyle::GothCatEye;
            else if (params.makeupStyle == MakeupStyle::SnowIdol) lStyle = EyelinerStyle::DouyinDelicate;
            DrawRealisticEyeliner(displayFace, params, lStyle, invAspect, meanZ, zScale);
        }
        if (params.makeupLashes > 0.01f || params.makeupLowerLashes > 0.01f) {
            Draw3DEyelashes(displayFace, params, invAspect, meanZ, zScale);
        }

        // ---------------------------------------------------------------------
        // LAYER 3 (INDEPENDENT): 3D AR ACCESSORIES & DECALS (ZERO forced makeup!)
        // ---------------------------------------------------------------------
        switch (params.accessory) {
            case AccessoryType::NoseBandAid:
                DrawCanonicalFaceUV(displayFace, params, 1, timeSeconds, aspect, meanZ, zScale);
                if (displayFace.smile > 0.35f) {
                    float twinkle = 0.7f + 0.3f * std::sin(timeSeconds * 6.5f);
                    glm::vec2 spPos = LocalOffset(displayFace.noseBridgeMid, displayFace.eyeDistance * 0.48f, 0.0f, displayFace.roll, invAspect);
                    AddSparkle(spPos, displayFace.eyeDistance * 0.14f * twinkle, timeSeconds * 1.5f, invAspect,
                               glm::vec4(1.0f, 0.96f, 0.78f, 0.85f * displayFace.smile));
                }
                break;
            case AccessoryType::HeartGlasses3D:
                DrawHeartGlassesAR(displayFace, propScale, timeSeconds, invAspect, meanZ, zScale);
                break;
            case AccessoryType::HeartCrown:
                DrawSnowHeartCrownAR(displayFace, propScale, timeSeconds, invAspect);
                break;
            case AccessoryType::SoftKitty3D:
            case AccessoryType::StarFreckles:
            case AccessoryType::CyberCircuits:
                DrawCanonicalFaceUV(displayFace, params, 1, timeSeconds, aspect, meanZ, zScale);
                break;
            case AccessoryType::TeddyBear:
                DrawTeddyBearAR(displayFace, propScale, timeSeconds, invAspect);
                break;
            case AccessoryType::StrawberryBunny:
                DrawStrawberryBunnyAR(displayFace, propScale, timeSeconds, invAspect);
                break;
            case AccessoryType::GoldenPuppy:
                DrawPuppyAR(displayFace, propScale, timeSeconds, invAspect);
                break;
            case AccessoryType::FluffyNeko:
                DrawCatNekoAR(displayFace, propScale, timeSeconds, invAspect);
                break;
            case AccessoryType::ButterflyFairy:
                DrawCanonicalFaceUV(displayFace, params, 1, timeSeconds, aspect, meanZ, zScale);
                DrawButterflyFairyAR(displayFace, propScale, timeSeconds, invAspect);
                break;
            case AccessoryType::CyberVisor:
                DrawCyberVisorAR(displayFace, propScale, timeSeconds, invAspect);
                break;
            case AccessoryType::DevilFire:
                DrawDevilFireAR(displayFace, propScale, timeSeconds, invAspect);
                break;
            case AccessoryType::AngelHalo:
                DrawAngelHaloAR(displayFace, propScale, timeSeconds, invAspect);
                break;
            default:
                break;
        }

        // LAYER 4: Optional Anime Eye Glints
        if (params.warp == WarpType::AnimeEyes) {
            DrawAnimeEyeGlints(displayFace, params.warpStrength, timeSeconds, invAspect);
        }

        if (params.showFaceMesh) {
            DrawFaceMeshHUD(displayFace, invAspect);
        }
    }

    // Interactive particles (hearts, sparkles, rainbow stream, fire breath)
    for (const auto& p : m_particles) {
        float t = p.life / p.maxLife;
        float fade = (t < 0.15f) ? (t / 0.15f) : (1.0f - (t - 0.15f) / 0.85f);
        glm::vec4 col = p.color;
        col.a *= std::clamp(fade, 0.0f, 1.0f);
        if (p.shape == 1) {
            AddHeart(p.pos, p.size, p.rotation, invAspect, col);
        } else if (p.shape == 3) {
            AddEllipse(p.pos, p.size, p.size * 1.25f, p.rotation, invAspect,
                       col, glm::vec4(col.r, col.g * 0.45f, 0.0f, 0.0f), 14);
        } else {
            AddSparkle(p.pos, p.size, p.rotation, invAspect, col);
        }
    }

    FlushTriangles();
    FlushLines();

    // Subtle skin-integration grain only if no standalone grain & no filter is active
    if (params.colorFilter == ColorFilterType::None && params.filmGrain <= 0.005f && params.makeupStyle != MakeupStyle::None) {
        DrawFilmGrainPass(0.008f, width, height, timeSeconds);
    }

    glDisable(GL_BLEND);
}
