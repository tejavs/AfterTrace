#include "asset/Animation.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace at {

void restPose(const ModelData& model, Pose& pose) {
    pose.local.resize(model.nodes.size());
    for (size_t i = 0; i < model.nodes.size(); ++i) pose.local[i] = model.nodes[i].local;
}

namespace {

XMFLOAT4 sampleTrack(const AnimTrack& tr, float t) {
    const auto& times = tr.times;
    if (times.size() == 1 || t <= times.front()) return tr.values.front();
    if (t >= times.back()) return tr.values.back();
    size_t hi = static_cast<size_t>(std::upper_bound(times.begin(), times.end(), t) - times.begin());
    size_t lo = hi - 1;
    if (tr.step) return tr.values[lo];
    float span = times[hi] - times[lo];
    float f = span > 1e-6f ? (t - times[lo]) / span : 0.0f;
    XMVECTOR a = XMLoadFloat4(&tr.values[lo]), b = XMLoadFloat4(&tr.values[hi]);
    XMFLOAT4 r;
    if (tr.path == AnimTrack::Rotation) XMStoreFloat4(&r, XMQuaternionNormalize(XMQuaternionSlerp(a, b, f)));
    else XMStoreFloat4(&r, XMVectorLerp(a, b, f));
    return r;
}

} // namespace

void sampleClip(const ModelData& model, const AnimClip& clip, float time, bool loop, Pose& pose) {
    if (pose.local.size() != model.nodes.size()) restPose(model, pose);
    float t = time;
    if (clip.duration > 0) {
        if (loop) {
            t = std::fmod(time, clip.duration);
            if (t < 0) t += clip.duration;
        } else {
            t = std::clamp(time, 0.0f, clip.duration);
        }
    }
    for (const AnimTrack& tr : clip.tracks) {
        if (tr.node < 0 || static_cast<size_t>(tr.node) >= pose.local.size() || tr.values.empty()) continue;
        XMFLOAT4 v = sampleTrack(tr, t);
        Transform& x = pose.local[static_cast<size_t>(tr.node)];
        switch (tr.path) {
        case AnimTrack::Translation: x.t = {v.x, v.y, v.z}; break;
        case AnimTrack::Rotation: x.r = v; break;
        case AnimTrack::Scale: x.s = {v.x, v.y, v.z}; break;
        }
    }
}

void blendPoses(const Pose& a, const Pose& b, float t, Pose& out) {
    const size_t n = std::min(a.local.size(), b.local.size());
    out.local.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const Transform &x = a.local[i], &y = b.local[i];
        Transform r;
        XMStoreFloat3(&r.t, XMVectorLerp(XMLoadFloat3(&x.t), XMLoadFloat3(&y.t), t));
        XMStoreFloat3(&r.s, XMVectorLerp(XMLoadFloat3(&x.s), XMLoadFloat3(&y.s), t));
        XMStoreFloat4(&r.r, XMQuaternionNormalize(XMQuaternionSlerp(XMLoadFloat4(&x.r), XMLoadFloat4(&y.r), t)));
        out.local[i] = r;
    }
}

void globalMatrices(const ModelData& model, const Pose& pose, std::vector<XMFLOAT4X4>& out) {
    out.resize(model.nodes.size());
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        XMMATRIX local = (i < pose.local.size() ? pose.local[i] : model.nodes[i].local).matrix();
        int parent = model.nodes[i].parent;  // parents are stored first
        XMMATRIX global = parent >= 0 ? local * XMLoadFloat4x4(&out[static_cast<size_t>(parent)]) : local;
        XMStoreFloat4x4(&out[i], global);
    }
}

void skinMatrices(const ModelData& model, int skin, const std::vector<XMFLOAT4X4>& globals, std::vector<XMFLOAT4X4>& out) {
    out.clear();
    if (skin < 0 || static_cast<size_t>(skin) >= model.skins.size()) return;
    const Skin& s = model.skins[static_cast<size_t>(skin)];
    out.resize(s.joints.size());
    for (size_t i = 0; i < s.joints.size(); ++i) {
        XMMATRIX m = XMLoadFloat4x4(&s.inverseBind[i]) * XMLoadFloat4x4(&globals[static_cast<size_t>(s.joints[i])]);
        XMStoreFloat4x4(&out[i], m);
    }
}

} // namespace at
