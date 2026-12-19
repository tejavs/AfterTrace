#pragma once
// Animation retargeting between skeletons with different bone names, proportions and rest poses
// (used to give Quaternius' Ultimate Modular Characters the Universal Animation Library's jump,
// crouch and sprint clips).
//
// For each mapped bone the target is rotated so its bone direction (towards `tip`) matches the
// source bone's animated direction: G_t(t) = G_t0 * A^-1 * G_s0^-1 * G_s(t), where G_*0 are bind-pose
// global rotations and A rotates the source's bind direction onto the target's. Bones without a tip
// reuse the correction of the closest mapped bone listed before them. Unmapped bones keep their rest
// local transform. The hips move by the source's offset from its bind pose, scaled by hip height.
#include "asset/Model.h"

#include <string>
#include <vector>

namespace at {

struct BoneMapEntry {
    std::string target, source;
    std::string targetTip, sourceTip;  // child bones defining the bone direction (empty: inherit)
    std::string anchor;                // target bone this one is attached to when that is not its parent
};

struct RetargetMap {
    std::string targetHips, sourceHips;  // root of the moving body
    std::vector<BoneMapEntry> bones;     // parents before children
};

// Bakes `clip` (from `source`) onto `target`'s skeleton at `fps`. Returns false if a mapped bone
// is missing or a model has no skin.
bool retargetClip(const ModelData& source, const AnimClip& clip, const ModelData& target, const RetargetMap& map,
                  AnimClip& out, std::string& error, float fps = 30.0f);

// Bone map from the Universal Animation Library (UE-style names) to Ultimate Modular Characters.
const RetargetMap& ualToModularCharacters();

} // namespace at
