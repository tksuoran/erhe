#include "erhe_bfxr/synth_registry.hpp"

#include "erhe_bfxr/synths/bfxr.hpp"
#include "erhe_bfxr/synths/birdr.hpp"
#include "erhe_bfxr/synths/boomr.hpp"
#include "erhe_bfxr/synths/bouncr.hpp"
#include "erhe_bfxr/synths/breathr.hpp"
#include "erhe_bfxr/synths/choirr.hpp"
#include "erhe_bfxr/synths/clonkr.hpp"
#include "erhe_bfxr/synths/crittr.hpp"
#include "erhe_bfxr/synths/fractr.hpp"
#include "erhe_bfxr/synths/glitchr.hpp"
#include "erhe_bfxr/synths/jinglr.hpp"
#include "erhe_bfxr/synths/machinr.hpp"
#include "erhe_bfxr/synths/mixr.hpp"
#include "erhe_bfxr/synths/pluckr.hpp"
#include "erhe_bfxr/synths/riftr.hpp"
#include "erhe_bfxr/synths/rustlr.hpp"
#include "erhe_bfxr/synths/signlr.hpp"
#include "erhe_bfxr/synths/squishr.hpp"
#include "erhe_bfxr/synths/swarmr.hpp"
#include "erhe_bfxr/synths/transfxr.hpp"
#include "erhe_bfxr/synths/whooshr.hpp"
#include "erhe_bfxr/synths/zappr.hpp"
#if defined(ERHE_BFXR_FOOTSTEPPR)
#   include "erhe_bfxr/synths/footsteppr.hpp"
#endif

#include <fmt/format.h>

#include <array>
#include <cstddef>

namespace erhe::bfxr {

namespace {

template <typename T>
[[nodiscard]] auto make() -> std::unique_ptr<Synth>
{
    return std::make_unique<T>();
}

using Factory = std::unique_ptr<Synth> (*)();

constexpr std::array c_names = std::to_array<std::string_view>({
    "Bfxr",
#if defined(ERHE_BFXR_FOOTSTEPPR)
    "Footsteppr",
#endif
    "Mixr",
    "Transfxr",
    "Jinglr",
    "Pluckr",
    "Choirr",
    "Crittr",
    "Birdr",
    "Swarmr",
    "Clonkr",
    "Bouncr",
    "Fractr",
    "Boomr",
    "Rustlr",
    "Squishr",
    "Machinr",
    "Breathr",
    "Whooshr",
    "Signlr",
    "Riftr",
    "Zappr",
    "Glitchr"
});

constexpr std::array c_factories = std::to_array<Factory>({
    &make<Bfxr>,
#if defined(ERHE_BFXR_FOOTSTEPPR)
    &make<Footsteppr>,
#endif
    &make<Mixr>,
    &make<Transfxr>,
    &make<Jinglr>,
    &make<Pluckr>,
    &make<Choirr>,
    &make<Crittr>,
    &make<Birdr>,
    &make<Swarmr>,
    &make<Clonkr>,
    &make<Bouncr>,
    &make<Fractr>,
    &make<Boomr>,
    &make<Rustlr>,
    &make<Squishr>,
    &make<Machinr>,
    &make<Breathr>,
    &make<Whooshr>,
    &make<Signlr>,
    &make<Riftr>,
    &make<Zappr>,
    &make<Glitchr>
});
static_assert(c_names.size() == c_factories.size());

} // anonymous namespace

auto get_synth_names() -> std::span<const std::string_view>
{
    return c_names;
}

auto make_synth(const std::string_view name) -> std::unique_ptr<Synth>
{
    for (std::size_t i = 0; i < c_names.size(); ++i) {
        if (c_names[i] == name) {
            return c_factories[i]();
        }
    }
    return {};
}

auto is_left_out([[maybe_unused]] const std::string_view name) -> bool
{
#if defined(ERHE_BFXR_FOOTSTEPPR)
    return false;
#else
    return name == "Footsteppr";
#endif
}

auto make_left_out_message(const std::string_view name) -> std::string
{
    return fmt::format("this program was built without the synth {}", name);
}

} // namespace erhe::bfxr
