#pragma once

#include "FaceData.h"
#include "Frame.h"
#include "GLLoader.h"
#include "OverlayRenderer.h"
#include "Shader.h"

#include <glm/glm.hpp>
#include <string>
#include <vector>

// Layer 1: Independent Color Grade & Stylization Filter (applied POST-COMPOSITE above Makeup & 3D Props!)
enum class ColorFilterType : int {
    None = 0,
    SnowMilky = 1,      // Airy creamy-porcelain SNOW clarity
    StrawberryMilk = 2, // Viral K-beauty creamy pink-peach milk pastel
    VintageFilm = 3,    // Warm Kodak Gold 35mm film grade (grain is now independent!)
    SoftProMist = 4,    // Dreamy Tiffen Pro-Mist pastel halation
    SakuraDream = 5,    // Japanese cherry-blossom rose-lilac airy halo
    FujiClassic = 6,    // Fujifilm Classic Chrome (teal-emerald shadows + creamy skin)
    CoolEditorial = 7,  // Crisp cool desaturated editorial tone
    CyberNeon = 8,      // Cyberpunk neon RGB split + wink glitch
    ComicInk = 9,       // Bold vibrant cel-shaded comic ink
    MangaTone = 10,     // Pastel shojo manga ink + Ben-Day halftone screentone shadows
    PopArtComic = 11,   // Vibrant Spider-Verse / Pop Art color-pop comic with halftone dots
    AnimePainterly = 12,// Soft Studio Ghibli / Shinkai pastel watercolor cel-shading & warm ink
    NeonSketch = 13     // Glowing magenta/cyan electric sketch outlines on stylized dark velvet
};

// Layer 2: Independent 3D Face-Mesh Makeup Style (presets + fully personalized Custom color mode!)
enum class MakeupStyle : int {
    None = 0,             // Bare face (individual sliders still work standalone!)
    AnimeDoll = 1,        // Douyin/Anime Doll: joined wing, inner/lower liner, manga lashes, rosy blush, nose blush, freckles & berry lips
    SnowNatural = 2,      // SNOW rose-mauve airbrushed eyeshadow, cheek mist & MLBB lip
    SnowIdol = 3,         // SNOW Ultra-Skin Clear + wet pearl lid shimmer & lashes
    CoquettePink = 4,     // Balletcore baby-pink cheek flush, petal-rose lips & champagne aegyo-sal
    Y2KFrost = 5,         // Icy lavender-pearl lid shimmer, cool mauve blush & frosted berry lips
    GothGlam = 6,         // Smoky plum eyes + bold siren cat-eye + velvet wine ombré lips
    VintageSunkissed = 7, // Warm terracotta cheek/nose blush + sun freckles + MLBB lip
    PeachDaily = 8,       // Soft warm peach-coral everyday streaming look
    Custom = 9            // Personalized mode: full custom RGB color pickers for every makeup zone!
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

// Flexible Eyeliner Shape Presets (freely combinable with Wing Size, Angle & Thickness sliders!)
enum class EyelinerShape : int {
    CatWing = 0,   // Classic sharp upturned joined cat-eye wing
    Puppy = 1,     // K-beauty cute rounded downward/straight innocent puppy liner
    FoxSiren = 2,  // Sleek elongated lifted siren wing + sharp inner-corner fox accent
    Tightline = 3, // Natural slim lash-root tightline with tiny soft outer taper
    Graphic = 4    // Bold dramatic thick editorial wing
};

struct FilterParams {
    // Modular 4-Layer Studio State (100% composable!)
    ColorFilterType colorFilter = ColorFilterType::SnowMilky;
    float filterStrength = 0.72f;
    float filmGrain = 0.00f;             // Standalone Film Grain overlay (works with ANY filter, including None!)

    MakeupStyle makeupStyle = MakeupStyle::AnimeDoll;
    float makeupBlush = 0.62f;           // High Igari / rosy cheek blush
    float makeupNoseBlush = 0.55f;       // Separate cute rosy nose-tip & bridge blush
    float makeupLip = 0.68f;             // Berry-rose gradient lip tint
    float makeupLipGloss = 0.00f;        // OFF by default (subtle satin sheen only if manually raised!)
    float makeupEyeshadow = 0.44f;       // Soft upper & outer-corner eyeshadow wash
    float makeupShimmer = 0.46f;         // Under-eye aegyo-sal cushion + lid/inner-corner glow
    float makeupLiner = 0.88f;           // Complete joined winged eyeliner opacity
    EyelinerShape eyelinerShape = EyelinerShape::CatWing; // Flexible eyeliner shape style
    float makeupWing = 0.78f;            // Wing length & outer flare (0.00 = tightline, 0.78 = anime wing, 1.40 = bold siren)
    float makeupWingAngle = 0.42f;       // Wing tilt (-0.60 = downward puppy, 0.00 = straight, +1.00 = high upturned siren)
    float makeupLinerThick = 0.92f;      // Eyeliner band & wing thickness (0.35 = ultra-slim, 1.60 = bold editorial)
    float makeupInnerLowerLiner = 0.00f; // Optional smoky outer-lower shadow only (OFF by default; no inner-corner hook!)
    float makeupLashes = 0.92f;          // True 3D D-curled refined anime triangle upper lashes (up to 1.50!)
    float makeupLowerLashes = 0.00f;     // Optional 3D dainty anime lower lashes (OFF by default on all filters!)
    float makeupFreckles = 0.68f;        // Skin-adaptive warm cinnamon-brown freckles (never black!)

    // Personalized Custom Makeup Colors (used when makeupStyle == MakeupStyle::Custom!)
    glm::vec3 customLipColor{0.90f, 0.28f, 0.46f};
    glm::vec3 customShadowColor{0.88f, 0.48f, 0.60f};
    glm::vec3 customAegyoColor{1.00f, 0.93f, 0.90f};
    glm::vec3 customBlushColor{0.96f, 0.46f, 0.56f};
    glm::vec3 customLinerColor{0.06f, 0.045f, 0.055f};
    glm::vec3 customFreckleColor{0.76f, 0.50f, 0.36f};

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
