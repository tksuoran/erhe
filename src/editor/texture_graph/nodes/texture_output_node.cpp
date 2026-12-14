#include "texture_graph/nodes/texture_output_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"

#include "texture_graph/bake_key_builder.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/node_bake.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "texture_graph/texture_graph_compose.hpp"
#include "texture_graph/texture_graph_widgets.hpp"
#include "texture_graph/texture_payload.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "scene/generated/graph_bake_encoder.hpp"
#include "scene/scene_root.hpp"

#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/shader_code.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cfloat>
#include <optional>
#include <utility>

namespace editor {

namespace {

constexpr const char* c_size_names[] = { "256", "512", "1024", "2048" };
constexpr int         c_size_values[] = { 256, 512, 1024, 2048 };

}

Texture_output_node::Texture_output_node(App_context& context)
    : Texture_graph_node{"Output"}
    , m_context         {context}
{
    // One pin per value type so any MVP generator can connect (pin keys are
    // per-type). f / rgb / rgba, keyed to match each type's source pin.
    make_input_pin(Texture_pin_key::grayscale, "f");
    make_input_pin(Texture_pin_key::rgb,       "rgb");
    make_input_pin(Texture_pin_key::rgba,      "rgba");
    m_material_reference.set_user_label("graph texture output material");
}

Texture_output_node::~Texture_output_node() noexcept
{
    if (!m_released.front()) {
        drop_compression();
    } else {
        detach_bake(m_compressed_texture);
    }
    unregister_texture();
}

auto Texture_output_node::get_material() const -> std::shared_ptr<erhe::primitive::Material>
{
    return m_material_reference.get_as<erhe::primitive::Material>();
}

void Texture_output_node::resolve_reference()
{
    // Main thread only (the manager verifies). scene_local misses do not
    // latch, so calls double as the retry. Deliberately does NOT mark the
    // node dirty: the render / assignment path consumes the just-resolved
    // material in the same pass, and a lingering dirty flag would cause a
    // spurious extra bake. The imgui retry marks dirty itself on the
    // resolve transition.
    if (m_material_reference.get() || m_material_reference.get_key().name.empty()) {
        return;
    }
    m_material_reference.resolve(*m_context.asset_manager);
}

void Texture_output_node::resolve_bake_references()
{
    resolve_reference();
}

void Texture_output_node::on_removed_from_graph()
{
    drop_compression();
    unregister_texture();
    m_released.front().reset();
    // Only a resolved material can carry this node's assignments; an
    // unresolved reference never assigned anything, so nothing to clear.
    const std::shared_ptr<erhe::primitive::Material> material = get_material();
    if (m_assign_to_material && material) {
        material->clear_value(erhe::primitive::Material::base_color_texture_property);
        material->set_slot_sampler(material->get_data().texture_samplers.base_color, {});
    }
}

void Texture_output_node::release_intermediates()
{
    // The bake stays: it is the preview texture.
}

void Texture_output_node::collect_textures(Texture_graph_textures& out) const
{
    if (m_compressed_texture) {
        out.final_bakes.push_back(m_compressed_texture.get());
        out.intermediates.push_back(m_registered_texture.get());
    } else {
        out.final_bakes.push_back(m_registered_texture.get());
    }
}

auto Texture_output_node::render_target_size() const -> int
{
    const int index = std::clamp(m_size_index, 0, 3);
    return c_size_values[index];
}

auto Texture_output_node::get_baked_texture() const -> const erhe::graphics::Texture*
{
    if (m_compressed_texture) {
        return m_compressed_texture.get();
    }
    return m_registered_texture.get();
}

auto Texture_output_node::connected_input_index() const -> int
{
    // Prefer the highest channel count when several inputs are connected.
    for (int i = 2; i >= 0; --i) {
        if (input_from_links(static_cast<std::size_t>(i)).source_node != nullptr) {
            return i;
        }
    }
    return -1;
}

void Texture_output_node::evaluate(Texture_graph&)
{
    // No outputs; refresh input payloads so a downstream query (none in the MVP)
    // and the UI's connectivity read are consistent.
    pull_inputs();
}

void Texture_output_node::render_products(App_context& context, Texture_renderer& renderer)
{
    update_bound_filter_class(); // a node added to a bound graph gets no users change
    if (context.current_command_buffer == nullptr) {
        return;
    }
    resolve_reference(); // main thread; deferred material key resolves here at the latest
    m_bake_current = false;
    const int input_index = connected_input_index();
    if (input_index < 0) {
        return; // disconnected - keep the last baked texture
    }
    const Texture_input input = typed_input_from_links(static_cast<std::size_t>(input_index));
    if (input.source.source_node == nullptr) {
        return;
    }

    const Texture_compose_dag dag = build_texture_input_dag(input);
    if (m_installed != nullptr) {
        m_preview_texture = m_installed->source.texture;
        note_dag_inputs(dag);
    } else if (!render_dag(context, renderer, dag, get_preview_texture_ref(), render_target_size(), get_bake_target_options())) {
        return; // compose error / buffer texture not ready - keep the previous texture
    }
    m_bake_current = true;
    m_bake_serial  = next_bake_serial();
    m_released.front() = (m_installed != nullptr) ? m_installed->source.stored : std::shared_ptr<const Stored_bake>{};

    register_texture();
    drop_compression(); // after the bake: a render that failed or waits keeps what the slots show
    if (m_assign_to_material) {
        assign_to_material();
    }
    if ((m_installed != nullptr) && !m_installed->compressed.empty()) {
        const std::optional<Bake_use> use = get_bake_use();
        adopt_compressed(m_installed->compressed.front().texture, use.value_or(Bake_use{.slot = m_installed->compressed.front().slot, .mip = get_bake_mip_choice(m_mip_settings, m_installed->compressed.front().slot), .encoder = get_bake_encoder()}));
    }
}

void Texture_output_node::collect_bake_pass_sources(std::size_t, std::vector<Texture_graph_node*>& out)
{
    if (const int input_index = connected_input_index(); input_index >= 0) {
        collect_sampled_sources(input_from_links(static_cast<std::size_t>(input_index)).source_node, out);
    }
}

void Texture_output_node::collect_bake_pass_shapes(const Texture_renderer& renderer, std::size_t, std::vector<Texture_target_shape>& out)
{
    const Texture_target_shape shape = renderer.get_target_shape(render_target_size(), render_target_size(), get_bake_target_options());
    const std::shared_ptr<erhe::graphics::Texture>& bake = get_preview_texture();
    const bool reused = bake && (bake->get_width() == shape.width) && (bake->get_pixelformat() == to_dataformat(shape.format));
    if (!reused && (connected_input_index() >= 0)) {
        out.push_back(shape);
    }
}

auto Texture_output_node::request_bake_pass_programs(Texture_renderer& renderer, std::size_t) -> Texture_program_state
{
    update_bound_filter_class(); // decides the target options, as in render_products()
    const int           input_index = connected_input_index();
    const Texture_input input       = (input_index >= 0) ? typed_input_from_links(static_cast<std::size_t>(input_index)) : Texture_input{};
    if (input.source.source_node == nullptr) {
        return Texture_program_state::ready; // renders nothing
    }
    return request_dag_program(renderer, build_texture_input_dag(input), get_preview_texture_ref(), get_bake_target_options());
}

void Texture_output_node::install_bakes(App_context& context, Texture_renderer& renderer, const std::span<const Installed_bake> bakes)
{
    m_installed = &bakes.front();
    render_products(context, renderer);
    m_installed = nullptr;
}

void Texture_output_node::collect_bakes(std::vector<Node_bake>& out) const
{
    const int           input_index = connected_input_index();
    const Texture_input input       = (input_index >= 0) ? typed_input_from_links(static_cast<std::size_t>(input_index)) : Texture_input{};
    if (input.source.source_node == nullptr) {
        return; // bakes nothing
    }
    const Texture_target_options options = get_bake_target_options();
    Node_bake& bake = out.emplace_back();
    bake.key = Bake_key{.channel = "output", .size = render_target_size(), .format = options.format, .key = {}};
    if (!shows_held_image()) {
        bake.key.key = Bake_key_builder{}.get_target_key(build_texture_input_dag(input), bake.key.size, options);
    }
    if (m_bake_current) {
        bake.source      = get_export_bake();
        bake.bake_serial = m_bake_serial;
    }
    const std::optional<Bake_use> use = get_bake_use();
    if (use.has_value()) {
        bake.uses.push_back(use.value());
    }
}

void Texture_output_node::register_texture()
{
    const std::shared_ptr<erhe::graphics::Texture>& texture = get_preview_texture();
    if (!texture) {
        return;
    }
    texture->set_name(m_texture_name);
    // The bake is internal to its Graph Texture, the one item of the graph the user sees and binds.
    texture->disable_flag_bits(erhe::Item_flags::show_in_ui);

    if (m_registered_texture == texture) {
        return; // already registered (same object, only its contents were re-rendered)
    }
    if (!attach_bake(texture)) {
        return;
    }
    detach_bake(m_registered_texture);
    m_registered_texture = texture;
    notify_referenced_texture_changed();
}

void Texture_output_node::unregister_texture()
{
    detach_bake(m_registered_texture);
    const bool had_texture = static_cast<bool>(m_registered_texture);
    m_registered_texture.reset();
    if (had_texture) {
        notify_referenced_texture_changed();
    }
}

auto Texture_output_node::get_export_bake() const -> Bake_source
{
    return Bake_source{.texture = m_registered_texture, .stored = m_released.front()};
}

auto Texture_output_node::has_compression() const -> bool
{
    return static_cast<bool>(m_compressed_texture);
}

auto Texture_output_node::get_compressed_family() const -> std::optional<Block_family>
{
    return m_compressed_texture ? get_format_block_family(m_compressed_texture->get_pixelformat()) : std::nullopt;
}

auto Texture_output_node::get_compressed_encoder() const -> std::optional<Graph_bake_encoder>
{
    return m_compressed_texture ? std::optional<Graph_bake_encoder>{m_compressed_use.encoder} : std::nullopt;
}

auto Texture_output_node::get_released_bakes() const -> std::span<const std::shared_ptr<const Stored_bake>>
{
    return m_released;
}

void Texture_output_node::release_bake(const std::size_t, const std::shared_ptr<const Stored_bake>& stored)
{
    if (!m_compressed_texture || !m_registered_texture) {
        return;
    }
    detach_bake(m_registered_texture);
    m_registered_texture.reset();
    m_preview_texture.reset();
    m_released.front() = stored;
}

void Texture_output_node::restore_bake(const std::size_t, const std::shared_ptr<erhe::graphics::Texture>& texture)
{
    m_released.front().reset();
    m_preview_texture = texture;
    register_texture();
}

void Texture_output_node::leave_compression()
{
    if (!m_compressed_texture) {
        return;
    }
    if (!m_context.texture_graph_baker->restore_uncompressed(*this)) {
        request_preview_render(); // its stored copy is gone
    }
    drop_compression();
}

auto Texture_output_node::get_bake_serial() const -> std::uint64_t
{
    return m_bake_serial;
}

auto Texture_output_node::get_bake_hash_cache() -> Bake_layout_hash_cache&
{
    return m_bake_hash_cache;
}

void Texture_output_node::apply_source_layout(const erhe::primitive::Material& material, erhe::primitive::Material_values& values) const
{
    for (const Material_layout_snapshot& snapshot : m_layout_snapshots) {
        snapshot.apply_captured(material, values);
    }
}

void Texture_output_node::compress(Bake_compressor& compressor)
{
    if (m_compressed_texture) {
        compressor.note_compressed(m_compressed_use.slot, *m_compressed_texture);
        return;
    }
    const std::shared_ptr<Graph_texture> owning = get_owning_graph_texture();
    if (!m_registered_texture || !owning) {
        return;
    }

    const std::optional<Bake_use> use = get_bake_use();
    if (!use.has_value()) {
        log_textures->warn(
            "Texture graph compression: '{}' is bound to slots without one block format, or to materials that read different channels; left uncompressed",
            owning->get_name()
        );
        return;
    }
    const std::shared_ptr<erhe::graphics::Texture> compressed = compressor.make_texture(
        compressor.find_blocks(*m_registered_texture, use.value(), m_texture_name + " compressed", m_bake_refusals, m_bake_serial)
    );
    if (compressed) {
        adopt_compressed(compressed, use.value());
    }
}

void Texture_output_node::adopt_compressed(const std::shared_ptr<erhe::graphics::Texture>& texture, const Bake_use& use)
{
    texture->set_name(m_texture_name + " compressed");
    texture->disable_flag_bits(erhe::Item_flags::show_in_ui);
    static_cast<void>(attach_bake(texture));
    m_compressed_texture = texture;
    m_compressed_use     = use;
    update_layout_snapshots();
    notify_referenced_texture_changed();
}

void Texture_output_node::update_layout_snapshots()
{
    Bound_slots bound;
    get_bound_slots(bound);
    std::erase_if(
        m_layout_snapshots,
        [&bound](Material_layout_snapshot& snapshot) -> bool {
            if (std::find(bound.materials.begin(), bound.materials.end(), snapshot.get_material()) != bound.materials.end()) {
                return false;
            }
            snapshot.restore();
            return true;
        }
    );
    for (const std::shared_ptr<erhe::primitive::Material>& material : bound.materials) {
        const bool captured = std::any_of(
            m_layout_snapshots.begin(), m_layout_snapshots.end(),
            [&material](const Material_layout_snapshot& snapshot) -> bool { return snapshot.get_material() == material; }
        );
        if (!captured) {
            m_layout_snapshots.emplace_back().capture(material, m_compressed_use.slot);
            apply_compressed_layout(*material, m_compressed_use.slot);
        }
    }
}

auto Texture_output_node::get_bake_use() const -> std::optional<Bake_use>
{
    Bound_slots bound;
    get_bound_slots(bound);
    if (bound.conflict) {
        return {};
    }
    const Bake_slot slot = bound.slot.value_or(Bake_slot::base_color);
    Bake_use        use{.slot = slot, .mip = get_bake_mip_choice(m_mip_settings, slot), .encoder = get_bake_encoder()};
    for (std::size_t i = 0, end = bound.materials.size(); i < end; ++i) {
        // As the material reads the uncompressed bake, whose channels must be the same for all.
        erhe::primitive::Material_values values = bound.materials[i]->get_values();
        apply_source_layout(*bound.materials[i], values);
        const std::array<erhe::primitive::Texture_channel, 2> channels = get_bake_source_channels(values, use.slot);
        if ((i > 0) && (channels != use.channels)) {
            return {};
        }
        use.channels = channels;
    }
    return use;
}

void Texture_output_node::get_bound_slots(Bound_slots& out) const
{
    out = Bound_slots{};
    const std::shared_ptr<Graph_texture> owning = get_owning_graph_texture();
    if (!owning) {
        return;
    }
    const erhe::graphics::Texture_reference* const reference = owning.get();
    std::vector<erhe::graphics::Texture_reference_user*> users;
    owning->get_users(users);
    for (erhe::graphics::Texture_reference_user* const user : users) {
        erhe::primitive::Material* const material = dynamic_cast<erhe::primitive::Material*>(user);
        if (material == nullptr) {
            continue;
        }
        const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
        const std::array<std::pair<const erhe::primitive::Material_texture_sampler*, std::optional<Bake_slot>>, 6> bindings{{
            {&samplers.base_color,         Bake_slot::base_color},
            {&samplers.emissive,           Bake_slot::emissive},
            {&samplers.normal,             Bake_slot::normal},
            {&samplers.metallic_roughness, Bake_slot::metallic_roughness},
            {&samplers.occlusion,          Bake_slot::occlusion},
            {&samplers.detail_blend,       std::nullopt}
        }};
        for (const std::pair<const erhe::primitive::Material_texture_sampler*, std::optional<Bake_slot>>& binding : bindings) {
            if (binding.first->texture_reference.get() != reference) {
                continue;
            }
            if (!binding.second.has_value() || (out.slot.has_value() && (out.slot.value() != binding.second.value()))) {
                out.conflict = true;
            }
            if (!out.slot.has_value()) {
                out.slot = binding.second;
            }
        }
        const std::shared_ptr<erhe::primitive::Material> shared = std::dynamic_pointer_cast<erhe::primitive::Material>(material->shared_from_this());
        if (shared && (std::find(out.materials.begin(), out.materials.end(), shared) == out.materials.end())) {
            out.materials.push_back(shared);
        }
    }
}

auto Texture_output_node::get_bake_target_options() const -> Texture_target_options
{
    Bound_slots bound;
    get_bound_slots(bound);
    if (bound.conflict && m_registered_texture) {
        // No one format serves slots of both kinds: the bake keeps the one it has.
        log_textures->warn("Texture graph: '{}' is bound to color and data material slots; its bake keeps {}", m_texture_name, erhe::dataformat::c_str(m_registered_texture->get_pixelformat()));
        const bool srgb = erhe::dataformat::is_srgb(m_registered_texture->get_pixelformat());
        return Texture_target_options{.format = srgb ? Texture_target_format::srgb8 : Texture_target_format::unorm8, .mipmap = Texture_target_mipmap::generated};
    }
    const bool srgb = erhe::dataformat::is_srgb(get_bake_format(bound.slot.value_or(Bake_slot::base_color)));
    return Texture_target_options{.format = srgb ? Texture_target_format::srgb8 : Texture_target_format::unorm8, .mipmap = Texture_target_mipmap::generated};
}

void Texture_output_node::update_bound_filter_class()
{
    Bound_slots bound;
    get_bound_slots(bound);
    m_bound_filter_class = bound.conflict ? std::optional<Bake_filter_class>{} : std::optional<Bake_filter_class>{get_bake_filter_class(bound.slot.value_or(Bake_slot::base_color))};
}

void Texture_output_node::on_users_changed()
{
    update_bound_filter_class();
    if (m_compressed_texture) {
        const std::optional<Bake_use> use = get_bake_use();
        if (use.has_value() && (use->slot == m_compressed_use.slot) && (use->channels == m_compressed_use.channels)) {
            update_layout_snapshots(); // the compressed copy serves the new holders too
            return;
        }
        leave_compression();
        if (const std::shared_ptr<Graph_texture> owning = get_owning_graph_texture(); owning) {
            owning->clear_compressed_by_command();
            m_context.texture_graph_baker->request_format_update(owning);
        }
    }
    if (!m_registered_texture) {
        return;
    }
    if (m_registered_texture->get_pixelformat() != to_dataformat(get_bake_target_options().format)) {
        request_preview_render(); // the bake changes format with the slot kind; the graph values stay
    }
}

void Texture_output_node::drop_compression()
{
    for (Material_layout_snapshot& snapshot : m_layout_snapshots) {
        snapshot.restore();
    }
    m_layout_snapshots.clear();
    if (!m_compressed_texture) {
        return;
    }
    detach_bake(m_compressed_texture);
    m_compressed_texture.reset();
    notify_referenced_texture_changed();
}

// The owning asset is the Texture_reference a material slot holds, so a bake
// that changed the texture this node exposes is announced through it.
void Texture_output_node::notify_referenced_texture_changed()
{
    const std::shared_ptr<Graph_texture> owning = get_owning_graph_texture();
    if (owning) {
        owning->notify_referenced_texture_changed();
    }
}

auto Texture_output_node::resolve_scene_root() -> std::shared_ptr<Scene_root>
{
    // Drop a stored selection whose scene was closed (m_scene_root is weak,
    // but the Scene_root can be pinned past its close by other holders).
    std::shared_ptr<Scene_root> scene_root = m_scene_root.lock();
    if (scene_root && !m_context.app_scenes->is_host_registered(scene_root.get())) {
        scene_root.reset();
        m_scene_root.reset();
    }
    if (!scene_root) {
        // Resolve the owning scene via the Graph_texture asset's Item_host
        // (works with any number of scenes open); see
        // Texture_material_output_node::resolve_scene_root.
        scene_root = get_hosting_scene_root(get_owning_graph_texture().get());
    }
    if (!scene_root) {
        scene_root = m_context.app_scenes->get_single_scene_root();
    }
    if (scene_root) {
        m_scene_root = scene_root;
    }
    return scene_root;
}

void Texture_output_node::assign_to_material()
{
    const std::shared_ptr<erhe::primitive::Material> material = get_material();
    if (!material) {
        return;
    }
    const std::shared_ptr<erhe::graphics::Texture>& texture = get_preview_texture();
    if (!texture) {
        return;
    }
    const erhe::primitive::Material_texture_sampler& base_color = material->get_data().texture_samplers.base_color;
    material->set_slot_sampler(base_color, get_bake_sampler_state(*m_context.graphics_device));
    // Bind the material to the owning content-library asset as a live
    // texture reference (the material samples the asset's baked output every
    // frame, and the binding is persisted on save).
    // Every node belongs to an asset - graphs only live in the content library.
    const std::shared_ptr<Graph_texture> owning = get_owning_graph_texture();
    if (!owning) {
        return;
    }
    material->set_base_color_texture(owning);
}

void Texture_output_node::imgui()
{
    // Texture name (committed on defocus, like the geometry output node).
    graph_line();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputText("##texture_name", &m_texture_name);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        mark_dirty();
    }

