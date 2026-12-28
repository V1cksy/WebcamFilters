#include "GLLoader.h"
#include "CameraCapture.h"
#include "FaceTracker.h"
#include "FilterEngine.h"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

enum class StudioTab : int {
    Filter = 0,
    Makeup = 1,
    Props = 2,
    Beauty = 3
};

void GlfwErrorCallback(int error, const char* description) {
    std::cerr << "[GLFW Error " << error << "] " << description << "\n";
}

// Clean modern dark-obsidian desktop studio theme (soft rose-indigo accent, spacious padding)
void ApplyModernStudioTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding    = 10.0f;
    s.ChildRounding     = 10.0f;
    s.FrameRounding     = 7.0f;
    s.GrabRounding      = 7.0f;
    s.PopupRounding     = 8.0f;
    s.ScrollbarRounding = 8.0f;
    s.ScrollbarSize     = 8.0f;
    s.FramePadding      = ImVec2(10.0f, 6.0f);
    s.ItemSpacing       = ImVec2(8.0f, 7.0f);
    s.WindowBorderSize  = 0.0f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg]         = ImVec4(0.067f, 0.071f, 0.090f, 1.00f);
    c[ImGuiCol_ChildBg]          = ImVec4(0.082f, 0.086f, 0.110f, 1.00f);
    c[ImGuiCol_PopupBg]          = ImVec4(0.095f, 0.100f, 0.130f, 0.98f);
    c[ImGuiCol_FrameBg]          = ImVec4(0.135f, 0.142f, 0.180f, 1.00f);
    c[ImGuiCol_FrameBgHovered]   = ImVec4(0.180f, 0.190f, 0.240f, 1.00f);
    c[ImGuiCol_FrameBgActive]    = ImVec4(0.220f, 0.232f, 0.295f, 1.00f);
    c[ImGuiCol_Button]           = ImVec4(0.140f, 0.148f, 0.188f, 1.00f);
    c[ImGuiCol_ButtonHovered]    = ImVec4(0.200f, 0.212f, 0.270f, 1.00f);
    c[ImGuiCol_ButtonActive]     = ImVec4(0.250f, 0.265f, 0.335f, 1.00f);
    c[ImGuiCol_SliderGrab]       = ImVec4(0.95f, 0.44f, 0.62f, 1.00f); // Modern studio rose accent
    c[ImGuiCol_SliderGrabActive] = ImVec4(1.00f, 0.56f, 0.72f, 1.00f);
    c[ImGuiCol_CheckMark]        = ImVec4(0.95f, 0.44f, 0.62f, 1.00f);
    c[ImGuiCol_Header]           = ImVec4(0.200f, 0.215f, 0.280f, 1.00f);
    c[ImGuiCol_HeaderHovered]    = ImVec4(0.260f, 0.278f, 0.360f, 1.00f);
    c[ImGuiCol_Separator]        = ImVec4(0.190f, 0.202f, 0.260f, 0.65f);
    c[ImGuiCol_Text]             = ImVec4(0.94f, 0.95f, 0.98f, 1.00f);
    c[ImGuiCol_TextDisabled]     = ImVec4(0.55f, 0.58f, 0.68f, 1.00f);
}

std::string BuildSnapshotFilename() {
    std::filesystem::create_directories("captures");
    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &now);
#else
    localtime_r(&now, &tmBuf);
#endif
    std::ostringstream oss;
    oss << "captures/lumina_" << std::put_time(&tmBuf, "%Y%m%d_%H%M%S") << ".png";
    return oss.str();
}

std::filesystem::path ResolveAssetDir(const char* argv0, const std::string& folder, const std::string& probeFile) {
    std::filesystem::path local(folder);
    if (std::filesystem::exists(local / probeFile)) return local;
    if (argv0 && *argv0) {
        std::filesystem::path besideExe = std::filesystem::path(argv0).parent_path() / folder;
        if (std::filesystem::exists(besideExe / probeFile)) return besideExe;
    }
    return local;
}

const char* ColorFilterName(ColorFilterType t) {
    switch (t) {
        case ColorFilterType::SnowMilky:      return "SNOW Milky";
        case ColorFilterType::StrawberryMilk: return "Berry Milk";
        case ColorFilterType::VintageFilm:    return "Vintage 35mm";
        case ColorFilterType::SoftProMist:    return "Soft Pro-Mist";
        case ColorFilterType::SakuraDream:    return "Sakura Dream";
        case ColorFilterType::FujiClassic:    return "Fuji Classic";
        case ColorFilterType::CoolEditorial:  return "Cool Editorial";
        case ColorFilterType::CyberNeon:      return "Cyber Neon";
        case ColorFilterType::ComicInk:       return "Comic Ink";
        case ColorFilterType::MangaTone:      return "Manga Tone";
        case ColorFilterType::PopArtComic:    return "Pop Art";
        case ColorFilterType::AnimePainterly: return "Anime Paint";
        case ColorFilterType::NeonSketch:     return "Neon Sketch";
        default:                              return "None";
    }
}

const char* MakeupStyleName(MakeupStyle t) {
    switch (t) {
        case MakeupStyle::AnimeDoll:        return "Anime Doll";
        case MakeupStyle::SnowNatural:      return "SNOW Natural";
        case MakeupStyle::SnowIdol:         return "SNOW Idol";
        case MakeupStyle::CoquettePink:     return "Coquette";
        case MakeupStyle::Y2KFrost:         return "Y2K Frost";
        case MakeupStyle::GothGlam:         return "Goth Glam";
        case MakeupStyle::VintageSunkissed: return "Sunkissed";
        case MakeupStyle::PeachDaily:       return "Peach Daily";
        case MakeupStyle::Custom:           return "Custom";
        default:                            return "Bare Face";
    }
}

const char* AccessoryName(AccessoryType t) {
    switch (t) {
        case AccessoryType::NoseBandAid:     return "3D Band-Aid";
        case AccessoryType::HeartGlasses3D:  return "Heart Glasses";
        case AccessoryType::HeartCrown:      return "Heart Crown";
        case AccessoryType::SoftKitty3D:     return "Soft Kitty 3D";
        case AccessoryType::TeddyBear:       return "Teddy Bear";
        case AccessoryType::StrawberryBunny: return "Berry Bunny";
        case AccessoryType::GoldenPuppy:     return "Golden Puppy";
        case AccessoryType::FluffyNeko:      return "Fluffy Neko";
        case AccessoryType::ButterflyFairy:  return "Butterfly";
        case AccessoryType::StarFreckles:    return "Star Freckles";
        case AccessoryType::CyberVisor:      return "Cyber Visor";
        case AccessoryType::CyberCircuits:   return "Circuits 3D";
        case AccessoryType::DevilFire:       return "Devil & Fire";
        case AccessoryType::AngelHalo:       return "Angel Halo";
        default:                             return "None";
    }
}

const char* WarpName(WarpType t) {
    switch (t) {
        case WarpType::AnimeEyes: return "Anime Eyes";
        case WarpType::BigHead:   return "Big Head";
        case WarpType::TinyFace:  return "Tiny Face";
        case WarpType::Swirl:     return "Swirl";
        case WarpType::Mirror:    return "Mirror";
        default:                  return "None";
    }
}

void DrawExpressionMeterRow(ImDrawList* dl, ImVec2 pos, float width, const char* label,
                            float value, ImU32 fillCol, bool triggered) {
    float v = std::clamp(value, 0.0f, 1.0f);
    ImU32 labelCol = triggered ? IM_COL32(255, 255, 255, 255) : IM_COL32(198, 206, 224, 220);
    dl->AddText(pos, labelCol, label);

    char pctBuf[16];
    std::snprintf(pctBuf, sizeof(pctBuf), "%3d%%", static_cast<int>(std::lround(v * 100.0f)));
    ImVec2 pctSz = ImGui::CalcTextSize(pctBuf);
    dl->AddText(ImVec2(pos.x + width - pctSz.x, pos.y), labelCol, pctBuf);

    float barY = pos.y + 15.0f;
    float barH = 7.0f;
    ImVec2 bMin(pos.x, barY);
    ImVec2 bMax(pos.x + width, barY + barH);
    dl->AddRectFilled(bMin, bMax, IM_COL32(34, 38, 52, 220), 3.5f);

    if (v > 0.01f) {
        float fillW = std::max(barH, width * v);
        dl->AddRectFilled(bMin, ImVec2(pos.x + fillW, barY + barH), fillCol, 3.5f);
    }
}

