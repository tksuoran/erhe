#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <mutex>

namespace erhe::sdf {

auto sdf_glsl_hash(const std::string_view text) -> std::uint64_t
{
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const char c : text) {
        hash = (hash ^ static_cast<std::uint64_t>(static_cast<unsigned char>(c))) * 0x100000001b3ull;
    }
    return hash;
}

auto make_sdf_glsl_buffer_data(std::vector<std::uint32_t> words) -> std::shared_ptr<const Sdf_glsl_buffer_data>
{
    static std::mutex    mutex;
    static std::uint64_t next_id = 1;
    std::uint64_t id = 0;
    {
        const std::lock_guard<std::mutex> lock{mutex};
        id = next_id++;
    }
    return std::make_shared<const Sdf_glsl_buffer_data>(Sdf_glsl_buffer_data{.words = std::move(words), .id = id});
}

auto Sdf_glsl_emitter::emit(const Sdf_function& root, const Sdf_glsl_emit_options& options) -> Sdf_glsl_program
{
    ERHE_VERIFY(
        std::all_of(
            options.name_suffix.begin(), options.name_suffix.end(),
            [](const char c) { return (std::isalnum(static_cast<unsigned char>(c)) != 0) || (c == '_') || (c == '$'); }
        )
    );
    ERHE_VERIFY(!options.slot_array.empty());
    m_options = options;
    m_function_names.clear();
    m_library_functions.clear();
    m_library_source.clear();
    m_function_source.clear();
    m_body_stack.clear();
    m_slots.clear();
    m_scalar_slot      = 0;
    m_scalar_component = 4;
    m_unsupported.clear();
    m_buffer_entries.clear();
    m_buffer_word_count = 0;

    const std::string root_name = emit_child(root);

    Sdf_glsl_program program;
    program.function_source = m_function_source;
    program.function_source += "vec2 sdf_map" + m_options.name_suffix + "(vec3 p)\n{\n    return " + root_name + "(p);\n}\n";
    program.source = m_library_source;
    program.source += program.function_source;
    program.library_functions = m_library_functions;
    program.source_hash     = sdf_glsl_hash(program.source);
    program.parameter_slots = m_slots;
    program.over_capacity   = (m_slots.size() > sdf_glsl_parameter_capacity);
    program.unsupported     = m_unsupported;
    program.buffer_entries     = m_buffer_entries;
    program.buffer_word_count  = m_buffer_word_count;
    program.over_buffer_capacity = ((m_buffer_word_count * sizeof(std::uint32_t)) > sdf_glsl_buffer_capacity_bytes);
    if (!m_buffer_entries.empty()) {
        std::uint64_t key = 0xcbf29ce484222325ull;
        for (const Sdf_glsl_buffer_entry& entry : m_buffer_entries) {
            for (unsigned int byte = 0; byte < 8; ++byte) {
                key = (key ^ ((entry.data->id >> (8 * byte)) & 0xffu)) * 0x100000001b3ull;
            }
        }
        program.buffer_key = key;
    }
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
    const std::string name = "sdf_node_" + std::to_string(m_function_names.size()) + m_options.name_suffix;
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
    for (const Sdf_glsl_library_function& function : m_library_functions) {
        if (function.name == name) {
            return;
        }
    }
    m_library_functions.push_back(Sdf_glsl_library_function{.name = std::string{name}, .source = std::string{source}});
    m_library_source += source;
    m_library_source += "\n";
}

auto Sdf_glsl_emitter::find_library_function(const std::string_view name_prefix) const -> std::string_view
{
    for (const Sdf_glsl_library_function& function : m_library_functions) {
        if (function.name.starts_with(name_prefix)) {
            return function.name;
        }
    }
    return {};
}

auto Sdf_glsl_emitter::get_slot_expression(
    const std::size_t slot,
    const std::size_t component,
    const std::size_t component_count
) const -> std::string
{
    static constexpr std::string_view components = "xyzw";
    return m_options.slot_array + "[" + std::to_string(slot) + "]." + std::string{components.substr(component, component_count)};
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
    const Sdf_glsl_array_parameter array{.first_slot = m_slots.size(), .capacity = capacity, .slot_array = m_options.slot_array};
    m_slots.insert(m_slots.end(), values.begin(), values.end());
    m_slots.resize(array.first_slot + capacity, glm::vec4{0.0f});
    return array;
}

auto Sdf_glsl_array_parameter::get_element(const std::string_view index) const -> std::string
{
    return slot_array + "[" + std::to_string(first_slot) + " + (" + std::string{index} + ")]";
}

auto Sdf_glsl_emitter::add_buffer_data(std::shared_ptr<const Sdf_glsl_buffer_data> data) -> std::string
{
    ERHE_VERIFY(data);
    for (const Sdf_glsl_buffer_entry& entry : m_buffer_entries) {
        if (entry.data->id == data->id) {
            return add_int_parameter(static_cast<int>(entry.word_offset * sizeof(std::uint32_t)));
        }
    }
    const std::size_t offset = m_buffer_word_count;
    m_buffer_word_count =
        ((offset + data->words.size() + sdf_glsl_buffer_entry_alignment_words - 1) / sdf_glsl_buffer_entry_alignment_words) *
        sdf_glsl_buffer_entry_alignment_words;
    m_buffer_entries.push_back(Sdf_glsl_buffer_entry{.data = std::move(data), .word_offset = offset});
    return add_int_parameter(static_cast<int>(offset * sizeof(std::uint32_t)));
}

void Sdf_glsl_emitter::set_body(const std::string_view body)
{
    ERHE_VERIFY(!m_body_stack.empty()); // only from emit_glsl()
    m_body_stack.back() = std::string{body};
}

} // namespace erhe::sdf
