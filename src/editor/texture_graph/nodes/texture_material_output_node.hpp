#pragma once

#include "assets/asset_reference.hpp"
#include "texture_graph/bake_compression.hpp"
#include "texture_graph/node_bake.hpp"
#include "texture_graph/texture_graph_node.hpp"

#include "erhe_primitive/material.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace erhe::graphics  { class Sampler; class Texture; }
namespace erhe::primitive { class Material; }

namespace editor {

class App_context;
class Content_library;
class Scene_root;
class Texture_renderer;

// One composed PBR channel of Texture_material_output_node: the assembled fragment body, its
// uniform values, the samplers it declares with the textures bound to them, and the file-name
// suffix (e.g. "albedo", "metallic_roughness"). The bake renders it into the channel's texture;
// the MCP export writes it to "<dir>/<base_name>_<suffix>.png".
class Material_channel_export
{
public:
    std::string                                suffix;
    std::string                                fragment;
    std::vector<erhe::texgen::Uniform>         uniforms;
    std::vector<erhe::texgen::Sampler_binding> sampler_decls;
    std::vector<Texture_sample_binding>        sampler_bindings;
    bool                                       sampled_texture_waits  {false}; // a texture it samples waits for a program
    bool                                       sampled_texture_pending{false}; // texture_dag_samples_pending_texture()
    std::string                                sampled_texture_error;          // describe_missing_sampled_texture()
    bool                                       reads_time{false};              // Shader_code::reads_time()
    bool                                       samples_held_image{false};      // texture_dag_samples_held_image()
};

// Terminal PBR material node: its inputs are the physically-based channels
// (albedo, metallic, roughness, normal, occlusion, emissive), each composed
// from its connected subtree and baked to a Content_library texture at a chosen
// power-of-two size, then assembled into a full erhe::primitive::Material.
//
// Channel -> material slot mapping (matching how standard.frag samples, see
// erhe::scene_renderer::Material_buffer and res/shaders/standard.frag):
//   albedo    -> base_color.texture      (base_color scalar driven to white)
//   normal    -> normal.texture          (normal_texture_scale = 1; converted from Material
//                                        Maker's encoding, doc/editor/texture_graph.md "Material output")
//   emissive  -> emissive.texture         (emissive scalar driven to white)
//   occlusion \                          occlusion.texture (occlusion.r);
//   roughness  } -> ONE packed ORM texture, glTF convention R = occlusion,
//   metallic  /                          G = roughness, B = metallic; assigned
//                                        to metallic_roughness.texture
//                                        (roughness = .g, metallic = .b) and,
//                                        when occlusion is connected, also to
//                                        occlusion.texture (occlusion = .r).
//                                        Baked for a linked normal alone too
//                                        (get_bake_variance()).
//
// Each channel has two type-tagged input pins so common generators connect
// (colorize / uniform emit rgba, normal_map / color_noise emit rgb, the noise
// family emits grayscale); the first connected pin per channel is baked, with
// texgen conversion applied to the channel's target type. Unconnected channels
// bake no texture and leave the material's scalar default.
//
// Like Texture_output_node, baking runs on the main thread from
// render_products() (driven by Texture_graph_window per dirty node): assemble +
// compile + render into persistent Textures, attach them under the owning Graph
// Texture (hidden items of its content library), and - when "Assign to
// material" is on and a material is selected - drive the material's texture
// samplers and scalar fallbacks.
// Disconnecting a channel drops its texture and reverts that slot; removing the
// node unregisters every texture and clears the assignments.
class Texture_material_output_node : public Texture_graph_node
{
public:
    explicit Texture_material_output_node(App_context& context);
    ~Texture_material_output_node() noexcept override;

    // Implements Texture_graph_node
    void evaluate         (Texture_graph& graph) override;
    void imgui            () override;
    void release_intermediates() override;
    // One pass per bake, by Node_bake::index.
    [[nodiscard]] auto get_bake_pass_count() const -> std::size_t override;
    void collect_bake_pass_sources(std::size_t pass, std::vector<Texture_graph_node*>& out) override;
    void collect_bake_pass_shapes (const Texture_renderer& renderer, std::size_t pass, std::vector<Texture_target_shape>& out) override;
    [[nodiscard]] auto get_bake_pass_texels      (std::size_t pass) -> std::uint64_t override;
    [[nodiscard]] auto request_bake_pass_programs(Texture_renderer& renderer, std::size_t pass) -> Texture_program_state override;
    void render_bake_pass(App_context& context, Texture_renderer& renderer, std::size_t pass) override;
    void begin_bake() override;
    void end_bake  () override;
    void collect_textures     (Texture_graph_textures& out) const override;
    [[nodiscard]] auto is_bake_output() const -> bool override { return true; }
    void collect_bakes(std::vector<Node_bake>& out) const override;
    void resolve_bake_references() override;
    void install_bakes(App_context& context, Texture_renderer& renderer, std::span<const Installed_bake> bakes) override;
    // The compressed copies are bound into the assigned material's slots.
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

