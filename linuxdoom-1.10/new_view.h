// new_view.h — DOOM-0565: which picture columns the traced view's turn has just uncovered.
//
// Those columns have no light history to average with, so the path tracer takes more light
// samples there (pathtrace.comp feedSampleCount). The extra shrinks as the strip widens, so
// a fast turn cannot run away with the frame time. A NaN or empty camera uncovers nothing.
#ifndef DOOM_NEW_VIEW_H
#define DOOM_NEW_VIEW_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace new_view {

constexpr uint32_t kBaseSamples = 4;
constexpr uint32_t kMaxSamples = 16;
constexpr uint32_t kFullRateWidthDivisor = 5;  // full rate for up to one fifth of the view
constexpr int kHistoryFrames = 4;

struct Camera { float dir[3], right[3], tanHalfFov; };
struct Columns { uint32_t left, right; };

class CameraRing {
public:
    void push(const Camera& camera)
    {
        frames[next] = camera;
        next = (next + 1) % kHistoryFrames;
        count = std::min(count + 1, kHistoryFrames);
    }

    void reset() { next = count = 0; }

    // Whole columns exposed since the oldest of the last four denoised frames.
    Columns columns(const Camera& current, uint32_t width) const
    {
        const Camera& old = frames[next];
        if (count < kHistoryFrames || width == 0 || !valid(current) || !valid(old)) return {};

        auto exposed = [&](double side) -> uint32_t {
            double forward = 0.0, across = 0.0;
            for (int i = 0; i < 3; i++)
            {
                const double edge = old.dir[i] + side * old.tanHalfFov * old.right[i];
                forward += edge * current.dir[i];
                across  += edge * current.right[i];
            }
            constexpr double kMinForward = 1e-6;
            if (forward <= kMinForward) return width;
            const double ndc = across / forward / current.tanHalfFov;
            const double fraction = std::clamp((1.0 - side * ndc) * 0.5, 0.0, 1.0);
            return static_cast<uint32_t>(fraction * width);
        };
        const uint32_t left = exposed(-1.0);
        return { left, std::min(exposed(1.0), width - left) };
    }

private:
    static bool valid(const Camera& camera)
    {
        if (!std::isfinite(camera.tanHalfFov) || camera.tanHalfFov <= 0.0f) return false;
        for (const float* axis : { camera.dir, camera.right })
            if (!std::isfinite(axis[0]) || !std::isfinite(axis[1]) || !std::isfinite(axis[2]) ||
                (axis[0] == 0.0f && axis[1] == 0.0f && axis[2] == 0.0f)) return false;
        return true;
    }

    Camera frames[kHistoryFrames] = {};
    int next = 0, count = 0;
};

inline uint32_t sampleCount(uint32_t columns, uint32_t width)
{
    if (columns == 0 || width == 0) return kBaseSamples;
    constexpr uint32_t extra = kMaxSamples - kBaseSamples;
    return kBaseSamples + std::min<uint64_t>(extra, uint64_t(extra) * width /
                                            (uint64_t(kFullRateWidthDivisor) * columns));
}

}

#endif
