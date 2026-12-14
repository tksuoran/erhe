#include "texture_graph/texture_graph_compose.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_payload.hpp"

#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace editor {

auto texture_graph_compose_options() -> erhe::texgen::Compose_options
{
    erhe::texgen::Compose_options options{};
    options.function_name           = "texture_graph_main"; // Texture_renderer writes main()
    options.output_variable_name     = "out_color";
    options.uv_source_expression     = "v_uv";
    options.uniform_declaration_mode = erhe::texgen::Uniform_declaration_mode::none;
    options.uniform_accessor_prefix  = "params.";
    return options;
}

auto texture_graph_compose_options(const Texture_compose_dag& dag) -> erhe::texgen::Compose_options
{
    erhe::texgen::Compose_options options = texture_graph_compose_options();
    options.time = dag.time;
    return options;
}

Texture_compose_dag::Texture_compose_dag() = default;
Texture_compose_dag::~Texture_compose_dag() noexcept = default;
Texture_compose_dag::Texture_compose_dag(Texture_compose_dag&&) noexcept = default;
auto Texture_compose_dag::operator=(Texture_compose_dag&&) noexcept -> Texture_compose_dag& = default;

auto texture_conversion_descriptor(const erhe::texgen::Value_type type) -> const erhe::texgen::Node_descriptor&
{
    static const std::array<erhe::texgen::Node_descriptor, erhe::texgen::value_type_count> descriptors = [] {
        std::array<erhe::texgen::Node_descriptor, erhe::texgen::value_type_count> result{};
        for (std::size_t i = 0; i < erhe::texgen::value_type_count; ++i) {
            const erhe::texgen::Value_type value_type = static_cast<erhe::texgen::Value_type>(i);
            erhe::texgen::Node_descriptor& d = result[i];
            d.name    = fmt::format("implicit_convert_{}", erhe::texgen::value_type_name(value_type));
            d.label   = "Convert";
            d.inputs  = {
                erhe::texgen::Input_descriptor{
                    .name               = "in",
                    .type               = value_type,
                    .default_expression = fmt::format("{}(0.0)", erhe::texgen::glsl_type_name(value_type))
                }
            };
            d.outputs = {erhe::texgen::Output_descriptor{.type = value_type, .expression = "$in($uv)"}};
        }
        return result;
    }();
    return descriptors[static_cast<std::size_t>(type)];
}

auto texture_pass_through_descriptor(const erhe::texgen::Value_type type) -> const erhe::texgen::Node_descriptor&
{
    using erhe::texgen::Value_type;
    static const std::array<Value_type, 3> types{Value_type::grayscale, Value_type::rgb, Value_type::rgba}; // a buffer's pins
    static const std::array<erhe::texgen::Node_descriptor, 3> descriptors = [] {
        std::array<erhe::texgen::Node_descriptor, 3> result{};
        for (std::size_t i = 0; i < types.size(); ++i) {
            erhe::texgen::Node_descriptor& d = result[i];
            d.name   = fmt::format("pass_through_{}", erhe::texgen::value_type_name(types[i]));
            d.label  = "Pass through";
            d.inputs = {
                erhe::texgen::Input_descriptor{
                    .name               = "in",
                    .type               = types[i],
                    .default_expression = fmt::format("{}(0.0)", erhe::texgen::glsl_type_name(types[i])) // an unlinked buffer is black
                }
            };
            for (const Value_type output_type : types) {
                d.outputs.push_back(erhe::texgen::Output_descriptor{.type = output_type, .expression = erhe::texgen::convert("$in($uv)", types[i], output_type)});
            }
        }
        return result;
    }();
    const std::size_t index = static_cast<std::size_t>(std::find(types.begin(), types.end(), type) - types.begin());
    return descriptors.at(index);
}

namespace {

// Depth-first builder mapping each editor node to one Compose_node, shared when
// reached through multiple paths (a DAG, not a tree). The visiting set breaks
// cycles: a source already on the recursion stack is skipped, leaving that
// input unconnected (its descriptor default is used).
class Dag_builder
{
public:
    explicit Dag_builder(Texture_compose_dag& dag)
        : m_dag{dag}
    {
    }

