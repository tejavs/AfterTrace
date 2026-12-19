#pragma once
// Wavefront OBJ + MTL loader (static props and level pieces, e.g. Quaternius Ultimate Modular Ruins).
// Produces a ModelData with one node and one mesh (one primitive per material). Like the glTF loader it
// converts the right-handed, Y-up file to the game's left-handed space by mirroring X, so a piece keeps
// its facing. Supported: v, vt, vn, f (any polygon, v / v/vt / v//vn / v/vt/vn, negative indices),
// usemtl, mtllib with newmtl / Kd / d / map_Kd. Faces without normals get flat normals.
#include "asset/Model.h"

#include <string>

namespace at {

bool loadObj(const std::wstring& path, ModelData& out, std::string& error);

} // namespace at
