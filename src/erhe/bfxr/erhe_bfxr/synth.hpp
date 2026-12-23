#pragma once

#include "erhe_bfxr/definitions.hpp"
#include "erhe_bfxr/parameter_value.hpp"
#include "erhe_bfxr/random.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::bfxr {

class IMix_synth;
class IPhrase_synth;

// The checkLocked argument: true is respect, false or none is ignore
enum class Locks { ignore, respect };

// What create_editor() makes
enum class Custom_editor { none, morph, phrase, mix };

// js/synths/SynthBase.js. "math_random" stands for Math.random (doc/erhe/bfxr.md "Porting a synth").
class Synth
{
public:
    explicit Synth(std::string_view name);
    virtual ~Synth() noexcept;

    Synth         (const Synth&) = delete;
    Synth         (Synth&&)      = delete;
    void operator=(const Synth&) = delete;
    void operator=(Synth&&)      = delete;

    // Overridden with false by the stub of a synth that is not ported yet
    [[nodiscard]] virtual auto is_ported() const -> bool;

    // 44100 Hz mono
    [[nodiscard]] virtual auto render(Random& math_random) const -> std::vector<float> = 0;

    // Parameters
    virtual void set_param   (std::string_view name, const Parameter_value& value, Locks locks);
    virtual void apply_params(const Params& params, Locks locks);
    void reset_params(Locks locks);
    void set_params  (Params params); // synth.params = params
    // Mixr.sanitize_source(): apply_params() that leaves known parameters with valid values only
    void sanitize_params(const Params& params);
    void lerp_params (const Params& params, double amount);

    // Generation
    virtual void randomize_params(Random& math_random);
    virtual void mutate_params   (Random& math_random);
    // Gives the file name of the template it picked
    virtual auto create_random_template(Random& math_random) -> std::string;
    // this[name](): a Template_definition::generator. False when the synth has no such method.
    virtual auto call_generator(std::string_view name, Random& math_random) -> bool;
    [[nodiscard]] virtual auto has_generator(std::string_view name) const -> bool;

    // For the editor
    [[nodiscard]] virtual auto param_is_disabled        (std::string_view name) const -> bool;
    [[nodiscard]] virtual auto param_is_hidden          (std::string_view name) const -> bool;
    [[nodiscard]] virtual auto get_custom_editor        () const -> Custom_editor;
    [[nodiscard]] virtual auto get_phrase_synth         () -> IPhrase_synth*;
    [[nodiscard]] virtual auto get_mix_synth            () -> IMix_synth*;
    // For a synth with transition parameters: the text of an end, and tweenfunctions
    [[nodiscard]] virtual auto format_transition_value  (std::string_view name, double value) const -> std::string;
    [[nodiscard]] virtual auto evaluate_transition_curve(std::string_view curve, double t) const -> double;

    // Locks
    [[nodiscard]] auto locked_param     (std::string_view name) const -> bool;
    void               set_locked_param (std::string_view name, bool value);
    [[nodiscard]] auto get_locked_params() const -> const Locked_params&;
    void               set_locked_params(Locked_params locked_params); // synth.locked_params = locked_params

    // The sound is kept until generate_sound() is called again
    void               generate_sound  (Random& math_random);
    [[nodiscard]] auto get_sound       () const -> const std::shared_ptr<const std::vector<float>>&;
    [[nodiscard]] auto is_sound_current() const -> bool; // no parameter was set or differs since generate_sound()

    [[nodiscard]] auto get_definition () const -> const Synth_definition&;
    [[nodiscard]] auto get_name       () const -> const std::string&;
    [[nodiscard]] auto get_params     () const -> const Params&;
    [[nodiscard]] auto get_number     (std::string_view name) const -> double; // this.params[name] or get_param(name)
    [[nodiscard]] auto default_params () const -> Params;
    [[nodiscard]] auto get_param_info (std::string_view name) const -> const Parameter_definition*;
    [[nodiscard]] auto param_min      (std::string_view name) const -> double;
    [[nodiscard]] auto param_max      (std::string_view name) const -> double;
    [[nodiscard]] auto param_default  (std::string_view name) const -> Parameter_value;

protected:
    // Whether apply_params() is the one of this class, which also takes names the synth does not have
    [[nodiscard]] virtual auto accepts_unknown_params() const -> bool;

    using Generator = std::function<void(Random& math_random)>;

    // A generate_ method of the class, for call_generator(); call this in the constructor.
    // A .bcol template of the same name goes first, as in JavaScript.
    void add_generator(std::string_view name, Generator generator);

    // this.params[name] = value
    void write_param(std::string_view name, Parameter_value value);

    // this.locked_params[name], which differs from locked_param() for a permanent lock an old file cleared
    [[nodiscard]] auto is_lock_set(std::string_view name) const -> bool;

private:
    [[nodiscard]] static auto pick_variety(std::span<const Template_variety> varieties, Random& math_random) -> const Template_variety&;
    [[nodiscard]] auto find_template_bounds(std::string_view generator_name) const -> const Template_bounds*;
    void generate_from_bounds(const Template_bounds& bounds, Random& math_random);

    class Named_generator
    {
    public:
        std::string name;
        Generator   function;
    };

    [[nodiscard]] auto find_generator(std::string_view name) const -> const Named_generator*;

    const Synth_definition&                   m_definition;
    Params                                    m_params;
    Locked_params                             m_locked_params;
    std::vector<Named_generator>              m_generators;
    std::shared_ptr<const std::vector<float>> m_sound;
    std::optional<std::string>                m_sound_params; // JSON text, in which NaN equals NaN
};

} // namespace erhe::bfxr