    // Creates a synthetic combiner Compose_node from descriptor (sharing this
    // builder's id space) and wires each of its inputs to the corresponding
    // channel root's source subtree. A null root leaves that input unconnected.
    auto build_combiner(
        const erhe::texgen::Node_descriptor& descriptor,
        const std::vector<Texture_payload>&  channel_roots
    ) -> erhe::texgen::Compose_node*
    {
        std::unique_ptr<erhe::texgen::Compose_node> owned = std::make_unique<erhe::texgen::Compose_node>(descriptor, m_next_id++);
        erhe::texgen::Compose_node* combiner = owned.get();
        m_dag.nodes.push_back(std::move(owned));

        const std::size_t input_count = descriptor.inputs.size();
        for (std::size_t i = 0, end = std::min(channel_roots.size(), input_count); i < end; ++i) {
            const Texture_payload& root = channel_roots[i];
            if (root.source_node == nullptr) {
                continue; // unconnected - the combiner input's default expression is used
            }
            bind_input(*combiner, i, root);
        }
        return combiner;
    }

    // Creates a hidden conversion Compose_node to input.type fed by input.source.
    auto build_conversion(const Texture_input& input) -> erhe::texgen::Compose_node*
    {
        std::unique_ptr<erhe::texgen::Compose_node> owned =
            std::make_unique<erhe::texgen::Compose_node>(texture_conversion_descriptor(input.type), m_next_id++);
        erhe::texgen::Compose_node* conversion = owned.get();
        m_dag.nodes.push_back(std::move(owned));
        bind_input(*conversion, 0, input.source);
        return conversion;
    }

    // Wires the sink's input `input_index` to the source described by `source`.
    // A sampler source (buffer, image) becomes a sampler leaf (its texture is
    // sampled, a buffer's input subtree is not inlined); any other source is
    // composed recursively.
    void bind_input(erhe::texgen::Compose_node& sink, std::size_t input_index, const Texture_payload& source)
    {
        if (source.source_node->is_sampler_source()) {
            erhe::texgen::Compose_node* sampler_source =
                get_sampler_source(*source.source_node, source.output_index, source.value_type);
            sink.set_input(input_index, sampler_source, 0);
            return;
        }
        erhe::texgen::Compose_node* source_compose = build(*source.source_node);
        if (source_compose != nullptr) {
            sink.set_input(input_index, source_compose, source.output_index);
        }
    }

    // Sampler leaf for a sampler-source node: one sampler binding per node
    // (shared across its output slots), one Compose_node per (node, output
    // slot) so each slot samples with its own value type.
    auto get_sampler_source(
        Texture_graph_node&      source,
        std::size_t              output_index,
        erhe::texgen::Value_type type
    ) -> erhe::texgen::Compose_node*
    {
        int binding;
        const std::unordered_map<Texture_graph_node*, int>::iterator binding_it = m_source_binding.find(&source);
        if (binding_it == m_source_binding.end()) {
            binding = m_next_binding++;
            m_source_binding.emplace(&source, binding);
            m_dag.sampler_sources.push_back(Texture_sampler_source{.binding = binding, .source_node = &source});
        } else {
            binding = binding_it->second;
        }
        const std::pair<Texture_graph_node*, std::size_t> key{&source, output_index};
        const auto slot_it = m_sampler_by_slot.find(key);
        if (slot_it != m_sampler_by_slot.end()) {
            return slot_it->second;
        }
        std::unique_ptr<erhe::texgen::Compose_node> owned =
            std::make_unique<erhe::texgen::Compose_node>(
                m_next_id++, binding, type,
                is_red_target_format(source.get_target_options().format) ? erhe::texgen::Value_type::grayscale : erhe::texgen::Value_type::rgba
            );
        erhe::texgen::Compose_node* sampler_source = owned.get();
        m_dag.nodes.push_back(std::move(owned));
        m_sampler_by_slot.emplace(key, sampler_source);
        return sampler_source;
    }