// Reusable sleek modern selectable card with color swatch or RGBA studio sticker thumbnail
bool DrawStudioCard(const char* id, const char* title, const char* subtitle,
                    bool selected, ImU32 swatchTop, ImU32 swatchBot,
                    GLuint stickerTex = 0, float stickerAspect = 1.0f,
                    float cardW = 152.0f, float cardH = 56.0f) {
    ImGui::PushID(id);
    ImVec2 pos = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton("##tile", ImVec2(cardW, cardH));
    bool hovered = ImGui::IsItemHovered();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 pMax(pos.x + cardW, pos.y + cardH);

    ImU32 bgCol = selected ? IM_COL32(42, 34, 52, 255)
                           : (hovered ? IM_COL32(32, 35, 48, 255) : IM_COL32(23, 25, 35, 255));
    dl->AddRectFilled(pos, pMax, bgCol, 10.0f);

    if (selected) {
        dl->AddRect(pos, pMax, IM_COL32(244, 112, 160, 255), 10.0f, 0, 2.0f);
    } else if (hovered) {
        dl->AddRect(pos, pMax, IM_COL32(78, 86, 114, 210), 10.0f, 0, 1.2f);
    }

    // Left circular swatch / sticker icon
    ImVec2 iconC(pos.x + 26.0f, pos.y + cardH * 0.5f);
    float r = 17.0f;
    dl->AddCircleFilled(iconC, r, swatchBot, 28);
    dl->AddCircleFilled(ImVec2(iconC.x, iconC.y - 2.0f), r * 0.86f, swatchTop, 28);

    if (stickerTex != 0) {
        float maxD = r * 1.52f;
        float sw = (stickerAspect >= 1.0f) ? maxD : (maxD * stickerAspect);
        float sh = (stickerAspect >= 1.0f) ? (maxD / stickerAspect) : maxD;
        dl->AddImage((ImTextureID)(intptr_t)stickerTex,
                     ImVec2(iconC.x - sw * 0.5f, iconC.y - sh * 0.5f),
                     ImVec2(iconC.x + sw * 0.5f, iconC.y + sh * 0.5f));
    } else if (selected) {
        dl->AddCircle(iconC, r + 1.5f, IM_COL32(255, 160, 198, 220), 28, 1.5f);
    }

    // Crisp Title + Subtitle
    float textX = pos.x + 50.0f;
    dl->AddText(ImVec2(textX, pos.y + 11.0f),
                selected ? IM_COL32(255, 218, 232, 255) : IM_COL32(236, 240, 250, 255),
                title);
    dl->AddText(ImVec2(textX, pos.y + 29.0f),
                IM_COL32(138, 146, 172, 230),
                subtitle);

    ImGui::PopID();
    return clicked;
}

} // namespace

