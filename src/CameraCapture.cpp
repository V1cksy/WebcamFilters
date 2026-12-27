#include "CameraCapture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>

#ifdef _WIN32
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace {

std::string WideToUtf8(const wchar_t* wstr) {
    if (!wstr || !*wstr) return {};
    int sizeNeeded = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (sizeNeeded <= 1) return {};
    std::string result(static_cast<size_t>(sizeNeeded - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, result.data(), sizeNeeded, nullptr, nullptr);
    return result;
}

inline uint8_t ClampByte(int v) {
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

void ConvertYUY2ToRGB24(const uint8_t* src, int srcStride, int width, int height, uint8_t* dst) {
    for (int y = 0; y < height; ++y) {
        const uint8_t* row = src + y * srcStride;
        uint8_t* out = dst + static_cast<size_t>(y) * width * 3;
        for (int x = 0; x + 1 < width; x += 2) {
            int y0 = row[x * 2 + 0];
            int u  = row[x * 2 + 1] - 128;
            int y1 = row[x * 2 + 2];
            int v  = row[x * 2 + 3] - 128;

            int c0 = y0 - 16;
            int c1 = y1 - 16;

            out[(x + 0) * 3 + 0] = ClampByte((298 * c0 + 409 * v + 128) >> 8);
            out[(x + 0) * 3 + 1] = ClampByte((298 * c0 - 100 * u - 208 * v + 128) >> 8);
            out[(x + 0) * 3 + 2] = ClampByte((298 * c0 + 516 * u + 128) >> 8);

            out[(x + 1) * 3 + 0] = ClampByte((298 * c1 + 409 * v + 128) >> 8);
            out[(x + 1) * 3 + 1] = ClampByte((298 * c1 - 100 * u - 208 * v + 128) >> 8);
            out[(x + 1) * 3 + 2] = ClampByte((298 * c1 + 516 * u + 128) >> 8);
        }
    }
}

void ConvertNV12ToRGB24(const uint8_t* src, int srcStride, int width, int height, uint8_t* dst) {
    const uint8_t* yPlane = src;
    const uint8_t* uvPlane = src + static_cast<size_t>(srcStride) * height;
    for (int y = 0; y < height; ++y) {
        const uint8_t* yRow = yPlane + static_cast<size_t>(y) * srcStride;
        const uint8_t* uvRow = uvPlane + static_cast<size_t>(y / 2) * srcStride;
        uint8_t* out = dst + static_cast<size_t>(y) * width * 3;
        for (int x = 0; x < width; ++x) {
            int c = yRow[x] - 16;
            int u = uvRow[(x & ~1) + 0] - 128;
            int v = uvRow[(x & ~1) + 1] - 128;

            out[x * 3 + 0] = ClampByte((298 * c + 409 * v + 128) >> 8);
            out[x * 3 + 1] = ClampByte((298 * c - 100 * u - 208 * v + 128) >> 8);
            out[x * 3 + 2] = ClampByte((298 * c + 516 * u + 128) >> 8);
        }
    }
}

void ConvertRGB32ToRGB24(const uint8_t* src, int stride, int width, int height, uint8_t* dst) {
    bool bottomUp = (stride < 0);
    int absStride = bottomUp ? -stride : stride;
    for (int y = 0; y < height; ++y) {
        int srcY = bottomUp ? (height - 1 - y) : y;
        const uint8_t* row = src + static_cast<size_t>(srcY) * absStride;
        uint8_t* out = dst + static_cast<size_t>(y) * width * 3;
        for (int x = 0; x < width; ++x) {
            // MFVideoFormat_RGB32 is stored in memory as B, G, R, X
            out[x * 3 + 0] = row[x * 4 + 2];
            out[x * 3 + 1] = row[x * 4 + 1];
            out[x * 3 + 2] = row[x * 4 + 0];
        }
    }
}

void ConvertRGB24BGRToRGB(const uint8_t* src, int stride, int width, int height, uint8_t* dst) {
    bool bottomUp = (stride < 0);
    int absStride = bottomUp ? -stride : stride;
    for (int y = 0; y < height; ++y) {
        int srcY = bottomUp ? (height - 1 - y) : y;
        const uint8_t* row = src + static_cast<size_t>(srcY) * absStride;
        uint8_t* out = dst + static_cast<size_t>(y) * width * 3;
        for (int x = 0; x < width; ++x) {
            out[x * 3 + 0] = row[x * 3 + 2];
            out[x * 3 + 1] = row[x * 3 + 1];
            out[x * 3 + 2] = row[x * 3 + 0];
        }
    }
}

struct ScopedMF {
    bool comInit = false;
    bool mfInit = false;

    ScopedMF() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        comInit = SUCCEEDED(hr);
        if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) {
            mfInit = SUCCEEDED(MFStartup(MF_VERSION));
        }
    }

    ~ScopedMF() {
        if (mfInit) MFShutdown();
        if (comInit) CoUninitialize();
    }
};

} // namespace
#endif

