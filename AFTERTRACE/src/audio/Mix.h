#pragma once
#include "core/Math.h"

#include <algorithm>
#include <cmath>

namespace at {

// How loud a sound at `source` is in each ear: full up to 4 m, fading to nothing at 45 m, panned by direction.
struct StereoGain {
    float left = 0, right = 0;
};

inline StereoGain positionalGain(Vec3 listener, float listenerYaw, Vec3 source) {
    constexpr float kFull = 4.0f, kSilent = 45.0f;
    const Vec3 d = source - listener;
    const float dist = length(d);
    if (dist >= kSilent) return {};
    const float fade = 1.0f - std::clamp((dist - kFull) / (kSilent - kFull), 0.0f, 1.0f);
    const float gain = fade * fade;
    const float flat = lengthXZ(d);
    // -1 = left, 1 = right. Very close sounds stay in the middle; no ear ever goes completely silent.
    float pan = flat > 0.01f ? dot(d, rightXZ(listenerYaw)) / flat : 0.0f;
    pan *= 0.85f * std::clamp(flat / 1.5f, 0.0f, 1.0f);
    const float angle = (pan + 1.0f) * 0.78539816f;
    return {gain * std::cos(angle), gain * std::sin(angle)};
}

} // namespace at
