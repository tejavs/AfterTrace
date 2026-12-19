#include "asset/Retarget.h"

#include "asset/Animation.h"

#include <cmath>

using namespace DirectX;

namespace at {

namespace {

// Bind-pose global matrix of every node of a skinned model: joints from their inverse bind matrices,
// other nodes from the rest pose.
void bindGlobals(const ModelData& m, std::vector<XMFLOAT4X4>& out) {
    Pose rest;
    restPose(m, rest);
    globalMatrices(m, rest, out);
    if (m.skins.empty()) return;
    const Skin& s = m.skins[0];
    for (size_t j = 0; j < s.joints.size() && j < s.inverseBind.size(); ++j) {
        XMMATRIX ib = XMLoadFloat4x4(&s.inverseBind[j]);
        XMStoreFloat4x4(&out[static_cast<size_t>(s.joints[j])], XMMatrixInverse(nullptr, ib));
    }
}

XMVECTOR rotationOf(const XMFLOAT4X4& m) {
    XMVECTOR s, r, t;
    XMMatrixDecompose(&s, &r, &t, XMLoadFloat4x4(&m));
    return XMQuaternionNormalize(r);
}

XMVECTOR positionOf(const XMFLOAT4X4& m) { return XMVectorSet(m._41, m._42, m._43, 1); }

// Shortest rotation taking direction a onto b (row-vector convention: rotate(a, q) == b).
XMVECTOR fromTo(XMVECTOR a, XMVECTOR b) {
    a = XMVector3Normalize(a);
    b = XMVector3Normalize(b);
    const float d = XMVectorGetX(XMVector3Dot(a, b));
    if (d > 0.99999f) return XMQuaternionIdentity();
    XMVECTOR axis = XMVector3Cross(a, b);
    if (XMVectorGetX(XMVector3LengthSq(axis)) < 1e-10f) {
        axis = XMVector3Cross(a, XMVectorSet(1, 0, 0, 0));
        if (XMVectorGetX(XMVector3LengthSq(axis)) < 1e-6f) axis = XMVector3Cross(a, XMVectorSet(0, 1, 0, 0));
    }
    axis = XMVector3Normalize(axis);
    const float angle = std::acos(std::fmax(-1.0f, std::fmin(1.0f, d)));
    XMVECTOR q = XMQuaternionRotationNormal(axis, angle);
    if (XMVectorGetX(XMVector3Dot(XMVector3Rotate(a, q), b)) < d) q = XMQuaternionRotationNormal(axis, -angle);
    return q;
}

} // namespace

bool retargetClip(const ModelData& source, const AnimClip& clip, const ModelData& target, const RetargetMap& map,
                  AnimClip& out, std::string& error, float fps) {
    if (source.skins.empty() || target.skins.empty()) {
        error = "model has no skin";
        return false;
    }
    struct Bone {
        int t = -1, s = -1, anchor = -1;
        XMFLOAT4 fix;  // G_t0 * A^-1 * G_s0^-1, applied before the source's animated rotation
        XMFLOAT3 anchorOffset{};
    };
    std::vector<XMFLOAT4X4> tBind, sBind;
    bindGlobals(target, tBind);
    bindGlobals(source, sBind);

    std::vector<Bone> bones;
    std::vector<int> boneOfTarget(target.nodes.size(), -1);
    XMVECTOR lastA = XMQuaternionIdentity();
    for (const BoneMapEntry& e : map.bones) {
        Bone b;
        b.t = target.findNode(e.target);
        b.s = source.findNode(e.source);
        if (b.t < 0 || b.s < 0) {
            error = "missing bone " + (b.t < 0 ? e.target : e.source);
            return false;
        }
        XMVECTOR a = lastA;
        if (!e.targetTip.empty()) {
            const int tt = target.findNode(e.targetTip), st = source.findNode(e.sourceTip);
            if (tt < 0 || st < 0) {
                error = "missing tip bone for " + e.target;
                return false;
            }
            XMVECTOR dt = positionOf(tBind[static_cast<size_t>(tt)]) - positionOf(tBind[static_cast<size_t>(b.t)]);
            XMVECTOR ds = positionOf(sBind[static_cast<size_t>(st)]) - positionOf(sBind[static_cast<size_t>(b.s)]);
            a = fromTo(ds, dt);
            lastA = a;
        }
        const XMVECTOR gt0 = rotationOf(tBind[static_cast<size_t>(b.t)]);
        const XMVECTOR gs0 = rotationOf(sBind[static_cast<size_t>(b.s)]);
        XMStoreFloat4(&b.fix, XMQuaternionMultiply(XMQuaternionMultiply(gt0, XMQuaternionInverse(a)), XMQuaternionInverse(gs0)));
        if (!e.anchor.empty()) {
            b.anchor = target.findNode(e.anchor);
            if (b.anchor < 0) {
                error = "missing anchor " + e.anchor;
                return false;
            }
            XMMATRIX inv = XMMatrixInverse(nullptr, XMLoadFloat4x4(&tBind[static_cast<size_t>(b.anchor)]));
            XMStoreFloat3(&b.anchorOffset, XMVector3TransformCoord(positionOf(tBind[static_cast<size_t>(b.t)]), inv));
        }
        boneOfTarget[static_cast<size_t>(b.t)] = static_cast<int>(bones.size());
        bones.push_back(b);
    }
    const int tHips = target.findNode(map.targetHips), sHips = source.findNode(map.sourceHips);
    if (tHips < 0 || sHips < 0) {
        error = "missing hips";
        return false;
    }
    const XMVECTOR tHips0 = positionOf(tBind[static_cast<size_t>(tHips)]);
    const XMVECTOR sHips0 = positionOf(sBind[static_cast<size_t>(sHips)]);
    const float hipScale = XMVectorGetY(sHips0) > 0.01f ? XMVectorGetY(tHips0) / XMVectorGetY(sHips0) : 1.0f;

    Pose tRest, sPose;
    restPose(target, tRest);
    std::vector<XMFLOAT4X4> tRestGlobals, sGlobals;
    globalMatrices(target, tRest, tRestGlobals);

    out = {};
    out.name = clip.name;
    out.duration = clip.duration;
    // One rotation track per mapped bone, translation tracks for the hips and anchored bones.
    std::vector<int> rotTrack(target.nodes.size(), -1), posTrack(target.nodes.size(), -1);
    for (const Bone& b : bones) {
        rotTrack[static_cast<size_t>(b.t)] = static_cast<int>(out.tracks.size());
        out.tracks.push_back({b.t, AnimTrack::Rotation, false, {}, {}});
        if (b.t == tHips || b.anchor >= 0) {
            posTrack[static_cast<size_t>(b.t)] = static_cast<int>(out.tracks.size());
            out.tracks.push_back({b.t, AnimTrack::Translation, false, {}, {}});
        }
    }

    const int frames = std::max(2, static_cast<int>(std::ceil(clip.duration * fps)) + 1);
    std::vector<XMFLOAT4X4> tGlobals(target.nodes.size());
    for (int f = 0; f < frames; ++f) {
        const float time = std::fmin(clip.duration, static_cast<float>(f) / fps);
        restPose(source, sPose);
        sampleClip(source, clip, time, false, sPose);
        globalMatrices(source, sPose, sGlobals);

        // Anchored bones (e.g. IK-driven feet parented to the root) are placed after their anchor.
        auto process = [&](size_t i) {
            const ModelNode& node = target.nodes[i];
            const XMMATRIX parent = node.parent >= 0 ? XMLoadFloat4x4(&tGlobals[static_cast<size_t>(node.parent)])
                                                     : XMMatrixIdentity();
            const int bi = boneOfTarget[i];
            if (bi < 0) {
                XMStoreFloat4x4(&tGlobals[i], tRest.local[i].matrix() * parent);
                return;
            }
            const Bone& b = bones[static_cast<size_t>(bi)];
            const XMVECTOR q = XMQuaternionNormalize(
                XMQuaternionMultiply(XMLoadFloat4(&b.fix), rotationOf(sGlobals[static_cast<size_t>(b.s)])));
            XMVECTOR pos;
            if (static_cast<int>(i) == tHips) {
                pos = tHips0 + (positionOf(sGlobals[static_cast<size_t>(sHips)]) - sHips0) * hipScale;
            } else if (b.anchor >= 0) {
                pos = XMVector3TransformCoord(XMLoadFloat3(&b.anchorOffset),
                                              XMLoadFloat4x4(&tGlobals[static_cast<size_t>(b.anchor)]));
            } else {
                pos = XMVector3TransformCoord(XMLoadFloat3(&tRest.local[i].t), parent);
            }
            XMVECTOR gs, gr, gt;
            XMMatrixDecompose(&gs, &gr, &gt, XMLoadFloat4x4(&tRestGlobals[i]));
            const XMMATRIX global = XMMatrixScalingFromVector(gs) * XMMatrixRotationQuaternion(q) *
                                    XMMatrixTranslationFromVector(XMVectorSetW(pos, 1));
            XMStoreFloat4x4(&tGlobals[i], global);

            // Local = global * inverse(parent global).
            const XMMATRIX local = global * XMMatrixInverse(nullptr, parent);
            XMVECTOR ls, lr, lt;
            XMMatrixDecompose(&ls, &lr, &lt, local);
            lr = XMQuaternionNormalize(lr);
            AnimTrack& rt = out.tracks[static_cast<size_t>(rotTrack[i])];
            if (!rt.values.empty()) {  // keep neighbouring keys in the same hemisphere
                XMVECTOR prev = XMLoadFloat4(&rt.values.back());
                if (XMVectorGetX(XMVector4Dot(prev, lr)) < 0) lr = XMVectorNegate(lr);
            }
            rt.times.push_back(time);
            rt.values.emplace_back();
            XMStoreFloat4(&rt.values.back(), lr);
            if (posTrack[i] >= 0) {
                AnimTrack& pt = out.tracks[static_cast<size_t>(posTrack[i])];
                pt.times.push_back(time);
                pt.values.emplace_back();
                XMStoreFloat4(&pt.values.back(), lt);
            }
        };
        for (size_t i = 0; i < target.nodes.size(); ++i)
            if (boneOfTarget[i] < 0 || bones[static_cast<size_t>(boneOfTarget[i])].anchor < 0) process(i);
        for (const Bone& b : bones)
            if (b.anchor >= 0) process(static_cast<size_t>(b.t));
    }
    return true;
}

const RetargetMap& ualToModularCharacters() {
    static const RetargetMap map = [] {
        RetargetMap m;
        m.targetHips = "Body";
        m.sourceHips = "pelvis";
        m.bones = {
            {"Body", "pelvis", "", "", ""},
            {"Abdomen", "spine_01", "Torso", "spine_02", ""},
            {"Torso", "spine_02", "Chest", "spine_03", ""},
            {"Chest", "spine_03", "Neck", "neck_01", ""},
            {"Neck", "neck_01", "Head", "Head", ""},
            {"Head", "Head", "", "", ""},
            {"Shoulder.L", "clavicle_l", "UpperArm.L", "upperarm_l", ""},
            {"UpperArm.L", "upperarm_l", "LowerArm.L", "lowerarm_l", ""},
            {"LowerArm.L", "lowerarm_l", "Wrist.L", "hand_l", ""},
            {"Wrist.L", "hand_l", "", "", ""},
            {"Shoulder.R", "clavicle_r", "UpperArm.R", "upperarm_r", ""},
            {"UpperArm.R", "upperarm_r", "LowerArm.R", "lowerarm_r", ""},
            {"LowerArm.R", "lowerarm_r", "Wrist.R", "hand_r", ""},
            {"Wrist.R", "hand_r", "", "", ""},
            {"UpperLeg.L", "thigh_l", "LowerLeg.L", "calf_l", ""},
            {"LowerLeg.L", "calf_l", "Foot.L", "foot_l", ""},
            {"Foot.L", "foot_l", "", "", "LowerLeg.L"},
            {"UpperLeg.R", "thigh_r", "LowerLeg.R", "calf_r", ""},
            {"LowerLeg.R", "calf_r", "Foot.R", "foot_r", ""},
            {"Foot.R", "foot_r", "", "", "LowerLeg.R"},
        };
        return m;
    }();
    return map;
}

} // namespace at
