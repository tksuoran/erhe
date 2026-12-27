#pragma once

#include "assets/asset_reference.hpp"
#include "texture_graph/bake_compression.hpp"
#include "texture_graph/node_bake.hpp"
#include "texture_graph/texture_graph_node.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace erhe::graphics  { class Sampler; class Texture; }
namespace erhe::primitive { class Material; }

namespace editor {

class App_context;
class Scene_root;

// Terminal node baking its input texture subtree into a Content_library texture
// at a chosen power-of-two size, optionally assigning it to a material's base
// color channel.
//
// It has no descriptor / GLSL of its own (descriptor() == nullptr); instead it
// composes and renders the node feeding its connected input. Three input pins
// (f / rgb / rgba) let any MVP value type connect (pin keys are per-type, so a
// single-type input would reject the others); the highest-channel connected
// input wins and is wrapped to vec4 by the composer at bake time.
//
// Baking runs on the main thread from Texture_graph_baker::update() via the
// overridden render_products(): assemble + compile + render into a persistent
// Texture, attach it under the owning Graph Texture (a hidden item of its
// content library) with the editable name, and - when "Assign to material base color" is on and a
// material is selected - set that material's base_color sampler. A disconnected
// input keeps the last baked texture (no crash).
class Texture_output_node : public Texture_graph_node
{
public:
    explicit Texture_output_node(App_context& context);
    ~Texture_output_node() noexcept override;

    // Implements Texture_graph_node
    void evaluate         (Texture_graph& graph) override;
    void imgui            () override;
    void release_intermediates() override;
    void collect_bake_pass_sources(std::size_t pass, std::vector<Texture_graph_node*>& out) override;
    void collect_bake_pass_shapes (const Texture_renderer& renderer, std::size_t pass, std::vector<Texture_target_shape>& out) override;
    [[nodiscard]] auto request_bake_pass_programs(Texture_renderer& renderer, std::size_t pass) -> Texture_program_state override;
    void collect_textures     (Texture_graph_textures& out) const override;
    [[nodiscard]] auto is_bake_output() const -> bool override { return true; }
    void collect_bakes(std::vector<Node_bake>& out) const override;
    void resolve_bake_references() override;
    void install_bakes(App_context& context, Texture_renderer& renderer, std::span<const Installed_bake> bakes) override;
    // The compressed copy is in the layout of the material slots bound to the owning Graph_texture.
    void compress(Bake_compressor& compressor) override;
    [[nodiscard]] auto has_compression() const -> bool override;
    [[nodiscard]] auto get_compressed_family() const -> std::optional<Block_family> override;
    [[nodiscard]] auto get_compressed_encoder() const -> std::optional<Graph_bake_encoder> override;
    void drop_compression() override;
    [[nodiscard]] auto get_released_bakes() const -> std::span<const std::shared_ptr<const Stored_bake>> override;
    void release_bake(std::size_t index, const std::shared_ptr<const Stored_bake>& stored) override;
    void restore_bake(std::size_t index, const std::shared_ptr<erhe::graphics::Texture>& texture) override;
    void on_removed_from_graph() override;
    void render_products  (App_context& context, Texture_renderer& renderer) override;
    void write_parameters (nlohmann::json& out) const override;
    void read_parameters  (const nlohmann::json& in) override;
    [[nodiscard]] auto render_target_size  () const -> int   override;
    // The bake resolution is content (the serialized "size" parameter) -
    // never display-scaled.
    [[nodiscard]] auto uses_display_scaled_preview() const -> bool override { return false; }

    // The compressed bake, else the latest bake; null before the first bake.
    [[nodiscard]] auto get_baked_texture() const -> const erhe::graphics::Texture*;

    // The material slots bound to the owning Graph_texture changed: drops a compression
    // made for another use, and bakes again when the bake format of the slot kind changed.
    void on_users_changed();