    // Output size (power-of-two stepper).
    graph_parameter_row("Size");
    if (imgui_enum_combo("size", m_size_index, c_size_names, 4, content_scale())) {
        request_target_sizes();
        mark_dirty();
    }

    // Scene selection (only shown when several scenes exist).
    const std::vector<std::shared_ptr<Scene_root>>& scene_roots = m_context.app_scenes->get_scene_roots();
    if (scene_roots.size() > 1) {
        const std::shared_ptr<Scene_root> current_scene_root = resolve_scene_root();
        graph_parameter_row("Scene");
        std::shared_ptr<Scene_root> picked_scene_root{};
        if (imgui_item_combo("scene", scene_roots, current_scene_root, current_scene_root ? current_scene_root->get_name().c_str() : "(no scene)", picked_scene_root, content_scale())) {
            leave_compression(); // against the old scene's materials
            m_scene_root = picked_scene_root;
            m_material_reference.set_key(Asset_key{});
            mark_dirty();
        }
    }

    // Per-frame retry of a deferred / broken reference while the node is
    // visible (the R2 slot-resolve cadence; scene_local misses do not latch).
    const bool was_unresolved = (m_material_reference.get() == nullptr) && !m_material_reference.get_key().name.empty();
    resolve_reference();
    const std::shared_ptr<erhe::primitive::Material> current_material = get_material();
    if (was_unresolved && current_material) {
        mark_dirty(); // re-bake to apply the assignment the unresolved bake could not make
    }

