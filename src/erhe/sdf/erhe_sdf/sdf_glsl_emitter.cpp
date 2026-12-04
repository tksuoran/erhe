#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <bit>

namespace erhe::sdf {

auto sdf_glsl_hash(const std::string_view text) -> std::uint64_t
{
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const char c : text) {
        hash = (hash ^ static_cast<std::uint64_t>(static_cast<unsigned char>(c))) * 0x100000001b3ull;
    }
    return hash;
}

auto Sdf_glsl_emitter::emit(const Sdf_function& root) -> Sdf_glsl_program
{
    m_function_names.clear();
    m_library_names.clear();
    m_library_source.clear();
    m_function_source.clear();
    m_body_stack.clear();
    m_slots.clear();
    m_scalar_slot      = 0;
    m_scalar_component = 4;
    m_unsupported.clear();

    const std::string root_name = emit_child(root);

    Sdf_glsl_program program;
    program.source = m_library_source;
    program.source += m_function_source;
    program.source += "vec2 sdf_map(vec3 p)\n{\n    return " + root_name + "(p);\n}\n";
    program.source_hash     = sdf_glsl_hash(program.source);
    program.parameter_slots = m_slots;
    program.over_capacity   = (m_slots.size() > sdf_glsl_parameter_capacity);
    program.unsupported     = m_unsupported;
    return program;
}

auto Sdf_glsl_emitter::emit_child(const Sdf_function& child) -> std::string
{
    const std::unordered_map<const Sdf_function*, std::string>::const_iterator i = m_function_names.find(&child);
    if (i != m_function_names.end()) {
        return i->second;
    }

    m_body_stack.emplace_back();
    child.emit_glsl(*this);
    const std::string body = std::move(m_body_stack.back());
    m_body_stack.pop_back();
    ERHE_VERIFY(!body.empty()); // emit_glsl() must call set_body()

    // Named in post order, so the source depends on the topology only.
    const std::string name = "sdf_node_" + std::to_string(m_function_names.size());
    m_function_source += "vec2 " + name + "(vec3 p)\n{\n" + body + "}\n\n";
    m_function_names.emplace(&child, name);
    return name;
}

void Sdf_glsl_emitter::set_unsupported(const std::string_view reason)
{
    if (m_unsupported.empty()) {
        m_unsupported = reason;
    }
}

void Sdf_glsl_emitter::add_library_function(const std::string_view name, const std::string_view source)
{
    if (std::find(m_library_names.begin(), m_library_names.end(), name) != m_library_names.end()) {
        return;
    }
    m_library_names.emplace_back(name);
    m_library_source += source;
    m_library_source += "\n";
}

auto Sdf_glsl_emitter::get_slot_expression(
    const std::size_t slot,
    const std::size_t component,
    const std::size_t component_count
) const -> std::string
{
    static constexpr std::string_view components = "xyzw";
    return
        std::string{c_sdf_glsl_parameter_block} + "." + c_sdf_glsl_parameter_member +
        "[" + std::to_string(slot) + "]." + std::string{components.substr(component, component_count)};
}

auto Sdf_glsl_emitter::add_float_parameter(const float value) -> std::string
{
    // Scalars share a slot; vec3 values take a slot of their own.
    if (m_scalar_component == 4) {
        m_scalar_slot      = m_slots.size();
        m_scalar_component = 0;
        m_slots.emplace_back(0.0f);
    }
    m_slots[m_scalar_slot][static_cast<glm::length_t>(m_scalar_component)] = value;
    const std::string expression = get_slot_expression(m_scalar_slot, m_scalar_component, 1);
    ++m_scalar_component;
    return expression;
}

auto Sdf_glsl_emitter::add_vec3_parameter(const glm::vec3 value) -> std::string
{
    const std::size_t slot = m_slots.size();
    m_slots.emplace_back(value, 0.0f);
    return get_slot_expression(slot, 0, 3);
}

auto Sdf_glsl_emitter::add_int_parameter(const int value) -> std::string
{
    return "floatBitsToInt(" + add_float_parameter(std::bit_cast<float>(value)) + ")";
}

auto Sdf_glsl_emitter::add_vec4_array_parameter(const std::span<const glm::vec4> values, const std::size_t capacity) -> Sdf_glsl_array_parameter
{
    ERHE_VERIFY(values.size() <= capacity);
    const Sdf_glsl_array_parameter array{.first_slot = m_slots.size(), .capacity = capacity};
    m_slots.insert(m_slots.end(), values.begin(), values.end());
    m_slots.resize(array.first_slot + capacity, glm::vec4{0.0f});
    return array;
}

auto Sdf_glsl_array_parameter::get_element(const std::string_view index) const -> std::string
{
    return
        std::string{c_sdf_glsl_parameter_block} + "." + c_sdf_glsl_parameter_member +
        "[" + std::to_string(first_slot) + " + (" + std::string{index} + ")]";
}

void Sdf_glsl_emitter::set_body(const std::string_view body)
{
    ERHE_VERIFY(!m_body_stack.empty()); // only from emit_glsl()
    m_body_stack.back() = std::string{body};
}

} // namespace erhe::sdf
