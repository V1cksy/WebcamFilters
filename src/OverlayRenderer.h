#pragma once

#include "FaceData.h"
#include "GLLoader.h"
#include "Shader.h"

#include <glm/glm.hpp>
#include <string>
#include <unordered_map>
#include <vector>

enum class ColorFilterType : int;
enum class MakeupStyle : int;
enum class AccessoryType : int;
enum class WarpType : int;
struct FilterParams;

// Textured 3D-tilted AR sticker + 468-vertex canonical UV face makeup + particle overlay renderer.
class OverlayRenderer {
public:
    OverlayRenderer() = default;
    ~OverlayRenderer();

    bool Init(const std::string& shaderDir, const std::string& assetsDir);

    void Render(const FaceTrackingResult& displayFace,
                const FilterParams& params,
                int width,
                int height,
                float timeSeconds,
                float dtSeconds,
                GLuint occlusionMaskTex = 0,
                GLuint sceneCopyTex = 0);

    // Expose loaded RGBA sticker OpenGL textures for Snap Camera-style visual thumbnail cards!
    GLuint GetStickerTextureId(const std::string& key, float* outAspect = nullptr) const;

private:
    struct Vertex {
        glm::vec2 uv;
        glm::vec4 color;
    };

    struct SpriteVertex {
        glm::vec3 posUVZ;
        glm::vec2 texUV;
        glm::vec4 tint;
    };

    struct SpriteTexture {
        GLuint id = 0;
        int width = 0;
        int height = 0;
        float aspect = 1.0f;
    };

    struct FaceUVVertex {
        glm::vec3 posUVZ; // x,y in display UV [0..1], z in mapped NDC depth [-0.9..+0.9]
        glm::vec2 canonUV;
        float facing;     // 3D normal facing camera [0..1]
    };

    struct EyelinerVertex {
        glm::vec3 posUVZ;
        glm::vec2 strokeUV; // x = t [0..1], y = across [-1..+1]
        float vis;          // Smooth 3D visibility fade [0..1]
    };

    struct Glasses3DVertex {
        glm::vec3 posUVZ;
        glm::vec4 color;
        glm::vec2 local;
    };

    enum class EyelinerStyle {
        KBeautyPuppy = 0,   // Soft dark espresso, natural gentle downward/horizontal puppy wing
        DouyinDelicate = 1, // Soft cocoa-plum, dainty horizontal-upward micro flick
        GothCatEye = 2      // Rich satin charcoal-black, sleek curved cat-eye wing
    };

    struct CanonicalTri {
        int lmIdx[3];
        int vtIdx[3];
    };

    struct Particle {
        glm::vec2 pos;
        glm::vec2 vel;
        float size = 0.015f;
        float life = 0.0f;
        float maxLife = 1.0f;
        float rotation = 0.0f;
        float rotSpeed = 0.0f;
        int shape = 0; // 0 = sparkle, 1 = heart, 2 = rainbow star, 3 = flame puff, 4 = crystal tear drop
        glm::vec4 color{1.0f};
    };

    bool LoadSticker(const std::string& key, const std::string& filePath);
    bool LoadCanonicalFaceMesh(const std::string& objPath);
    const SpriteTexture* GetSticker(const std::string& key) const;

    void RenderFaceDepthOccluder(const FaceTrackingResult& face, float aspect, float meanZ, float zScale);
    void DrawCanonicalFaceUV(const FaceTrackingResult& face, const FilterParams& params,
                             int pass, float timeSec,
                             float aspect, float meanZ, float zScale);
    void DrawRealisticEyeliner(const FaceTrackingResult& face, const FilterParams& params,
                               EyelinerStyle style, float invAspect, float meanZ, float zScale);
    void Draw3DEyelashes(const FaceTrackingResult& face, const FilterParams& params,
                         float invAspect, float meanZ, float zScale);
    void DrawFilmGrainPass(float grainAmount, int width, int height, float timeSec);

    void DrawSticker(const std::string& key,
                     const glm::vec2& anchorUV,
                     float widthH,
                     float roll,
                     float yaw,
                     float invAspect,
                     bool flipX = false,
                     const glm::vec4& tint = glm::vec4(1.0f),
                     bool castShadow = true,
                     float shadowOffsetY = 0.008f,
                     float shadowAlpha = 0.24f,
                     float pivotX = 0.5f,
                     float pivotY = 0.5f,
                     float stretchY = 1.0f);

