#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace erhe::sdf {

class Sdf_function;

// The parameter block the emitted source reads: uniform block c_sdf_glsl_parameter_block
// with one member `vec4 c_sdf_glsl_parameter_member[sdf_glsl_parameter_capacity]`.
constexpr std::size_t sdf_glsl_parameter_capacity = 256;
constexpr const char* c_sdf_glsl_parameter_block  = "sdf_parameters";
constexpr const char* c_sdf_glsl_parameter_member = "slots";

// Emitted GLSL of one function tree; source and source_hash depend on the topology only.
class Sdf_glsl_program
{
public:
    std::string            source         {}; // library functions, node functions, vec2 sdf_map(vec3 p)
    std::uint64_t          source_hash    {0};
    std::vector<glm::vec4> parameter_slots{}; // block contents in tree order; may exceed the capacity
    bool                   over_capacity  {false};
    std::string            unsupported    {}; // non-empty: the tree has no GLSL form; the reason, for the host to show
};

// A run of `capacity` contiguous vec4 slots starting at first_slot.
class Sdf_glsl_array_parameter
{
public:
    std::size_t first_slot{0};
    std::size_t capacity  {0};

    // GLSL expression of the vec4 at the GLSL int expression `index`.
    [[nodiscard]] auto get_element(std::string_view index) const -> std::string;
};

// Composes the GLSL form of a function tree (doc/erhe/sdf.md "GLSL emitter").
class Sdf_glsl_emitter
{
public:
    [[nodiscard]] auto emit(const Sdf_function& root) -> Sdf_glsl_program;

    // For Sdf_function::emit_glsl(): name of the `vec2 f(vec3 p)` of a child, emitting it once.
    [[nodiscard]] auto emit_child(const Sdf_function& child) -> std::string;

    // Material Maker `global` text; the first registration of a name is kept.
    void add_library_function(std::string_view name, std::string_view source);

    // GLSL expressions that read a parameter slot.
    [[nodiscard]] auto add_float_parameter(float value) -> std::string;
    [[nodiscard]] auto add_vec3_parameter (glm::vec3 value) -> std::string;
    [[nodiscard]] auto add_int_parameter  (int value) -> std::string;

    // `values` padded with zeros to `capacity` slots; a fixed capacity keeps the source
    // independent of the value count (pass the count with add_int_parameter()).
    [[nodiscard]] auto add_vec4_array_parameter(std::span<const glm::vec4> values, std::size_t capacity) -> Sdf_glsl_array_parameter;

    // Statements of the function of the node being emitted; `p` is its vec3 argument.
    void set_body(std::string_view body);

    // For a node without a GLSL form: marks the program unsupported (the first reason is kept);
    // the node still sets a valid body, which a host never compiles.
    void set_unsupported(std::string_view reason);

private:
    [[nodiscard]] auto get_slot_expression(std::size_t slot, std::size_t component, std::size_t component_count) const -> std::string;

    std::unordered_map<const Sdf_function*, std::string> m_function_names;
    std::vector<std::string>                             m_library_names;
    std::string                                          m_library_source;
    std::string                                          m_function_source;
    std::vector<std::string>                             m_body_stack;
    std::vector<glm::vec4>                               m_slots;
    std::size_t                                          m_scalar_slot     {0};
    std::size_t                                          m_scalar_component{4}; // 4: no partly filled scalar slot
    std::string                                          m_unsupported;
};

// FNV-1a over the text.
[[nodiscard]] auto sdf_glsl_hash(std::string_view text) -> std::uint64_t;

} // namespace erhe::sdf
