// Asset pipeline tests: JSON reader, glTF loader and skeletal animation, using the shipped
// character model. Exit code 0 = all passed.

#include "asset/Animation.h"
#include "asset/Model.h"
#include "asset/Obj.h"
#include "asset/Retarget.h"
#include "asset/Wav.h"
#include "audio/Mix.h"
#include "core/Config.h"
#include "core/Json.h"
#include "render/Cull.h"

#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

using namespace at;
using namespace DirectX;

namespace {

int g_failures = 0, g_checks = 0;

void check(bool ok, const char* what, double value = 0) {
    ++g_checks;
    std::printf("  [%s] %s (value %.4f)\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok) ++g_failures;
}

std::wstring widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

XMFLOAT3 nodePos(const std::vector<XMFLOAT4X4>& g, int node) {
    return {g[static_cast<size_t>(node)]._41, g[static_cast<size_t>(node)]._42, g[static_cast<size_t>(node)]._43};
}

// Skins every vertex of every skinned mesh with the given pose and returns the bounds.
void skinnedBounds(const ModelData& m, const Pose& pose, XMFLOAT3& mn, XMFLOAT3& mx) {
    std::vector<XMFLOAT4X4> globals, skin;
    globalMatrices(m, pose, globals);
    skinMatrices(m, 0, globals, skin);
    mn = {1e9f, 1e9f, 1e9f};
    mx = {-1e9f, -1e9f, -1e9f};
    for (const MeshData& mesh : m.meshes)
        for (const MeshVertex& v : mesh.vertices) {
            XMVECTOR p = XMLoadFloat3(&v.pos), acc = XMVectorZero();
            const float w[4] = {v.weights.x, v.weights.y, v.weights.z, v.weights.w};
            for (int k = 0; k < 4; ++k)
                if (w[k] > 0) acc += XMVector3Transform(p, XMLoadFloat4x4(&skin[v.joints[k]])) * w[k];
            XMFLOAT3 q;
            XMStoreFloat3(&q, acc);
            mn = {std::min(mn.x, q.x), std::min(mn.y, q.y), std::min(mn.z, q.z)};
            mx = {std::max(mx.x, q.x), std::max(mx.y, q.y), std::max(mx.z, q.z)};
        }
}

} // namespace

int main() {
    std::printf("JSON reader\n");
    {
        Json j;
        bool ok = Json::parse(R"({"a": [1, -2.5e1, true, null], "s": "x\"é\n", "o": {"k": {}}})", j);
        check(ok, "parses a nested document");
        check(j["a"].size() == 4 && j["a"][1].num() == -25.0 && j["a"][2].boolean() && j["a"][3].isNull(), "arrays, numbers, literals");
        check(j["s"].str() == "x\"\xC3\xA9\n", "string escapes and \\u to UTF-8");
        check(j["o"]["k"].isObject() && j["missing"]["deeper"].isNull(), "missing keys are null, not a crash");
        Json bad;
        std::string err;
        check(!Json::parse("{\"a\": [1, 2}", bad, &err) && !err.empty(), "rejects malformed input with a message");
    }

    std::printf("Character model (Universal Animation Library mannequin)\n");
    const std::string root = AT_SOURCE_DIR;
    ModelData m;
    std::string error;
    bool loaded = loadGltf(widen(root + "/assets/models/characters/UAL1_Standard.glb"), m, error);
    check(loaded, ("loads UAL1_Standard.glb " + error).c_str());
    if (!loaded) return 1;
    size_t verts = 0;
    for (const MeshData& mesh : m.meshes) verts += mesh.vertices.size();
    std::printf("  %zu nodes, %zu meshes, %zu vertices, %zu skins, %zu clips\n", m.nodes.size(), m.meshes.size(), verts,
                m.skins.size(), m.clips.size());
    check(m.skins.size() == 1 && m.skins[0].joints.size() == 65, "one skin with 65 joints", m.skins.empty() ? 0 : static_cast<double>(m.skins[0].joints.size()));
    check(m.clips.size() == 43, "43 animation clips", static_cast<double>(m.clips.size()));
    const char* needed[] = {"Idle_Loop", "Jog_Fwd_Loop", "Sprint_Loop", "Walk_Loop", "Jump_Start", "Jump_Loop", "Jump_Land",
                            "Crouch_Idle_Loop", "Pistol_Idle_Loop", "Pistol_Shoot", "Pistol_Aim_Neutral", "Hit_Chest", "Death01"};
    bool all = true;
    for (const char* n : needed)
        if (m.findClip(n) < 0) {
            std::printf("    missing clip %s\n", n);
            all = false;
        }
    check(all, "all clips the game uses are present");
    bool parentsFirst = true;
    for (size_t i = 0; i < m.nodes.size(); ++i) parentsFirst = parentsFirst && m.nodes[i].parent < static_cast<int>(i);
    check(parentsFirst, "nodes ordered parents-first");
    float height = m.boundsMax.y - m.boundsMin.y;
    check(height > 1.7f && height < 1.95f && std::fabs(m.boundsMin.y) < 0.05f, "about 1.8 m tall, feet at y = 0", height);

