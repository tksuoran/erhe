#pragma once

#include "texture_graph/bake_key.hpp"

#include "erhe_hash/content_hash.hpp"

#include <cstddef>
#include <optional>
#include <unordered_map>
#include <vector>

namespace editor {

class Texture_compose_dag;
class Texture_graph_node;
class Texture_input;

// Where the walk is relative to an iteration zone; it decides what the zone's begin node holds.
enum class Zone_walk : unsigned int
{
    outside = 0, // the input of the last iteration
    init    = 1, // nothing
    loop    = 2  // the image of the previous iteration
};

// Makes the key of one bake by composing its graph and every texture it samples, as the bake
// does; renders and compiles nothing. Main thread; the graph is evaluated. One builder makes one
// bake's key: zones are numbered in walk order (doc/editor/graph_texture.md "Bake keys").
class Bake_key_builder
{
public:
    // The key of dag rendered into a target; nullopt when it does not compose or samples something without a key.
    [[nodiscard]] auto get_target_key(const Texture_compose_dag& dag, int size, const Texture_target_options& options) -> std::optional<erhe::hash::Content_hash>;
    [[nodiscard]] auto get_composition_key(const Texture_compose_dag& dag) -> std::optional<erhe::hash::Content_hash>;
    // What is linked to input; an input without a source renders transparent black.
    [[nodiscard]] auto get_input_key(const Texture_input& input) -> std::optional<erhe::hash::Content_hash>;

    // For the zone nodes' make_sampled_key(). begin may be null.
    class Zone_scope
    {
    public:
        Zone_scope(Bake_key_builder& builder, const Texture_graph_node* begin, Zone_walk walk);
        ~Zone_scope() noexcept;
        Zone_scope(const Zone_scope&) = delete;
        void operator=(const Zone_scope&) = delete;

    private:
        Bake_key_builder&         m_builder;
        const Texture_graph_node* m_begin;
    };
    // The walk's state for begin's zone, noted as an input of the keys being made.
    [[nodiscard]] auto read_zone_walk(const Texture_graph_node& begin) -> Zone_walk;
    [[nodiscard]] auto get_zone_number(const Texture_graph_node& begin) -> std::size_t;
    // The content key of a sampler source's texture.
    [[nodiscard]] auto get_source_key(const Texture_graph_node& node) -> std::optional<erhe::hash::Content_hash>;

private:
    class Zone_read
    {
    public:
        const Texture_graph_node* begin{nullptr};
        Zone_walk                 walk {Zone_walk::outside};

        [[nodiscard]] auto operator==(const Zone_read&) const -> bool = default;
    };
    class Entry
    {
    public:
        std::optional<erhe::hash::Content_hash> key;
        std::vector<Zone_read>                  zone_reads; // the entry holds while the walk's states equal these
    };

    [[nodiscard]] auto get_zone_walk(const Texture_graph_node& begin) const -> Zone_walk;
    void note_zone_read(const Zone_read& zone_read);

    std::unordered_map<const Texture_graph_node*, Entry>       m_entries;
    std::vector<std::vector<Zone_read>>                        m_reading; // one per get_source_key() in progress
    std::vector<Zone_read>                                     m_zones;   // the zones the walk is inside
    std::unordered_map<const Texture_graph_node*, std::size_t> m_zone_numbers;
};

} // namespace editor
