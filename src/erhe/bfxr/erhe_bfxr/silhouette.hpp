#pragma once

#include <span>
#include <vector>

namespace erhe::bfxr {

// SynthBase.generateSilhouette(): the maximum and the minimum of each bar, one after the other.
// A height above the sample count gives fewer bars.
void generate_silhouette(std::span<const float> samples, int height, std::vector<double>& out_silhouette);

} // namespace erhe::bfxr
