#pragma once

#include "FaceData.h"
#include "Frame.h"
#include "GLLoader.h"
#include "OverlayRenderer.h"
#include "Shader.h"

#include <glm/glm.hpp>
#include <string>
#include <vector>

// Layer 1: Independent Color Grade & Atmosphere Filter (applied POST-COMPOSITE above Makeup & 3D Props!)
enum class ColorFilterType : int {
    None = 0,
    SnowMilky = 1,      // Airy creamy-porcelain SNOW clarity
    VintageFilm = 2,    // Warm Kodak Gold 35mm film grade + organic grain
    SoftProMist = 3,    // Dreamy Tiffen Pro-Mist pastel halation
    StrawberryMilk = 4, // Viral K-beauty creamy pink-peach milk pastel
    GoldenHour = 5,     // Warm honey sunset sunlight radiance
    FujiClassic = 6,    // Fujifilm Classic Chrome (teal-emerald shadows + creamy skin)
    SakuraDream = 7,    // Japanese cherry-blossom rose-lilac airy halo
    MatchaCream = 8,    // Seoul cafe sage-cream velvety matte aesthetic
    MidnightBlue = 9,   // Moody twilight sapphire-indigo shadows (night streaming)
    CoolEditorial = 10, // Crisp cool desaturated editorial tone
    CyberNeon = 11,     // Cyberpunk neon RGB split + wink glitch
    ComicInk = 12       // Bold vibrant cel-shaded anime/comic ink
};

// Layer 2: Independent 3D Face-Mesh Makeup Style (all features independently customizable!)
enum class MakeupStyle : int {
    None = 0,             // Bare face (still lets you toggle any single makeup slider independently!)
    SnowNatural = 1,      // SNOW rose-mauve airbrushed eyeshadow, cheek mist & MLBB lip
    SnowIdol = 2,         // SNOW Ultra-Skin Clear + wet pearl lid shimmer & lashes
    GothGlam = 3,         // Smoky plum eyes + dark wispy lashes + velvet wine ombré lips
    VintageSunkissed = 4, // Warm terracotta cheek/nose blush + sun freckles + MLBB lip
    PeachDaily = 5,       // Soft warm peach-coral everyday streaming look
    AnimeDoll = 6         // Douyin/Anime Doll: joined wing, inner/lower liner, manga lashes, rosy blush, nose blush, cinnamon freckles & glossy berry lips
};

// Layer 3: Independent 3D AR Accessories & Decals (ZERO forced makeup!)
enum class AccessoryType : int {
    None = 0,
    NoseBandAid = 1,     // True 3D face-mesh-wrapped nose band-aid
    HeartGlasses3D = 2,  // True 3D rose-gold heart glasses with temple arms
    HeartCrown = 3,      // SNOW translucent glowing pink bokeh heart halo crown
    SoftKitty3D = 4,     // 3D skin-wrapped Kawaii kitty & sakura decals
    TeddyBear = 5,       // SNOW plush hairline ears + tiny dark nose + fine whiskers
    StrawberryBunny = 6, // Fluffy bunny ears (brow-raise bounce)
    GoldenPuppy = 7,     // Golden puppy ears + wet nose + mouth-open tongue
    FluffyNeko = 8,      // Anime cat ears + whiskers
    ButterflyFairy = 9,  // Cheek butterflies + 3D iridescent pearls
    StarFreckles = 10,   // 3D golden twinkling cheek stars
    CyberVisor = 11,     // Neon cyber visor (wink sparks)
    CyberCircuits = 12,  // 3D glowing neon face circuits
    DevilFire = 13,      // Chibi devil horns + open-mouth fire breath
    AngelHalo = 14       // Floating golden halo + smile hearts + open-mouth rainbow
};

// Layer 4: Optional Fun Face Warps
enum class WarpType : int {
    None = 0,
    AnimeEyes = 1,
    BigHead = 2,
    TinyFace = 3,
    Swirl = 4,
    Mirror = 5
};

