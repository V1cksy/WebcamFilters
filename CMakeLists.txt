cmake_minimum_required(VERSION 3.20)
project(LuminaAR VERSION 0.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# ---------------------------------------------------------
# 1. Lightweight dependencies fetched automatically
# ---------------------------------------------------------
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.1
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.5
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG master
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(glfw glm imgui stb)

# ---------------------------------------------------------
# 2. ONNX Runtime (prebuilt native C++ SDK, CPU SIMD)
# ---------------------------------------------------------
set(ORT_VERSION "1.32.0")
if(WIN32)
    FetchContent_Declare(
        onnxruntime
        URL "https://github.com/microsoft/onnxruntime/releases/download/v${ORT_VERSION}/onnxruntime-win-x64-${ORT_VERSION}.zip"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(onnxruntime)
    set(ONNXRUNTIME_INCLUDE_DIR "${onnxruntime_SOURCE_DIR}/include")
    set(ONNXRUNTIME_LIB "${onnxruntime_SOURCE_DIR}/lib/onnxruntime.lib")
    set(ONNXRUNTIME_DLL "${onnxruntime_SOURCE_DIR}/lib/onnxruntime.dll")
endif()

# ---------------------------------------------------------
# 3. Download lightweight ONNX face tracking models once
# ---------------------------------------------------------
set(MODELS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/models")
file(MAKE_DIRECTORY "${MODELS_DIR}")

set(BLAZEFACE_MODEL "${MODELS_DIR}/face_detection_short_range.onnx")
if(NOT EXISTS "${BLAZEFACE_MODEL}")
    message(STATUS "[LuminaAR] Downloading BlazeFace short-range detector ONNX...")
    file(DOWNLOAD
        "https://github.com/yakhyo/mediapipe-face-mesh-onnx/releases/download/weights/face_detection_short_range.onnx"
        "${BLAZEFACE_MODEL}"
        STATUS DL_STATUS_BF
        SHOW_PROGRESS
    )
    list(GET DL_STATUS_BF 0 DL_CODE_BF)
    if(NOT DL_CODE_BF EQUAL 0)
        file(REMOVE "${BLAZEFACE_MODEL}")
        message(WARNING "[LuminaAR] Failed to download BlazeFace model: ${DL_STATUS_BF}")
    endif()
endif()

set(FACELANDMARKER_MODEL "${MODELS_DIR}/face_landmarker_Nx3x256x256.onnx")
if(NOT EXISTS "${FACELANDMARKER_MODEL}")
    message(STATUS "[LuminaAR] Downloading MediaPipe 256x256 Attention Face Landmarker (478 pts) ONNX...")
    file(DOWNLOAD
        "https://github.com/yakhyo/mediapipe-face-mesh-onnx/releases/download/weights/face_landmarker_Nx3x256x256.onnx"
        "${FACELANDMARKER_MODEL}"
        STATUS DL_STATUS_FL
        SHOW_PROGRESS
    )
    list(GET DL_STATUS_FL 0 DL_CODE_FL)
    if(NOT DL_CODE_FL EQUAL 0)
        file(REMOVE "${FACELANDMARKER_MODEL}")
        message(WARNING "[LuminaAR] Failed to download Face Landmarker model: ${DL_STATUS_FL}")
    endif()
endif()

set(FACEMESH_TURBO_MODEL "${MODELS_DIR}/face_mesh_Nx3x192x192.onnx")
if(NOT EXISTS "${FACEMESH_TURBO_MODEL}")
    message(STATUS "[LuminaAR] Downloading Turbo 192x192 Face Mesh (3.4ms mode) ONNX...")
    file(DOWNLOAD
        "https://github.com/yakhyo/mediapipe-face-mesh-onnx/releases/download/weights/face_mesh_Nx3x192x192.onnx"
        "${FACEMESH_TURBO_MODEL}"
        STATUS DL_STATUS_TM
        SHOW_PROGRESS
    )
    list(GET DL_STATUS_TM 0 DL_CODE_TM)
    if(NOT DL_CODE_TM EQUAL 0)
        file(REMOVE "${FACEMESH_TURBO_MODEL}")
        message(WARNING "[LuminaAR] Failed to download Turbo Face Mesh model: ${DL_STATUS_TM}")
    endif()
endif()

set(OCCLUSION_SEG_MODEL "${MODELS_DIR}/selfie_multiclass_256x256.onnx")
if(NOT EXISTS "${OCCLUSION_SEG_MODEL}")
    message(STATUS "[LuminaAR] Downloading MediaPipe Selfie Multiclass 256x256 Occlusion Segmentation ONNX...")
    file(DOWNLOAD
        "https://huggingface.co/FreeHugsForRobots/ps-skin-seg/resolve/main/selfie_multiclass_256x256.onnx"
        "${OCCLUSION_SEG_MODEL}"
        STATUS DL_STATUS_SEG
        SHOW_PROGRESS
    )
    list(GET DL_STATUS_SEG 0 DL_CODE_SEG)
    if(NOT DL_CODE_SEG EQUAL 0)
        file(REMOVE "${OCCLUSION_SEG_MODEL}")
        message(WARNING "[LuminaAR] Failed to download Occlusion Segmentation model: ${DL_STATUS_SEG}")
    endif()
endif()

set(IRIS_LANDMARK_MODEL "${MODELS_DIR}/iris_landmark.onnx")
if(NOT EXISTS "${IRIS_LANDMARK_MODEL}")
    message(STATUS "[LuminaAR] Downloading MediaPipe 64x64 Dedicated Eye/Iris Contour Refiner ONNX...")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/keijiro/IrisBarracuda/main/Packages/jp.keijiro.mediapipe.iris/ONNX/iris_landmark_barracuda.onnx"
        "${IRIS_LANDMARK_MODEL}"
        STATUS DL_STATUS_IRIS
        SHOW_PROGRESS
    )
    list(GET DL_STATUS_IRIS 0 DL_CODE_IRIS)
    if(NOT DL_CODE_IRIS EQUAL 0)
        file(REMOVE "${IRIS_LANDMARK_MODEL}")
        message(WARNING "[LuminaAR] Failed to download Iris Landmark model: ${DL_STATUS_IRIS}")
    endif()
endif()

# Compile Dear ImGui as a static library with GLFW + OpenGL3 backends
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(imgui PUBLIC glfw)

# ---------------------------------------------------------
# 4. OpenGL & Main LuminaAR executable
# ---------------------------------------------------------
find_package(OpenGL REQUIRED)

add_executable(LuminaAR
    src/main.cpp
    src/Frame.h
    src/FaceData.h
    src/OneEuroFilter.h
    src/GLLoader.h
    src/GLLoader.cpp
    src/Shader.h
    src/Shader.cpp
    src/CameraCapture.h
    src/CameraCapture.cpp
    src/FaceTracker.h
    src/FaceTracker.cpp
    src/OverlayRenderer.h
    src/OverlayRenderer.cpp
    src/FilterEngine.h
    src/FilterEngine.cpp
)

target_include_directories(LuminaAR PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${stb_SOURCE_DIR}
    ${ONNXRUNTIME_INCLUDE_DIR}
)

target_link_libraries(LuminaAR PRIVATE
    glfw
    glm::glm
    imgui
    OpenGL::GL
    ${ONNXRUNTIME_LIB}
)

if(WIN32)
    target_compile_definitions(LuminaAR PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    # Native Windows Media Foundation webcam capture libraries
    target_link_libraries(LuminaAR PRIVATE
        mfplat
        mf
        mfreadwrite
        mfuuid
        ole32
    )
endif()

# Copy shaders/, assets/, models/, and onnxruntime.dll next to the executable after build
add_custom_command(TARGET LuminaAR POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
        "$<TARGET_FILE_DIR:LuminaAR>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:LuminaAR>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/models"
        "$<TARGET_FILE_DIR:LuminaAR>/models"
    COMMENT "Copying shaders, AR sticker assets, and ONNX models next to executable..."
)

if(WIN32 AND EXISTS "${ONNXRUNTIME_DLL}")
    add_custom_command(TARGET LuminaAR POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${ONNXRUNTIME_DLL}"
            "$<TARGET_FILE_DIR:LuminaAR>"
        COMMENT "Copying onnxruntime.dll next to executable..."
    )
endif()