    // Composes every connected channel, as the bake does, for scripted PNG export (the ORM channels
    // are packed into one "metallic_roughness" fragment; occlusion is also exported standalone).
    // The sampler bindings point at the buffers' current textures. Empty when nothing is connected.
    [[nodiscard]] auto build_channel_exports() const -> std::vector<Material_channel_export>;
    [[nodiscard]] auto get_base_name() const -> const std::string&;

    // The uncompressed bake material's slot samples (the bake or its compressed copy bound); false for none.
    [[nodiscard]] auto get_export_bake(
        const erhe::primitive::Material& material,
        Bake_slot                        slot,
        Bake_source&                     out_bake
    ) const -> bool;
    // The widening of the slot's use: the one source of collect_bakes(), compress() and Export.
    [[nodiscard]] auto get_bake_variance(Bake_slot slot) const -> std::optional<Bake_variance_use>;
    // Puts back into values the layout settings a compression changed on material.
    void apply_source_layout(const erhe::primitive::Material& material, erhe::primitive::Material_values& values) const;
    [[nodiscard]] auto get_bake_serial() const -> std::uint64_t override;
    [[nodiscard]] auto get_bake_hash_cache() -> Bake_layout_hash_cache&;
    [[nodiscard]] auto get_mip_settings() const -> const Bake_mip_settings& { return m_mip_settings; }

private:
    // The bake a material slot of this node samples, null when that channel has none.
    [[nodiscard]] auto get_slot_bake(Bake_slot slot) const -> const std::shared_ptr<erhe::graphics::Texture>&;
    // Whether a slot samples the uncompressed bake (Node_bake::index), or none a compressed version of it.
    [[nodiscard]] auto samples_uncompressed(std::size_t index) const -> bool;
    // drop_compression() of one slot.
    void drop_slot_compression(Bake_slot slot);
    // Back to the uncompressed bakes, uploaded again where they were released.
    void leave_compression();
    // Whether any of the three channels of the ORM bake is linked.
    [[nodiscard]] auto is_orm_linked() const -> bool;
    // Whether the spread of a linked normal widens the roughness of the assigned material's compressed ORM bake.
    [[nodiscard]] auto widens_roughness() const -> bool;
    // What the ORM bake holds (doc/editor/graph_texture.md "Normal variance into roughness").
    enum class Orm_bake : unsigned int {
        none = 0,
        channels, // the linked channels; the node's roughness factor is on the material
        widened,  // the same with the roughness factor in G; the material's is 1
        unlinked  // the constant of a linked normal alone; the material's roughness factor is 1
    };
    [[nodiscard]] auto get_orm_bake() const -> Orm_bake;
    [[nodiscard]] auto build_current_orm_dag() const -> Texture_compose_dag;
    // The composition of a bake pass; not ok for a channel that is not linked.
    [[nodiscard]] auto build_bake_pass_dag(std::size_t pass, Texture_target_options& out_options) const -> Texture_compose_dag;
    // The metallic and roughness that go with m_orm_bake.
    void write_orm_factors(erhe::primitive::Material& material) const;
    [[nodiscard]] auto make_bake_key(const Texture_compose_dag& dag, const Texture_target_options& options) const -> std::optional<erhe::hash::Content_hash>;
    // Hides texture and holds it as the compressed version of slot.
    void hold_compressed(Bake_slot slot, const std::shared_ptr<erhe::graphics::Texture>& texture);
    // Binds the slot's bake, the compressed version with its layout where the node holds one.
    void bind_slot(const std::shared_ptr<erhe::primitive::Material>& material, Bake_slot slot);
    // After a bake (index as collect_bakes()): the slots' compressed versions are those of the installed bake, or none.
    void finish_bake(std::size_t index, std::span<const Bake_slot> slots);
    void update_preview_texture();
    void register_orm();