    // Material selection.
    const std::shared_ptr<Scene_root> selection_root = resolve_scene_root();
    if (selection_root) {
        const std::shared_ptr<Content_library> library = selection_root->get_content_library();
        if (library) {
            const std::vector<std::shared_ptr<erhe::primitive::Material>>& materials = library->get_all<erhe::primitive::Material>();
            if (!materials.empty()) {
                char preview_buffer[128];
                const char* preview = reference_preview(
                    preview_buffer,
                    current_material ? current_material->get_name().c_str() : nullptr,
                    m_material_reference.get_key().name,
                    "(no material)"
                );
                graph_parameter_row("Material");
                std::shared_ptr<erhe::primitive::Material> picked{};
                if (imgui_item_combo("material", materials, current_material, preview, picked, content_scale(), dropped_item_as<erhe::primitive::Material>)) {
                    leave_compression(); // against the old material
                    m_material_reference.adopt(*m_context.asset_manager, picked);
                    mark_dirty();
                }
            }
        }
    }

    graph_parameter_row("Assign to base color");
    if (ImGui::Checkbox("##assign_to_base_color", &m_assign_to_material)) {
        mark_dirty();
    }
    // The classes of the slots the bake is encoded for; a conflicting binding is not compressed.
    if (m_bound_filter_class.has_value()) {
        const std::array<Bake_filter_class, 1> classes{m_bound_filter_class.value()};
        if (imgui_bake_mip_rows(m_mip_settings, classes, content_scale())) {
            leave_compression();
            mark_dirty();
        }
    }
    imgui_bake_refusals(m_bake_refusals, m_bake_serial);
}

