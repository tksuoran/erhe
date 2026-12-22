#pragma once

#include "texture_graph/texture_graph_node.hpp"
#include "app_message.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <memory>
#include <string>

namespace erhe::graphics { class Texture; }

namespace editor {

class App_context;

// Image node: samples a texture of the hosting scene's content library
// (doc/editor/texture_graph.md "Image node"; Material Maker's gen_image.gd).
class Texture_image_node : public Texture_graph_node
{
public:
    explicit Texture_image_node(App_context& context);

    // Implements Texture_graph_node
    void evaluate             (Texture_graph& graph) override;
    void imgui                () override;
    void release_intermediates() override;
    void collect_textures     (Texture_graph_textures& out) const override;
    void on_removed_from_graph() override;
    void render_products      (App_context& context, Texture_renderer& renderer) override;
    void render_preview_size  (App_context& context, Texture_renderer& renderer) override;
    [[nodiscard]] auto make_sampled_key(Bake_key_builder& builder) const -> std::optional<erhe::hash::Content_hash> override;
    void write_parameters     (nlohmann::json& out) const override;
    void read_parameters      (const nlohmann::json& in) override;
    [[nodiscard]] auto is_sampler_source  () const -> bool override;
    [[nodiscard]] auto get_sampled_texture() const -> const erhe::graphics::Texture* override;
    [[nodiscard]] auto get_target_options () const -> Texture_target_options override;
    void collect_bake_pass_shapes(const Texture_renderer& renderer, std::size_t pass, std::vector<Texture_target_shape>& out) override;
    [[nodiscard]] auto get_bake_pass_texels  (std::size_t pass) -> std::uint64_t override;
    [[nodiscard]] auto get_sampled_byte_count(const Texture_renderer& renderer) -> std::size_t override;
    // Without the thumbnail.
    void render_bake_pass(App_context& context, Texture_renderer& renderer, std::size_t pass) override;
    void recycle_targets (Texture_target_pool& pool) override;

    // The library texture the node samples; null while its name resolves to none.
    [[nodiscard]] auto get_image() const -> const std::shared_ptr<erhe::graphics::Texture>&;

private:
    // Finds the named texture in the hosting scene's library; main thread.
    void resolve();
    void set_texture(const std::shared_ptr<erhe::graphics::Texture>& texture);
    void on_items_removed(Items_removed_message& message);
    // Drops the texture, keeping its current name to resolve it again.
    void release_texture();
    // An sRGB texture is sampled through m_codes, a copy of its stored codes,
    // since graph values are sRGB-encoded as in Material Maker; false while it renders.
    [[nodiscard]] auto render_codes(App_context& context, Texture_renderer& renderer) -> bool;
    [[nodiscard]] auto needs_codes() const -> bool;

    App_context&                                          m_context;
    std::string                                           m_texture_name;
    std::shared_ptr<erhe::graphics::Texture>              m_texture;
    std::shared_ptr<erhe::graphics::Texture>              m_codes;
    erhe::message_bus::Subscription<Items_removed_message> m_items_removed_subscription;
    bool                                                  m_subscribed{false};
};

} // namespace editor
