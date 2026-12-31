#pragma once
#include <DirectXMath.h>
#include <cstdint>

namespace at {

// Night-blue fog (linear colour) and its density, shared by every renderer.
inline constexpr DirectX::XMFLOAT4 kFogColor{0.008f, 0.010f, 0.030f, 0.022f};

// Axis-aligned box drawn with the neon-edge arena shader.
struct BoxInstance {
    DirectX::XMFLOAT3 center{};
    DirectX::XMFLOAT3 size{1, 1, 1};
    DirectX::XMFLOAT4 color{1, 1, 1, 1};
    float glow = 1.0f;  // strength of the neon edge lines
};

// Glowing see-through effect geometry (echoes, trails, pulses). Drawn additively.
// pattern: 1 hologram body (scanlines), 2 soft ribbon, 3 dashed ribbon, 4 faint dotted body (own echo),
//          5 ring, 6 ghost body with flicker (reserved for Phantom Clone tell)
struct FxVertex {
    DirectX::XMFLOAT3 pos;
    DirectX::XMFLOAT3 nrm;
    DirectX::XMFLOAT4 color;   // rgb + alpha
    DirectX::XMFLOAT4 params;  // x = pattern, y = across (0..1), z = along (metres), w = unused
};

// How a model is drawn.
struct ModelStyle {
    enum Mode : uint8_t { Lit, Hologram };
    Mode mode = Lit;
    DirectX::XMFLOAT4 tint{1, 1, 1, 1};  // Lit: multiplies material colour. Hologram: colour + alpha.
    float pattern = 1;                    // Hologram pattern (same numbers as FxVertex)
    float emissive = 0;                   // Lit: glow added on top (0..1)
    bool depthTest = true;                // Hologram: false shows through walls
    uint32_t hiddenMeshes = 0;            // bit i set: mesh i is not drawn (e.g. a prop baked into a character)
};

struct Camera {
    DirectX::XMFLOAT3 pos{};
    float yaw = 0;      // radians, 0 = +Z
    float pitch = 0;    // radians, + = up
    float fovDeg = 90;  // horizontal field of view
};

} // namespace at