void Texture_output_node::write_parameters(nlohmann::json& out) const
{
    out["name"]   = m_texture_name;
    out["size"]   = render_target_size();
    out["assign"] = m_assign_to_material;
    write_bake_mip_settings(out, m_mip_settings);
    // Empty means the scene hosting the graph, so a loaded copy binds in the scene it is loaded into.
    const std::shared_ptr<Scene_root> scene_root = m_scene_root.lock();
    const bool other_scene = scene_root && (scene_root != get_hosting_scene_root(get_owning_graph_texture().get()));
    out["scene"] = other_scene ? scene_root->get_name() : std::string{};
    // The key is written even while unresolved (R4: no silent loss).
    const std::string& material_name = m_material_reference.get_key().name;
    if (!material_name.empty()) {
        out["material"] = material_name;
    }
}

void Texture_output_node::read_parameters(const nlohmann::json& in)
{
    if (m_compressed_texture && names_other_target(*this, in)) {
        leave_compression(); // against the material and scene before the parameters change them
    }
    m_texture_name = in.value("name", m_texture_name);
    if (in.contains("size")) {
        const int size = in["size"].get<int>();
        for (int i = 0; i < 4; ++i) {
            if (c_size_values[i] == size) {
                if (m_size_index != i) {
                    m_size_index = i;
                    request_target_sizes();
                }
                break;
            }
        }
    }
    m_assign_to_material = in.value("assign", m_assign_to_material);
    if (read_bake_mip_settings(in, m_mip_settings)) {
        leave_compression();
    }

    if (in.contains("scene")) {
        const std::string scene_name = in.value("scene", "");
        if (scene_name.empty()) {
            m_scene_root.reset(); // the hosting scene (resolve_scene_root())
        } else {
            for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
                if (scene_root->get_name() == scene_name) {
                    m_scene_root = scene_root;
                    break;
                }
            }
        }
    }
    if (in.contains("material")) {
        // Store the key only; resolution is deferred to the main thread
        // (render_products / imgui resolve through the manager).
        Asset_key key;
        key.scope = Asset_scope::scene_local;
        key.type  = Asset_type::material;
        key.name  = in.value("material", std::string{});
        m_material_reference.set_key(key);
    }
    mark_dirty();
}

} // namespace editor