namespace {

inline void BlendPixel(FrameRGB& img, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || x >= img.width || y < 0 || y >= img.height) return;
    size_t idx = (static_cast<size_t>(y) * img.width + x) * 3;
    img.data[idx + 0] = r;
    img.data[idx + 1] = g;
    img.data[idx + 2] = b;
}

void DrawFilledCircle(FrameRGB& img, int cx, int cy, int radius, uint8_t r, uint8_t g, uint8_t b) {
    int r2 = radius * radius;
    int y0 = std::max(0, cy - radius);
    int y1 = std::min(img.height - 1, cy + radius);
    int x0 = std::max(0, cx - radius);
    int x1 = std::min(img.width - 1, cx + radius);
    for (int y = y0; y <= y1; ++y) {
        int dy = y - cy;
        for (int x = x0; x <= x1; ++x) {
            int dx = x - cx;
            if (dx * dx + dy * dy <= r2) {
                BlendPixel(img, x, y, r, g, b);
            }
        }
    }
}

void DrawSmileArc(FrameRGB& img, int cx, int cy, int rx, int ry, int thickness, uint8_t r, uint8_t g, uint8_t b) {
    for (int deg = 15; deg <= 165; ++deg) {
        double rad = deg * 3.14159265358979323846 / 180.0;
        int px = cx + static_cast<int>(std::cos(rad) * rx);
        int py = cy + static_cast<int>(std::sin(rad) * ry);
        DrawFilledCircle(img, px, py, thickness, r, g, b);
    }
}

} // namespace

CameraCapture::~CameraCapture() {
    Stop();
}

std::vector<CameraDeviceInfo> CameraCapture::ListDevices() {
    std::vector<CameraDeviceInfo> devices;
#ifdef _WIN32
    ScopedMF mf;
    if (!mf.mfInit) return devices;

    ComPtr<IMFAttributes> attr;
    if (FAILED(MFCreateAttributes(&attr, 1))) return devices;
    if (FAILED(attr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID))) {
        return devices;
    }

    IMFActivate** ppDevices = nullptr;
    UINT32 count = 0;
    if (SUCCEEDED(MFEnumDeviceSources(attr.Get(), &ppDevices, &count))) {
        for (UINT32 i = 0; i < count; ++i) {
            WCHAR* friendlyName = nullptr;
            UINT32 nameLen = 0;
            std::string name = "Camera #" + std::to_string(i);
            if (SUCCEEDED(ppDevices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &friendlyName, &nameLen))) {
                name = WideToUtf8(friendlyName);
                CoTaskMemFree(friendlyName);
            }
            devices.push_back({static_cast<int>(i), name});
            ppDevices[i]->Release();
        }
        CoTaskMemFree(ppDevices);
    }
#endif
    return devices;
}

bool CameraCapture::Start(int deviceIndex, int width, int height, int fps) {
    Stop();
    m_deviceIndex = deviceIndex;
    m_width.store(width);
    m_height.store(height);
    m_running.store(true);
    m_thread = std::thread(&CameraCapture::CaptureLoop, this, width, height, fps);
    return true;
}

void CameraCapture::Stop() {
    m_running.store(false);
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

std::string CameraCapture::GetActiveDeviceName() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_deviceName;
}

