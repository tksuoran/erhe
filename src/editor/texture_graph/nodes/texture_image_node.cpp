#include "texture_graph/nodes/texture_image_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "texture_graph/bake_key_builder.hpp"
#include "texture_graph/texture_graph_compose.hpp"
#include "texture_graph/texture_payload.hpp"
#include "texture_graph/texture_renderer.hpp"
#include "texture_graph/texture_target_pool.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "content_library/content_library.hpp"
#include "scene/scene_root.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_gltf/gltf.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_texgen/shader_code.hpp"
#include "erhe_texgen/value_type.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace editor {

Texture_image_node::Texture_image_node(App_context& context)
    : Texture_graph_node{"Image"}
    , m_context         {context}
{
    make_output_pin(Texture_pin_key::rgba, "rgba");
}

auto Texture_image_node::is_sampler_source() const -> bool
{
    return true;
}

auto Texture_image_node::get_sampled_texture() const -> const erhe::graphics::Texture*
{
    if (m_texture && erhe::dataformat::is_srgb(m_texture->get_pixelformat())) {
        return m_codes.get();
    }
    return m_texture.get();
}

auto Texture_image_node::get_target_options() const -> Texture_target_options
{
    // Mip levels are used when the texture has them (Texture_renderer::get_sampler).
    return Texture_target_options{
        .format = Texture_target_format::unorm8,
        .filter = Texture_target_filter::linear,
        .mipmap = Texture_target_mipmap::generated
    };
}

auto Texture_image_node::make_sampled_key(Bake_key_builder&) const -> std::optional<erhe::hash::Content_hash>
{
    const std::shared_ptr<Scene_root>      scene_root = get_hosting_scene_root(this);
    const std::shared_ptr<Content_library> library    = scene_root ? scene_root->get_content_library() : std::shared_ptr<Content_library>{};
    if (!m_texture || !library) {
        return {};
    }
    const Resource_metadata* const metadata = library->find_metadata(*m_texture);
    if ((metadata == nullptr) || !metadata->image_source) {
        return {}; // a texture without a source image, such as a render target
    }
    const erhe::gltf::Gltf_image_source& source = *metadata->image_source;
    std::optional<erhe::hash::Content_hash> content_hash = source.get_content_hash();
    if (!content_hash.has_value()) {
        std::vector<std::byte> stream;
        if (!source.read(stream) || stream.empty()) {
            return {};
        }
        content_hash = erhe::hash::Xxh3_128_hasher::hash(stream);
        source.set_content_hash(content_hash.value());
    }
    // The format tells which decode or transcode of the stream is sampled.
    Bake_key_hasher hasher{"image"};
    hasher.add_key (content_hash.value());
    hasher.add_text(erhe::dataformat::c_str(m_texture->get_pixelformat()));
    hasher.add_uint(static_cast<std::uint64_t>(m_texture->get_width()));
    hasher.add_uint(static_cast<std::uint64_t>(m_texture->get_height()));
    hasher.add_uint(static_cast<std::uint64_t>(m_texture->get_level_count()));
    hasher.add_target_options(get_target_options());
    return hasher.finish();
}