    // Returns the Compose_node for a (non-sampler-source) node, creating it on first
    // visit, or nullptr when node has no descriptor or a cycle was hit.
    auto build(Texture_graph_node& node) -> erhe::texgen::Compose_node*
    {
        const auto existing = m_by_node.find(&node);
        if (existing != m_by_node.end()) {
            return existing->second;
        }
        const erhe::texgen::Node_descriptor* descriptor = node.descriptor();
        if (descriptor == nullptr) {
            return nullptr;
        }
        if (m_visiting.count(&node) != 0) {
            return nullptr; // cycle - defensive; connect() already rejects cycles
        }
        m_visiting.insert(&node);
        if (!m_has_time) {
            m_dag.time = node.get_graph_time(); // every node of one composition has the same outermost graph
            m_has_time = true;
        }

        // Ids follow the walk, across group boundaries too, so the same graph composes to the same text.
        std::unique_ptr<erhe::texgen::Compose_node> owned = std::make_unique<erhe::texgen::Compose_node>(*descriptor, m_next_id++);
        erhe::texgen::Compose_node* compose_node = owned.get();
        m_dag.nodes.push_back(std::move(owned));
        m_by_node.emplace(&node, compose_node);

        node.configure(*compose_node);

        const std::size_t input_count = std::min(descriptor->inputs.size(), node.compose_input_count());
        for (std::size_t input_index = 0; input_index < input_count; ++input_index) {
            const Texture_payload source = node.compose_input(input_index);
            if (source.source_node == nullptr) {
                continue; // unconnected - descriptor default expression is used
            }
            bind_input(*compose_node, input_index, source);
        }

        m_visiting.erase(&node);
        return compose_node;
    }

private:
    Texture_compose_dag&                                                m_dag;
    std::unordered_map<Texture_graph_node*, erhe::texgen::Compose_node*> m_by_node;
    std::unordered_set<Texture_graph_node*>                             m_visiting;
    std::unordered_map<Texture_graph_node*, int>                       m_source_binding;   // sampler-source node -> sampler binding
    std::map<std::pair<Texture_graph_node*, std::size_t>, erhe::texgen::Compose_node*> m_sampler_by_slot;
    int                                                                m_next_id{1};
    int                                                                m_next_binding{0};
    bool                                                               m_has_time{false};
};

} // namespace

auto build_texture_compose_dag(Texture_graph_node& sink_node, const std::size_t output_index) -> Texture_compose_dag
{
    if (sink_node.forwards_outputs()) {
        if (output_index >= sink_node.get_output_pins().size()) {
            return Texture_compose_dag{};
        }
        return build_texture_input_dag(
            Texture_input{
                .source = sink_node.get_linked_output(output_index),
                .type   = pin_key_to_value_type(sink_node.get_output_pins().at(output_index).get_key())
            }
        );
    }
    Texture_compose_dag dag{};
    Dag_builder builder{dag};
    erhe::texgen::Compose_node* sink = nullptr;
    if (sink_node.is_sampler_source()) {
        // Rendering / exporting a sampler source itself: sample its texture
        // rather than re-inlining a buffer's input subtree. An output without a
        // producer (an image node with no texture) composes nothing.
        const Texture_payload& output = sink_node.get_output(output_index);
        if (output.source_node != nullptr) {
            sink = builder.get_sampler_source(sink_node, output_index, output.value_type);
        }
    } else {
        sink = builder.build(sink_node);
    }
    if (sink == nullptr) {
        dag.ok = false;
        return dag;
    }
    dag.sink              = sink;
    dag.sink_output_index = (sink->is_sampler_source() ? 0 : output_index);
    dag.ok                = true;
    return dag;
}

auto build_texture_input_dag(const Texture_input& input) -> Texture_compose_dag
{
    if (input.source.source_node == nullptr) {
        return Texture_compose_dag{};
    }
    if (input.source.value_type == input.type) {
        return build_texture_compose_dag(*input.source.source_node, input.source.output_index);
    }
    Texture_compose_dag dag{};
    Dag_builder builder{dag};
    dag.sink              = builder.build_conversion(input);
    dag.sink_output_index = 0;
    dag.ok                = true;
    return dag;
}

auto build_texture_combiner_dag(
    const erhe::texgen::Node_descriptor& combiner_descriptor,
    const std::vector<Texture_payload>&  channel_roots
) -> Texture_compose_dag
{
    Texture_compose_dag dag{};
    Dag_builder builder{dag};
    erhe::texgen::Compose_node* combiner = builder.build_combiner(combiner_descriptor, channel_roots);
    if (combiner == nullptr) {
        dag.ok = false;
        return dag;
    }
    dag.sink              = combiner;
    dag.sink_output_index = 0;
    dag.ok                = true;
    return dag;
}

} // namespace editor
