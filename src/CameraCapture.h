#pragma once

#include "Frame.h"
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct CameraDeviceInfo {
    int index = 0;
    std::string name;
};

// Cross-platform webcam capture interface (native Windows Media Foundation on Windows,
// with animated synthetic fallback when no physical camera is connected).
class CameraCapture {
public:
    CameraCapture() = default;
    ~CameraCapture();

    CameraCapture(const CameraCapture&) = delete;
    CameraCapture& operator=(const CameraCapture&) = delete;

    // Enumerates available physical video capture devices.
    static std::vector<CameraDeviceInfo> ListDevices();

    bool Start(int deviceIndex = 0, int width = 1280, int height = 720, int fps = 30);
    void Stop();

    // Returns true if a new frame was available and swaps/copies it into outRgbFrame.
    bool GetLatestFrameRGB(FrameRGB& outRgbFrame);

    bool IsUsingFallback() const { return m_useFallback.load(); }
    int GetWidth() const { return m_width.load(); }
    int GetHeight() const { return m_height.load(); }
    int GetDeviceIndex() const { return m_deviceIndex; }
    std::string GetActiveDeviceName() const;

private:
    void CaptureLoop(int reqWidth, int reqHeight, int reqFps);
    void GenerateTestFrame(FrameRGB& dst, int width, int height, double timeSec);

    std::thread m_thread;
    mutable std::mutex m_mutex;

    FrameRGB m_latestRgb;
    bool m_hasNewFrame = false;

    std::atomic<bool> m_running{false};
    std::atomic<bool> m_useFallback{false};
    std::atomic<int> m_width{1280};
    std::atomic<int> m_height{720};
    int m_deviceIndex = 0;
    std::string m_deviceName = "Simulated Camera";
};