void Texture_image_node::resolve()
{
    if (m_texture || m_texture_name.empty() || (m_context.app_scenes == nullptr)) {
        return;
    }
    // Only the hosting scene's library, and only while that scene is open (doc/editor/coding_rules.md).
    erhe::Item_host* const host = get_item_host();
    if ((host == nullptr) || !m_context.app_scenes->is_host_registered(host)) {
        return;
    }
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(this);
    const std::shared_ptr<Content_library> library = scene_root ? scene_root->get_content_library() : std::shared_ptr<Content_library>{};
    if (!library) {
        return;
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
    for (const std::shared_ptr<erhe::graphics::Texture>& texture : library->get_all<erhe::graphics::Texture>()) {
        // A hidden texture is a graph bake, internal to its Graph Texture.
        if (texture->is_shown_in_ui() && (texture->get_name() == m_texture_name)) {
            set_texture(texture);
            return;
        }
    }
}

void Texture_image_node::set_texture(const std::shared_ptr<erhe::graphics::Texture>& texture)
{
    m_texture = texture;
    if (!m_texture || m_subscribed || (m_context.app_message_bus == nullptr)) {
        return;
    }
    // Weak, so a message dispatched while the node is being released does not reach a dead node.
    const std::weak_ptr<erhe::graph::Node> weak_node = node_from_this();
    m_items_removed_subscription = m_context.app_message_bus->items_removed.subscribe(
        [weak_node](Items_removed_message& message) {
            const std::shared_ptr<erhe::graph::Node> node = weak_node.lock();
            if (node) {
                static_cast<Texture_image_node*>(node.get())->on_items_removed(message);
            }
        }
    );
    m_subscribed = true;
}

void Texture_image_node::on_items_removed(Items_removed_message& message)
{
    if (m_texture && message.removed->lookup.contains(m_texture.get())) {
        release_texture();
        mark_dirty();
    }
}

void Texture_image_node::release_texture()
{
    if (m_texture) {
        m_texture_name = m_texture->get_name(); // the current name (a rename follows), so the texture resolves again
    }
    m_texture.reset();
    m_codes.reset();
}

void Texture_image_node::on_removed_from_graph()
{
    // A removed node waits in the undo history; it must not keep the texture alive there.
    release_texture();
    m_preview_texture.reset();
}

void Texture_image_node::release_intermediates()
{
    // m_texture is the content library's.
    m_codes.reset();
    Texture_graph_node::release_intermediates();
}

void Texture_image_node::collect_textures(Texture_graph_textures& out) const
{
    out.intermediates.push_back(m_codes.get());
    Texture_graph_node::collect_textures(out);
}

void Texture_image_node::evaluate(Texture_graph&)
{
    resolve();
    // Without a texture the output has no producer: links from it read as unconnected.
    Texture_payload payload{};
    if (m_texture) {
        payload.source_node  = this;
        payload.output_index = 0;
        payload.value_type   = erhe::texgen::Value_type::rgba;
    }
    set_output(0, payload);
}

namespace {

constexpr Texture_target_options c_codes_options{
    .format = Texture_target_format::unorm8,
    .filter = Texture_target_filter::nearest,
    .mipmap = Texture_target_mipmap::generated
};

} // anonymous namespace

auto Texture_image_node::needs_codes() const -> bool
{
    return m_texture && erhe::dataformat::is_srgb(m_texture->get_pixelformat());
}

void Texture_image_node::collect_bake_pass_shapes(const Texture_renderer& renderer, std::size_t, std::vector<Texture_target_shape>& out)
{
    if (needs_codes()) {
        out.push_back(renderer.get_target_shape(m_texture->get_width(), m_texture->get_height(), c_codes_options));
    }
}

auto Texture_image_node::get_bake_pass_texels(std::size_t) -> std::uint64_t
{
    return needs_codes() ? (static_cast<std::uint64_t>(m_texture->get_width()) * static_cast<std::uint64_t>(m_texture->get_height())) : 0u;
}

auto Texture_image_node::get_sampled_byte_count(const Texture_renderer& renderer) -> std::size_t
{
    return needs_codes() ? renderer.get_target_shape(m_texture->get_width(), m_texture->get_height(), c_codes_options).get_byte_count() : 0u;
}

void Texture_image_node::render_bake_pass(App_context& context, Texture_renderer& renderer, std::size_t)
{
    if (m_texture && (context.current_command_buffer != nullptr)) {
        static_cast<void>(render_codes(context, renderer));
    }
}

void Texture_image_node::recycle_targets(Texture_target_pool& pool)
{
    pool.recycle(std::move(m_codes));
    Texture_graph_node::recycle_targets(pool);
}

auto Texture_image_node::render_codes(App_context& context, Texture_renderer& renderer) -> bool
{
    if (!needs_codes()) {
        m_codes.reset();
        return true;
    }
    // The hardware decodes the sample; encoding it again gives the stored codes, exact at 8 bits.
    static const std::string fragment =
        "void texture_graph_main()\n"
        "{\n"
        "    vec4 c = texture(tex_0, v_uv);\n"
        "    vec3 l = clamp(c.rgb, vec3(0.0), vec3(1.0));\n"
        "    out_color = vec4(mix(l * 12.92, (1.055 * pow(l, vec3(1.0 / 2.4))) - 0.055, greaterThan(l, vec3(0.0031308))), c.a);\n"
        "}\n";
    static const std::vector<erhe::texgen::Uniform>         uniforms{};
    static const std::vector<erhe::texgen::Sampler_binding> sampler_decls{erhe::texgen::Sampler_binding{.name = "tex_0", .binding = 0}};
    const std::vector<Texture_sample_binding> sampler_bindings{
        Texture_sample_binding{
            .binding = 0,
            .name    = "tex_0",
            .texture = m_texture.get(),
            .options = Texture_target_options{.format = Texture_target_format::unorm8, .filter = Texture_target_filter::nearest, .mipmap = Texture_target_mipmap::none}
        }
    };
    return renderer.render_into(
        *context.current_command_buffer, m_codes, m_texture->get_width(), m_texture->get_height(),
        fragment, uniforms, sampler_decls, sampler_bindings, c_codes_options
    );
}

void Texture_image_node::render_products(App_context& context, Texture_renderer& renderer)
{
    if (!m_texture) {
        m_codes.reset();
        m_preview_texture.reset();
        return;
    }
    if ((context.current_command_buffer == nullptr) || !render_codes(context, renderer)) {
        return; // the copy's program is pending; the window renders the node again when it is ready
    }
    if (get_enclosing_group() != nullptr) {
        return; // no window draws a node inside a group
    }
    render_preview_dag(context, renderer, build_texture_compose_dag(*this, 0));
}

void Texture_image_node::render_preview_size(App_context& context, Texture_renderer& renderer)
{
    if (needs_codes() && !m_codes) {
        render_products(context, renderer);
        return;
    }
    render_preview_dag(context, renderer, build_texture_compose_dag(*this, 0)); // the full size copy is current
}

void Texture_image_node::imgui()
{
    // Retry of a missing texture while the node is drawn: the library announces no additions.
    if (!m_texture && !m_texture_name.empty()) {
        resolve();
        if (m_texture) {
            mark_dirty();
        }
    }
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(this);
    const std::shared_ptr<Content_library> library = scene_root ? scene_root->get_content_library() : std::shared_ptr<Content_library>{};
    if (!library) {
        graph_text_line();
        ImGui::TextUnformatted("(no scene)");
        return;
    }
    std::shared_ptr<erhe::graphics::Texture> selected = m_texture;
    graph_parameter_row("Texture");
    const bool picked = library->combo<erhe::graphics::Texture>(m_context, "##texture", selected, true);
    // The combo lists shown textures only; a dropped graph bake is refused as resolve() would.
    if (picked && (!selected || selected->is_shown_in_ui())) {
        m_texture_name = selected ? selected->get_name() : std::string{};
        set_texture(selected);
        mark_dirty();
    }
    if (!m_texture && !m_texture_name.empty()) {
        graph_text_line();
        ImGui::Text("(missing: %s)", m_texture_name.c_str());
    }
}

auto Texture_image_node::get_image() const -> const std::shared_ptr<erhe::graphics::Texture>&
{
    return m_texture;
}

void Texture_image_node::write_parameters(nlohmann::json& out) const
{
    // The name is the texture's key in the scene's library: its current name (a rename follows), or the missing one's.
    out["texture"] = m_texture ? m_texture->get_name() : m_texture_name;
}

void Texture_image_node::read_parameters(const nlohmann::json& in)
{
    if (in.contains("texture") && in["texture"].is_string()) {
        const std::string name = in["texture"].get<std::string>();
        if (name != m_texture_name) {
            m_texture_name = name;
            m_texture.reset(); // resolved in the next evaluation, on the main thread
        }
    }
    mark_dirty();
}

} // namespace editor
