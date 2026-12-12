#include "texture_graph/bake_key_builder.hpp"

#include "texture_graph/texture_graph_compose.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_payload.hpp"

#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/shader_code.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace editor {

Bake_key_builder::Zone_scope::Zone_scope(Bake_key_builder& builder, const Texture_graph_node* const begin, const Zone_walk walk)
    : m_builder{builder}
    , m_begin  {begin}
{
    if (m_begin != nullptr) {
        m_builder.m_zones.push_back(Zone_read{.begin = m_begin, .walk = walk});
    }
}

Bake_key_builder::Zone_scope::~Zone_scope() noexcept
{
    if (m_begin == nullptr) {
        return;
    }
    m_builder.m_zones.pop_back();
    // Reads of the zone inside itself are no input of the zone's result.
    if (!m_builder.m_reading.empty()) {
        std::erase_if(m_builder.m_reading.back(), [this](const Zone_read& zone_read) -> bool { return zone_read.begin == m_begin; });
    }
}

auto Bake_key_builder::get_zone_walk(const Texture_graph_node& begin) const -> Zone_walk
{
    for (const Zone_read& zone : m_zones) {
        if (zone.begin == &begin) {
            return zone.walk;
        }
    }
    return Zone_walk::outside;
}

void Bake_key_builder::note_zone_read(const Zone_read& zone_read)
{
    if (m_reading.empty()) {
        return;
    }
    std::vector<Zone_read>& zone_reads = m_reading.back();
    if (std::find(zone_reads.begin(), zone_reads.end(), zone_read) == zone_reads.end()) {
        zone_reads.push_back(zone_read);
    }
}

auto Bake_key_builder::read_zone_walk(const Texture_graph_node& begin) -> Zone_walk
{
    const Zone_walk walk = get_zone_walk(begin);
    note_zone_read(Zone_read{.begin = &begin, .walk = walk});
    return walk;
}

auto Bake_key_builder::get_zone_number(const Texture_graph_node& begin) -> std::size_t
{
    return m_zone_numbers.try_emplace(&begin, m_zone_numbers.size()).first->second;
}

auto Bake_key_builder::get_source_key(const Texture_graph_node& node) -> std::optional<erhe::hash::Content_hash>
{
    const std::unordered_map<const Texture_graph_node*, Entry>::const_iterator i = m_entries.find(&node);
    if (i != m_entries.end()) {
        const Entry& entry = i->second;
        const bool   holds = std::all_of(
            entry.zone_reads.begin(), entry.zone_reads.end(),
            [this](const Zone_read& zone_read) -> bool { return get_zone_walk(*zone_read.begin) == zone_read.walk; }
        );
        if (holds) {
            for (const Zone_read& zone_read : entry.zone_reads) {
                note_zone_read(zone_read);
            }
            return entry.key;
        }
    }
    m_reading.emplace_back();
    Entry entry{};
    // A texture that failed to render, or that a pause holds, is not what the graph describes.
    if (node.get_render_error().empty() && !node.shows_held_image()) {
        entry.key = node.make_sampled_key(*this);
    }
    entry.zone_reads = std::move(m_reading.back());
    m_reading.pop_back();
    for (const Zone_read& zone_read : entry.zone_reads) {
        note_zone_read(zone_read);
    }
    const std::optional<erhe::hash::Content_hash> key = entry.key;
    m_entries.insert_or_assign(&node, std::move(entry));
    return key;
}

auto Bake_key_builder::get_composition_key(const Texture_compose_dag& dag) -> std::optional<erhe::hash::Content_hash>
{
    if (!dag.ok || (dag.sink == nullptr)) {
        return {};
    }
    const erhe::texgen::Composer    composer{texture_graph_compose_options(dag)};
    const erhe::texgen::Shader_code shader_code = composer.compose(*dag.sink, dag.sink_output_index);
    const std::string               fragment    = composer.assemble_fragment(shader_code);
    if (fragment.find("(error:") != std::string::npos) {
        return {};
    }
    std::vector<Bake_key_sample> samples;
    samples.reserve(dag.sampler_sources.size());
    for (const Texture_sampler_source& sampler_source : dag.sampler_sources) {
        const std::optional<erhe::hash::Content_hash> key = get_source_key(*sampler_source.source_node);
        if (!key.has_value()) {
            return {};
        }
        samples.push_back(Bake_key_sample{.binding = sampler_source.binding, .key = key.value()});
    }
    return make_composition_key(fragment, shader_code.get_uniforms(), samples);
}

auto Bake_key_builder::get_input_key(const Texture_input& input) -> std::optional<erhe::hash::Content_hash>
{
    if (input.source.source_node == nullptr) {
        return Bake_key_hasher{"unsourced"}.finish();
    }
    return get_composition_key(build_texture_input_dag(input));
}

auto Bake_key_builder::get_target_key(const Texture_compose_dag& dag, const int size, const Texture_target_options& options) -> std::optional<erhe::hash::Content_hash>
{
    const std::optional<erhe::hash::Content_hash> composition = get_composition_key(dag);
    if (!composition.has_value()) {
        return {};
    }
    return make_target_key(composition.value(), size, options);
}

} // namespace editor
