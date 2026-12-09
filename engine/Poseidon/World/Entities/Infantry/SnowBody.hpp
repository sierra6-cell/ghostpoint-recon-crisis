#pragma once

#include <Poseidon/World/Simulation/Animation/RtAnimation.hpp>

namespace Poseidon
{
// A man's model, each graphic LOD: where lying and kneeling in the snow or mud
// dirties him (Shape::_snowBody), from his skeleton's knees, elbows and hips;
// his arms and head marked for the snow on him (seasons, step 3).
void ComputeSnowBody(LODShape* lShape, const Skeleton* skeleton, const WeightInfo& weights);
} // namespace Poseidon
