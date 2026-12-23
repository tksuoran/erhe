#include "erhe_bfxr/synth_registry.hpp"

#include "erhe_bfxr/synths/bfxr.hpp"
#include "erhe_bfxr/synths/birdr.hpp"
#include "erhe_bfxr/synths/boomr.hpp"
#include "erhe_bfxr/synths/bouncr.hpp"
#include "erhe_bfxr/synths/breathr.hpp"
#include "erhe_bfxr/synths/choirr.hpp"
#include "erhe_bfxr/synths/clonkr.hpp"
#include "erhe_bfxr/synths/crittr.hpp"
#include "erhe_bfxr/synths/footsteppr.hpp"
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

#include <array>

namespace erhe::bfxr {

namespace {

template <typename T>
[[nodiscard]] auto make() -> std::unique_ptr<Synth>
{
    return std::make_unique<T>();
}

using Factory = std::unique_ptr<Synth> (*)();

constexpr std::array<std::string_view, 23> c_names{
    "Bfxr",
    "Footsteppr",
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
};

constexpr std::array<Factory, 23> c_factories{
    &make<Bfxr>,
    &make<Footsteppr>,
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
};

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

} // namespace erhe::bfxr