void CameraCapture::CaptureLoop(int reqWidth, int reqHeight, int reqFps) {
    auto startTime = std::chrono::steady_clock::now();
    FrameRGB workFrame;

#ifdef _WIN32
    ScopedMF mf;
    ComPtr<IMFSourceReader> reader;
    GUID activeSubtype = GUID_NULL;
    int activeW = reqWidth;
    int activeH = reqHeight;
    LONG activeStride = reqWidth * 4;
    bool opened = false;

    if (mf.mfInit) {
        ComPtr<IMFAttributes> enumAttr;
        if (SUCCEEDED(MFCreateAttributes(&enumAttr, 1)) &&
            SUCCEEDED(enumAttr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID))) {

            IMFActivate** ppDevices = nullptr;
            UINT32 count = 0;
            if (SUCCEEDED(MFEnumDeviceSources(enumAttr.Get(), &ppDevices, &count)) &&
                m_deviceIndex >= 0 && static_cast<UINT32>(m_deviceIndex) < count) {

                WCHAR* friendlyName = nullptr;
                UINT32 nameLen = 0;
                std::string devName = "Camera #" + std::to_string(m_deviceIndex);
                if (SUCCEEDED(ppDevices[m_deviceIndex]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &friendlyName, &nameLen))) {
                    devName = WideToUtf8(friendlyName);
                    CoTaskMemFree(friendlyName);
                }

                ComPtr<IMFMediaSource> source;
                if (SUCCEEDED(ppDevices[m_deviceIndex]->ActivateObject(IID_PPV_ARGS(&source)))) {
                    ComPtr<IMFAttributes> readerAttr;
                    MFCreateAttributes(&readerAttr, 2);
                    if (readerAttr) {
                        readerAttr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
                        readerAttr->SetUINT32(MF_LOW_LATENCY, TRUE);
                    }

                    if (SUCCEEDED(MFCreateSourceReaderFromMediaSource(source.Get(), readerAttr.Get(), &reader))) {
                        // Step A: Enumerate NATIVE camera sensor modes and pick the sharpest HD mode >= 24 FPS!
                        // (Previously requesting RGB32 directly failed on MJPG/NV12 HD cameras and fell back to 480p!)
                        ComPtr<IMFMediaType> bestNativeType;
                        double bestScore = -1.0;
                        UINT32 bestW = 0, bestH = 0;

                        for (DWORD idx = 0;; ++idx) {
                            ComPtr<IMFMediaType> nativeType;
                            HRESULT hrEnum = reader->GetNativeMediaType(
                                static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), idx, &nativeType);
                            if (FAILED(hrEnum) || !nativeType) break;

                            UINT32 w = 0, h = 0, fpsNum = 0, fpsDen = 1;
                            if (FAILED(MFGetAttributeSize(nativeType.Get(), MF_MT_FRAME_SIZE, &w, &h)) || w == 0 || h == 0) {
                                continue;
                            }
                            double fps = 30.0;
                            if (SUCCEEDED(MFGetAttributeRatio(nativeType.Get(), MF_MT_FRAME_RATE, &fpsNum, &fpsDen)) && fpsDen > 0) {
                                fps = static_cast<double>(fpsNum) / static_cast<double>(fpsDen);
                            }

                            // Cap at 1080p so CPU/GPU stay ultra-fast while looking razor sharp!
                            if (w > 1920 || h > 1080) continue;

                            // Prefer modes >= 24 FPS (streaming/video smoothness!), then highest HD resolution (1080p > 720p > 480p)
                            double fpsBonus = (fps >= 28.0) ? 10000000.0 : ((fps >= 24.0) ? 5000000.0 : fps * 50000.0);
                            double resScore = static_cast<double>(w) * static_cast<double>(h);
                            // Prefer hardware-friendly NV12 / MJPG / YUY2 at HD
                            GUID sub = GUID_NULL;
                            nativeType->GetGUID(MF_MT_SUBTYPE, &sub);
                            double fmtBonus = (sub == MFVideoFormat_NV12 || sub == MFVideoFormat_YUY2) ? 25000.0
                                            : (sub == MFVideoFormat_MJPG ? 20000.0 : 0.0);

                            double score = fpsBonus + resScore + fmtBonus;
                            if (score > bestScore) {
                                bestScore = score;
                                bestNativeType = nativeType;
                                bestW = w;
                                bestH = h;
                            }
                        }

                        // Lock the sensor to the chosen native HD mode first (so Media Foundation keeps 1080p/720p!)
                        if (bestNativeType) {
                            reader->SetCurrentMediaType(
                                static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, bestNativeType.Get());
                        }

                        // Step B: Request decoded RGB32 (or fallback) at the EXACT native HD size so Video Processor MFT
                        // decodes MJPG/NV12 -> crisp full-resolution RGB32 without downscaling to 480p!
                        const GUID preferredSubtypes[] = {
                            MFVideoFormat_RGB32,
                            MFVideoFormat_RGB24,
                            MFVideoFormat_YUY2,
                            MFVideoFormat_NV12
                        };

                        UINT32 targetW = (bestW > 0) ? bestW : static_cast<UINT32>(reqWidth);
                        UINT32 targetH = (bestH > 0) ? bestH : static_cast<UINT32>(reqHeight);

                        for (const GUID& sub : preferredSubtypes) {
                            ComPtr<IMFMediaType> type;
                            if (SUCCEEDED(MFCreateMediaType(&type))) {
                                type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                                type->SetGUID(MF_MT_SUBTYPE, sub);
                                MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, targetW, targetH);

                                if (SUCCEEDED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, type.Get()))) {
                                    opened = true;
                                    break;
                                }
                                ComPtr<IMFMediaType> relaxedType;
                                if (SUCCEEDED(MFCreateMediaType(&relaxedType))) {
                                    relaxedType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                                    relaxedType->SetGUID(MF_MT_SUBTYPE, sub);
                                    if (SUCCEEDED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, relaxedType.Get()))) {
                                        opened = true;
                                        break;
                                    }
                                }
                            }
                        }

                        if (opened) {
                            ComPtr<IMFMediaType> currentType;
                            if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &currentType))) {
                                UINT32 w = 0, h = 0;
                                if (SUCCEEDED(MFGetAttributeSize(currentType.Get(), MF_MT_FRAME_SIZE, &w, &h)) && w > 0 && h > 0) {
                                    activeW = static_cast<int>(w);
                                    activeH = static_cast<int>(h);
                                }
                                currentType->GetGUID(MF_MT_SUBTYPE, &activeSubtype);
                                UINT32 strideAttr = 0;
                                if (SUCCEEDED(currentType->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideAttr))) {
                                    activeStride = static_cast<LONG>(strideAttr);
                                } else {
                                    LONG calcStride = 0;
                                    if (SUCCEEDED(MFGetStrideForBitmapInfoHeader(activeSubtype.Data1, static_cast<DWORD>(activeW), &calcStride))) {
                                        activeStride = calcStride;
                                    } else {
                                        activeStride = activeW * 4;
                                    }
                                }
                            }

                            m_width.store(activeW);
                            m_height.store(activeH);
                            m_useFallback.store(false);
                            {
                                std::lock_guard<std::mutex> lock(m_mutex);
                                m_deviceName = devName;
                            }
                            std::cout << "[Camera] Media Foundation opened '" << devName
                                      << "' (" << activeW << "x" << activeH << ")\n";
                        }
                    }
                }
            }

            if (ppDevices) {
                for (UINT32 i = 0; i < count; ++i) ppDevices[i]->Release();
                CoTaskMemFree(ppDevices);
            }
        }
    }

    if (!opened) {
        m_useFallback.store(true);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_deviceName = "Simulated Camera";
        }
        std::cout << "[Camera] No physical camera available at index " << m_deviceIndex
                  << ". Using simulated animated feed.\n";
    }

    while (m_running.load()) {
        if (opened && reader) {
            DWORD streamIndex = 0;
            DWORD flags = 0;
            LONGLONG timestamp = 0;
            ComPtr<IMFSample> sample;

            HRESULT hr = reader->ReadSample(
                static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
                0, &streamIndex, &flags, &timestamp, &sample);

            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }

            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
                ComPtr<IMFMediaType> currentType;
                if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &currentType))) {
                    UINT32 w = 0, h = 0;
                    if (SUCCEEDED(MFGetAttributeSize(currentType.Get(), MF_MT_FRAME_SIZE, &w, &h)) && w > 0 && h > 0) {
                        activeW = static_cast<int>(w);
                        activeH = static_cast<int>(h);
                        m_width.store(activeW);
                        m_height.store(activeH);
                    }
                    currentType->GetGUID(MF_MT_SUBTYPE, &activeSubtype);
                    UINT32 strideAttr = 0;
                    if (SUCCEEDED(currentType->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideAttr))) {
                        activeStride = static_cast<LONG>(strideAttr);
                    }
                }
            }

            if (!sample) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }

            ComPtr<IMFMediaBuffer> buffer;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)) && buffer) {
                BYTE* raw = nullptr;
                DWORD maxLen = 0, curLen = 0;
                if (SUCCEEDED(buffer->Lock(&raw, &maxLen, &curLen)) && raw && curLen > 0) {
                    workFrame.allocate(activeW, activeH);

                    if (activeSubtype == MFVideoFormat_RGB32) {
                        ConvertRGB32ToRGB24(raw, static_cast<int>(activeStride), activeW, activeH, workFrame.data.data());
                    } else if (activeSubtype == MFVideoFormat_RGB24) {
                        ConvertRGB24BGRToRGB(raw, static_cast<int>(activeStride), activeW, activeH, workFrame.data.data());
                    } else if (activeSubtype == MFVideoFormat_YUY2) {
                        int s = (activeStride != 0) ? std::abs(static_cast<int>(activeStride)) : activeW * 2;
                        ConvertYUY2ToRGB24(raw, s, activeW, activeH, workFrame.data.data());
                    } else if (activeSubtype == MFVideoFormat_NV12) {
                        int s = (activeStride != 0) ? std::abs(static_cast<int>(activeStride)) : activeW;
                        ConvertNV12ToRGB24(raw, s, activeW, activeH, workFrame.data.data());
                    }

                    buffer->Unlock();

                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        std::swap(m_latestRgb, workFrame);
                        m_hasNewFrame = true;
                    }
                }
            }
        } else {
            auto now = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(now - startTime).count();
            GenerateTestFrame(workFrame, m_width.load(), m_height.load(), elapsed);
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                std::swap(m_latestRgb, workFrame);
                m_hasNewFrame = true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }
