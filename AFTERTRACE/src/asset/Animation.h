#pragma once
// Skeletal animation: sample clips into poses, blend, and build skinning matrices.

#include "asset/Model.h"

#include <vector>

namespace at {

struct Pose {
    std::vector<Transform> local;  // one per model node
};

void restPose(const ModelData& model, Pose& pose);

// Overwrites the nodes the clip animates. time wraps when loop is true, else clamps.
void sampleClip(const ModelData& model, const AnimClip& clip, float time, bool loop, Pose& pose);

// out = lerp/slerp(a, b, t). All three may alias.
void blendPoses(const Pose& a, const Pose& b, float t, Pose& out);

// Model-space matrix of every node.
void globalMatrices(const ModelData& model, const Pose& pose, std::vector<DirectX::XMFLOAT4X4>& out);

// Skinning matrices (inverseBind * global) for one skin, ready for the GPU.
void skinMatrices(const ModelData& model, int skin, const std::vector<DirectX::XMFLOAT4X4>& globals,
                  std::vector<DirectX::XMFLOAT4X4>& out);

} // namespace at