    // The uncompressed bake; none when the graph has not baked.
    [[nodiscard]] auto get_export_bake() const -> Bake_source;
    [[nodiscard]] auto get_bake_serial() const -> std::uint64_t override;
    [[nodiscard]] auto get_bake_hash_cache() -> Bake_layout_hash_cache&;
    [[nodiscard]] auto get_mip_settings() const -> const Bake_mip_settings& { return m_mip_settings; }
    // Puts back into values the layout settings a compression changed on material.
    void apply_source_layout(const erhe::primitive::Material& material, erhe::primitive::Material_values& values) const;

private:
    class Bound_slots
    {
    public:
        std::optional<Bake_slot>                                slot;     // unbound: none
        bool                                                    conflict{false}; // bound to slots of different kinds
        std::vector<std::shared_ptr<erhe::primitive::Material>> materials;
    };
    // What a compression encodes the bake for; nullopt when the bound slots or their channels differ.
    [[nodiscard]] auto get_bake_use() const -> std::optional<Bake_use>;
    // The material slots bound to the owning Graph_texture.
    void get_bound_slots(Bound_slots& out) const;
    // Caches the filter class of the bound slots for imgui(); runs where the bindings change.
    void update_bound_filter_class();
    // The format of the bake: that of the bound slot kind; unbound, base color.
    [[nodiscard]] auto get_bake_target_options() const -> Texture_target_options;

    // Index (0..3) of the connected input pin to bake, preferring the highest
    // channel count (rgba > rgb > f); -1 when nothing is connected.
    [[nodiscard]] auto connected_input_index() const -> int;
    // Binds texture as the compressed copy for use: the layout of the bound materials follows it.
    void adopt_compressed(const std::shared_ptr<erhe::graphics::Texture>& texture, const Bake_use& use);
    // The layout of exactly the bound materials is the compressed one.
    void update_layout_snapshots();
    // Back to the uncompressed bake, uploaded again when it was released.
    void leave_compression();
    void register_texture();
    void unregister_texture();
    void notify_referenced_texture_changed();
    void assign_to_material();
    // The scene whose content library holds the material: the stored
    // selection when set and still registered, else re-resolved through the
    // owning asset's host (single-scene fallback); stored back on resolve.
    [[nodiscard]] auto resolve_scene_root() -> std::shared_ptr<Scene_root>;
    // Main-thread lazy resolution of the stored material key through the
    // asset manager (R4: read_parameters only stores the key).
    void resolve_reference();
    [[nodiscard]] auto get_material() const -> std::shared_ptr<erhe::primitive::Material>;

    App_context&                               m_context;
    // weak: this node is owned (via its Graph_texture asset) by the scene's
    // content library, so a shared_ptr here would be a strong ownership
    // cycle Scene_root -> content library -> Graph_texture -> this node ->
    // Scene_root, keeping a closed scene alive forever (scene-close bug
    // class, see doc/editor/coding_rules.md "Scene-hosted references in editor parts").
    // The scene is not an asset; the material reference is (R4).
    std::weak_ptr<Scene_root>                  m_scene_root;
    Asset_reference                            m_material_reference{Asset_hold::observing}; // the material holds the graph
    std::shared_ptr<erhe::graphics::Texture>   m_registered_texture; // what is currently attached under the owning asset
    std::shared_ptr<erhe::graphics::Texture>   m_compressed_texture; // also attached under the owning asset while set
    std::vector<Material_layout_snapshot>      m_layout_snapshots;   // one per material bound when compressed
    Bake_mip_settings                          m_mip_settings;
    std::optional<Bake_filter_class>           m_bound_filter_class{get_bake_filter_class(Bake_slot::base_color)}; // none: bound to slots of different kinds
    Bake_use                                   m_compressed_use;     // of m_compressed_texture
    std::array<std::shared_ptr<const Stored_bake>, 1> m_released{};  // the uncompressed bake while it is not on the GPU
    const Installed_bake*                      m_installed{nullptr}; // install_bakes() only: render_products() takes it
    bool                                       m_bake_current{false}; // the last render_products() made the bake
    std::uint64_t                              m_bake_serial{0};
    Bake_layout_hash_cache                     m_bake_hash_cache;
    Bake_refusal_cache                         m_bake_refusals;
    std::string                                m_texture_name{"Texture Graph"};
    int                                        m_size_index{2};      // 0:256 1:512 2:1024 3:2048
    bool                                       m_assign_to_material{false};
};

} // namespace editor
