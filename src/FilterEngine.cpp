#include "FilterEngine.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <vector>

FilterEngine::~FilterEngine() {
    if (m_fboDepthRbo) gl::DeleteRenderbuffers(1, &m_fboDepthRbo);
    if (m_fbo) gl::DeleteFramebuffers(1, &m_fbo);
    if (m_fboTexture) glDeleteTextures(1, &m_fboTexture);
    if (m_sceneCopyTex) glDeleteTextures(1, &m_sceneCopyTex);
    if (m_inputTexture) glDeleteTextures(1, &m_inputTexture);
    if (m_occlusionMaskTex) glDeleteTextures(1, &m_occlusionMaskTex);
    if (m_defaultMaskTex) glDeleteTextures(1, &m_defaultMaskTex);
    if (m_vbo) gl::DeleteBuffers(1, &m_vbo);
    if (m_vao) gl::DeleteVertexArrays(1, &m_vao);
}

bool FilterEngine::Init(const std::string& shaderDir, const std::string& assetsDir) {
    std::filesystem::path dir(shaderDir);
    if (!m_shader.LoadFromFiles((dir / "webcam.vert").string(), (dir / "webcam.frag").string())) {
        return false;
    }
    if (!m_postShader.LoadFromFiles((dir / "post_filter.vert").string(), (dir / "post_filter.frag").string())) {
        return false;
    }
    if (!m_overlay.Init(shaderDir, assetsDir)) {
        return false;
    }

    const float quadVertices[] = {
        -1.0f,  1.0f,  0.0f, 1.0f,
        -1.0f, -1.0f,  0.0f, 0.0f,
         1.0f, -1.0f,  1.0f, 0.0f,

        -1.0f,  1.0f,  0.0f, 1.0f,
         1.0f, -1.0f,  1.0f, 0.0f,
         1.0f,  1.0f,  1.0f, 1.0f
    };

    gl::GenVertexArrays(1, &m_vao);
    gl::GenBuffers(1, &m_vbo);
    gl::BindVertexArray(m_vao);
    gl::BindBuffer(GL_ARRAY_BUFFER, m_vbo);
    gl::BufferData(GL_ARRAY_BUFFER, sizeof(quadVertices), quadVertices, GL_STATIC_DRAW);

    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    gl::BindVertexArray(0);

    glGenTextures(1, &m_inputTexture);
    glBindTexture(GL_TEXTURE_2D, m_inputTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // Real-time 2-channel semantic occlusion mask texture (R=faceVisible, G=handBlocker)
    glGenTextures(1, &m_occlusionMaskTex);
    glBindTexture(GL_TEXTURE_2D, m_occlusionMaskTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // 1x1 fallback mask (R=255 faceVisible, G=0 no handBlocker) when occlusion masking is off
    const uint8_t defaultPx[3] = {255, 0, 255};
    glGenTextures(1, &m_defaultMaskTex);
    glBindTexture(GL_TEXTURE_2D, m_defaultMaskTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1, 1, 0, GL_RGB, GL_UNSIGNED_BYTE, defaultPx);
    glBindTexture(GL_TEXTURE_2D, 0);

    gl::GenFramebuffers(1, &m_fbo);
    glGenTextures(1, &m_fboTexture);
    glGenTextures(1, &m_sceneCopyTex);
    gl::GenRenderbuffers(1, &m_fboDepthRbo);

    return true;
}

void FilterEngine::EnsureFramebufferSize(int width, int height) {
    if (width == m_texWidth && height == m_texHeight) {
        return;
    }

    m_texWidth = width;
    m_texHeight = height;

    glBindTexture(GL_TEXTURE_2D, m_inputTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);

    glBindTexture(GL_TEXTURE_2D, m_fboTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glBindTexture(GL_TEXTURE_2D, m_sceneCopyTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    gl::BindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_fboTexture, 0);

    // 24-bit Depth + 8-bit Stencil Renderbuffer: 3D self-occlusion + 1-pass zero-double-blend lip/makeup stencil!
    gl::BindRenderbuffer(GL_RENDERBUFFER, m_fboDepthRbo);
    gl::RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    gl::FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_fboDepthRbo);
    gl::BindRenderbuffer(GL_RENDERBUFFER, 0);

    if (gl::CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        std::cerr << "[FilterEngine] Error: Framebuffer incomplete.\n";
    }
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
}

void FilterEngine::UploadFrameRGB(const FrameRGB& rgbFrame) {
    if (rgbFrame.empty()) return;

    EnsureFramebufferSize(rgbFrame.width, rgbFrame.height);

    glBindTexture(GL_TEXTURE_2D, m_inputTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, rgbFrame.width, rgbFrame.height,
                    GL_RGB, GL_UNSIGNED_BYTE, rgbFrame.data.data());
}

void FilterEngine::UploadOcclusionMaskRGB(const std::vector<uint8_t>& maskRGB, int width, int height) {
    if (maskRGB.empty() || width <= 0 || height <= 0 || !m_occlusionMaskTex) return;
    if (maskRGB.size() < static_cast<size_t>(width) * height * 3) return;

    glBindTexture(GL_TEXTURE_2D, m_occlusionMaskTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (width != m_maskWidth || height != m_maskHeight) {
        m_maskWidth = width;
        m_maskHeight = height;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, maskRGB.data());
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, maskRGB.data());
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    m_hasOcclusionMask = true;
}

FaceTrackingResult FilterEngine::ToDisplaySpace(const FaceTrackingResult& raw, bool mirrorX) {
    if (!mirrorX || !raw.detected) return raw;

    FaceTrackingResult d = raw;
    auto flipX = [](glm::vec2& p) { p.x = 1.0f - p.x; };

    for (auto& lm : d.landmarks) {
        lm.x = 1.0f - lm.x;
    }

    flipX(d.faceCenter);
    flipX(d.leftEye);
    flipX(d.rightEye);
    std::swap(d.leftEye, d.rightEye);
    std::swap(d.leftEyeWidth, d.rightEyeWidth);

    flipX(d.leftBrow);
    flipX(d.rightBrow);
    std::swap(d.leftBrow, d.rightBrow);

    flipX(d.noseTip);
    flipX(d.noseBridge);
    flipX(d.noseBridgeMid);

    flipX(d.mouthCenter);
    flipX(d.upperLip);
    flipX(d.lowerLip);
    flipX(d.mouthLeft);
    flipX(d.mouthRight);
    std::swap(d.mouthLeft, d.mouthRight);

    flipX(d.foreheadTop);
    flipX(d.leftForehead);
    flipX(d.rightForehead);
    std::swap(d.leftForehead, d.rightForehead);
    flipX(d.chinTip);

    flipX(d.leftJaw);
    flipX(d.rightJaw);
    std::swap(d.leftJaw, d.rightJaw);

    flipX(d.leftOuterCheek);
    flipX(d.rightOuterCheek);
    std::swap(d.leftOuterCheek, d.rightOuterCheek);

    flipX(d.leftCheek);
    flipX(d.rightCheek);
    std::swap(d.leftCheek, d.rightCheek);

    flipX(d.leftTemple);
    flipX(d.rightTemple);
    std::swap(d.leftTemple, d.rightTemple);

    std::swap(d.leftEyeClosed, d.rightEyeClosed);
    std::swap(d.isLeftWink, d.isRightWink);
    d.roll = -d.roll;
    d.yaw = -d.yaw;
    return d;
}

void FilterEngine::RenderToFBO(const FilterParams& params,
                               const FaceTrackingResult& rawFace,
                               float timeSeconds,
                               float dtSeconds) {
    if (m_texWidth <= 0 || m_texHeight <= 0 || !m_shader.IsValid()) {
        return;
    }

    FaceTrackingResult face = ToDisplaySpace(rawFace, params.mirrorHorizontal);

    bool winking = face.detected && (face.isLeftWink || face.isRightWink);
    if (winking) {
        m_winkPulse = 1.0f;
    } else {
        m_winkPulse = std::max(0.0f, m_winkPulse - dtSeconds * 3.5f);
    }

    glm::vec2 effectiveFocus = params.focusPoint;
    float effectiveRadius = params.radius;
    if (params.autoFaceLock && face.detected) {
        effectiveFocus = face.noseTip;
        effectiveRadius = std::clamp(face.faceWidth * 1.15f, 0.14f, 0.75f);
    }

    gl::BindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glViewport(0, 0, m_texWidth, m_texHeight);
    glDepthMask(GL_TRUE);
    glStencilMask(0xFF);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glClearColor(0.05f, 0.05f, 0.08f, 1.0f);
    glClearDepth(1.0);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    GLuint activeMaskTex = (params.enableOcclusionMask && m_hasOcclusionMask)
                               ? m_occlusionMaskTex
                               : m_defaultMaskTex;

    // Pass 1: Full-screen webcam shader (beauty, blink-safe eye morphing, igari blush, warps + occlusion mask)
    m_shader.Use();
    gl::ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_inputTexture);
    gl::ActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, activeMaskTex);
    gl::ActiveTexture(GL_TEXTURE0);

    m_shader.SetInt("uTexture", 0);
    m_shader.SetInt("uFaceMask", 1);
    m_shader.SetInt("uColorFilter", static_cast<int>(params.colorFilter));
    m_shader.SetFloat("uFilterStrength", params.filterStrength);
    m_shader.SetInt("uWarpType", static_cast<int>(params.warp));
    m_shader.SetFloat("uWarpStrength", params.warpStrength);
    m_shader.SetFloat("uRadius", effectiveRadius);
    m_shader.SetFloat("uTime", timeSeconds);
    m_shader.SetVec2("uFocusPoint", effectiveFocus);
    m_shader.SetVec2("uResolution", glm::vec2(static_cast<float>(m_texWidth), static_cast<float>(m_texHeight)));
    m_shader.SetInt("uMirrorX", params.mirrorHorizontal ? 1 : 0);

    m_shader.SetInt("uFaceDetected", face.detected ? 1 : 0);
    m_shader.SetVec2("uFaceCenter", face.faceCenter);
    m_shader.SetVec2("uLeftEye", face.leftEye);
    m_shader.SetVec2("uRightEye", face.rightEye);
    m_shader.SetVec2("uNoseTip", face.noseTip);
    m_shader.SetVec2("uNoseBridgeMid", face.noseBridgeMid);
    m_shader.SetVec2("uMouthCenter", face.mouthCenter);
    m_shader.SetVec2("uChinTip", face.chinTip);
    m_shader.SetVec2("uLeftJaw", face.leftJaw);
    m_shader.SetVec2("uRightJaw", face.rightJaw);
    m_shader.SetVec2("uLeftOuterCheek", face.leftOuterCheek);
    m_shader.SetVec2("uRightOuterCheek", face.rightOuterCheek);
    m_shader.SetVec2("uLeftCheek", face.leftCheek);
    m_shader.SetVec2("uRightCheek", face.rightCheek);
    m_shader.SetFloat("uFaceWidth", face.faceWidth);
    m_shader.SetFloat("uFaceHeight", face.faceHeight);
    m_shader.SetFloat("uEyeDistance", face.eyeDistance);
    m_shader.SetFloat("uLeftEyeWidth", face.leftEyeWidth);
    m_shader.SetFloat("uRightEyeWidth", face.rightEyeWidth);
    m_shader.SetFloat("uLeftEyeOpen", std::clamp(1.0f - face.leftEyeClosed, 0.0f, 1.0f));
    m_shader.SetFloat("uRightEyeOpen", std::clamp(1.0f - face.rightEyeClosed, 0.0f, 1.0f));
    m_shader.SetFloat("uMouthOpen", face.mouthOpen);
    m_shader.SetFloat("uWinkActive", m_winkPulse);

    m_shader.SetFloat("uBeautySmooth", params.beautySkinSmooth);
    m_shader.SetFloat("uBeautyEyeScale", params.beautyEyeScale);
    m_shader.SetFloat("uBeautyFaceSlim", params.beautyFaceSlim);

    gl::BindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    gl::BindVertexArray(0);

    // Fast GPU-to-GPU copy (<0.08ms) so face-mesh makeup shader can read live skin pixels for true Soft Light / Screen blending!
    glBindTexture(GL_TEXTURE_2D, m_sceneCopyTex);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, m_texWidth, m_texHeight);
    glBindTexture(GL_TEXTURE_2D, 0);

    // Pass 2: High-res RGBA AR stickers, 3D Soft-Light UV makeup, joined eyeliner, 3D lashes & interactive particles
    m_overlay.Render(face, params, m_texWidth, m_texHeight, timeSeconds, dtSeconds, activeMaskTex, m_sceneCopyTex);

    // Pass 3: POST-COMPOSITE COLOR FILTER & STANDALONE FILM GRAIN (ABOVE Makeup, Eyeliner, Lashes & 3D Props!)
    // Runs whenever ANY color filter OR standalone Film Grain is active!
    bool needPostPass = ((params.colorFilter != ColorFilterType::None && params.filterStrength > 0.005f)
                         || params.filmGrain > 0.005f);
    if (needPostPass && m_postShader.IsValid()) {
        glBindTexture(GL_TEXTURE_2D, m_sceneCopyTex);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, m_texWidth, m_texHeight);
        glBindTexture(GL_TEXTURE_2D, 0);

        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);

        m_postShader.Use();
        gl::ActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_sceneCopyTex);
        m_postShader.SetInt("uSceneTex", 0);
        m_postShader.SetInt("uColorFilter", static_cast<int>(params.colorFilter));
        m_postShader.SetFloat("uFilterStrength", params.filterStrength);
        m_postShader.SetFloat("uFilmGrain", params.filmGrain);
        m_postShader.SetFloat("uTime", timeSeconds);
        m_postShader.SetVec2("uResolution", glm::vec2(static_cast<float>(m_texWidth), static_cast<float>(m_texHeight)));
        m_postShader.SetFloat("uWinkActive", m_winkPulse);
        m_postShader.SetInt("uFaceDetected", face.detected ? 1 : 0);
        m_postShader.SetVec2("uFaceCenter", face.faceCenter);
        m_postShader.SetFloat("uFaceWidth", face.faceWidth);
        m_postShader.SetFloat("uFaceHeight", face.faceHeight);

        gl::BindVertexArray(m_vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        gl::BindVertexArray(0);
    }

    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool FilterEngine::SaveSnapshotPNG(const std::string& filePath) const {
    if (m_texWidth <= 0 || m_texHeight <= 0) return false;

    std::vector<unsigned char> pixels(static_cast<size_t>(m_texWidth) * m_texHeight * 3);
    gl::BindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, m_texWidth, m_texHeight, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);

    stbi_flip_vertically_on_write(1);
    return stbi_write_png(filePath.c_str(), m_texWidth, m_texHeight, 3, pixels.data(), m_texWidth * 3) != 0;
}
