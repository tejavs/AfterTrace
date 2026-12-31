#pragma once
// Player characters and their animations.
//  - Outfits: Quaternius Ultimate Modular Characters (CC0), 11 characters on one rig with their own
//    run/idle/gun/hit/death clips. Clips they lack (sprint, jump, crouch, reload, dance) are retargeted
//    from the Universal Animation Library at load time.
//  - Mannequin: Universal Animation Library (CC0), used when an outfit is missing.
// Used for echoes (as holograms), the lobby preview, the menu backdrop and debug views of other players.

#include "asset/Animation.h"
#include "asset/Model.h"
#include "core/Math.h"
#include "render/RenderTypes.h"

#include <array>
#include <string>
#include <vector>

namespace at {

class Renderer;

enum class CharAnim : uint8_t {
    Idle, Walk, Jog, Sprint, JumpStart, JumpLoop, JumpLand, CrouchIdle, CrouchWalk,
    PistolIdle, PistolAim, PistolShoot, PistolReload, HitChest, Death, Roll, Dance,
    RunBack, RunLeft, RunRight, Count
};

constexpr int kOutfitCount = 11;
const char* outfitName(int outfit);  // display name, "" when out of range

// A gun to put in a character's right hand: model handle and its frame (grip at the origin, barrel
// along +Z, in character model units).
struct HeldGun {
    int handle = -1;
    DirectX::XMFLOAT4X4 local;
};

class CharacterKit {
public:
    // charactersDir: assets\models\characters\ (with trailing slash).
    bool load(Renderer& renderer, const std::wstring& charactersDir);
    // Loads one outfit that was missing before and has arrived since (browser version). True if it did.
    bool loadArrived(Renderer& renderer, const std::wstring& charactersDir);
    bool loaded() const { return mannequin_.handle >= 0; }
    bool outfitLoaded(int outfit) const;

    float clipLength(int outfit, CharAnim a) const;

    // Draws a character standing at `feet`, facing `yaw` (0 = +Z), playing `a` at `time` seconds.
    // outfit < 0 (or not loaded) draws the mannequin. blendTo/blend mix in a second animation.
    void draw(Renderer& r, int outfit, Vec3 feet, float yaw, CharAnim a, float time, const ModelStyle& style,
              CharAnim blendTo = CharAnim::Count, float blendTime = 0, float blend = 0,
              const HeldGun* gun = nullptr);

private:
    struct Character {
        ModelData model;
        int handle = -1;
        float scale = 1.0f;
        std::array<int, static_cast<size_t>(CharAnim::Count)> clips{};
        uint32_t hiddenMeshes = 0;
        int handNode = -1;               // node the held gun follows
        DirectX::XMFLOAT4X4 hold{};      // gun frame -> hand node space
        bool hasHold = false;
    };
    static bool findHold(Character& c);
    void shareHold();
    bool loadCharacter(Renderer& r, const std::wstring& path, bool outfit, Character& c);
    const Character& pick(int outfit) const;

    Character mannequin_;
    std::array<Character, kOutfitCount> outfits_;
    Pose pose_, poseB_;
    std::vector<DirectX::XMFLOAT4X4> globals_, skin_;
};

} // namespace at
