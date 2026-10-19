#pragma once

#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>

#include <string>
#include <vector>

namespace Poseidon::Asset::Formats::MLOD
{
// A binarized (ODOL) model as an editable MLOD: every LOD with its points,
// normals, textured faces, named selections (with weights), named properties,
// proxies (their triangles, which ODOL drops from the faces) and the geometry
// LOD's mass. Points keep their original coordinates (ODOL stores them about
// the model's bounding centre).
std::vector<WriterLod> OdolToMlod(const std::string& path);
} // namespace Poseidon::Asset::Formats::MLOD
