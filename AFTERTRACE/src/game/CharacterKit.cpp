#include "game/CharacterKit.h"

#include "asset/Animation.h"
#include "asset/Retarget.h"
#include "core/Build.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "render/Renderer.h"

#include <chrono>
#include <filesystem>

using namespace DirectX;

namespace at {

namespace {

// Clip names for each CharAnim: Universal Animation Library, Ultimate Modular Characters.
// A missing outfit name means the UAL clip is retargeted onto the outfit. A missing UAL name falls back
// to the forward jog on the mannequin.
struct ClipNames {
    const char* ual;
    const char* outfit;
};
const ClipNames kClipNames[] = {
    {"Idle_Loop", "Idle"},                    {"Walk_Loop", "Walk"},
    {"Jog_Fwd_Loop", "Run"},                  {"Sprint_Loop", nullptr},
    {"Jump_Start", nullptr},                  {"Jump_Loop", nullptr},
    {"Jump_Land", nullptr},                   {"Crouch_Idle_Loop", nullptr},
    {"Crouch_Fwd_Loop", nullptr},             {"Pistol_Idle_Loop", "Idle_Gun"},
    {"Pistol_Aim_Neutral", "Idle_Gun_Pointing"}, {"Pistol_Shoot", "Idle_Gun_Shoot"},
    {"Pistol_Reload", nullptr},               {"Hit_Chest", "HitRecieve"},
    {"Death01", "Death"},                     {"Roll", "Roll"},
    {"Dance_Loop", nullptr},                  {nullptr, "Run_Back"},
    {nullptr, "Run_Left"},                    {nullptr, "Run_Right"},
};
static_assert(std::size(kClipNames) == static_cast<size_t>(CharAnim::Count), "clip table out of date");

struct OutfitInfo {
    const wchar_t* file;
    const char* name;
};
const OutfitInfo kOutfits[kOutfitCount] = {
    {L"Adventurer", "Adventurer"}, {L"Beach", "Beach"},     {L"Casual_2", "Casual"},
    {L"Casual_Hoodie", "Hoodie"},  {L"Farmer", "Farmer"},   {L"King", "King"},
    {L"Punk", "Punk"},             {L"Spacesuit", "Spacesuit"}, {L"Suit", "Suit"},
    {L"Swat", "SWAT"},             {L"Worker", "Worker"},
};

constexpr float kPlayerHeight = 1.8f;
constexpr float kOutfitBodyHeight = 1.86f;  // top of the head without hair/hats, same for every outfit

// Meshes baked into an outfit that the game does not want on it (weapons come from the guns pack).
bool hiddenMeshName(const std::string& n) { return n == "Pistol"; }

} // namespace

const char* outfitName(int outfit) {
    return outfit >= 0 && outfit < kOutfitCount ? kOutfits[outfit].name : "";
}

bool CharacterKit::loadCharacter(Renderer& r, const std::wstring& path, bool outfit, Character& c) {
    std::string error;
    if (!loadGltf(path, c.model, error)) {
        logf("Character model failed to load: %s", error.c_str());
        return false;
    }
    for (size_t i = 0; i < c.clips.size(); ++i) {
        const char* name = outfit ? kClipNames[i].outfit : kClipNames[i].ual;
        c.clips[i] = name ? c.model.findClip(name) : -1;
        if (outfit && !name && kClipNames[i].ual && mannequin_.handle >= 0) {
            const int src = mannequin_.model.findClip(kClipNames[i].ual);
            AnimClip baked;
            if (src >= 0 && retargetClip(mannequin_.model, mannequin_.model.clips[static_cast<size_t>(src)], c.model,
                                         ualToModularCharacters(), baked, error)) {
                c.model.clips.push_back(std::move(baked));
                c.clips[i] = static_cast<int>(c.model.clips.size()) - 1;
            } else {
                logf("Character: retargeting %s failed: %s", kClipNames[i].ual, error.c_str());
            }
        }
    }
    for (size_t n = 0; n < c.model.nodes.size(); ++n) {
        const ModelNode& node = c.model.nodes[n];
        if (node.mesh >= 0 && node.mesh < 32 && hiddenMeshName(node.name)) c.hiddenMeshes |= 1u << node.mesh;
    }
    const float h = c.model.boundsMax.y - c.model.boundsMin.y;
    c.scale = outfit ? kPlayerHeight / kOutfitBodyHeight : (h > 0.1f ? kPlayerHeight / h : 1.0f);
    c.handle = r.createModel(c.model);
    return c.handle >= 0;
}

// Where a gun sits in the hand: the outfits that ship with a pistol (Suit, SWAT) have it weighted to
// one finger bone, which gives the grip position. The barrel direction comes from the aiming clip:
// whatever bind-space direction that pose turns to face straight ahead is "along the barrel".
bool CharacterKit::findHold(Character& c) {
    for (const ModelNode& node : c.model.nodes) {
        if (node.mesh < 0 || !hiddenMeshName(node.name) || node.skin < 0) continue;
        const MeshData& mesh = c.model.meshes[static_cast<size_t>(node.mesh)];
        const Skin& skin = c.model.skins[static_cast<size_t>(node.skin)];
        if (mesh.vertices.empty()) continue;
        XMVECTOR mn = XMVectorReplicate(1e9f), mx = XMVectorReplicate(-1e9f);
        for (const MeshVertex& v : mesh.vertices) {
            const XMVECTOR p = XMLoadFloat3(&v.pos);
            mn = XMVectorMin(mn, p);
            mx = XMVectorMax(mx, p);
        }
        const int joint = mesh.vertices[0].joints[0];
        if (joint >= static_cast<int>(skin.joints.size())) continue;
        // The grip: the lowest part of the gun, where the hand closes.
        const float lowY = XMVectorGetY(mn) + (XMVectorGetY(mx) - XMVectorGetY(mn)) * 0.2f;
        XMVECTOR sum = XMVectorZero();
        float count = 0;
        for (const MeshVertex& v : mesh.vertices)
            if (v.pos.y <= lowY) {
                sum += XMLoadFloat3(&v.pos);
                count += 1;
            }
        XMFLOAT3 grip;
        XMStoreFloat3(&grip, count > 0 ? sum / count : (mn + mx) * 0.5f);
        c.handNode = skin.joints[static_cast<size_t>(joint)];
        const XMMATRIX ibm = XMLoadFloat4x4(&skin.inverseBind[static_cast<size_t>(joint)]);
        XMMATRIX frame = XMMatrixIdentity();  // gun space (x right, y up, z barrel) -> bind space
        const int aim = c.clips[static_cast<size_t>(CharAnim::PistolAim)];
        if (aim >= 0) {
            Pose pose;
            std::vector<XMFLOAT4X4> globals;
            restPose(c.model, pose);
            sampleClip(c.model, c.model.clips[static_cast<size_t>(aim)], 0.0f, true, pose);
            globalMatrices(c.model, pose, globals);
            XMVECTOR det;
            const XMMATRIX toBind = XMMatrixInverse(&det, ibm * XMLoadFloat4x4(&globals[static_cast<size_t>(c.handNode)]));
            const XMVECTOR fwd = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0, 0, 1, 0), toBind));
            const XMVECTOR upHint = XMVector3TransformNormal(XMVectorSet(0, 1, 0, 0), toBind);
            const XMVECTOR right = XMVector3Normalize(XMVector3Cross(upHint, fwd));
            const XMVECTOR up = XMVector3Cross(fwd, right);
            frame.r[0] = right;
            frame.r[1] = up;
            frame.r[2] = fwd;
        }
        XMStoreFloat4x4(&c.hold, frame * XMMatrixTranslation(grip.x, grip.y, grip.z) * ibm);
        c.hasHold = true;
        return true;
    }
    return false;
}

