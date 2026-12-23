#include "erhe_bfxr/silhouette.hpp"

#include "erhe_bfxr/js_math.hpp"

namespace erhe::bfxr {

void generate_silhouette(const std::span<const float> samples, const int height, std::vector<double>& out_silhouette)
{
    out_silhouette.clear();

    double       current_bar = 0.0;
    double       current_max = js::read(samples, 0.0);
    double       current_min = current_max;
    const double length      = static_cast<double>(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const double value = samples[i];
        if ((static_cast<double>(i) / length) > (current_bar / static_cast<double>(height))) {
            if (js::abs(current_max - current_min) < 0.01) {
                current_max += 0.005;
                current_min -= 0.005;
            }
            out_silhouette.push_back(current_max);
            out_silhouette.push_back(current_min);
            current_bar += 1.0;
            current_min = value;
            current_max = value;
        } else {
            if (value < current_min) {
                current_min = value;
            }
            if (value > current_max) {
                current_max = value;
            }
        }
    }
    out_silhouette.push_back(current_max);
    out_silhouette.push_back(current_min);
}

} // namespace erhe::bfxr
