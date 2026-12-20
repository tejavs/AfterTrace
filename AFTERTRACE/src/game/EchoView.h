#pragma once
#include "game/CharacterKit.h"
#include "render/RenderTypes.h"
#include "sim/Collision.h"
#include "sim/Echo.h"

#include <vector>

namespace at {

// Distinct per-player colours (lobby swatches use the same ones). Shapes and patterns also differ
// per clue type so colour is never the only cue.
DirectX::XMFLOAT3 playerColor(uint8_t id);

// A hologram figure to draw with the character model (one per visible echo body).
struct EchoFigure {
    Vec3 pos;
    float yaw = 0;
    CharAnim anim = CharAnim::Idle;
    float animTime = 0;
    DirectX::XMFLOAT4 color{1, 1, 1, 1};  // rgb + alpha
    float pattern = 1;
    uint8_t player = 0;  // whose echo
    int outfit = -1;     // character to draw (-1 = mannequin); filled in by the app
    int weapon = -1;     // gun in the hand (shot echoes), -1 = none
    bool throughWalls = false;  // Pulse Scan results and the killer replay
};

// Echoes received from the host, turned into glowing geometry each frame.
// Visibility rules: shown from dueTick for `lifetime` seconds, newest `maxActive` per player,
// only with line of sight from the camera. During your Pulse Scan, echoes within its radius skip the
// line-of-sight test, and the scan's own results (history 0.75 s+ old) are shown through walls.
class EchoView {
public:
    void clear() {
        echoes_.clear();
        scanned_.clear();
        archive_.clear();
        seenIds_.clear();
        appeared_.clear();
        scanTick_ = -1e9f;
    }
    // A Pulse Scan result: shown from now for `duration` seconds, through walls.
    void addScan(Vec3 origin, float nowTick, float radius, float duration, std::vector<Echo> echoes);
    bool scanActive(float nowTick) const { return nowTick < scanTick_ + scanDuration_ * kTickRate; }
    // Echoes of `owner` that became visible (dueTick) between the two ticks, oldest first (kept ~15 s).
    std::vector<Echo> shownBetween(uint8_t owner, float fromTick, float toTick) const;
    void setSettings(const EchoSettings& s) { settings_ = s; }
    const EchoSettings& settings() const { return settings_; }
    void add(Echo e);

    // Glow geometry (trails, rings) goes to `out`. Bodies go to `figures` when given (drawn as
    // hologram characters), else they are built from glowing boxes into `out`.
    // `xray` receives glow that must be drawn without depth testing (scan results), if given.
    void build(std::vector<FxVertex>& out, std::vector<EchoFigure>* figures, const Camera& cam,
               const CollisionWorld& world, uint8_t localId, float nowTick, std::vector<FxVertex>* xray = nullptr);
    // Other players' echoes that came into view since the last call (each one once): these make a sound.
    // An echo behind a wall is never listed, so sound gives away nothing the rules hide.
    std::vector<Echo> takeAppeared() {
        std::vector<Echo> out;
        out.swap(appeared_);
        return out;
    }
    int visibleCount() const { return visible_; }
    int hiddenByWalls() const { return hidden_; }

private:
    std::vector<Echo> echoes_;
    std::vector<Echo> scanned_;
    std::vector<Echo> archive_;
    std::vector<uint32_t> seenIds_;  // visible echoes already reported by takeAppeared
    std::vector<Echo> appeared_;
    Vec3 scanOrigin_;
    float scanTick_ = -1e9f, scanRadius_ = 0, scanDuration_ = 1.5f;
    EchoSettings settings_;
    int visible_ = 0;
    int hidden_ = 0;
};

// Geometry helpers (also used by later effects).
namespace fx {
void addBox(std::vector<FxVertex>& out, Vec3 center, Vec3 size, float yaw, DirectX::XMFLOAT4 color, float pattern);
void addBody(std::vector<FxVertex>& out, Vec3 feet, float yaw, DirectX::XMFLOAT4 color, float pattern);
void addGroundRibbon(std::vector<FxVertex>& out, const std::vector<Vec3>& path, float width, DirectX::XMFLOAT3 rgb,
                     float alphaOld, float alphaNew, float pattern);
void addFacingRibbon(std::vector<FxVertex>& out, const std::vector<Vec3>& path, float width, Vec3 eye,
                     DirectX::XMFLOAT3 rgb, float alpha, float pattern);
void addRing(std::vector<FxVertex>& out, Vec3 center, float radius, float width, DirectX::XMFLOAT4 color);
// Translucent sphere shell (Snare zone), pattern 7: bright rim, rising bands, faint grid.
void addDome(std::vector<FxVertex>& out, Vec3 center, float radius, DirectX::XMFLOAT4 color);
}

} // namespace at