struct FilterParams {
    // Modular 4-Layer Studio State (100% composable!)
    ColorFilterType colorFilter = ColorFilterType::SnowMilky;
    float filterStrength = 0.72f;
    float filmGrain = 0.72f;

    MakeupStyle makeupStyle = MakeupStyle::AnimeDoll;
    float makeupBlush = 0.62f;           // High Igari / rosy cheek blush
    float makeupNoseBlush = 0.55f;       // Separate cute rosy nose-tip & bridge blush + satin tip glow
    float makeupLip = 0.68f;             // Berry-rose gradient lip tint
    float makeupLipGloss = 0.72f;        // Separate glassy wet-lip highlight sheen
    float makeupEyeshadow = 0.44f;       // Soft upper & outer-corner eyeshadow wash
    float makeupShimmer = 0.46f;         // Under-eye aegyo-sal cushion + lid/inner-corner glow
    float makeupLiner = 0.88f;           // Complete joined winged eyeliner opacity
    float makeupWing = 0.78f;            // Wing length & outer flare (0.00 = tightline, 0.78 = anime wing, 1.20 = bold siren)
    float makeupInnerLowerLiner = 0.68f; // Separate anime inner-corner point ('<') + smoky outer-lower lashline shadow
    float makeupLashes = 0.82f;          // True 3D curled Manga upper cluster lashes
    float makeupLowerLashes = 0.56f;     // Separate 3D dainty anime lower lashes
    float makeupFreckles = 0.68f;        // Skin-adaptive warm cinnamon-brown freckles (never black!)

    AccessoryType accessory = AccessoryType::None;
    float accessoryScale = 0.90f;

    WarpType warp = WarpType::None;
    float warpStrength = 0.75f;
    float radius = 0.36f;
    glm::vec2 focusPoint{0.5f, 0.5f};

    // Independent subtle Beauty retouch (defaults clean & headset-safe!)
    float beautySkinSmooth = 0.20f;
    float beautyFaceSlim = 0.00f;  // OFF by default for 0 headset/mic artifacts; smooth C2 bottom lift when raised
    float beautyEyeScale = 0.00f;

    // Camera & Tracking toggles
    bool mirrorHorizontal = true;
    bool autoFaceLock = true;
    bool showFaceMesh = false;
    bool enableOcclusionMask = true;
};

class FilterEngine {
public:
    FilterEngine() = default;
    ~FilterEngine();

    bool Init(const std::string& shaderDir, const std::string& assetsDir);
    void UploadFrameRGB(const FrameRGB& rgbFrame);
    void UploadOcclusionMaskRGB(const std::vector<uint8_t>& maskRGB, int width, int height);

    void RenderToFBO(const FilterParams& params,
                     const FaceTrackingResult& rawFace,
                     float timeSeconds,
                     float dtSeconds);

    bool SaveSnapshotPNG(const std::string& filePath) const;

    GLuint GetOutputTexture() const { return m_fboTexture; }
    GLuint GetStickerTextureId(const std::string& key, float* outAspect = nullptr) const {
        return m_overlay.GetStickerTextureId(key, outAspect);
    }
    int GetWidth() const { return m_texWidth; }
    int GetHeight() const { return m_texHeight; }

private:
    void EnsureFramebufferSize(int width, int height);
    static FaceTrackingResult ToDisplaySpace(const FaceTrackingResult& raw, bool mirrorX);

    Shader m_shader;
    Shader m_postShader;
    OverlayRenderer m_overlay;

    GLuint m_vao = 0;
    GLuint m_vbo = 0;
    GLuint m_inputTexture = 0;
    GLuint m_occlusionMaskTex = 0;
    GLuint m_defaultMaskTex = 0;
    int m_maskWidth = 0;
    int m_maskHeight = 0;
    bool m_hasOcclusionMask = false;

    GLuint m_fbo = 0;
    GLuint m_fboTexture = 0;
    GLuint m_sceneCopyTex = 0;
    GLuint m_fboDepthRbo = 0;

    int m_texWidth = 0;
    int m_texHeight = 0;
    float m_winkPulse = 0.0f;
};