bool CharacterKit::load(Renderer& renderer, const std::wstring& dir) {
    const auto start = std::chrono::steady_clock::now();
    if (loadCharacter(renderer, dir + L"UAL1_Standard.glb", false, mannequin_))
        logf("Character: mannequin loaded, %zu clips", mannequin_.model.clips.size());
    int count = 0;
    std::error_code ec;
    for (int i = 0; i < kOutfitCount; ++i)
        if (!kWebVersion || std::filesystem::exists(filePath(dir + L"outfits\\" + kOutfits[i].file + L".gltf"), ec))
            count += loadCharacter(renderer, dir + L"outfits\\" + kOutfits[i].file + L".gltf", true, outfits_[i]);
    shareHold();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    logf("Character: %d/%d outfits loaded (%.0f ms)", count, kOutfitCount, ms);
    return loaded();
}

bool CharacterKit::loadArrived(Renderer& renderer, const std::wstring& dir) {
    for (int i = 0; i < kOutfitCount; ++i) {
        Character& c = outfits_[static_cast<size_t>(i)];
        const std::wstring path = dir + L"outfits\\" + kOutfits[i].file + L".gltf";
        std::error_code ec;
        if (c.handle >= 0 || !std::filesystem::exists(filePath(path), ec)) continue;
        if (!loadCharacter(renderer, path, true, c)) continue;
        shareHold();
        return true;
    }
    return false;
}