    Pose rest;
    restPose(m, rest);
    std::vector<XMFLOAT4X4> globals, skin;
    globalMatrices(m, rest, globals);
    skinMatrices(m, 0, globals, skin);
    float worst = 0;
    for (const XMFLOAT4X4& s : skin)
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) worst = std::max(worst, std::fabs(s.m[r][c] - (r == c ? 1.0f : 0.0f)));
    check(worst < 1e-3f, "rest pose reproduces the bind pose (skin matrices = identity)", worst);

    // Orientation after the right-to-left-handed conversion: faces +Z, left hand on -X.
    const int handL = m.findNode("hand_l"), handR = m.findNode("hand_r"), toeL = m.findNode("ball_l"), footL = m.findNode("foot_l");
    check(handL >= 0 && handR >= 0 && toeL >= 0 && footL >= 0, "found hand and foot bones");
    if (handL >= 0 && handR >= 0 && toeL >= 0 && footL >= 0) {
        XMFLOAT3 hl = nodePos(globals, handL), hr = nodePos(globals, handR), tl = nodePos(globals, toeL), fl = nodePos(globals, footL);
        std::printf("    hand_l %.2f %.2f %.2f  hand_r %.2f %.2f %.2f  foot_l z %.3f  ball_l z %.3f\n", hl.x, hl.y, hl.z, hr.x, hr.y, hr.z, fl.z, tl.z);
        check(tl.z > fl.z, "toes point to +Z (model faces yaw 0)", tl.z - fl.z);
        check(hl.x < 0 && hr.x > 0, "left hand on the left (-X), not mirrored", hl.x);
    }

    std::printf("Animation\n");
    const AnimClip& jog = m.clips[static_cast<size_t>(m.findClip("Jog_Fwd_Loop"))];
    check(jog.duration > 0.3f && jog.duration < 3.0f, "jog loop has a sensible length", jog.duration);
    Pose a = rest, b = rest, c = rest;
    sampleClip(m, jog, 0.1f, true, a);
    sampleClip(m, jog, 0.1f + jog.duration, true, b);
    sampleClip(m, jog, 0.1f + jog.duration * 0.5f, true, c);
    float loopDiff = 0, halfDiff = 0;
    for (size_t i = 0; i < a.local.size(); ++i) {
        XMVECTOR qa = XMLoadFloat4(&a.local[i].r);
        loopDiff = std::max(loopDiff, XMVectorGetX(XMVector4Length(qa - XMLoadFloat4(&b.local[i].r))));
        halfDiff = std::max(halfDiff, XMVectorGetX(XMVector4Length(qa - XMLoadFloat4(&c.local[i].r))));
    }
    check(loopDiff < 1e-4f, "looping wraps exactly one period later", loopDiff);
    check(halfDiff > 0.05f, "half a cycle later the pose has changed", halfDiff);
    XMFLOAT3 mn, mx;
    skinnedBounds(m, a, mn, mx);
    check(mx.y - mn.y > 1.4f && mx.y - mn.y < 2.0f && mx.x - mn.x < 1.6f, "jogging body stays human-sized (no exploded bones)", mx.y - mn.y);

    Pose blended;
    blendPoses(a, c, 0.5f, blended);
    bool normal = true;
    for (const Transform& t : blended.local) normal = normal && std::fabs(XMVectorGetX(XMVector4Length(XMLoadFloat4(&t.r))) - 1) < 1e-3f;
    check(normal, "blended rotations stay normalised");

    std::printf("Outfits (Ultimate Modular Men)\n");
    {
        const char* outfits[] = {"Adventurer", "Beach", "Casual_2", "Casual_Hoodie", "Farmer", "King",
                                 "Punk", "Spacesuit", "Suit", "Swat", "Worker"};
        const char* clips[] = {"Idle", "Idle_Neutral", "Walk", "Run", "Run_Back", "Run_Left", "Run_Right",
                               "Idle_Gun", "Gun_Shoot", "Run_Shoot", "HitRecieve", "Death", "Roll"};
        int ok = 0;
        for (const char* o : outfits) {
            ModelData cm;
            std::string err;
            if (!loadGltf(widen(root + "/assets/models/characters/outfits/" + o + ".gltf"), cm, err)) {
                std::printf("    %s: %s\n", o, err.c_str());
                continue;
            }
            bool good = cm.skins.size() == 1 && cm.skins[0].joints.size() == 62;
            for (const char* cl : clips) good = good && cm.findClip(cl) >= 0;
            const float h = cm.boundsMax.y - cm.boundsMin.y;
            good = good && h > 1.8f && h < 2.0f && std::fabs(cm.boundsMin.y) < 0.05f;
            Pose rp;
            restPose(cm, rp);
            std::vector<XMFLOAT4X4> g;
            globalMatrices(cm, rp, g);
            int hl = cm.findNode("Wrist.L"), hr = cm.findNode("Wrist.R"), ft = cm.findNode("Foot.L"), toe = cm.findNode("PT.L");
            good = good && hl >= 0 && hr >= 0 && ft >= 0;
            if (good) good = nodePos(g, hl).x < 0 && nodePos(g, hr).x > 0;
            if (!good) std::printf("    %s: unexpected (height %.2f)\n", o, h);
            if (good && std::string(o) == "Swat")
                std::printf("    Swat: wrist_l x %.2f, foot z %.3f, PT.L z %.3f, height %.2f\n", nodePos(g, hl).x,
                            nodePos(g, ft).z, toe >= 0 ? nodePos(g, toe).z : 0.0f, h);
            ok += good;
        }
        check(ok == 11, "all 11 outfits load with 62 joints, the 13 clips used, ~1.9 m, left hand on the left", ok);
    }

    std::printf("OBJ pieces (Ultimate Modular Ruins)\n");
    {
        ModelData wall, stairs;
        std::string err;
        const bool ok = loadObj(widen(root + "/assets/models/ruins/Wall.obj"), wall, err) &&
                        loadObj(widen(root + "/assets/models/ruins/Stairs.obj"), stairs, err);
        check(ok && wall.meshes.size() == 1 && wall.meshes[0].indices.size() >= 608 * 3 &&
                  wall.materials.size() == 2,
              "wall piece loads (608 polygons, 2 materials from its .mtl)", ok ? static_cast<float>(wall.materials.size()) : 0);
        check(ok && std::fabs(wall.boundsMin.x + 1) < 0.02f && std::fabs(wall.boundsMax.y - 2) < 0.02f &&
                  std::fabs(wall.boundsMin.z + 0.25f) < 0.02f,
              "wall is 2 x 2 m, back face at z -0.25", ok ? wall.boundsMax.x - wall.boundsMin.x : 0);
        // Mirrored like glTF: the stairs rise towards -x in game space.
        float highX = 0, highY = -9;
        if (ok)
            for (const MeshVertex& v : stairs.meshes[0].vertices) {
                if (std::fabs(v.pos.z) > 0.7f) continue;
                if (v.pos.y > highY) { highY = v.pos.y; highX = v.pos.x; }
            }
        check(ok && highX < -0.5f, "stairs rise towards -x after mirroring (matches kit collision)", highX);
        float worstN = 0;
        if (ok)
            for (const MeshVertex& v : wall.meshes[0].vertices)
                worstN = std::fmax(worstN, std::fabs(std::sqrt(v.nrm.x * v.nrm.x + v.nrm.y * v.nrm.y + v.nrm.z * v.nrm.z) - 1));
        check(ok && worstN < 0.01f, "normals are unit length", worstN);
    }

    std::printf("Retargeting (Universal Animation Library -> Swat)\n");
    {
        ModelData swat;
        std::string err;
        const bool ok = loaded && loadGltf(widen(root + "/assets/models/characters/outfits/Swat.gltf"), swat, err);
        const char* clips[] = {"Jump_Loop", "Crouch_Idle_Loop", "Sprint_Loop", "Jump_Land"};
        // Bone pairs (target from/to, source from/to) whose directions must match.
        const char* pairs[][4] = {{"UpperArm.L", "LowerArm.L", "upperarm_l", "lowerarm_l"},
                                  {"LowerArm.R", "Wrist.R", "lowerarm_r", "hand_r"},
                                  {"UpperLeg.L", "LowerLeg.L", "thigh_l", "calf_l"},
                                  {"LowerLeg.R", "Foot.R", "calf_r", "foot_r"},
                                  {"Abdomen", "Chest", "spine_01", "spine_03"}};
        float dirWorst = 1.0f;
        int baked = 0;
        float crouchDrop = 0, crouchDropSrc = 0;
        for (const char* name : clips) {
            const int ci = ok ? m.findClip(name) : -1;
            AnimClip out;
            if (ci < 0 || !retargetClip(m, m.clips[static_cast<size_t>(ci)], swat, ualToModularCharacters(), out, err)) {
                std::printf("    %s: %s\n", name, err.c_str());
                continue;
            }
            ++baked;
            for (float frac : {0.0f, 0.37f, 0.81f}) {
                const float t = out.duration * frac;
                Pose sp, tp;
                restPose(m, sp);
                sampleClip(m, m.clips[static_cast<size_t>(ci)], t, false, sp);
                restPose(swat, tp);
                sampleClip(swat, out, t, false, tp);
                std::vector<XMFLOAT4X4> sg, tg;
                globalMatrices(m, sp, sg);
                globalMatrices(swat, tp, tg);
                for (auto& pr : pairs) {
                    auto v = [](XMFLOAT3 p) { return XMLoadFloat3(&p); };
                    XMVECTOR dt = v(nodePos(tg, swat.findNode(pr[1]))) - v(nodePos(tg, swat.findNode(pr[0])));
                    XMVECTOR ds = v(nodePos(sg, m.findNode(pr[3]))) - v(nodePos(sg, m.findNode(pr[2])));
                    dirWorst = std::fmin(dirWorst, XMVectorGetX(XMVector3Dot(XMVector3Normalize(dt), XMVector3Normalize(ds))));
                }
                if (std::string(name) == "Crouch_Idle_Loop" && frac == 0.37f) {
                    Pose sr, tr;
                    restPose(m, sr);
                    restPose(swat, tr);
                    std::vector<XMFLOAT4X4> srg, trg;
                    globalMatrices(m, sr, srg);
                    globalMatrices(swat, tr, trg);
                    crouchDropSrc = 1.0f - nodePos(sg, m.findNode("pelvis")).y / nodePos(srg, m.findNode("pelvis")).y;
                    crouchDrop = 1.0f - nodePos(tg, swat.findNode("Body")).y / nodePos(trg, swat.findNode("Body")).y;
                }
            }
        }
        check(baked == 4, "jump, crouch, sprint and landing clips retarget onto the outfit rig", static_cast<float>(baked));
        check(dirWorst > 0.97f, "arm, leg and spine directions match the source animation", dirWorst);
        check(crouchDrop > 0.2f && std::fabs(crouchDrop - crouchDropSrc) < 0.08f, "crouch lowers the hips like the source",
              crouchDrop);
    }

    std::printf("Weapon models (Sci-Fi Modular Guns)\n");
    {
        const char* guns[3] = {"Pistol_1.gltf", "Grenade_2.gltf", "Sniper_2.gltf"};
        float lengths[3] = {};
        for (int i = 0; i < 3; ++i) {
            ModelData g;
            std::string gerr;
            const bool ok = loadGltf(widen(root + "/assets/models/guns/" + guns[i]), g, gerr);
            check(ok && !g.meshes.empty(), (std::string("loads ") + guns[i] + " " + gerr).c_str());
            if (!ok) continue;
            lengths[i] = g.boundsMax.x - g.boundsMin.x;
            // Barrel at -X after loading: that end is thinner than the back (where the grip and body are).
            float frontH0 = 1e9f, frontH1 = -1e9f, backH0 = 1e9f, backH1 = -1e9f;
            for (const MeshData& mesh : g.meshes)
                for (const MeshVertex& v : mesh.vertices) {
                    if (v.pos.x < g.boundsMin.x + lengths[i] * 0.05f) {
                        frontH0 = std::min(frontH0, v.pos.y);
                        frontH1 = std::max(frontH1, v.pos.y);
                    }
                    if (v.pos.x > g.boundsMax.x - lengths[i] * 0.05f) {
                        backH0 = std::min(backH0, v.pos.y);
                        backH1 = std::max(backH1, v.pos.y);
                    }
                }
            check(frontH1 - frontH0 < backH1 - backH0, (std::string(guns[i]) + ": muzzle end is at -X").c_str(),
                  frontH1 - frontH0);
        }
        check(lengths[0] < lengths[1] && lengths[1] < lengths[2], "pistol < scatter blaster < rail shooter in length");
    }

    std::printf("View culling\n");
    {
        XMFLOAT4X4 vp;  // at the origin, looking along +Z, 90 degrees wide
        XMStoreFloat4x4(&vp, XMMatrixLookToLH(XMVectorZero(), XMVectorSet(0, 0, 1, 0), XMVectorSet(0, 1, 0, 0)) *
                                 XMMatrixPerspectiveFovLH(XM_PIDIV2, 1.0f, 0.05f, 400.0f));
        const Frustum f(vp);
        auto box = [&](float x, float y, float z) { return f.sees({x - 1, y - 1, z - 1}, {x + 1, y + 1, z + 1}); };
        check(box(0, 0, 10) && box(9.5f, 0, 10) && box(0, 0, 0), "boxes in view, at the edge and around the camera are drawn");
        check(!box(0, 0, -10) && !box(20, 0, 10) && !box(-20, 0, 10) && !box(0, 20, 10) && !box(0, 0, 500),
              "boxes behind, beside, above and too far are not");
    }

    std::printf("Sounds\n");
    {
        const std::wstring dir = widen(std::string(AT_SOURCE_DIR) + "/assets/audio/");
        Config list;
        check(list.load(dir + L"sounds.cfg"), "sounds.cfg loads");
        // Every sound the game asks for (src/game/App.cpp).
        const char* names[] = {"shot_pistol", "shot_scatter", "shot_rail", "reload", "reload_done", "swap", "step", "jump",
                               "land", "scan", "clone", "throw", "pickup", "snare_burst", "hit", "headshot", "blocked",
                               "kill", "hurt", "death", "respawn", "body", "countdown", "go", "last_seconds",
                               "sudden_death", "round_win", "round_lose", "victory", "defeat", "draw", "echo_steps",
                               "echo_idle", "ui_click"};
        int missing = 0, bad = 0, files = 0;
        float longest = 0, peak = 0;
        for (const char* n : names) {
            std::istringstream line(list.getString(n, ""));
            float volume = 0, jitter = 0;
            line >> volume >> jitter;
            std::string f;
            int variants = 0;
            while (line >> f) {
                ++variants;
                ++files;
                WavData w;
                std::string wavError;
                if (!loadWav(dir + widen(f), w, wavError) || w.rate != 44100) {
                    std::printf("  %s: %s\n", f.c_str(), wavError.c_str());
                    ++bad;
                    continue;
                }
                longest = std::max(longest, static_cast<float>(w.samples.size()) / 44100.0f);
                for (int16_t v : w.samples) peak = std::max(peak, std::abs(static_cast<float>(v)) / 32768.0f);
            }
            if (variants == 0 || volume <= 0 || volume > 1) {
                std::printf("  %s: missing or bad volume\n", n);
                ++missing;
            }
        }
        check(missing == 0, "every sound the game plays is listed", missing);
        check(bad == 0, "every sound file is 44.1 kHz 16-bit mono", files);
        check(longest < 1.5f, "sounds are short (s)", longest);
        check(peak < 0.97f, "no sound is clipped", peak);

        WavData w;
        std::string wavError;
        check(!parseWav("RIFF", w, wavError) && !parseWav("RIFF....WAVEdata\xff\xff\xff\x7f", w, wavError),
              "broken WAV files are refused");

        const Vec3 ear{0, 1.6f, 0};  // facing +Z, right is +X
        const StereoGain r = positionalGain(ear, 0, {10, 1.6f, 0}), l = positionalGain(ear, 0, {-10, 1.6f, 0});
        check(r.right > r.left * 3 && l.left > l.right * 3, "sounds pan to the side they come from", r.right);
        const StereoGain turned = positionalGain(ear, 3.14159265f, {10, 1.6f, 0});
        check(turned.left > turned.right * 3, "turning round swaps the sides", turned.left);
        const StereoGain f = positionalGain(ear, 0, {0, 1.6f, 10}), n2 = positionalGain(ear, 0, {0, 1.6f, 3});
        check(std::fabs(f.left - f.right) < 0.01f && n2.left > f.left, "ahead is centred, nearer is louder", n2.left);
        const StereoGain gone = positionalGain(ear, 0, {0, 1.6f, 60});
        check(gone.left == 0 && gone.right == 0, "silent beyond 45 m");
    }

    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