int main(int argc, char** argv) {
    glfwSetErrorCallback(GlfwErrorCallback);
    if (!glfwInit()) {
        std::cerr << "[LuminaAR] Failed to initialize GLFW.\n";
        return 1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif

    GLFWwindow* window = glfwCreateWindow(1440, 860, "LuminaAR Studio", nullptr, nullptr);
    if (!window) {
        std::cerr << "[LuminaAR] Failed to create OpenGL window.\n";
        glfwTerminate();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    if (!gl::LoadFunctions()) {
        std::cerr << "[LuminaAR] Failed to load OpenGL 3.3 functions.\n";
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ApplyModernStudioTheme();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    const char* exePath = (argc > 0) ? argv[0] : "";
    std::filesystem::path shaderDir = ResolveAssetDir(exePath, "shaders", "facemesh_uv.frag");
    std::filesystem::path assetsDir = ResolveAssetDir(exePath, "assets", "makeup_uv_atlas.png");
    std::filesystem::path modelsDir = ResolveAssetDir(exePath, "models", "face_landmarker_Nx3x256x256.onnx");
    if (!std::filesystem::exists(modelsDir / "face_landmarker_Nx3x256x256.onnx")) {
        modelsDir = ResolveAssetDir(exePath, "models", "face_mesh_Nx3x192x192.onnx");
    }

    FilterEngine engine;
    if (!engine.Init(shaderDir.string(), assetsDir.string())) {
        std::cerr << "[LuminaAR] Failed loading shaders/assets.\n";
        return 1;
    }

    FaceTracker tracker;
    std::filesystem::path landmarkerPath = modelsDir / "face_landmarker_Nx3x256x256.onnx";
    std::filesystem::path turboPath      = modelsDir / "face_mesh_Nx3x192x192.onnx";
    std::filesystem::path occlusionPath  = modelsDir / "selfie_multiclass_256x256.onnx";
    std::filesystem::path irisPath       = modelsDir / "iris_landmark.onnx";
    if (!std::filesystem::exists(landmarkerPath)) landmarkerPath = turboPath;

    bool aiReady = tracker.Init(
        (modelsDir / "face_detection_short_range.onnx").string(),
        landmarkerPath.string(),
        occlusionPath.string(),
        turboPath.string(),
        irisPath.string());

    std::vector<CameraDeviceInfo> devices = CameraCapture::ListDevices();
    CameraCapture camera;
    int selectedCamIndex = 0;
    camera.Start(selectedCamIndex, 1920, 1080, 30);

    FilterParams params;
    FrameRGB latestFrame;
    TrackedFrame syncedFrame;
    FaceTrackingResult activeFace;
    std::vector<uint8_t> occlusionMaskRGB;
    int occMaskW = 0, occMaskH = 0;

    bool zeroSlipSync = true;
    bool turboTracker = false;
    bool showExpressionsHUD = true;
    StudioTab activeTab = StudioTab::Makeup;

    std::string toastMessage;
    float toastTimer = 0.0f;
    float shutterFlash = 0.0f;

    const ImVec4 accentRose(0.95f, 0.44f, 0.62f, 1.0f);
    const ImVec4 accentMint(0.32f, 0.92f, 0.62f, 1.0f);

    double prevTimeSec = glfwGetTime();

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        double nowSec = glfwGetTime();
        float dtSec = static_cast<float>(std::clamp(nowSec - prevTimeSec, 0.001, 0.1));
        prevTimeSec = nowSec;

        if (toastTimer > 0.0f) toastTimer = std::max(0.0f, toastTimer - dtSec);
        if (shutterFlash > 0.0f) shutterFlash = std::max(0.0f, shutterFlash - dtSec * 3.5f);

        if (camera.GetLatestFrameRGB(latestFrame)) {
            if (aiReady) {
                tracker.SubmitFrame(latestFrame);
                if (!zeroSlipSync) engine.UploadFrameRGB(latestFrame);
            } else {
                engine.UploadFrameRGB(latestFrame);
            }
        }

        if (aiReady) {
            tracker.SetOcclusionEnabled(params.enableOcclusionMask);
            tracker.SetTurboMode(turboTracker);
            if (tracker.ConsumeOcclusionMask(occlusionMaskRGB, occMaskW, occMaskH)) {
                engine.UploadOcclusionMaskRGB(occlusionMaskRGB, occMaskW, occMaskH);
            }
        }

        if (aiReady && zeroSlipSync) {
            if (tracker.ConsumeTrackedFrame(syncedFrame)) {
                engine.UploadFrameRGB(syncedFrame.frame);
                activeFace = syncedFrame.face;
            }
        } else {
            activeFace = tracker.GetLatestResult();
        }

        const FaceTrackingResult& face = activeFace;
        engine.RenderToFBO(params, face, static_cast<float>(nowSec), dtSec);

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        int winW = 0, winH = 0;
        glfwGetFramebufferSize(window, &winW, &winH);
        const float fw = static_cast<float>(winW);
        const float fh = static_cast<float>(winH);

        const float topBarH  = 46.0f;
        const float sideW    = std::clamp(fw * 0.27f, 336.0f, 384.0f);
        const float stageW   = std::max(320.0f, fw - sideW);
        const float stageH   = std::max(240.0f, fh - topBarH);

        // =====================================================================
        // 1. MINIMAL MODERN STUDIO TOP HEADER
        // =====================================================================
        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(fw, topBarH), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 9.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.055f, 0.058f, 0.075f, 1.0f));
        ImGui::Begin("##StudioTopBar", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse);

        // Clean modern brand pill
        ImGui::PushStyleColor(ImGuiCol_Button, accentRose);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, accentRose);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, accentRose);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.06f, 0.05f, 0.08f, 1.0f));
        ImGui::Button("LUMINA STUDIO", ImVec2(0, 27.0f));
        ImGui::PopStyleColor(4);

        ImGui::SameLine(0, 14.0f);
        ImGuiIO& io = ImGui::GetIO();
        ImDrawList* topDL = ImGui::GetWindowDrawList();
        ImVec2 dotPos = ImGui::GetCursorScreenPos();
        if (!aiReady) {
            topDL->AddCircleFilled(ImVec2(dotPos.x + 5.0f, dotPos.y + 13.0f), 4.5f, IM_COL32(255, 95, 80, 255));
            ImGui::Dummy(ImVec2(12.0f, 1.0f));
            ImGui::SameLine(0, 4.0f);
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "Models Missing");
        } else if (face.detected) {
            topDL->AddCircleFilled(ImVec2(dotPos.x + 5.0f, dotPos.y + 13.0f), 4.5f, IM_COL32(72, 236, 152, 255));
            ImGui::Dummy(ImVec2(12.0f, 1.0f));
            ImGui::SameLine(0, 4.0f);
            ImGui::TextColored(accentMint, "LOCKED");
        } else {
            topDL->AddCircleFilled(ImVec2(dotPos.x + 5.0f, dotPos.y + 13.0f), 4.5f, IM_COL32(255, 196, 68, 255));
            ImGui::Dummy(ImVec2(12.0f, 1.0f));
            ImGui::SameLine(0, 4.0f);
            ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.25f, 1.0f), "SEARCHING");
        }
        ImGui::SameLine(0, 12.0f);
        ImGui::TextDisabled("%dx%d  |  %.0f FPS  |  AI %.1f ms",
                            camera.GetWidth(), camera.GetHeight(), io.Framerate, face.inferenceMs);

        // Right-aligned camera & quick toggles
        float rightControlsW = 685.0f;
        ImGui::SameLine(std::max(420.0f, fw - rightControlsW));

        if (!devices.empty()) {
            const char* camName = (selectedCamIndex >= 0 && selectedCamIndex < static_cast<int>(devices.size()))
                                      ? devices[selectedCamIndex].name.c_str()
                                      : "Camera";
            ImGui::SetNextItemWidth(168.0f);
            if (ImGui::BeginCombo("##CamDrop", camName)) {
                for (int i = 0; i < static_cast<int>(devices.size()); ++i) {
                    bool isSel = (selectedCamIndex == i);
                    if (ImGui::Selectable(devices[i].name.c_str(), isSel)) {
                        selectedCamIndex = i;
                        camera.Start(selectedCamIndex, 1920, 1080, 30);
                        toastMessage = "Camera: " + devices[i].name;
                        toastTimer = 2.5f;
                    }
                    if (isSel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine(0, 8.0f);
        }

        auto toggleBtn = [&](const char* label, bool& flag, ImVec4 activeCol) {
            if (flag) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(activeCol.x * 0.28f, activeCol.y * 0.28f, activeCol.z * 0.32f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, activeCol);
            }
            if (ImGui::Button(label, ImVec2(0, 27.0f))) flag = !flag;
            if (flag) ImGui::PopStyleColor(2);
            ImGui::SameLine(0, 6.0f);
        };

        if (tracker.HasTurboModel()) {
            toggleBtn(turboTracker ? "Turbo 3ms" : "HD 10ms", turboTracker, accentMint);
        }
        toggleBtn("Mirror", params.mirrorHorizontal, accentRose);
        toggleBtn("Occlusion", params.enableOcclusionMask, accentRose);
        toggleBtn("Zero-Slip", zeroSlipSync, accentRose);
        toggleBtn("Mesh", params.showFaceMesh, accentRose);
        toggleBtn("Expressions", showExpressionsHUD, accentRose);

        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        // =====================================================================
        // 2. LEFT MAIN STAGE: UNOBSTRUCTED 16:9 HD CAMERA PREVIEW
        // =====================================================================
        ImGui::SetNextWindowPos(ImVec2(0, topBarH), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(stageW, stageH), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.042f, 0.045f, 0.058f, 1.0f));
        ImGui::Begin("##MainStage", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

        float pad = 16.0f;
        float availW = stageW - pad * 2.0f;
        float availH = stageH - pad * 2.0f - 54.0f; // Reserve clean breathing room for bottom capsule
        float texW = static_cast<float>(engine.GetWidth() > 0 ? engine.GetWidth() : 1920);
        float texH = static_cast<float>(engine.GetHeight() > 0 ? engine.GetHeight() : 1080);
        float aspect = texW / texH;

        float drawW = availW;
        float drawH = drawW / aspect;
        if (drawH > availH) {
            drawH = availH;
            drawW = drawH * aspect;
        }

        ImVec2 imgPos((stageW - drawW) * 0.5f, topBarH + pad + (availH - drawH) * 0.5f);
        ImDrawList* bgDL = ImGui::GetWindowDrawList();

        bgDL->AddRectFilled(ImVec2(imgPos.x - 1.5f, imgPos.y - 1.5f),
                            ImVec2(imgPos.x + drawW + 1.5f, imgPos.y + drawH + 1.5f),
                            IM_COL32(48, 52, 70, 220), 10.0f);

        ImGui::SetCursorScreenPos(imgPos);
        ImGui::Image((ImTextureID)(intptr_t)engine.GetOutputTexture(),
                     ImVec2(drawW, drawH), ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));

        if (ImGui::IsItemHovered() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            ImVec2 mouse = ImGui::GetMousePos();
            params.focusPoint.x = std::clamp((mouse.x - imgPos.x) / drawW, 0.0f, 1.0f);
            params.focusPoint.y = std::clamp((mouse.y - imgPos.y) / drawH, 0.0f, 1.0f);
        }

        if (shutterFlash > 0.01f) {
            bgDL->AddRectFilled(imgPos, ImVec2(imgPos.x + drawW, imgPos.y + drawH),
                                IM_COL32(255, 255, 255, static_cast<int>(shutterFlash * 155.0f)));
        }

        if (toastTimer > 0.0f && !toastMessage.empty()) {
            ImVec2 tSz = ImGui::CalcTextSize(toastMessage.c_str());
            ImVec2 pMin(stageW * 0.5f - tSz.x * 0.5f - 16.0f, topBarH + 20.0f);
            ImVec2 pMax(stageW * 0.5f + tSz.x * 0.5f + 16.0f, topBarH + 46.0f);
            bgDL->AddRectFilled(pMin, pMax, IM_COL32(18, 20, 30, 232), 13.0f);
            bgDL->AddRect(pMin, pMax, IM_COL32(244, 112, 160, 190), 13.0f, 0, 1.3f);
            bgDL->AddText(ImVec2(stageW * 0.5f - tSz.x * 0.5f, pMin.y + 6.0f), IM_COL32(255, 255, 255, 255), toastMessage.c_str());
        }

        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        // --- Optional Compact LIVE EXPRESSIONS HUD (Top-Right of Stage) ---
        if (showExpressionsHUD && aiReady) {
            const float hudW = 226.0f;
            const float hudH = 216.0f;
            ImGui::SetNextWindowPos(ImVec2(stageW - hudW - 18.0f, topBarH + 18.0f), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(hudW, hudH), ImGuiCond_Always);
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.055f, 0.060f, 0.085f, 0.78f));
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.24f, 0.27f, 0.38f, 0.65f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(11.0f, 9.0f));
            ImGui::Begin("##ExpressionsHUD", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse);

            ImGui::TextColored(accentRose, "EXPRESSIONS");
            ImGui::SameLine(hudW - 56.0f);
            ImGui::TextDisabled(face.detected ? "LIVE" : "IDLE");

            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 p = ImGui::GetCursorScreenPos();
            float barW = hudW - 22.0f;

            DrawExpressionMeterRow(dl, ImVec2(p.x, p.y + 2.0f),   barW, "Mouth Open",
                                   face.mouthOpen,      IM_COL32(244, 112, 160, 255), face.isMouthOpen);
            DrawExpressionMeterRow(dl, ImVec2(p.x, p.y + 32.0f),  barW, "Smile",
                                   face.smile,          IM_COL32(255, 206, 86, 255),  face.isSmiling);
            DrawExpressionMeterRow(dl, ImVec2(p.x, p.y + 62.0f),  barW, "Eyebrows",
                                   face.eyebrowRaise,   IM_COL32(178, 138, 255, 255), face.isBrowRaised);
            DrawExpressionMeterRow(dl, ImVec2(p.x, p.y + 92.0f),  barW, "Left Wink",
                                   face.leftEyeClosed,  IM_COL32(64, 214, 255, 255),  face.isLeftWink);
            DrawExpressionMeterRow(dl, ImVec2(p.x, p.y + 122.0f), barW, "Right Wink",
                                   face.rightEyeClosed, IM_COL32(110, 174, 255, 255), face.isRightWink);

            float chipY = p.y + 156.0f;
            float chipW = (barW - 12.0f) * 0.25f;
            struct Chip { const char* txt; bool on; ImU32 col; };
            Chip chips[4] = {
                {"MOUTH", face.detected && face.isMouthOpen,                       IM_COL32(244, 112, 160, 255)},
                {"SMILE", face.detected && face.isSmiling,                         IM_COL32(255, 204, 78, 255)},
                {"WINK",  face.detected && (face.isLeftWink || face.isRightWink),  IM_COL32(64, 214, 255, 255)},
                {"BROWS", face.detected && face.isBrowRaised,                      IM_COL32(178, 138, 255, 255)},
            };
            for (int i = 0; i < 4; ++i) {
                ImVec2 cMin(p.x + i * (chipW + 4.0f), chipY);
                ImVec2 cMax(cMin.x + chipW, chipY + 21.0f);
                dl->AddRectFilled(cMin, cMax, chips[i].on ? chips[i].col : IM_COL32(30, 34, 48, 220), 6.0f);
                ImVec2 ts = ImGui::CalcTextSize(chips[i].txt);
                ImU32 tc = chips[i].on ? IM_COL32(15, 16, 22, 255) : IM_COL32(128, 136, 158, 200);
                dl->AddText(ImVec2(cMin.x + (chipW - ts.x) * 0.5f, cMin.y + 4.0f), tc, chips[i].txt);
            }

            ImGui::End();
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
        }

        // --- Bottom Active Layers Capsule & Capture Bar (Cleanly below 16:9 viewport) ---
        {
            const float barW = std::min(stageW - 32.0f, 760.0f);
            const float barH = 44.0f;
            ImGui::SetNextWindowPos(ImVec2((stageW - barW) * 0.5f, fh - barH - 12.0f), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(barW, barH), ImGuiCond_Always);
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.082f, 0.088f, 0.115f, 0.94f));
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.24f, 0.27f, 0.36f, 0.70f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 22.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 8.0f));
            ImGui::Begin("##ActiveLayersBar", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse);

            bool anyActive = false;
            auto layerChip = [&](const char* prefix, const char* name, ImVec4 col, auto onClear) {
                anyActive = true;
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(col.x * 0.24f, col.y * 0.24f, col.z * 0.28f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(col.x * 0.36f, col.y * 0.36f, col.z * 0.42f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, col);
                std::string txt = std::string(prefix) + ": " + name + "  x";
                if (ImGui::Button(txt.c_str(), ImVec2(0, 28.0f))) onClear();
                ImGui::PopStyleColor(3);
                ImGui::SameLine(0, 6.0f);
            };

            if (params.colorFilter != ColorFilterType::None) {
                layerChip("Filter", ColorFilterName(params.colorFilter), ImVec4(0.98f, 0.76f, 0.48f, 1.0f),
                          [&]() { params.colorFilter = ColorFilterType::None; });
            }
            if (params.filmGrain > 0.01f) {
                layerChip("Grain", "35mm", ImVec4(0.84f, 0.82f, 0.76f, 1.0f),
                          [&]() { params.filmGrain = 0.0f; });
            }
            if (params.makeupStyle != MakeupStyle::None) {
                layerChip("Makeup", MakeupStyleName(params.makeupStyle), ImVec4(1.0f, 0.62f, 0.78f, 1.0f),
                          [&]() {
                              params.makeupStyle = MakeupStyle::None;
                              params.makeupBlush = 0.0f; params.makeupNoseBlush = 0.0f;
                              params.makeupLip = 0.0f;   params.makeupLipGloss = 0.0f;
                              params.makeupEyeshadow = 0.0f; params.makeupShimmer = 0.0f;
                              params.makeupLiner = 0.0f; params.makeupInnerLowerLiner = 0.0f;
                              params.makeupLashes = 0.0f; params.makeupLowerLashes = 0.0f;
                              params.makeupFreckles = 0.0f;
                          });
            }
            if (params.accessory != AccessoryType::None) {
                layerChip("Prop", AccessoryName(params.accessory), ImVec4(0.56f, 0.86f, 1.0f, 1.0f),
                          [&]() { params.accessory = AccessoryType::None; });
            }
            if (params.warp != WarpType::None) {
                layerChip("Warp", WarpName(params.warp), ImVec4(0.76f, 0.68f, 1.0f, 1.0f),
                          [&]() { params.warp = WarpType::None; });
            }
            if (!anyActive) {
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f);
                ImGui::TextDisabled("Original Camera  -  Combine any Filter, Makeup, or 3D Prop on the right");
            }

            // Right side: Clear All + Snap Photo
            ImGui::SameLine(barW - 188.0f);
            if (ImGui::Button("Reset", ImVec2(66.0f, 28.0f))) {
                params.colorFilter = ColorFilterType::None;
                params.filmGrain   = 0.0f;
                params.makeupStyle = MakeupStyle::None;
                params.accessory   = AccessoryType::None;
                params.warp        = WarpType::None;
                params.makeupBlush = 0.0f; params.makeupNoseBlush = 0.0f;
                params.makeupLip = 0.0f;   params.makeupLipGloss = 0.0f;
                params.makeupEyeshadow = 0.0f; params.makeupShimmer = 0.0f;
                params.makeupLiner = 0.0f; params.makeupInnerLowerLiner = 0.0f;
                params.makeupLashes = 0.0f; params.makeupLowerLashes = 0.0f;
                params.makeupFreckles = 0.0f;
                params.beautyFaceSlim = 0.0f;
                params.beautyEyeScale = 0.0f;
                params.beautySkinSmooth = 0.0f;
            }
            ImGui::SameLine(0, 6.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, accentRose);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.56f, 0.72f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.85f, 0.36f, 0.54f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.06f, 0.05f, 0.08f, 1.0f));
            if (ImGui::Button("SNAP PHOTO", ImVec2(100.0f, 28.0f))) {
                std::string file = BuildSnapshotFilename();
                if (engine.SaveSnapshotPNG(file)) {
                    toastMessage = "Saved " + file;
                    toastTimer = 2.8f;
                    shutterFlash = 1.0f;
                } else {
                    toastMessage = "Failed saving snapshot.";
                    toastTimer = 2.5f;
                }
            }
            ImGui::PopStyleColor(4);

            ImGui::End();
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor(2);
        }

        // =====================================================================
        // 3. RIGHT STUDIO INSPECTOR DOCK (4 INDEPENDENT COMPOSABLE TABS!)
        // =====================================================================
        ImGui::SetNextWindowPos(ImVec2(stageW, topBarH), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(sideW, stageH), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 12.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.074f, 0.078f, 0.100f, 1.0f));
        ImGui::Begin("##StudioInspector", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

        // Clean 4-tab segmented pill bar
        const float tabW = (sideW - 28.0f - 18.0f) * 0.25f;
        struct TabDef { StudioTab tab; const char* label; };
        const TabDef tabs[4] = {
            {StudioTab::Filter, "Filter"},
            {StudioTab::Makeup, "Makeup"},
            {StudioTab::Props,  "3D Props"},
            {StudioTab::Beauty, "Beauty"},
        };
        for (int i = 0; i < 4; ++i) {
            bool active = (activeTab == tabs[i].tab);
            if (active) {
                ImGui::PushStyleColor(ImGuiCol_Button, accentRose);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, accentRose);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.06f, 0.05f, 0.08f, 1.0f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.125f, 0.132f, 0.172f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.175f, 0.185f, 0.238f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.82f, 0.85f, 0.92f, 1.0f));
            }
            if (ImGui::Button(tabs[i].label, ImVec2(tabW, 30.0f))) {
                activeTab = tabs[i].tab;
            }
            ImGui::PopStyleColor(3);
            if (i < 3) ImGui::SameLine(0, 6.0f);
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        const float innerW = sideW - 28.0f;
        const float colCardW = (innerW - 8.0f) * 0.5f;

        // ---------------------------------------------------------------------
        // TAB 1: COLOR FILTERS & STANDALONE FILM GRAIN (Applied ABOVE Makeup & Props!)
        // ---------------------------------------------------------------------
        if (activeTab == StudioTab::Filter) {
            ImGui::TextDisabled("FILTERS & ART STYLES (ABOVE MAKEUP)");
            ImGui::Spacing();

            ImGui::BeginChild("##FiltersScroll", ImVec2(0, std::max(210.0f, stageH - 226.0f)), false);
            struct FilterCard { ColorFilterType type; const char* title; const char* sub; ImU32 top; ImU32 bot; };
            const FilterCard cards[] = {
                {ColorFilterType::None,           "None",           "Raw HD",       IM_COL32(72, 78, 96, 255),   IM_COL32(42, 46, 60, 255)},
                {ColorFilterType::SnowMilky,      "SNOW Milky",     "Airy Glow",    IM_COL32(255, 228, 238, 255),IM_COL32(226, 178, 200, 255)},
                {ColorFilterType::StrawberryMilk, "Berry Milk",     "K-Pastel",     IM_COL32(255, 192, 214, 255),IM_COL32(236, 134, 172, 255)},
                {ColorFilterType::VintageFilm,    "Vintage 35mm",   "Warm Film",    IM_COL32(238, 170, 126, 255),IM_COL32(166, 92, 72, 255)},
                {ColorFilterType::SoftProMist,    "Soft Pro-Mist",  "Dreamy Halo",  IM_COL32(252, 214, 218, 255),IM_COL32(214, 152, 168, 255)},
                {ColorFilterType::SakuraDream,    "Sakura Dream",   "Rose Lilac",   IM_COL32(250, 196, 232, 255),IM_COL32(198, 138, 220, 255)},
                {ColorFilterType::FujiClassic,    "Fuji Classic",   "Teal Chrome",  IM_COL32(142, 208, 196, 255),IM_COL32(66, 126, 124, 255)},
                {ColorFilterType::CoolEditorial,  "Cool Editorial", "Crisp Moody",  IM_COL32(148, 164, 208, 255),IM_COL32(74, 86, 122, 255)},
                {ColorFilterType::ComicInk,       "Comic Ink",      "Cel Shade",    IM_COL32(246, 118, 122, 255),IM_COL32(138, 48, 86, 255)},
                {ColorFilterType::MangaTone,      "Manga Tone",     "Pastel Dots",  IM_COL32(255, 198, 218, 255),IM_COL32(158, 92, 140, 255)},
                {ColorFilterType::PopArtComic,    "Pop Art",        "Spider Comic", IM_COL32(255, 214, 64, 255), IM_COL32(214, 48, 126, 255)},
                {ColorFilterType::AnimePainterly, "Anime Paint",    "Soft Cel",     IM_COL32(168, 218, 255, 255),IM_COL32(228, 156, 198, 255)},
                {ColorFilterType::NeonSketch,     "Neon Sketch",    "Glow Lines",   IM_COL32(46, 234, 255, 255), IM_COL32(214, 38, 168, 255)},
                {ColorFilterType::CyberNeon,      "Cyber Neon",     "RGB Glitch",   IM_COL32(46, 214, 245, 255), IM_COL32(150, 38, 198, 255)},
            };

            const float fCardW = (ImGui::GetContentRegionAvail().x - 8.0f) * 0.5f;
            for (size_t i = 0; i < std::size(cards); ++i) {
                if (i % 2 == 1) ImGui::SameLine(0, 8.0f);
                if (DrawStudioCard(cards[i].title, cards[i].title, cards[i].sub,
                                   params.colorFilter == cards[i].type,
                                   cards[i].top, cards[i].bot, 0, 1.0f, fCardW, 52.0f)) {
                    params.colorFilter = cards[i].type;
                }
            }
            ImGui::EndChild();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextColored(accentRose, "FILTER & STANDALONE FILM GRAIN");
            ImGui::Spacing();
            ImGui::PushItemWidth(innerW - 98.0f);
            ImGui::SliderFloat("Strength",   &params.filterStrength, 0.0f, 1.2f, "%.2f");
            ImGui::SliderFloat("Film Grain", &params.filmGrain,      0.0f, 1.2f, "%.2f");
            ImGui::PopItemWidth();
            // Quick 1-click Film Grain buttons (layers independently over ANY filter!)
            const float gBtnW = (innerW - 18.0f) * 0.25f;
            struct GrainPreset { const char* lbl; float val; };
            const GrainPreset gp[4] = {{"Off", 0.0f}, {"Subtle", 0.35f}, {"35mm", 0.72f}, {"Heavy", 1.10f}};
            for (int i = 0; i < 4; ++i) {
                bool on = (std::fabs(params.filmGrain - gp[i].val) < 0.06f);
                if (on) {
                    ImGui::PushStyleColor(ImGuiCol_Button, accentRose);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.06f, 0.05f, 0.08f, 1.0f));
                }
                if (ImGui::Button(gp[i].lbl, ImVec2(gBtnW, 24.0f))) params.filmGrain = gp[i].val;
                if (on) ImGui::PopStyleColor(2);
                if (i < 3) ImGui::SameLine(0, 6.0f);
            }
        }
        // ---------------------------------------------------------------------
        // TAB 2: INDEPENDENT MAKEUP STUDIO (Presets + Personalized Custom Color Mode!)
        // ---------------------------------------------------------------------
        else if (activeTab == StudioTab::Makeup) {
            ImGui::TextDisabled("MAKEUP STYLES (OR CHOOSE CUSTOM COLORS)");
            ImGui::Spacing();

            // Compact scrollable preset grid (10 styles including Coquette, Y2K Frost & Personalized Custom!)
            ImGui::BeginChild("##MakeupPresetGrid", ImVec2(0, 168.0f), false);
            struct MakeupCard { MakeupStyle style; const char* title; const char* sub; ImU32 top; ImU32 bot; };
            const MakeupCard cards[] = {
                {MakeupStyle::AnimeDoll,        "Anime Doll",   "Wing + Manga", IM_COL32(255, 134, 178, 255),IM_COL32(196, 56, 110, 255)},
                {MakeupStyle::Custom,           "Custom",       "Pick Colors!", IM_COL32(255, 198, 92, 255), IM_COL32(192, 92, 246, 255)},
                {MakeupStyle::CoquettePink,     "Coquette",     "Ballet Pink",  IM_COL32(255, 184, 212, 255),IM_COL32(236, 120, 164, 255)},
                {MakeupStyle::Y2KFrost,         "Y2K Frost",    "Icy Lilac",    IM_COL32(196, 186, 255, 255),IM_COL32(138, 108, 214, 255)},
                {MakeupStyle::SnowNatural,      "SNOW Natural", "Rose-Mauve",   IM_COL32(252, 160, 184, 255),IM_COL32(204, 96, 134, 255)},
                {MakeupStyle::SnowIdol,         "SNOW Idol",    "Pearl Clear",  IM_COL32(188, 206, 255, 255),IM_COL32(214, 140, 238, 255)},
                {MakeupStyle::GothGlam,         "Goth Glam",    "Plum & Wine",  IM_COL32(106, 40, 86, 255),  IM_COL32(34, 16, 44, 255)},
                {MakeupStyle::VintageSunkissed, "Sunkissed",    "Warm Blush",   IM_COL32(240, 148, 126, 255),IM_COL32(182, 86, 74, 255)},
                {MakeupStyle::PeachDaily,       "Peach Daily",  "Soft Coral",   IM_COL32(255, 182, 154, 255),IM_COL32(226, 114, 102, 255)},
                {MakeupStyle::None,             "Bare Face",    "Zero All",     IM_COL32(72, 78, 96, 255),   IM_COL32(42, 46, 60, 255)},
            };

            const float mCardW = (ImGui::GetContentRegionAvail().x - 8.0f) * 0.5f;
            for (size_t i = 0; i < std::size(cards); ++i) {
                if (i % 2 == 1) ImGui::SameLine(0, 8.0f);
                if (DrawStudioCard(cards[i].title, cards[i].title, cards[i].sub,
                                   params.makeupStyle == cards[i].style,
                                   cards[i].top, cards[i].bot, 0, 1.0f, mCardW, 48.0f)) {
                    MakeupStyle prevStyle = params.makeupStyle;
                    params.makeupStyle = cards[i].style;
                    if (cards[i].style == MakeupStyle::None) {
                        params.makeupBlush = 0.0f; params.makeupNoseBlush = 0.0f;
                        params.makeupLip = 0.0f;   params.makeupLipGloss = 0.0f;
                        params.makeupEyeshadow = 0.0f; params.makeupShimmer = 0.0f;
                        params.makeupLiner = 0.0f; params.makeupInnerLowerLiner = 0.0f;
                        params.makeupLashes = 0.0f; params.makeupLowerLashes = 0.0f;
                        params.makeupFreckles = 0.0f;
                    } else if (cards[i].style == MakeupStyle::Custom) {
                        // Seed sensible visible sliders if user switched from Bare Face (lower lashes stay optional OFF!)
                        if (prevStyle == MakeupStyle::None) {
                            params.makeupBlush = 0.55f; params.makeupNoseBlush = 0.30f;
                            params.makeupLip = 0.62f;   params.makeupLipGloss = 0.00f;
                            params.makeupEyeshadow = 0.48f; params.makeupShimmer = 0.50f;
                            params.makeupLiner = 0.85f; params.makeupWing = 0.72f;
                            params.makeupInnerLowerLiner = 0.00f;
                            params.makeupLashes = 0.85f; params.makeupLowerLashes = 0.00f;
                            params.makeupFreckles = 0.45f;
                        }
                    } else if (cards[i].style == MakeupStyle::AnimeDoll) {
                        params.makeupBlush = 0.62f; params.makeupNoseBlush = 0.55f;
                        params.makeupLip = 0.68f;   params.makeupLipGloss = 0.00f;
                        params.makeupEyeshadow = 0.44f; params.makeupShimmer = 0.46f;
                        params.makeupLiner = 0.88f;
                        params.eyelinerShape = EyelinerShape::CatWing;
                        params.makeupWing = 0.78f; params.makeupWingAngle = 0.42f; params.makeupLinerThick = 0.92f;
                        params.makeupInnerLowerLiner = 0.00f;
                        params.makeupLashes = 0.92f; params.makeupLowerLashes = 0.00f;
                        params.makeupFreckles = 0.68f;
                        params.customLipColor = glm::vec3(0.92f, 0.28f, 0.46f);
                        params.customShadowColor = glm::vec3(0.92f, 0.52f, 0.62f);
                        params.customAegyoColor = glm::vec3(1.00f, 0.94f, 0.91f);
                        params.customBlushColor = glm::vec3(0.97f, 0.44f, 0.55f);
                        params.customLinerColor = glm::vec3(0.06f, 0.045f, 0.055f);
                    } else if (cards[i].style == MakeupStyle::CoquettePink) {
                        params.makeupBlush = 0.66f; params.makeupNoseBlush = 0.42f;
                        params.makeupLip = 0.58f;   params.makeupLipGloss = 0.00f;
                        params.makeupEyeshadow = 0.44f; params.makeupShimmer = 0.52f;
                        params.makeupLiner = 0.72f;
                        params.eyelinerShape = EyelinerShape::Puppy;
                        params.makeupWing = 0.64f; params.makeupWingAngle = -0.18f; params.makeupLinerThick = 0.80f;
                        params.makeupInnerLowerLiner = 0.00f;
                        params.makeupLashes = 0.84f; params.makeupLowerLashes = 0.00f;
                        params.makeupFreckles = 0.28f;
                        params.customLipColor = glm::vec3(0.98f, 0.54f, 0.68f);
                        params.customShadowColor = glm::vec3(0.98f, 0.66f, 0.76f);
                        params.customAegyoColor = glm::vec3(1.00f, 0.91f, 0.96f);
                        params.customBlushColor = glm::vec3(1.00f, 0.58f, 0.72f);
                        params.customLinerColor = glm::vec3(0.18f, 0.10f, 0.12f);
                    } else if (cards[i].style == MakeupStyle::Y2KFrost) {
                        params.makeupBlush = 0.46f; params.makeupNoseBlush = 0.15f;
                        params.makeupLip = 0.62f;   params.makeupLipGloss = 0.00f;
                        params.makeupEyeshadow = 0.58f; params.makeupShimmer = 0.78f;
                        params.makeupLiner = 0.86f;
                        params.eyelinerShape = EyelinerShape::FoxSiren;
                        params.makeupWing = 0.92f; params.makeupWingAngle = 0.68f; params.makeupLinerThick = 0.84f;
                        params.makeupInnerLowerLiner = 0.00f;
                        params.makeupLashes = 0.90f; params.makeupLowerLashes = 0.00f;
                        params.makeupFreckles = 0.00f;
                        params.customLipColor = glm::vec3(0.82f, 0.38f, 0.64f);
                        params.customShadowColor = glm::vec3(0.70f, 0.62f, 0.94f);
                        params.customAegyoColor = glm::vec3(0.84f, 0.88f, 1.00f);
                        params.customBlushColor = glm::vec3(0.90f, 0.48f, 0.70f);
                        params.customLinerColor = glm::vec3(0.05f, 0.04f, 0.07f);
                    } else if (cards[i].style == MakeupStyle::SnowNatural) {
                        params.makeupBlush = 0.42f; params.makeupNoseBlush = 0.15f;
                        params.makeupLip = 0.42f;   params.makeupLipGloss = 0.00f;
                        params.makeupEyeshadow = 0.28f; params.makeupShimmer = 0.28f;
                        params.makeupLiner = 0.48f;
                        params.eyelinerShape = EyelinerShape::Puppy;
                        params.makeupWing = 0.48f; params.makeupWingAngle = -0.22f; params.makeupLinerThick = 0.65f;
                        params.makeupInnerLowerLiner = 0.00f;
                        params.makeupLashes = 0.58f; params.makeupLowerLashes = 0.00f;
                        params.makeupFreckles = 0.00f;
                    } else if (cards[i].style == MakeupStyle::SnowIdol) {
                        params.makeupBlush = 0.40f; params.makeupNoseBlush = 0.22f;
                        params.makeupLip = 0.48f;   params.makeupLipGloss = 0.00f;
                        params.makeupEyeshadow = 0.34f; params.makeupShimmer = 0.72f;
                        params.makeupLiner = 0.64f;
                        params.eyelinerShape = EyelinerShape::CatWing;
                        params.makeupWing = 0.58f; params.makeupWingAngle = 0.26f; params.makeupLinerThick = 0.76f;
                        params.makeupInnerLowerLiner = 0.00f;
                        params.makeupLashes = 0.78f; params.makeupLowerLashes = 0.00f;
                        params.makeupFreckles = 0.00f;
                    } else if (cards[i].style == MakeupStyle::GothGlam) {
                        params.makeupBlush = 0.38f; params.makeupNoseBlush = 0.00f;
                        params.makeupLip = 0.76f;   params.makeupLipGloss = 0.00f;
                        params.makeupEyeshadow = 0.68f; params.makeupShimmer = 0.35f;
                        params.makeupLiner = 0.96f;
                        params.eyelinerShape = EyelinerShape::Graphic;
                        params.makeupWing = 1.05f; params.makeupWingAngle = 0.62f; params.makeupLinerThick = 1.18f;
                        params.makeupInnerLowerLiner = 0.00f;
                        params.makeupLashes = 1.05f; params.makeupLowerLashes = 0.00f;
                        params.makeupFreckles = 0.00f;
                        params.customLipColor = glm::vec3(0.54f, 0.14f, 0.24f);
                        params.customShadowColor = glm::vec3(0.42f, 0.24f, 0.40f);
                        params.customAegyoColor = glm::vec3(0.86f, 0.80f, 1.00f);
                        params.customBlushColor = glm::vec3(0.82f, 0.36f, 0.48f);
                        params.customLinerColor = glm::vec3(0.035f, 0.025f, 0.04f);
                    } else if (cards[i].style == MakeupStyle::VintageSunkissed) {
                        params.makeupBlush = 0.56f; params.makeupNoseBlush = 0.48f;
                        params.makeupLip = 0.44f;   params.makeupLipGloss = 0.00f;
                        params.makeupEyeshadow = 0.26f; params.makeupShimmer = 0.18f;
                        params.makeupLiner = 0.38f;
                        params.eyelinerShape = EyelinerShape::Tightline;
                        params.makeupWing = 0.35f; params.makeupWingAngle = 0.08f; params.makeupLinerThick = 0.60f;
                        params.makeupInnerLowerLiner = 0.00f;
                        params.makeupLashes = 0.52f; params.makeupLowerLashes = 0.00f;
                        params.makeupFreckles = 0.72f;
                    } else if (cards[i].style == MakeupStyle::PeachDaily) {
                        params.makeupBlush = 0.48f; params.makeupNoseBlush = 0.28f;
                        params.makeupLip = 0.46f;   params.makeupLipGloss = 0.00f;
                        params.makeupEyeshadow = 0.28f; params.makeupShimmer = 0.26f;
                        params.makeupLiner = 0.44f;
                        params.eyelinerShape = EyelinerShape::Puppy;
                        params.makeupWing = 0.45f; params.makeupWingAngle = -0.15f; params.makeupLinerThick = 0.68f;
                        params.makeupInnerLowerLiner = 0.00f;
                        params.makeupLashes = 0.58f; params.makeupLowerLashes = 0.00f;
                        params.makeupFreckles = 0.20f;
                    }
                }
            }
            ImGui::EndChild();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // Clean scrollable inspector with Personalized Color Pickers (when Custom active) + all 12 sliders!
            ImGui::BeginChild("##MakeupSlidersScroll", ImVec2(0, std::max(180.0f, stageH - 278.0f)), false);
            float slW = ImGui::GetContentRegionAvail().x - 106.0f;

            if (params.makeupStyle == MakeupStyle::Custom) {
                ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.38f, 1.0f), "PERSONALIZED COLORS (CLICK SWATCH)");
                ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x - 110.0f);
                ImGui::ColorEdit3("Lip Color",   &params.customLipColor.x,     ImGuiColorEditFlags_NoInputs);
                ImGui::SameLine(ImGui::GetContentRegionAvail().x * 0.52f);
                ImGui::ColorEdit3("Eyeshadow",   &params.customShadowColor.x,  ImGuiColorEditFlags_NoInputs);
                ImGui::ColorEdit3("Aegyo-Sal",   &params.customAegyoColor.x,   ImGuiColorEditFlags_NoInputs);
                ImGui::SameLine(ImGui::GetContentRegionAvail().x * 0.52f);
                ImGui::ColorEdit3("Blush Color", &params.customBlushColor.x,   ImGuiColorEditFlags_NoInputs);
                ImGui::ColorEdit3("Eyeliner",    &params.customLinerColor.x,   ImGuiColorEditFlags_NoInputs);
                ImGui::SameLine(ImGui::GetContentRegionAvail().x * 0.52f);
                ImGui::ColorEdit3("Freckles",    &params.customFreckleColor.x, ImGuiColorEditFlags_NoInputs);
                ImGui::PopItemWidth();
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
            }

            ImGui::PushItemWidth(slW);
            ImGui::TextColored(accentRose, "EYES & FLEXIBLE EYELINER SHAPE");
            // 5-Shape Eyeliner Style Bar (sets natural defaults, still 100% customizable with sliders below!)
            {
                const float shBtnW = (ImGui::GetContentRegionAvail().x - 16.0f) * 0.20f;
                struct LinerDef { EyelinerShape sh; const char* lbl; float wing; float ang; float thk; };
                const LinerDef lds[5] = {
                    {EyelinerShape::CatWing,   "Cat",   0.78f,  0.42f, 0.92f},
                    {EyelinerShape::Puppy,     "Puppy", 0.66f, -0.25f, 0.84f},
                    {EyelinerShape::FoxSiren,  "Siren", 1.02f,  0.72f, 0.82f},
                    {EyelinerShape::Tightline, "Tight", 0.32f,  0.06f, 0.56f},
                    {EyelinerShape::Graphic,   "Bold",  1.15f,  0.58f, 1.32f},
                };
                for (int i = 0; i < 5; ++i) {
                    bool on = (params.eyelinerShape == lds[i].sh);
                    if (on) {
                        ImGui::PushStyleColor(ImGuiCol_Button, accentRose);
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.06f, 0.05f, 0.08f, 1.0f));
                    }
                    if (ImGui::Button(lds[i].lbl, ImVec2(shBtnW, 24.0f))) {
                        params.eyelinerShape    = lds[i].sh;
                        params.makeupWing       = lds[i].wing;
                        params.makeupWingAngle  = lds[i].ang;
                        params.makeupLinerThick = lds[i].thk;
                        if (params.makeupLiner < 0.15f) params.makeupLiner = 0.85f;
                    }
                    if (on) ImGui::PopStyleColor(2);
                    if (i < 4) ImGui::SameLine(0, 4.0f);
                }
            }
            ImGui::SliderFloat("Eyeliner",     &params.makeupLiner,           0.0f,  1.2f, "%.2f");
            ImGui::SliderFloat("Wing Size",    &params.makeupWing,            0.0f,  1.4f, "%.2f");
            ImGui::SliderFloat("Wing Angle",   &params.makeupWingAngle,      -0.6f,  1.0f, "%.2f");
            ImGui::SliderFloat("Liner Thick",  &params.makeupLinerThick,      0.35f, 1.6f, "%.2f");
            ImGui::SliderFloat("Lower Shadow", &params.makeupInnerLowerLiner, 0.0f,  1.2f, "%.2f");
            ImGui::SliderFloat("Upper Lashes", &params.makeupLashes,          0.0f,  1.5f, "%.2f");
            bool lowerLashesOn = (params.makeupLowerLashes > 0.01f);
            if (ImGui::Checkbox("Enable Lower Lashes (Optional)", &lowerLashesOn)) {
                params.makeupLowerLashes = lowerLashesOn ? 0.58f : 0.00f;
            }
            if (lowerLashesOn) {
                ImGui::SliderFloat("Lower Lashes", &params.makeupLowerLashes, 0.0f, 1.5f, "%.2f");
            }
            ImGui::SliderFloat("Eyeshadow",    &params.makeupEyeshadow,       0.0f,  1.2f, "%.2f");
            ImGui::SliderFloat("Aegyo-Sal",    &params.makeupShimmer,         0.0f,  1.2f, "%.2f");

            ImGui::Spacing();
            ImGui::TextColored(accentRose, "CHEEKS, FRECKLES & LIPS");
            ImGui::SliderFloat("Cheek Blush", &params.makeupBlush,           0.0f, 1.2f, "%.2f");
            ImGui::SliderFloat("Nose Blush",  &params.makeupNoseBlush,       0.0f, 1.2f, "%.2f");
            ImGui::SliderFloat("Freckles",     &params.makeupFreckles,        0.0f, 1.2f, "%.2f");
            ImGui::SliderFloat("Lip Tint",     &params.makeupLip,             0.0f, 1.2f, "%.2f");
            ImGui::SliderFloat("Lip Satin",    &params.makeupLipGloss,        0.0f, 1.2f, "%.2f");

            ImGui::PopItemWidth();
            ImGui::Spacing();
            if (ImGui::Button("Zero All Makeup Sliders", ImVec2(ImGui::GetContentRegionAvail().x, 28.0f))) {
                params.makeupBlush = 0.0f;
                params.makeupNoseBlush = 0.0f;
                params.makeupLip = 0.0f;
                params.makeupLipGloss = 0.0f;
                params.makeupEyeshadow = 0.0f;
                params.makeupShimmer = 0.0f;
                params.makeupLiner = 0.0f;
                params.makeupInnerLowerLiner = 0.0f;
                params.makeupLashes = 0.0f;
                params.makeupLowerLashes = 0.0f;
                params.makeupFreckles = 0.0f;
            }
            ImGui::EndChild();
        }
        // ---------------------------------------------------------------------
        // TAB 3: INDEPENDENT 3D AR PROPS & FUN WARPS (ZERO forced makeup!)
        // ---------------------------------------------------------------------
        else if (activeTab == StudioTab::Props) {
            ImGui::TextDisabled("3D ACCESSORIES & DECALS (NO FORCED MAKEUP)");
            ImGui::Spacing();

            ImGui::BeginChild("##PropsScroll", ImVec2(0, stageH - 258.0f), false);
            struct PropCard { AccessoryType type; const char* title; const char* sub; const char* stKey; ImU32 top; ImU32 bot; };
            const PropCard cards[] = {
                {AccessoryType::None,            "None",          "No Prop",     "",              IM_COL32(72, 78, 96, 255),   IM_COL32(42, 46, 60, 255)},
                {AccessoryType::NoseBandAid,     "3D Band-Aid",   "3D Mesh",     "nose_bandaid",  IM_COL32(255, 212, 200, 255),IM_COL32(240, 150, 165, 255)},
                {AccessoryType::HeartGlasses3D,  "Heart Glasses", "3D Eyewear",  "heart_glasses", IM_COL32(255, 166, 212, 255),IM_COL32(226, 92, 166, 255)},
                {AccessoryType::HeartCrown,      "Heart Crown",   "SNOW Bokeh",  "",              IM_COL32(255, 152, 202, 255),IM_COL32(224, 64, 138, 255)},
                {AccessoryType::SoftKitty3D,     "Soft Kitty 3D", "3D Decals",   "",              IM_COL32(255, 220, 228, 255),IM_COL32(226, 150, 174, 255)},
                {AccessoryType::TeddyBear,       "Teddy Bear",    "SNOW Ears",   "bear_ear",      IM_COL32(230, 182, 136, 255),IM_COL32(168, 108, 68, 255)},
                {AccessoryType::StrawberryBunny, "Berry Bunny",   "Brows Up",    "bunny_ear",     IM_COL32(255, 186, 208, 255),IM_COL32(236, 114, 154, 255)},
                {AccessoryType::GoldenPuppy,     "Golden Puppy",  "Open Mouth",  "puppy_nose",    IM_COL32(242, 198, 132, 255),IM_COL32(182, 118, 62, 255)},
                {AccessoryType::FluffyNeko,      "Fluffy Neko",   "Brows Up",    "cat_ear",       IM_COL32(255, 212, 226, 255),IM_COL32(214, 146, 188, 255)},
                {AccessoryType::ButterflyFairy,  "Butterfly",     "3D Pearls",   "butterfly",     IM_COL32(170, 212, 255, 255),IM_COL32(184, 138, 246, 255)},
                {AccessoryType::StarFreckles,    "Star Cheek",    "3D Gold",     "",              IM_COL32(255, 216, 140, 255),IM_COL32(226, 142, 88, 255)},
                {AccessoryType::CyberVisor,      "Cyber Visor",   "Wink FX",     "cyber_visor",   IM_COL32(48, 202, 242, 255), IM_COL32(118, 40, 184, 255)},
                {AccessoryType::CyberCircuits,   "Circuits 3D",   "Neon UV",     "",              IM_COL32(34, 162, 218, 255), IM_COL32(164, 34, 144, 255)},
                {AccessoryType::DevilFire,       "Devil & Fire",  "Open Mouth",  "devil_horn",    IM_COL32(228, 70, 76, 255),  IM_COL32(112, 20, 38, 255)},
                {AccessoryType::AngelHalo,       "Angel Halo",    "Open Mouth",  "",              IM_COL32(255, 226, 130, 255),IM_COL32(242, 154, 184, 255)},
            };

            const float scrollCardW = (ImGui::GetContentRegionAvail().x - 8.0f) * 0.5f;
            for (size_t i = 0; i < std::size(cards); ++i) {
                if (i % 2 == 1) ImGui::SameLine(0, 8.0f);
                float stAsp = 1.0f;
                GLuint stTex = (cards[i].stKey[0] != '\0') ? engine.GetStickerTextureId(cards[i].stKey, &stAsp) : 0;
                if (DrawStudioCard(cards[i].title, cards[i].title, cards[i].sub,
                                   params.accessory == cards[i].type,
                                   cards[i].top, cards[i].bot, stTex, stAsp, scrollCardW, 54.0f)) {
                    params.accessory = cards[i].type;
                }
            }
            ImGui::EndChild();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::PushItemWidth(innerW - 96.0f);
            ImGui::SliderFloat("Prop Size", &params.accessoryScale, 0.50f, 1.30f, "%.2f");
            ImGui::PopItemWidth();

            ImGui::Spacing();
            ImGui::TextDisabled("OPTIONAL FUN WARPS");
            const WarpType warps[] = {WarpType::None, WarpType::AnimeEyes, WarpType::BigHead, WarpType::TinyFace, WarpType::Swirl, WarpType::Mirror};
            for (size_t i = 0; i < std::size(warps); ++i) {
                bool sel = (params.warp == warps[i]);
                if (sel) {
                    ImGui::PushStyleColor(ImGuiCol_Button, accentRose);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.06f, 0.05f, 0.08f, 1.0f));
                }
                if (ImGui::Button(WarpName(warps[i]), ImVec2((innerW - 12.0f) / 3.0f, 26.0f))) {
                    params.warp = warps[i];
                }
                if (sel) ImGui::PopStyleColor(2);
                if (i % 3 != 2) ImGui::SameLine(0, 6.0f);
            }
        }
        // ---------------------------------------------------------------------
        // TAB 4: INDEPENDENT BEAUTY RETOUCH (Optional & clean by default!)
        // ---------------------------------------------------------------------
        else if (activeTab == StudioTab::Beauty) {
            ImGui::TextDisabled("SUBTLE VIDEO RETOUCH (ALL OPTIONAL)");
            ImGui::Spacing();
            ImGui::PushItemWidth(innerW - 98.0f);
            ImGui::SliderFloat("Skin Smooth", &params.beautySkinSmooth, 0.0f, 1.0f, "%.2f");
            ImGui::SliderFloat("Face Slim",   &params.beautyFaceSlim,   0.0f, 1.0f, "%.2f");
            ImGui::SliderFloat("Subtle Eyes", &params.beautyEyeScale,   0.0f, 1.0f, "%.2f");
            ImGui::PopItemWidth();

            ImGui::Spacing();
            ImGui::TextWrapped("Tip: Face Slim uses a single C2-smooth lower-face contour. Keep it subtle (0.00 - 0.25) when wearing a gaming headset.");
            ImGui::Spacing();
            if (ImGui::Button("Reset Beauty to 0.00", ImVec2(innerW, 28.0f))) {
                params.beautySkinSmooth = 0.0f;
                params.beautyFaceSlim = 0.0f;
                params.beautyEyeScale = 0.0f;
            }
        }

        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        ImGui::Render();
        glViewport(0, 0, winW, winH);
        glClearColor(0.042f, 0.045f, 0.058f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    tracker.Shutdown();
    camera.Stop();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
