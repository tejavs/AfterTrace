#include "game/WeaponModels.h"

#include "asset/Model.h"
#include "core/Log.h"
#include "render/Renderer.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace at {

namespace {

constexpr float kPi = 3.14159265f;

struct GunInfo {
    const wchar_t* file;
    float handLength;  // held by a character (character model units, the body is ~1.86 tall)
    float viewLength;  // first person (metres)
    XMFLOAT3 viewPos;  // first person: centre of the gun in view space (right, up, forward)
};
const GunInfo kGuns[kWeaponCount] = {
    {L"Pistol_1.gltf", 0.24f, 0.26f, {0.19f, -0.19f, 0.44f}},
    {L"Grenade_2.gltf", 0.42f, 0.50f, {0.20f, -0.21f, 0.50f}},
    {L"Sniper_2.gltf", 0.62f, 0.78f, {0.18f, -0.20f, 0.56f}},
};

} // namespace

bool WeaponModels::load(Renderer& r, const std::wstring& dir) {
    int count = 0;
    for (int i = 0; i < kWeaponCount; ++i) {
        ModelData m;
        std::string error;
        if (!loadGltf(dir + kGuns[i].file, m, error)) {
            logf("Weapon model %d failed to load: %s", i, error.c_str());
            continue;
        }
        Gun& g = guns_[static_cast<size_t>(i)];
        g.centre = {(m.boundsMin.x + m.boundsMax.x) * 0.5f, (m.boundsMin.y + m.boundsMax.y) * 0.5f,
                    (m.boundsMin.z + m.boundsMax.z) * 0.5f};
        g.size = {m.boundsMax.x - m.boundsMin.x, m.boundsMax.y - m.boundsMin.y, m.boundsMax.z - m.boundsMin.z};
        // The barrel ends at the gun's front (-X after loading): average the vertices there.
        float sy = 0, sz = 0;
        int n = 0;
        for (const MeshData& mesh : m.meshes)
            for (const MeshVertex& v : mesh.vertices)
                if (v.pos.x < m.boundsMin.x + g.size.x * 0.03f) {
                    sy += v.pos.y;
                    sz += v.pos.z;
                    ++n;
                }
        g.muzzle = {m.boundsMin.x, n ? sy / n : g.centre.y, n ? sz / n : g.centre.z};
        // The handle: the lowest vertices (the guns have no stock hanging lower than their grip).
        float gx = 0, gy = 0, gz = 0;
        n = 0;
        for (const MeshData& mesh : m.meshes)
            for (const MeshVertex& v : mesh.vertices)
                if (v.pos.y < m.boundsMin.y + g.size.y * 0.12f) {
                    gx += v.pos.x;
                    gy += v.pos.y;
                    gz += v.pos.z;
                    ++n;
                }
        g.grip = n ? XMFLOAT3{gx / n, gy / n, gz / n} : g.centre;
        g.handle = r.createModel(m);
        count += g.handle >= 0;
    }
    logf("Weapons: %d/%d gun models loaded", count, kWeaponCount);
    return count == kWeaponCount;
}

float WeaponModels::handLength(int weapon) {
    return weapon >= 0 && weapon < kWeaponCount ? kGuns[weapon].handLength : 0.3f;
}

XMMATRIX WeaponModels::normalized(int weapon, float length) const {
    const Gun& g = guns_[static_cast<size_t>(std::clamp(weapon, 0, kWeaponCount - 1))];
    const float s = length / std::max(0.01f, g.size.x);
    // The pack's guns point along +X in their files, which is -X after the right- to left-handed
    // conversion; a quarter turn about Y points them along +Z.
    return XMMatrixTranslation(-g.centre.x, -g.centre.y, -g.centre.z) * XMMatrixRotationY(kPi * 0.5f) *
           XMMatrixScaling(s, s, s);
}

XMMATRIX WeaponModels::held(int weapon) const {
    const Gun& g = guns_[static_cast<size_t>(std::clamp(weapon, 0, kWeaponCount - 1))];
    const float s = handLength(weapon) / std::max(0.01f, g.size.x);
    return XMMatrixTranslation(-g.grip.x, -g.grip.y, -g.grip.z) * XMMatrixRotationY(kPi * 0.5f) * XMMatrixScaling(s, s, s);
}

Vec3 WeaponModels::muzzle(int weapon, float length) const {
    const Gun& g = guns_[static_cast<size_t>(std::clamp(weapon, 0, kWeaponCount - 1))];
    XMFLOAT3 out;
    XMStoreFloat3(&out, XMVector3TransformCoord(XMLoadFloat3(&g.muzzle), normalized(weapon, length)));
    return {out.x, out.y, out.z};
}

XMMATRIX WeaponModels::viewModel(const Camera& cam, const ViewGunPose& p) const {
    const int w = std::clamp(p.weapon, 0, kWeaponCount - 1);
    const GunInfo& info = kGuns[w];
    const float dip = p.reload >= 0 ? std::sin(std::clamp(p.reload, 0.0f, 1.0f) * kPi) : 0.0f;
    const float kick = std::clamp(p.kick, 0.0f, 1.0f);
    const float lower = std::clamp(p.lower, 0.0f, 1.0f);
    // Gun-local motion: recoil pushes back and tips the muzzle up; reloading dips and rolls it;
    // swapping lowers it out of view.
    const XMMATRIX local = XMMatrixRotationZ(-dip * 0.6f) * XMMatrixRotationX(-kick * 0.16f + dip * 0.35f + lower * 0.9f) *
                           XMMatrixTranslation(info.viewPos.x + p.bobX, info.viewPos.y + p.bobY - dip * 0.10f - lower * 0.35f,
                                               info.viewPos.z - kick * 0.06f);
    const XMMATRIX camera = XMMatrixRotationX(-cam.pitch) * XMMatrixRotationY(cam.yaw) *
                            XMMatrixTranslation(cam.pos.x, cam.pos.y, cam.pos.z);
    return local * camera;
}

Vec3 WeaponModels::firstPersonMuzzle(const Camera& cam, const ViewGunPose& pose) const {
    const int w = std::clamp(pose.weapon, 0, kWeaponCount - 1);
    const Vec3 m = muzzle(w, kGuns[w].viewLength);
    XMFLOAT3 out;
    XMStoreFloat3(&out, XMVector3TransformCoord(XMVectorSet(m.x, m.y, m.z, 1), viewModel(cam, pose)));
    return {out.x, out.y, out.z};
}

Vec3 WeaponModels::drawFirstPerson(Renderer& r, const Camera& cam, const ViewGunPose& pose) const {
    const int w = std::clamp(pose.weapon, 0, kWeaponCount - 1);
    if (!loaded(w)) return {cam.pos.x, cam.pos.y, cam.pos.z};
    XMFLOAT4X4 world;
    XMStoreFloat4x4(&world, normalized(w, kGuns[w].viewLength) * viewModel(cam, pose));
    ModelStyle style;
    style.emissive = 0.05f + 0.6f * std::clamp(pose.flash, 0.0f, 1.0f);
    r.drawModelStatic(guns_[static_cast<size_t>(w)].handle, world, style);
    return firstPersonMuzzle(cam, pose);
}

} // namespace at
