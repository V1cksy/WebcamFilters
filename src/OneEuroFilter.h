#pragma once

#include <cmath>
#include <glm/glm.hpp>

// One-Euro Filter (Casiez et al., CHI 2012):
// Ultra-responsive real-time calibration for normalized [0..1] UV landmark space:
// - High dCutoff (12 Hz) eliminates the old 159ms derivative warmup lag!
// - High beta (80.0) snaps instantly to rapid head turns, blinks, and speech.
class OneEuroFilter1D {
public:
    OneEuroFilter1D(float minCutoff = 7.5f, float beta = 80.0f, float dCutoff = 12.0f)
        : m_minCutoff(minCutoff), m_beta(beta), m_dCutoff(dCutoff) {}

    void Configure(float minCutoff, float beta, float dCutoff) {
        m_minCutoff = minCutoff;
        m_beta = beta;
        m_dCutoff = dCutoff;
    }

    void Reset() { m_initialized = false; }

    float Filter(float value, float dtSeconds) {
        if (!m_initialized || dtSeconds <= 1e-5f) {
            m_initialized = true;
            m_prevX = value;
            m_prevDX = 0.0f;
            return value;
        }

        float freq = 1.0f / dtSeconds;
        float dx = (value - m_prevX) * freq;
        float edx = LowPass(dx, m_prevDX, Alpha(m_dCutoff, dtSeconds));
        m_prevDX = edx;

        float cutoff = m_minCutoff + m_beta * std::fabs(edx);
        float filtered = LowPass(value, m_prevX, Alpha(cutoff, dtSeconds));
        m_prevX = filtered;
        return filtered;
    }

private:
    static float Alpha(float cutoff, float dt) {
        constexpr float kTwoPi = 6.28318530718f;
        float tau = 1.0f / (kTwoPi * cutoff);
        return 1.0f / (1.0f + tau / dt);
    }

    static float LowPass(float x, float prevX, float alpha) {
        return alpha * x + (1.0f - alpha) * prevX;
    }

    float m_minCutoff;
    float m_beta;
    float m_dCutoff;
    bool m_initialized = false;
    float m_prevX = 0.0f;
    float m_prevDX = 0.0f;
};

class OneEuroFilterVec3 {
public:
    OneEuroFilterVec3(float minCutoff = 7.5f, float beta = 80.0f, float dCutoff = 12.0f)
        : m_fx(minCutoff, beta, dCutoff),
          m_fy(minCutoff, beta, dCutoff),
          m_fz(minCutoff, beta, dCutoff) {}

    void Configure(float minCutoff, float beta, float dCutoff) {
        m_fx.Configure(minCutoff, beta, dCutoff);
        m_fy.Configure(minCutoff, beta, dCutoff);
        m_fz.Configure(minCutoff, beta, dCutoff);
    }

    void Reset() {
        m_fx.Reset();
        m_fy.Reset();
        m_fz.Reset();
    }

    glm::vec3 Filter(const glm::vec3& v, float dtSeconds) {
        return glm::vec3(
            m_fx.Filter(v.x, dtSeconds),
            m_fy.Filter(v.y, dtSeconds),
            m_fz.Filter(v.z, dtSeconds)
        );
    }

private:
    OneEuroFilter1D m_fx;
    OneEuroFilter1D m_fy;
    OneEuroFilter1D m_fz;
};
