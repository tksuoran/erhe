#include "erhe_bfxr/decoder.hpp"
#include "erhe_bfxr/synth.hpp"
#include "erhe_bfxr/synth_registry.hpp"

namespace erhe::bfxr {

auto render_sound(const Sound& sound, const std::uint32_t random_seed, std::string& out_error) -> std::optional<std::vector<float>>
{
    const std::unique_ptr<Synth> synth = make_synth(sound.synth_type);
    if (!synth) {
        out_error = "Unknown synth: " + sound.synth_type;
        return {};
    }
    if (!synth->is_ported()) {
        out_error = "Synth without an implementation: " + sound.synth_type;
        return {};
    }
    synth->sanitize_params(sound.params);
    Random math_random{random_seed};
    return synth->render(math_random);
}

} // namespace erhe::bfxr
