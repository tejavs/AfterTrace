#pragma once
// The three weapon models (Quaternius Sci-Fi Modular Guns): drawn in first person and in the hands
// of echo holograms.
#include "core/Math.h"
#include "render/RenderTypes.h"
#include "sim/Combat.h"

#include <DirectXMath.h>
#include <array>
#include <string>

namespace at {

class Renderer;

// What the first-person gun is doing this frame (all 0..1 unless noted).
struct ViewGunPose {
    int weapon = 0;
    float kick = 0;     // recoil, 1 right after a shot
    float reload = -1;  // reload progress, -1 when not reloading
    float lower = 0;    // swap: 1 = fully lowered out of view
    float bobX = 0, bobY = 0;
    float flash = 0;    // muzzle flash strength
};

class WeaponModels {
public:
    // gunsDir: assets\models\guns\ (with trailing slash).
    bool load(Renderer& r, const std::wstring& gunsDir);
    bool loaded(int weapon) const { return weapon >= 0 && weapon < kWeaponCount && guns_[weapon].handle >= 0; }
    int handle(int weapon) const { return loaded(weapon) ? guns_[weapon].handle : -1; }

    // Gun space -> a frame with the gun centred on the origin, barrel along +Z, `length` long.
    DirectX::XMMATRIX normalized(int weapon, float length) const;
    // Muzzle position in that normalized frame (for tracers and flashes).
    Vec3 muzzle(int weapon, float length) const;
    // Length of the gun when held by a character (character model units).
    static float handLength(int weapon);
    // Gun space -> grip at the origin, barrel along +Z, held size (for CharacterKit's HeldGun).
    DirectX::XMMATRIX held(int weapon) const;

    // Draws the first-person gun for `cam` (clear depth first so it never sinks into walls) and
    // returns the muzzle's world position.
    Vec3 drawFirstPerson(Renderer& r, const Camera& cam, const ViewGunPose& pose) const;
    // Muzzle position of the first-person gun without drawing it.
    Vec3 firstPersonMuzzle(const Camera& cam, const ViewGunPose& pose) const;

private:
    DirectX::XMMATRIX viewModel(const Camera& cam, const ViewGunPose& pose) const;
    struct Gun {
        int handle = -1;
        DirectX::XMFLOAT3 centre{0, 0, 0};
        DirectX::XMFLOAT3 size{1, 1, 1};
        DirectX::XMFLOAT3 muzzle{0, 0, 0};  // model space: middle of the barrel's front end
        DirectX::XMFLOAT3 grip{0, 0, 0};    // model space: bottom of the handle
    };
    std::array<Gun, kWeaponCount> guns_{};
};

} // namespace at
