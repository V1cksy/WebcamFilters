#pragma once

#include <cstdint>
#include <vector>

struct FrameRGB {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> data; // Tightly packed RGB24 (width * height * 3), top-to-bottom

    bool empty() const {
        return width <= 0 || height <= 0 || data.empty();
    }

    void allocate(int w, int h) {
        if (w <= 0 || h <= 0) {
            width = 0;
            height = 0;
            data.clear();
            return;
        }
        width = w;
        height = h;
        data.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
    }
};