#else
    m_useFallback.store(true);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_deviceName = "Simulated Camera";
    }
    while (m_running.load()) {
        auto now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(now - startTime).count();
        GenerateTestFrame(workFrame, m_width.load(), m_height.load(), elapsed);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            std::swap(m_latestRgb, workFrame);
            m_hasNewFrame = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
#endif
}

void CameraCapture::GenerateTestFrame(FrameRGB& dst, int width, int height, double t) {
    dst.allocate(width, height);

    // Subtle dark-slate background with reference grid
    for (int y = 0; y < height; ++y) {
        bool gridY = (y % 60 == 0);
        uint8_t* row = dst.data.data() + static_cast<size_t>(y) * width * 3;
        for (int x = 0; x < width; ++x) {
            bool grid = gridY || (x % 60 == 0);
            row[x * 3 + 0] = grid ? 48 : 22;
            row[x * 3 + 1] = grid ? 56 : 26;
            row[x * 3 + 2] = grid ? 78 : 38;
        }
    }

    // Animated synthetic face to test GPU distortions without a physical webcam
    int cx = width / 2 + static_cast<int>(std::sin(t * 1.1) * 70.0);
    int cy = height / 2 + static_cast<int>(std::cos(t * 0.8) * 35.0);

    DrawFilledCircle(dst, cx, cy, 145, 235, 195, 165);
    DrawFilledCircle(dst, cx - 50, cy - 30, 22, 255, 255, 255);
    DrawFilledCircle(dst, cx + 50, cy - 30, 22, 255, 255, 255);
    DrawFilledCircle(dst, cx - 50, cy - 30, 10, 35, 45, 70);
    DrawFilledCircle(dst, cx + 50, cy - 30, 10, 35, 45, 70);
    DrawSmileArc(dst, cx, cy + 36, 48, 22, 4, 180, 65, 85);
}

bool CameraCapture::GetLatestFrameRGB(FrameRGB& outRgbFrame) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_hasNewFrame || m_latestRgb.empty()) {
        return false;
    }
    outRgbFrame = m_latestRgb;
    m_hasNewFrame = false;
    return true;
}