    // A separately-baked channel (albedo / normal / emissive): its persistent
    // render target and the texture currently attached under the owning Graph Texture.
    class Baked_texture
    {
    public:
        std::shared_ptr<erhe::graphics::Texture> target;     // persistent render target (reused / resized)
        std::shared_ptr<erhe::graphics::Texture> registered; // what is currently attached under the owning asset
    };

    enum class Separate_channel : std::size_t { albedo = 0, normal = 1, emissive = 2, count = 3 };

    // The connected source for a channel (empty source_node when unconnected),
    // preferring the channel's primary input pin over its secondary one.
    [[nodiscard]] auto pick_channel(std::size_t first_pin) const -> Texture_input;

    void render_separate_channel(
        Texture_renderer&      renderer,
        Separate_channel       channel,
        const Texture_input&   input,
        int                    size
    );
    void render_orm(Texture_renderer& renderer, int size);

    void register_texture  (Baked_texture& slot, const std::string& name);
    void unregister_texture(Baked_texture& slot);
    void unregister_orm    ();
    // The scene whose content library holds the material: the stored
    // selection when set and still registered, else re-resolved through the
    // owning asset's host (single-scene fallback). The resolved scene is
    // stored back into m_scene_root.
    [[nodiscard]] auto resolve_scene_root() -> std::shared_ptr<Scene_root>;
    // resolve_scene_root()'s content library; null when no scene resolves
    // or the library has no textures folder.
    [[nodiscard]] auto get_content_library() -> std::shared_ptr<Content_library>;
    // Main-thread lazy resolution of the stored material key through the
    // asset manager (R4: read_parameters only stores the key).
    void resolve_reference();
    [[nodiscard]] auto get_material() const -> std::shared_ptr<erhe::primitive::Material>;

    App_context&                                                        m_context;
    // weak: this node is owned (via its Graph_texture asset) by the scene's
    // content library, so a shared_ptr here would be a strong ownership
    // cycle Scene_root -> content library -> Graph_texture -> this node ->
    // Scene_root, keeping a closed scene alive forever (scene-close bug
    // class, see doc/editor/coding_rules.md "Scene-hosted references in editor parts").
    // The scene is not an asset; the material reference is (R4).
    std::weak_ptr<Scene_root>                                           m_scene_root;
    Asset_reference                                                     m_material_reference{Asset_hold::observing}; // a graph does not keep its closed scene loaded
    std::array<Baked_texture, static_cast<std::size_t>(Separate_channel::count)> m_separate;
    std::shared_ptr<erhe::graphics::Texture>                            m_orm_target;
    std::shared_ptr<erhe::graphics::Texture>                            m_orm_registered;
    Orm_bake                                                            m_orm_bake{Orm_bake::none}; // of m_orm_target, or of the released one
    // Indexed by Bake_slot; each also attached under the owning asset while set.
    std::array<std::shared_ptr<erhe::graphics::Texture>, 5>             m_compressed;
    Graph_bake_encoder                                                  m_compressed_encoder{}; // of every texture of m_compressed
    Material_layout_snapshot                                            m_layout_snapshot;
    Bake_mip_settings                                                   m_mip_settings;
    std::uint64_t                                                       m_bake_serial{0}; // of every bake of the last render_products()
    Bake_layout_hash_cache                                              m_bake_hash_cache;
    Bake_refusal_cache                                                  m_bake_refusals;
    // The bakes by Node_bake::index: the separate channels, then the ORM bake.
    std::array<const Installed_bake*, 4>                                m_installed{};            // install_bakes() only
    std::array<std::shared_ptr<const Stored_bake>, 4>                   m_released{};             // the uncompressed bakes that are not on the GPU
    std::array<bool, 4>                                                 m_bake_current{};         // the last render_products() made it
    std::string                                                         m_base_name{"Material"};
    int                                                                 m_size_index{2}; // 0:256 1:512 2:1024 3:2048
    bool                                                                m_assign_to_material{true};
    // The material's scalars for the baked channels (doc/editor/texture_graph.md "Material output").
    std::array<float, 4>                                                m_albedo_color{1.0f, 1.0f, 1.0f, 1.0f}; // alpha unused
    float                                                               m_metallic         {1.0f};
    float                                                               m_roughness        {1.0f};
    float                                                               m_emission_energy  {1.0f};
    float                                                               m_normal_scale     {1.0f};
    float                                                               m_occlusion_direct {0.0f};
    float                                                               m_normal_variance_roughness{1.0f}; // strength of the widening, 0 for none
};

} // namespace editor
