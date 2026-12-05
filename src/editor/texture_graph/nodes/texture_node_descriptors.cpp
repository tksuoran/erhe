#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include "texture_graph/nodes/texture_node_builder.hpp"
#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/common_library.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <fmt/format.h>

#include <cctype>
#include <memory>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

namespace {

// Descriptors live in a vector that is fully populated before any pointer into
// it is taken, so the pointer lists stay valid.
class Descriptor_registry
{
public:
    std::vector<Node_descriptor>        descriptors;
    std::vector<const Node_descriptor*> ordered;
    std::vector<const Node_descriptor*> palette;
    std::vector<Texture_node_type>      types;

    Descriptor_registry()
    {
        Texture_node_registry registry;
        register_texture_nodes_generators(registry);
        register_texture_nodes_gradients(registry);
        register_texture_nodes_patterns(registry);
        register_texture_nodes_filters(registry);
        register_texture_nodes_transforms(registry);
        register_texture_nodes_color(registry);
        register_texture_nodes_channels(registry);
        register_texture_nodes_utility(registry);
        register_texture_nodes_filters_small(registry);
        register_texture_nodes_filters_sampling(registry);
        register_texture_nodes_patterns_more(registry);
        register_texture_nodes_sdf_shapes_a(registry);
        register_texture_nodes_sdf_shapes_b(registry);
        register_texture_nodes_sdf_operators(registry);
        register_texture_nodes_fill(registry);
        register_texture_nodes_bricks_more(registry);
        register_texture_nodes_tilers(registry);
        register_texture_nodes_variations(registry);
        register_texture_nodes_point_lists(registry);
        register_texture_nodes_groups_plain(registry);
        register_texture_nodes_groups_blur(registry);
        register_texture_nodes_groups_height(registry);
        register_texture_nodes_groups_warp(registry);
        register_texture_nodes_groups_noise(registry);
        register_texture_nodes_groups_iterate(registry);
        const std::vector<Texture_node_registry::Entry>& entries = registry.get_entries();
        descriptors.reserve(entries.size());
        for (const Texture_node_registry::Entry& entry : entries) {
            descriptors.push_back(entry.descriptor);
        }
        ordered.reserve(descriptors.size());
        types.reserve(descriptors.size());
        for (std::size_t i = 0, end = descriptors.size(); i < end; ++i) {
            ordered.push_back(&descriptors[i]);
            types.push_back(
                Texture_node_type{
                    .descriptor = &descriptors[i],
                    .stem       = entries[i].stem,
                    .visibility = entries[i].visibility
                }
            );
            if (entries[i].visibility == Palette_visibility::visible) {
                palette.push_back(&descriptors[i]);
            }
        }
    }
};

[[nodiscard]] auto registry() -> const Descriptor_registry&
{
    static const Descriptor_registry s_registry;
    return s_registry;
}

[[nodiscard]] auto is_identifier_char(const char c) -> bool
{
    return (std::isalnum(static_cast<unsigned char>(c)) != 0) || (c == '_');
}

// Names of the functions defined at brace depth 0 of a GLSL text: an identifier
// followed by '(' whose matching ')' is followed by '{', after a type word.
void collect_function_definitions(const std::string& text, std::vector<std::string>& names)
{
    int depth = 0;
    for (std::size_t i = 0, end = text.size(); i < end; ++i) {
        const char c = text[i];
        if (c == '{') {
            ++depth;
        } else if (c == '}') {
            --depth;
        } else if ((depth == 0) && (c == '(') && (i > 0) && is_identifier_char(text[i - 1])) {
            std::size_t name_end   = i;
            std::size_t name_begin = name_end;
            while ((name_begin > 0) && is_identifier_char(text[name_begin - 1])) {
                --name_begin;
            }
            // A definition has a type word before the name.
            std::size_t before = name_begin;
            while ((before > 0) && (std::isspace(static_cast<unsigned char>(text[before - 1])) != 0)) {
                --before;
            }
            const bool has_type = (before < name_begin) && (before > 0) && is_identifier_char(text[before - 1]);
            int        parens   = 0;
            std::size_t j       = i;
            for (; j < end; ++j) {
                if (text[j] == '(') {
                    ++parens;
                } else if (text[j] == ')') {
                    --parens;
                    if (parens == 0) {
                        break;
                    }
                }
            }
            std::size_t after = j + 1;
            while ((after < end) && (std::isspace(static_cast<unsigned char>(text[after])) != 0)) {
                ++after;
            }
            if (has_type && (after < end) && (text[after] == '{')) {
                names.push_back(text.substr(name_begin, name_end - name_begin));
            }
        }
    }
}

} // anonymous namespace

