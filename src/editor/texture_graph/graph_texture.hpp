#pragma once

#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/embedded_group.hpp"
#include "texture_graph/graph_attribution.hpp"
#include "texture_graph/texture_graph.hpp"
#include "editor_item_bits.hpp"
// Complete type needed: Graph_asset::set_item_host (a virtual, instantiated
// with the class) forwards the host to the nodes.
#include "texture_graph/texture_graph_node.hpp"
#include "graph_editor/graph_asset.hpp"

#include "erhe_item/item.hpp"
#include "erhe_graphics/texture_reference.hpp"
#include "erhe_property/dependency_property.hpp"

#include <mutex>
#include <string_view>
#include <vector>

enum class Graph_evaluation : unsigned int; // scene/generated/graph_evaluation.hpp
enum class Graph_bake_encoder : unsigned int; // scene/generated/graph_bake_encoder.hpp

namespace editor {

// A procedural texture asset backed by a node graph.
//
// Graph_texture is the content-library home of a texture node graph: it owns the
// Texture_graph (its links + evaluation state) and the node objects, and exposes
// the graph's baked output as an erhe::graphics::Texture_reference so a Material
// slot (Material_texture_sampler::texture_reference) can sample it. Because the
// renderer resolves the reference every frame and get_referenced_texture()
// returns the current baked output, editing the graph updates every material
// that sources it with no push logic.
//
// The graph is EDITED by Texture_graph_window (the window follows the selected
// Graph_texture); this class only owns the state. It is intentionally
// not_clonable (like erhe::graphics::Texture) - a deep copy would need the node
// factory's App_context, and the content-library duplication path does not
// require it for the MVP; graph duplication is done via serialization instead.
class Graph_texture
    : public Graph_asset<Graph_texture, Texture_graph, Texture_graph_node>
    , public erhe::graphics::Texture_reference
{
public:
    Graph_texture();
    explicit Graph_texture(std::string_view name);
    ~Graph_texture() noexcept override;

    // Implements erhe::Item_base
    static constexpr std::string_view static_type_name{"Graph_texture"};
    [[nodiscard]] static constexpr auto get_static_type() -> uint64_t { return erhe::Typed::get_static_type() | editor::Editor_item_types::graph_texture | erhe::Item_type::texture_reference; }

    // Overrides erhe::Typed: the class fixes the token. USD has no prim type
    // for this kind, so the token is the erhe class name, written as a custom
    // typeName (doc/erhe/usd_compatibility.md).
    [[nodiscard]] auto get_class_type_name() const -> std::string_view override { return "Graph_texture"; }

    // Implements erhe::graphics::Texture_reference: the most recently baked
    // texture of this graph's output node, or nullptr when the graph has no
    // usable output (an unbound slot then renders as white).
    [[nodiscard]] auto get_referenced_texture() const -> const erhe::graphics::Texture* override;

    // Overrides erhe::graphics::Texture_reference: the holders a bake must
    // reach - the material slots bound to this graph. A holder registers
    // while it holds the reference (erhe::primitive::Material does it from
    // its slot texture property), so the pointers are those of live objects.
    // Material registers from its copy, assignment and destructor, so these
    // only record the change; the main thread drops the compression.
    void add_user   (erhe::graphics::Texture_reference_user& user) override;
    void remove_user(erhe::graphics::Texture_reference_user& user) override;
    // True once after add_user() / remove_user(); main thread.
    [[nodiscard]] auto take_users_changed() -> bool;
    // The bound material slots changed: the Output nodes go back to their
    // uncompressed bakes and bake again for a new slot kind; main thread.
    void on_users_changed();
    // An evaluation, an output node's bake or its program, or an iteration run waits for Texture_graph_baker::update().
    [[nodiscard]] auto has_pending_bake() const -> bool;
    // A Bake_run renders the graph: its output nodes have no request left, and their bakes are not there yet.
    void set_bake_running(bool running);

    // The output node calls this when the texture get_referenced_texture()
    // returns becomes a different object, which is what every holder's
    // record was built from.
    void notify_referenced_texture_changed();

    // Copies the holders registered through add_user() (the bound material slots).
    void get_users(std::vector<erhe::graphics::Texture_reference_user*>& out_users) const;

    // Scene load: the bakes come from the editor asset where it holds them, which then gets those it
    // lacks (doc/editor/graph_texture.md "Stored bakes").
    void on_loaded();
    [[nodiscard]] auto wants_stored_bakes() const -> bool;
    void clear_stored_bake_request();
    // A node, also of a group, reads something that arrives on a later frame.
    [[nodiscard]] auto is_waiting_for_source() const -> bool;
    // The load's bakes are stored once they are current; a user edit cancels it.
    [[nodiscard]] auto wants_store_after_load() const -> bool;
    void clear_store_after_load();
    // The compress command chose the compressed bakes; until the next bake or a change of the scene's format.
    [[nodiscard]] auto is_compressed_by_command() const -> bool;
    void set_compressed_by_command();
    void clear_compressed_by_command();

    // The encoder the graph's scene chooses for the compressed bakes, the default without a scene.
    [[nodiscard]] auto get_bake_encoder() const -> Graph_bake_encoder;
    // Scene_settings::graph_evaluation of the hosting scene; faster without one.
    [[nodiscard]] auto get_evaluation() const -> Graph_evaluation;
    // The change site of that setting, or of the hosting scene: what follows it evaluates again.
    void on_evaluation_changed();

    // A format update was dropped while no open scene held the graph; it is requested again when one does (undo).
    [[nodiscard]] auto missed_format_update() const -> bool;
    void set_missed_format_update();
    void clear_missed_format_update();

    // Saved with the graph JSON; shown by the texture graph window and written beside an exported material.
    [[nodiscard]] auto get_attribution() const -> const Graph_attribution&;
    void set_attribution(const Graph_attribution& attribution);

    // $time of every composition of this graph and of its groups' subgraphs (doc/editor/texture_graph.md "Graph time").
    static const erhe::property::Property<float> time_property;
    [[nodiscard]] auto get_time() const -> float;
    // Through time_property: a change marks the nodes whose last render read $time dirty.
    void set_time(float time);

    // The node descriptors this graph owns (doc/editor/texture_graph.md "Embedded descriptors"); the factory
    // resolves a type name here first. A node holds its own descriptor, so replacing the table leaves nodes valid.
    [[nodiscard]] auto get_embedded_descriptors() const -> const Embedded_descriptor_table&;
    void set_embedded_descriptors(Embedded_descriptor_table&& table);

    // The group assets this graph owns (doc/editor/texture_graph.md "Embedded groups"); the factory resolves a
    // type name here after the descriptors. A group node holds its own entry, as a descriptor node does.
    [[nodiscard]] auto get_embedded_groups() const -> const Embedded_group_table&;
    void set_embedded_groups(Embedded_group_table&& table);

private:
    mutable std::mutex                                   m_users_mutex;
    std::vector<erhe::graphics::Texture_reference_user*> m_users;         // guarded by m_users_mutex
    bool                                                 m_users_changed{false}; // guarded by m_users_mutex
    bool                                                 m_store_after_load{false};
    bool                                                 m_compressed_by_command{false};
    bool                                                 m_wants_stored_bakes{false};
    bool                                                 m_bake_running{false};
    bool                                                 m_missed_format_update{false};
    // Marks the nodes whose last render read $time dirty, in the groups' subgraphs too.
    void on_time_changed();

    Graph_attribution                                    m_attribution;
    float                                                m_time{0.0f};
    Embedded_descriptor_table                            m_embedded_descriptors;
    Embedded_group_table                                 m_embedded_groups;
};

} // namespace editor