    void UpdateParticlesAndAnimations(const FaceTrackingResult& face, const FilterParams& params, float timeSec, float dtSec);
    void FlushTriangles();
    void FlushLines();

    glm::vec2 LocalOffset(const glm::vec2& origin, float lx, float ly, float roll, float invAspect) const;

    void AddTriangle(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c, const glm::vec4& col);
    void AddQuad(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c, const glm::vec2& d, const glm::vec4& col);
    void AddLine(const glm::vec2& a, const glm::vec2& b, const glm::vec4& col);
    void AddEllipse(const glm::vec2& center, float rx, float ry, float roll, float invAspect,
                    const glm::vec4& centerCol, const glm::vec4& edgeCol, int segments = 24);
    void AddSparkle(const glm::vec2& center, float size, float rot, float invAspect, const glm::vec4& col);
    void AddHeart(const glm::vec2& center, float size, float rot, float invAspect, const glm::vec4& col);

    void DrawNoseBandAidAR(const FaceTrackingResult& face, float intensity, float timeSec,
                           float invAspect, float meanZ, float zScale);
    void DrawPuppyAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect);
    void DrawCatNekoAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect);
    void DrawStrawberryBunnyAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect);
    void DrawTeddyBearAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect);
    void DrawSnowHeartCrownAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect);
    void DrawButterflyFairyAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect);
    void DrawHeartGlassesAR(const FaceTrackingResult& face, float intensity, float timeSec,
                            float invAspect, float meanZ, float zScale);
    void DrawCyberVisorAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect);
    void DrawDevilFireAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect);
    void DrawAngelHaloAR(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect);
    void DrawAnimeEyeGlints(const FaceTrackingResult& face, float intensity, float timeSec, float invAspect);
    void DrawFaceMeshHUD(const FaceTrackingResult& face, float invAspect);

    Shader m_vecShader;
    Shader m_spriteShader;
    Shader m_faceUVShader;
    Shader m_eyelinerShader;
    Shader m_grainShader;
    Shader m_glasses3DShader;
    GLuint m_vecVao = 0;
    GLuint m_vecVbo = 0;
    GLuint m_spriteVao = 0;
    GLuint m_spriteVbo = 0;
    GLuint m_faceUVVao = 0;
    GLuint m_faceUVVbo = 0;
    GLuint m_eyelinerVao = 0;
    GLuint m_eyelinerVbo = 0;
    GLuint m_grainVao = 0;
    GLuint m_grainVbo = 0;
    GLuint m_glasses3DVao = 0;
    GLuint m_glasses3DVbo = 0;
    GLuint m_activeMaskTex = 0;
    GLuint m_activeSceneTex = 0;
    GLuint m_makeupAtlasTex = 0;
    GLuint m_eyelashMapTex = 0;
    GLuint m_animeUpperLashTex = 0;
    GLuint m_animeLowerLashTex = 0;
    int m_activeMirrorX = 1;

    std::vector<glm::vec2> m_canonicalUVs;
    std::vector<CanonicalTri> m_canonicalTris;   // 852 skin/lip triangles (mouth cavity & eyeballs cut out!)
    std::vector<CanonicalTri> m_mouthCavityTris; // 18 inner-mouth triangles emitted ONLY when mouth is closed to seal lip seam!
    std::vector<CanonicalTri> m_occluderTris;    // All 898 watertight triangles for 3D depth self-occlusion
    std::vector<FaceUVVertex> m_faceUVVerts;
    std::vector<EyelinerVertex> m_eyelinerVerts;
    std::vector<Glasses3DVertex> m_glasses3DVerts;

    std::unordered_map<std::string, SpriteTexture> m_stickers;
    std::vector<Vertex> m_triVerts;
    std::vector<Vertex> m_lineVerts;
    std::vector<Particle> m_particles;

    float m_spawnAccum = 0.0f;
    float m_tongueAnim = 0.0f;
    float m_browBounce = 0.0f;
    bool m_prevBlink = false;
    uint32_t m_rngState = 0x1337C0DEu;

    float RandFloat(float lo, float hi);
};