// Every outfit shares the rig, so the hold found on one works for all of them.
void CharacterKit::shareHold() {
    const Character* donor = nullptr;
    for (Character& c : outfits_)
        if (c.handle >= 0 && (c.hasHold || findHold(c)) && !donor) donor = &c;
    if (donor) {
        const std::string& bone = donor->model.nodes[static_cast<size_t>(donor->handNode)].name;
        for (Character& c : outfits_) {
            if (c.handle < 0 || c.hasHold) continue;
            c.handNode = c.model.findNode(bone);
            c.hold = donor->hold;
            c.hasHold = c.handNode >= 0;
        }
    }
}

bool CharacterKit::outfitLoaded(int outfit) const {
    return outfit >= 0 && outfit < kOutfitCount && outfits_[static_cast<size_t>(outfit)].handle >= 0;
}

const CharacterKit::Character& CharacterKit::pick(int outfit) const {
    return outfitLoaded(outfit) ? outfits_[static_cast<size_t>(outfit)] : mannequin_;
}

float CharacterKit::clipLength(int outfit, CharAnim a) const {
    const Character& c = pick(outfit);
    int ci = c.clips[static_cast<size_t>(a)];
    if (ci < 0) ci = c.clips[static_cast<size_t>(CharAnim::Jog)];
    return ci >= 0 ? c.model.clips[static_cast<size_t>(ci)].duration : 1.0f;
}

void CharacterKit::draw(Renderer& r, int outfit, Vec3 feet, float yaw, CharAnim a, float time,
                        const ModelStyle& style, CharAnim blendTo, float blendTime, float blend, const HeldGun* gun) {
    const Character& c = pick(outfit);
    if (c.handle < 0) return;
    auto clipFor = [&](CharAnim x) {
        int ci = c.clips[static_cast<size_t>(x)];
        return ci >= 0 ? ci : c.clips[static_cast<size_t>(CharAnim::Jog)];
    };
    restPose(c.model, pose_);
    const int ca = clipFor(a);
    if (ca >= 0) sampleClip(c.model, c.model.clips[static_cast<size_t>(ca)], time, true, pose_);
    if (blendTo != CharAnim::Count && blend > 0.001f) {
        const int cb = clipFor(blendTo);
        if (cb >= 0) {
            restPose(c.model, poseB_);
            sampleClip(c.model, c.model.clips[static_cast<size_t>(cb)], blendTime, true, poseB_);
            blendPoses(pose_, poseB_, blend, pose_);
        }
    }
    globalMatrices(c.model, pose_, globals_);
    skinMatrices(c.model, 0, globals_, skin_);
    XMFLOAT4X4 world;
    XMStoreFloat4x4(&world, XMMatrixScaling(c.scale, c.scale, c.scale) * XMMatrixRotationY(yaw) *
                                XMMatrixTranslation(feet.x, feet.y, feet.z));
    ModelStyle s = style;
    s.hiddenMeshes |= c.hiddenMeshes;
    r.drawModel(c.handle, world, globals_, skin_, s);

    if (gun && gun->handle >= 0 && c.hasHold && c.handNode >= 0 && c.handNode < static_cast<int>(globals_.size())) {
        XMFLOAT4X4 gw;
        XMStoreFloat4x4(&gw, XMLoadFloat4x4(&gun->local) * XMLoadFloat4x4(&c.hold) *
                                 XMLoadFloat4x4(&globals_[static_cast<size_t>(c.handNode)]) * XMLoadFloat4x4(&world));
        ModelStyle gs = style;
        gs.hiddenMeshes = 0;
        r.drawModelStatic(gun->handle, gw, gs);
    }
}

} // namespace at