auto get_texture_node_descriptor(const std::string_view type_name) -> const Node_descriptor*
{
    for (const Node_descriptor* descriptor : registry().ordered) {
        if (descriptor->name == type_name) {
            return descriptor;
        }
    }
    return nullptr;
}

auto all_texture_node_descriptors() -> const std::vector<const Node_descriptor*>&
{
    return registry().ordered;
}

auto all_texture_node_types() -> const std::vector<Texture_node_type>&
{
    return registry().types;
}

auto palette_texture_node_descriptors() -> const std::vector<const Node_descriptor*>&
{
    return registry().palette;
}

auto check_texture_node_descriptors() -> std::vector<std::string>
{
    std::vector<std::string> failures;
    const erhe::texgen::Composer composer{};
    for (const Node_descriptor* descriptor : registry().ordered) {
        for (std::size_t output_index = 0, end = descriptor->outputs.size(); output_index < end; ++output_index) {
            // A single unconnected node uses each input's default expression,
            // so this exercises every ported GLSL template + parameter
            // substitution without needing an editor graph.
            erhe::texgen::Compose_node compose_node{*descriptor, 1};
            erhe::texgen::Shader_code  shader_code = composer.compose(compose_node, output_index);
            std::string                fragment    = composer.assemble_fragment(shader_code);
            // $input.texture and $input.size need a buffer behind the input: link one to each input.
            std::vector<std::unique_ptr<erhe::texgen::Compose_node>> samplers;
            if (fragment.find("needs an input linked to a buffer") != std::string::npos) {
                for (std::size_t input_index = 0, input_end = descriptor->inputs.size(); input_index < input_end; ++input_index) {
                    samplers.push_back(std::make_unique<erhe::texgen::Compose_node>(static_cast<int>(100 + input_index), static_cast<int>(input_index), erhe::texgen::Value_type::rgba));
                    compose_node.set_input(input_index, samplers.back().get(), 0);
                }
                shader_code = composer.compose(compose_node, output_index);
                fragment    = composer.assemble_fragment(shader_code);
            }
            if (fragment.find("(error:") != std::string::npos) {
                failures.push_back(
                    fmt::format("node '{}' output {} ({})", descriptor->name, output_index, erhe::texgen::value_type_name(descriptor->outputs[output_index].type))
                );
            }
        }
    }
    // A function name defined by two different global texts collides when both nodes reach one shader.
    std::map<std::string, std::string> definer_by_function; // function name -> first global text defining it
    std::map<std::string, std::string> definer_node;
    {
        const std::string_view     library_text = erhe::texgen::common_library_glsl();
        const std::string          library{library_text};
        std::vector<std::string>   library_names;
        collect_function_definitions(library, library_names);
        for (const std::string& name : library_names) {
            definer_by_function.emplace(name, library);
            definer_node.emplace(name, "the common library");
        }
    }
    const auto check_text = [&](const std::string& text, const std::string& definer) {
        std::vector<std::string> names;
        collect_function_definitions(text, names);
        for (const std::string& name : names) {
            auto found = definer_by_function.find(name);
            if (found == definer_by_function.end()) {
                definer_by_function.emplace(name, text);
                definer_node.emplace(name, definer);
            } else if (found->second != text) {
                failures.push_back(
                    fmt::format("function '{}' is defined by different globals of {} and {}", name, definer_node[name], definer)
                );
            }
        }
    };
    for (const erhe::texgen::Global_chunk* chunk : all_mm_include_chunks()) {
        check_text(chunk->code, fmt::format("chunk '{}'", chunk->name));
    }
    for (const Node_descriptor* descriptor : registry().ordered) {
        check_text(descriptor->global, fmt::format("node '{}'", descriptor->name));
    }
    return failures;
}

} // namespace editor
