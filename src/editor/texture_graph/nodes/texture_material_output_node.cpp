#include "texture_graph/nodes/texture_material_output_node.hpp"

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
#include "operations/operation_stack.hpp"
#include "app_scenes.hpp"
#include "assets/asset_manager.hpp"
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
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/shader_code.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cfloat>

namespace editor {

namespace {

constexpr const char* c_size_names[]  = { "256", "512", "1024", "2048" };
constexpr int         c_size_values[] = { 256, 512, 1024, 2048 };

// The ORM bake's index after the separate channels'.
constexpr std::size_t c_orm_bake = 3;

// Occlusion, roughness and metallic are data: UNORM, with the mip chain a material samples.
constexpr Texture_target_options c_orm_target_options{.mipmap = Texture_target_mipmap::generated};

// First input pin slot of each channel (each channel owns two type-tagged pins,
// its primary type first). Kept in sync with the make_input_pin() calls below.
constexpr std::size_t c_pin_albedo    = 0;  // rgba, rgb
constexpr std::size_t c_pin_metallic  = 2;  // f, rgba
constexpr std::size_t c_pin_roughness = 4;  // f, rgba
constexpr std::size_t c_pin_normal    = 6;  // rgb, rgba
constexpr std::size_t c_pin_occlusion = 8;  // f, rgba
constexpr std::size_t c_pin_emissive  = 10; // rgb, rgba

// Synthetic combiner descriptor that packs three grayscale channels into one
// glTF ORM (occlusion-roughness-metallic) rgb texture. R = occlusion,
// G = roughness, B = metallic. Defaults are chosen so an unconnected channel,
// combined with the scalar multiplier the material carries (metallic = 1,
// roughness = vec2(1)), yields the sensible fallback: occlusion default 1.0
// (fully lit; the occlusion slot is only assigned when occlusion is connected),
// roughness default 1.0 (Material Maker's default), metallic default 0.0
// (dielectric). Not registered in the node factory / palette - built and owned
// here, referenced only during composition.
[[nodiscard]] auto orm_combiner_descriptor() -> const erhe::texgen::Node_descriptor&
{
    static const erhe::texgen::Node_descriptor descriptor = [] {
        erhe::texgen::Node_descriptor d{};
        d.name  = "material_orm_combiner";
        d.label = "ORM";
        d.inputs = {
            erhe::texgen::Input_descriptor{.name = "occlusion", .type = erhe::texgen::Value_type::grayscale, .default_expression = "1.0"},
            erhe::texgen::Input_descriptor{.name = "roughness", .type = erhe::texgen::Value_type::grayscale, .default_expression = "1.0"},
            erhe::texgen::Input_descriptor{.name = "metallic",  .type = erhe::texgen::Value_type::grayscale, .default_expression = "0.0"}
        };
        d.outputs = {
            erhe::texgen::Output_descriptor{.type = erhe::texgen::Value_type::rgb, .expression = "vec3($occlusion($uv), $roughness($uv), $metallic($uv))"}
        };
        return d;
    }();
    return descriptor;
}

// The scalars of a material this node bakes neither a metallic nor a roughness for.
constexpr float c_unlinked_metallic  = 0.0f;
constexpr float c_unlinked_roughness = 0.5f;

// The ORM bake of a node none of whose ORM channels is linked: it holds c_unlinked_roughness, not 1, so
// that its levels have room for the widening; metallic 1 keeps the material's metallic.
[[nodiscard]] auto unlinked_orm_descriptor() -> const erhe::texgen::Node_descriptor&
{
    static const erhe::texgen::Node_descriptor descriptor = [] {
        erhe::texgen::Node_descriptor d{};
        d.name  = "material_unlinked_orm";
        d.label = "ORM";
        d.outputs = {
            erhe::texgen::Output_descriptor{.type = erhe::texgen::Value_type::rgb, .expression = fmt::format("vec3(1.0, {:.2f}, 1.0)", c_unlinked_roughness)}
        };
        return d;
    }();
    return descriptor;
}

// orm_combiner_descriptor() with the roughness factor in G, for a bake whose roughness is widened:
// a factor below 1 on the material would cap what the widening can reach.
[[nodiscard]] auto widened_orm_descriptor() -> const erhe::texgen::Node_descriptor&
{
    static const erhe::texgen::Node_descriptor descriptor = [] {
        erhe::texgen::Node_descriptor d = orm_combiner_descriptor();
        d.name       = "material_widened_orm";
        d.parameters = {
            erhe::texgen::Parameter_descriptor{.name = "roughness_factor", .label = "Roughness", .default_float = 1.0f}
        };
        d.outputs = {
            erhe::texgen::Output_descriptor{.type = erhe::texgen::Value_type::rgb, .expression = "vec3($occlusion($uv), $roughness($uv)*$roughness_factor, $metallic($uv))"}
        };
        return d;
    }();
    return descriptor;
}

enum class Material_channel_kind : unsigned int { color = 0, normal = 1 };

// The normal channel's sink: Material Maker's material.mmg conversion of its normal encoding
// (a flat normal is (0.5, 0.5, 0.0)) to the tangent-space encoding standard.frag reads. Z comes from X and Y, as in
// Material Maker's preview (doc/editor/texture_graph.md "Material output"): a blend of normals is no unit vector.
[[nodiscard]] auto normal_convert_descriptor() -> const erhe::texgen::Node_descriptor&
{
    static const erhe::texgen::Node_descriptor descriptor = [] {
        erhe::texgen::Node_descriptor d{};
        d.name  = "material_normal_convert";
        d.label = "Normal";
        d.inputs = {
            erhe::texgen::Input_descriptor{.name = "normal", .type = erhe::texgen::Value_type::rgb, .default_expression = "vec3(0.5, 0.5, 0.0)"}
        };
        d.outputs = {
            erhe::texgen::Output_descriptor{.type = erhe::texgen::Value_type::rgb, .expression = "material_unit_normal($normal($uv)*vec3(-1.0, 1.0, -1.0)+vec3(1.0, 0.0, 1.0))"}
        };
        d.global =
            "vec3 material_unit_normal(vec3 encoded) {\n"
            "    vec2 xy = encoded.xy * 2.0 - 1.0;\n"
            "    xy /= max(1.0, length(xy));\n"
            "    float z = sqrt(max(0.0, 1.0 - dot(xy, xy)));\n"
            "    return vec3(xy, (encoded.z < (126.0 / 255.0)) ? -z : z) * 0.5 + 0.5;\n" // a map that is none of Material Maker's stays refused
            "}\n";
        return d;
    }();
    return descriptor;
}

// Composes dag into out (fragment, uniforms, sampler declarations and the textures bound to
// them). Returns false, leaving out untouched, when the DAG is empty or composition failed.
[[nodiscard]] auto compose_export(const Texture_compose_dag& dag, Material_channel_export& out) -> bool
{
    if (!dag.ok || (dag.sink == nullptr)) {
        return false;
    }
    const erhe::texgen::Composer    composer{texture_graph_compose_options(dag)};
    const erhe::texgen::Shader_code shader_code = composer.compose(*dag.sink, dag.sink_output_index);
    std::string                     fragment    = composer.assemble_fragment(shader_code);
    if (fragment.find("(error:") != std::string::npos) {
        return false;
    }
    out.fragment      = std::move(fragment);
    out.uniforms      = shader_code.get_uniforms();
    out.sampler_decls = shader_code.get_samplers();
    out.reads_time    = shader_code.reads_time();
    out.samples_held_image = texture_dag_samples_held_image(dag);
    make_texture_sample_bindings(dag, out.sampler_bindings);
    out.sampled_texture_waits   = texture_dag_waits_for_program(dag);
    out.sampled_texture_pending = out.sampled_texture_waits || texture_dag_samples_pending_texture(dag);
    out.sampled_texture_error   = describe_missing_sampled_texture(dag);
    return true;
}

// The composition of a connected channel; the normal channel goes through normal_convert_descriptor().
[[nodiscard]] auto build_channel_dag(const Texture_input& input, const Material_channel_kind kind) -> Texture_compose_dag
{
    if (kind == Material_channel_kind::normal) {
        const std::vector<Texture_payload> roots{input.source};
        return build_texture_combiner_dag(normal_convert_descriptor(), roots);
    }
    return build_texture_input_dag(input);
}

// The composition of the packed ORM texture as the node's channels have it.
[[nodiscard]] auto build_orm_dag(const Texture_payload& occlusion, const Texture_payload& roughness, const Texture_payload& metallic) -> Texture_compose_dag
{
    const std::vector<Texture_payload> roots{occlusion, roughness, metallic};
    return build_texture_combiner_dag(orm_combiner_descriptor(), roots);
}

[[nodiscard]] auto build_widened_orm_dag(
    const Texture_payload& occlusion,
    const Texture_payload& roughness,
    const Texture_payload& metallic,
    const float            roughness_factor
) -> Texture_compose_dag
{
    const std::vector<Texture_payload> roots{occlusion, roughness, metallic};
    Texture_compose_dag dag = build_texture_combiner_dag(widened_orm_descriptor(), roots);
    dag.sink->set_float("roughness_factor", roughness_factor);
    return dag;
}

// Albedo and emissive are colors, stored sRGB-encoded as Material Maker writes them; normals are data.
[[nodiscard]] auto get_channel_target_options(const Material_channel_kind kind) -> Texture_target_options
{
    return Texture_target_options{
        .format = (kind == Material_channel_kind::normal) ? Texture_target_format::unorm8 : Texture_target_format::srgb8,
        .mipmap = Texture_target_mipmap::generated
    };
}

// Composes a connected channel subtree.
[[nodiscard]] auto compose_channel(const Texture_input& input, const Material_channel_kind kind, Material_channel_export& out) -> bool
{
    if (input.source.source_node == nullptr) {
        return false;
    }
    return compose_export(build_channel_dag(input, kind), out);
}

// Starts the compile of a channel whose sampled texture waits and reports the deferred render.
[[nodiscard]] auto defer_for_sampled_texture(
    Texture_renderer&                               renderer,
    const Material_channel_export&                  composed,
    const std::shared_ptr<erhe::graphics::Texture>& target,
    const Texture_target_options&                   target_options
) -> bool
{
    if (!composed.sampled_texture_waits) {
        return false;
    }
    static_cast<void>(renderer.request_program(composed.fragment, composed.uniforms, composed.sampler_decls, target_options, target));
    renderer.note_deferred_render();
    return true;
}

// The bake (Node_bake::index) a slot samples.
[[nodiscard]] auto get_bake_index(const Bake_slot slot) -> std::size_t
{
    switch (slot) {
        case Bake_slot::normal:             return 1;
        case Bake_slot::emissive:           return 2;
        case Bake_slot::metallic_roughness: return c_orm_bake;
        case Bake_slot::occlusion:          return c_orm_bake;
        case Bake_slot::base_color:
        default:                            return 0;
    }
}

// The first input pin of a separate channel's bake.
[[nodiscard]] auto get_first_pin(const std::size_t pass) -> std::size_t
{
    switch (pass) {
        case 1:  return c_pin_normal;
        case 2:  return c_pin_emissive;
        default: return c_pin_albedo;
    }
}

[[nodiscard]] auto holds(const erhe::primitive::Material_texture_sampler& sampler, const erhe::graphics::Texture* texture) -> bool
{
    return (texture != nullptr) && (sampler.texture_reference.get() == static_cast<const erhe::graphics::Texture_reference*>(texture));
}

} // namespace

Texture_material_output_node::Texture_material_output_node(App_context& context)
    : Texture_graph_node{"Material"}
    , m_context         {context}
{
    // Two pins per PBR channel so common generator output types connect (the
    // primary type is listed first; pick_channel() prefers it). Keep this in
    // lockstep with the c_pin_* slot constants above.
    make_input_pin(Texture_pin_key::rgba,      "Albedo");
    make_input_pin(Texture_pin_key::rgb,       "Albedo rgb");
    make_input_pin(Texture_pin_key::grayscale, "Metallic");
    make_input_pin(Texture_pin_key::rgba,      "Metallic rgba");
    make_input_pin(Texture_pin_key::grayscale, "Roughness");
    make_input_pin(Texture_pin_key::rgba,      "Roughness rgba");
    make_input_pin(Texture_pin_key::rgb,       "Normal");
    make_input_pin(Texture_pin_key::rgba,      "Normal rgba");
    make_input_pin(Texture_pin_key::grayscale, "Occlusion");
    make_input_pin(Texture_pin_key::rgba,      "Occlusion rgba");
    make_input_pin(Texture_pin_key::rgb,       "Emissive");
    make_input_pin(Texture_pin_key::rgba,      "Emissive rgba");
    m_material_reference.set_user_label("graph material output material");
}

Texture_material_output_node::~Texture_material_output_node() noexcept
{
    for (const Bake_slot slot : c_bake_slots) {
        if (get_slot_bake(slot)) {
            drop_slot_compression(slot);
        } else {
            detach_bake(m_compressed[static_cast<std::size_t>(slot)]); // the material keeps what it shows
        }
    }
    for (Baked_texture& slot : m_separate) {
        unregister_texture(slot);
    }
    unregister_orm();
}

auto Texture_material_output_node::get_material() const -> std::shared_ptr<erhe::primitive::Material>
{
    return m_material_reference.get_as<erhe::primitive::Material>();
}

void Texture_material_output_node::resolve_reference()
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
    // A scene-local name means the node's selected scene, even when another open
    // scene has a same-named material. The bakes stay under the Graph Texture;
    // a Material in another scene is a cross-scene reference to them.
    const Asset_key& key = m_material_reference.get_key();
    if (key.scope == Asset_scope::scene_local) {
        const std::shared_ptr<Content_library> library = get_content_library();
        if (library) {
            for (const std::shared_ptr<erhe::primitive::Material>& material : library->get_all<erhe::primitive::Material>()) {
                if (material && (material->get_name() == key.name)) {
                    m_material_reference.adopt(*m_context.asset_manager, material);
                    return;
                }
            }
        }
    }
    m_material_reference.resolve(*m_context.asset_manager);
}

void Texture_material_output_node::on_removed_from_graph()
{
    drop_compression();
    for (Baked_texture& slot : m_separate) {
        unregister_texture(slot);
    }
    unregister_orm();
    m_orm_bake = Orm_bake::none;
    m_released.fill({});
    // Only a resolved material can carry this node's assignments; an
    // unresolved reference never assigned anything, so nothing to clear.
    const std::shared_ptr<erhe::primitive::Material> material = get_material();
    if (m_assign_to_material && material) {
        const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
        material->set_base_color_texture({});
        material->set_slot_sampler(samplers.base_color, {});
        material->set_normal_texture({});
        material->set_slot_sampler(samplers.normal, {});
        material->set_emissive_texture({});
        material->set_slot_sampler(samplers.emissive, {});
        material->set_metallic_roughness_texture({});
        material->set_slot_sampler(samplers.metallic_roughness, {});
        material->set_occlusion_texture({});
        material->set_slot_sampler(samplers.occlusion, {});
        material->set_metallic(0.0f);
        material->set_roughness(glm::vec2{0.5f, 0.5f});
        material->set_emissive(glm::vec3{0.0f, 0.0f, 0.0f});
    }
}

void Texture_material_output_node::release_intermediates()
{
    // The bakes stay: they are the material's textures.
}

void Texture_material_output_node::collect_textures(Texture_graph_textures& out) const
{
    for (const Bake_slot slot : c_bake_slots) {
        out.final_bakes.push_back(m_compressed[static_cast<std::size_t>(slot)].get());
        (samples_uncompressed(get_bake_index(slot)) ? out.final_bakes : out.intermediates).push_back(get_slot_bake(slot).get());
    }
}

auto Texture_material_output_node::samples_uncompressed(const std::size_t index) const -> bool
{
    const std::shared_ptr<erhe::primitive::Material> material = m_layout_snapshot.get_material();
    bool compressed = false;
    for (const Bake_slot slot : c_bake_slots) {
        if (get_bake_index(slot) != index) {
            continue;
        }
        if (m_compressed[static_cast<std::size_t>(slot)]) {
            compressed = true;
        } else if (material && holds(get_bake_slot_sampler(*material, slot), get_slot_bake(slot).get())) {
            return true;
        }
    }
    return !compressed;
}

auto Texture_material_output_node::render_target_size() const -> int
{
    return c_size_values[std::clamp(m_size_index, 0, 3)];
}

auto Texture_material_output_node::get_base_name() const -> const std::string&
{
    return m_base_name;
}

auto Texture_material_output_node::pick_channel(const std::size_t first_pin) const -> Texture_input
{
    // Prefer the channel's primary input pin (listed first); fall back to its
    // secondary pin.
    for (std::size_t offset = 0; offset < 2; ++offset) {
        const Texture_input input = typed_input_from_links(first_pin + offset);
        if (input.source.source_node != nullptr) {
            return input;
        }
    }
    return Texture_input{};
}

void Texture_material_output_node::evaluate(Texture_graph&)
{
    pull_inputs();
}

auto Texture_material_output_node::resolve_scene_root() -> std::shared_ptr<Scene_root>
{
    // Drop a stored selection whose scene was closed (m_scene_root is weak,
    // but the Scene_root can be pinned past its close by other holders).
    std::shared_ptr<Scene_root> scene_root = m_scene_root.lock();
    if (scene_root && !m_context.app_scenes->is_host_registered(scene_root.get())) {
        scene_root.reset();
        m_scene_root.reset();
    }
    if (!scene_root) {
        // The owning Graph_texture asset lives in exactly one scene's content
        // library, and library items are hosted by their owning Scene_root -
        // resolve through the asset so this works with any number of scenes
        // open (the old get_single_scene_root() returned null for >1 scene).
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

auto Texture_material_output_node::get_content_library() -> std::shared_ptr<Content_library>
{
    const std::shared_ptr<Scene_root> scene_root = resolve_scene_root();
    if (!scene_root) {
        return {};
    }
    const std::shared_ptr<Content_library> library = scene_root->get_content_library();
    if (library) {
        return library;
    }
    return {};
}

void Texture_material_output_node::register_texture(Baked_texture& slot, const std::string& name)
{
    if (!slot.target) {
        return;
    }
    slot.target->set_name(name);
    slot.target->disable_flag_bits(erhe::Item_flags::show_in_ui); // a bake is internal; the node binds it itself
    if (slot.registered == slot.target) {
        return; // same object, only its contents were re-rendered
    }
    detach_bake(slot.registered);
    slot.registered.reset();
    if (attach_bake(slot.target)) {
        slot.registered = slot.target;
    }
}

void Texture_material_output_node::unregister_texture(Baked_texture& slot)
{
    detach_bake(slot.registered);
    slot.registered.reset();
}

void Texture_material_output_node::unregister_orm()
{
    detach_bake(m_orm_registered);
    m_orm_registered.reset();
}

void Texture_material_output_node::render_separate_channel(
    Texture_renderer&      renderer,
    const Separate_channel channel,
    const Texture_input&   input,
    const int              size
)
{
    const std::size_t channel_index = static_cast<std::size_t>(channel);
    Baked_texture&    slot          = m_separate[channel_index];
    const Bake_slot   bake_slot     =
        (channel == Separate_channel::normal)   ? Bake_slot::normal   :
        (channel == Separate_channel::emissive) ? Bake_slot::emissive :
                                                  Bake_slot::base_color;

    const std::shared_ptr<erhe::primitive::Material> material = get_material();
    const erhe::primitive::Material_texture_sampler* sampler_slot = nullptr;
    const char*                                      suffix       = "";
    if (material) {
        const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
        switch (channel) {
            case Separate_channel::albedo:   sampler_slot = &samplers.base_color; suffix = "Albedo";   break;
            case Separate_channel::normal:   sampler_slot = &samplers.normal;     suffix = "Normal";   break;
            case Separate_channel::emissive: sampler_slot = &samplers.emissive;   suffix = "Emissive"; break;
            default: break;
        }
    } else {
        switch (channel) {
            case Separate_channel::albedo:   suffix = "Albedo";   break;
            case Separate_channel::normal:   suffix = "Normal";   break;
            case Separate_channel::emissive: suffix = "Emissive"; break;
            default: break;
        }
    }

    Material_channel_export composed{};
    const Material_channel_kind kind = (channel == Separate_channel::normal) ? Material_channel_kind::normal : Material_channel_kind::color;
    const bool connected = compose_channel(input, kind, composed);
    if (composed.reads_time) {
        note_time_read();
    }
    m_shows_held_image = m_shows_held_image || composed.samples_held_image;
    if (!connected) {
        // Unconnected (or failed compose): drop the baked texture and revert the
        // material slot to its scalar default.
        unregister_texture(slot);
        slot.target.reset();
        m_released[channel_index].reset();
        drop_slot_compression(bake_slot);
        if (m_assign_to_material && (sampler_slot != nullptr)) {
            material->set_slot_texture(*sampler_slot, {});
            material->set_slot_sampler(*sampler_slot, {});
            if (channel == Separate_channel::emissive) {
                material->set_emissive(glm::vec3{0.0f, 0.0f, 0.0f});
            }
        }
        return;
    }

    if (m_context.current_command_buffer == nullptr) {
        return;
    }
    const Texture_target_options target_options = get_channel_target_options(kind);
    const Installed_bake* const  installed      = m_installed[channel_index];
    if (installed != nullptr) {
        slot.target = installed->source.texture;
    } else if (defer_for_sampled_texture(renderer, composed, slot.target, target_options)) {
        return; // keeps the previous texture / assignment; the window wakes the node
    }
    const bool ok = (installed != nullptr) || renderer.render_into(
        *m_context.current_command_buffer, slot.target, size, size,
        composed.fragment, composed.uniforms, composed.sampler_decls, composed.sampler_bindings,
        target_options
    );
    if (!ok) {
        return; // compile failure or a sampled buffer without its texture - keep the previous texture / assignment
    }
    register_texture(slot, m_base_name + " " + suffix);
    finish_bake(channel_index, std::span<const Bake_slot>{&bake_slot, 1});

    if (m_assign_to_material && (sampler_slot != nullptr)) {
        bind_slot(material, bake_slot);
        if (channel == Separate_channel::albedo) {
            material->set_base_color(glm::vec3{m_albedo_color[0], m_albedo_color[1], m_albedo_color[2]});
        } else if (channel == Separate_channel::normal) {
            material->set_normal_texture_scale(m_normal_scale);
        } else if (channel == Separate_channel::emissive) {
            material->set_emissive(glm::vec3{m_emission_energy, m_emission_energy, m_emission_energy});
        }
    }
}

void Texture_material_output_node::finish_bake(const std::size_t index, const std::span<const Bake_slot> slots)
{
    const Installed_bake* const installed = m_installed[index];
    m_bake_current[index] = true;
    m_released[index]     = (installed != nullptr) ? installed->source.stored : std::shared_ptr<const Stored_bake>{};
    for (const Bake_slot slot : slots) {
        drop_slot_compression(slot);
    }
    if (installed != nullptr) {
        for (const Compressed_slot& compressed : installed->compressed) {
            hold_compressed(compressed.slot, compressed.texture);
        }
    }
}

void Texture_material_output_node::hold_compressed(const Bake_slot slot, const std::shared_ptr<erhe::graphics::Texture>& texture)
{
    texture->set_name(fmt::format("{} {} compressed", m_base_name, c_str(slot)));
    texture->disable_flag_bits(erhe::Item_flags::show_in_ui);
    static_cast<void>(attach_bake(texture)); // without an owning asset the copy is bound but not listed
    m_compressed[static_cast<std::size_t>(slot)] = texture;
    m_compressed_encoder = get_bake_encoder();
}

void Texture_material_output_node::bind_slot(const std::shared_ptr<erhe::primitive::Material>& material, const Bake_slot slot)
{
    const std::shared_ptr<erhe::graphics::Texture>& compressed = m_compressed[static_cast<std::size_t>(slot)];
    if (compressed) {
        m_layout_snapshot.capture(material, slot);
        apply_compressed_layout(*material, slot);
    }
    const erhe::primitive::Material_texture_sampler& sampler = get_bake_slot_sampler(*material, slot);
    material->set_slot_texture(sampler, compressed ? compressed : get_slot_bake(slot));
    material->set_slot_sampler(sampler, get_bake_sampler_state(*m_context.graphics_device));
}

void Texture_material_output_node::render_orm(Texture_renderer& renderer, const int size)
{
    static constexpr std::array<Bake_slot, 2> slots{Bake_slot::metallic_roughness, Bake_slot::occlusion};
    const std::shared_ptr<erhe::primitive::Material> material    = get_material();
    const Orm_bake                                   orm_bake    = get_orm_bake();
    const Orm_bake                                   former_bake = m_orm_bake;
    // The slots of the material that hold the former bake, also where it is no longer assigned.
    std::array<bool, slots.size()> held{};
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const std::size_t slot_index = static_cast<std::size_t>(slots[i]);
        held[i] = material && (
            holds(get_bake_slot_sampler(*material, slots[i]), m_orm_target.get()) ||
            holds(get_bake_slot_sampler(*material, slots[i]), m_compressed[slot_index].get())
        );
    }
    Material_channel_export composed{};
    const bool any = (orm_bake != Orm_bake::none) && compose_export(build_current_orm_dag(), composed);
    if (composed.reads_time) {
        note_time_read();
    }
    m_shows_held_image = m_shows_held_image || composed.samples_held_image;
    if (!any) {
        unregister_orm();
        m_orm_target.reset();
        m_orm_bake = Orm_bake::none;
        m_released[c_orm_bake].reset();
        drop_slot_compression(Bake_slot::metallic_roughness);
        drop_slot_compression(Bake_slot::occlusion);
        if (material && (m_assign_to_material || (held[0] && (former_bake == Orm_bake::unlinked)))) {
            const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
            material->set_metallic_roughness_texture({});
            material->set_slot_sampler(samplers.metallic_roughness, {});
            material->set_occlusion_texture({});
            material->set_slot_sampler(samplers.occlusion, {});
            material->set_metallic(c_unlinked_metallic);
            material->set_roughness(glm::vec2{c_unlinked_roughness, c_unlinked_roughness});
        }
        return;
    }

    if (m_context.current_command_buffer == nullptr) {
        return;
    }
    const Installed_bake* const installed = m_installed[c_orm_bake];
    // A bake that takes another roughness factor is a new texture: whatever still holds the former one keeps its factor too.
    const std::shared_ptr<erhe::graphics::Texture> former_target = m_orm_target;
    if (orm_bake != former_bake) {
        m_orm_target.reset();
    }
    if (installed != nullptr) {
        m_orm_target = installed->source.texture;
    } else if (defer_for_sampled_texture(renderer, composed, m_orm_target, c_orm_target_options)) {
        m_orm_target = former_target;
        return; // keeps the previous texture / assignment; the window wakes the node
    }
    const bool ok = (installed != nullptr) || renderer.render_into(
        *m_context.current_command_buffer, m_orm_target, size, size,
        composed.fragment, composed.uniforms, composed.sampler_decls, composed.sampler_bindings, c_orm_target_options
    );
    if (!ok) {
        m_orm_target = former_target;
        return;
    }
    m_orm_bake = orm_bake;
    register_orm();
    finish_bake(c_orm_bake, slots);

    if (m_assign_to_material && material) {
        const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
        // Packed texture drives roughness (.g) and metallic (.b).
        bind_slot(material, Bake_slot::metallic_roughness);
        write_orm_factors(*material);

        // erhe samples occlusion from a separate slot (.r); assign the same
        // packed texture there only when occlusion is actually connected, else
        // leave occlusion at the shader default of 1.0.
        if (pick_channel(c_pin_occlusion).source.source_node != nullptr) {
            bind_slot(material, Bake_slot::occlusion);
            material->set_occlusion_texture_strength(1.0f);
            material->set_occlusion_direct_strength(m_occlusion_direct);
        } else {
            material->set_occlusion_texture({});
            material->set_slot_sampler(samplers.occlusion, {});
        }
    } else if (material && (orm_bake != former_bake)) {
        // No longer assigned, the material follows the bakes it holds, with the factor of this one.
        for (std::size_t i = 0; i < slots.size(); ++i) {
            if (held[i]) {
                bind_slot(material, slots[i]);
            }
        }
        if (held[0]) {
            write_orm_factors(*material);
        }
    }
}

void Texture_material_output_node::write_orm_factors(erhe::primitive::Material& material) const
{
    const float roughness = (m_orm_bake == Orm_bake::channels) ? m_roughness : 1.0f; // else the bake holds the factor
    material.set_metallic((m_orm_bake == Orm_bake::unlinked) ? c_unlinked_metallic : m_metallic);
    material.set_roughness(glm::vec2{roughness, roughness});
}

void Texture_material_output_node::register_orm()
{
    if (!m_orm_target) {
        return;
    }
    m_orm_target->set_name(m_base_name + " ORM");
    m_orm_target->disable_flag_bits(erhe::Item_flags::show_in_ui); // a bake is internal; the node binds it itself
    if (m_orm_registered == m_orm_target) {
        return;
    }
    detach_bake(m_orm_registered);
    m_orm_registered.reset();
    if (attach_bake(m_orm_target)) {
        m_orm_registered = m_orm_target;
    }
}

void Texture_material_output_node::update_preview_texture()
{
    const std::shared_ptr<erhe::graphics::Texture>& albedo = m_separate[static_cast<std::size_t>(Separate_channel::albedo)].target;
    // Without an albedo the node shows the ORM texture, unless that is the constant of unlinked channels.
    m_preview_texture = (albedo || !is_orm_linked()) ? albedo : m_orm_target;
}

void Texture_material_output_node::render_products(App_context& context, Texture_renderer& renderer)
{
    if (m_context.current_command_buffer == nullptr) {
        return;
    }
    begin_bake();
    for (std::size_t pass = 0, end = get_bake_pass_count(); pass < end; ++pass) {
        render_bake_pass(context, renderer, pass);
    }
    end_bake();
}

void Texture_material_output_node::begin_bake()
{
    resolve_reference(); // main thread; deferred material key resolves here at the latest
    m_shows_held_image = false;
    m_bake_current.fill(false);
}

void Texture_material_output_node::end_bake()
{
    m_bake_serial = next_bake_serial();
    update_preview_texture();
}

auto Texture_material_output_node::get_bake_pass_count() const -> std::size_t
{
    return c_orm_bake + 1;
}

void Texture_material_output_node::render_bake_pass(App_context&, Texture_renderer& renderer, const std::size_t pass)
{
    const int size = render_target_size();
    if (pass == c_orm_bake) {
        render_orm(renderer, size);
    } else {
        render_separate_channel(renderer, static_cast<Separate_channel>(pass), pick_channel(get_first_pin(pass)), size);
    }
}

auto Texture_material_output_node::build_bake_pass_dag(const std::size_t pass, Texture_target_options& out_options) const -> Texture_compose_dag
{
    if (pass == c_orm_bake) {
        out_options = c_orm_target_options;
        return (get_orm_bake() != Orm_bake::none) ? build_current_orm_dag() : Texture_compose_dag{};
    }
    const Material_channel_kind kind  = (static_cast<Separate_channel>(pass) == Separate_channel::normal) ? Material_channel_kind::normal : Material_channel_kind::color;
    const Texture_input         input = pick_channel(get_first_pin(pass));
    out_options = get_channel_target_options(kind);
    return (input.source.source_node != nullptr) ? build_channel_dag(input, kind) : Texture_compose_dag{};
}

void Texture_material_output_node::collect_bake_pass_sources(const std::size_t pass, std::vector<Texture_graph_node*>& out)
{
    Texture_target_options    options{};
    const Texture_compose_dag dag = build_bake_pass_dag(pass, options);
    for (const Texture_sampler_source& sampler_source : dag.sampler_sources) {
        out.push_back(sampler_source.source_node);
    }
}

void Texture_material_output_node::collect_bake_pass_shapes(const Texture_renderer& renderer, const std::size_t pass, std::vector<Texture_target_shape>& out)
{
    Texture_target_options    options{};
    const Texture_compose_dag dag   = build_bake_pass_dag(pass, options);
    const int                 size  = render_target_size();
    const std::shared_ptr<erhe::graphics::Texture>& bake = (pass == c_orm_bake) ? m_orm_target : m_separate[pass].target;
    if (dag.ok && (!bake || (bake->get_width() != size))) {
        out.push_back(renderer.get_target_shape(size, size, options));
    }
}

auto Texture_material_output_node::get_bake_pass_texels(const std::size_t pass) -> std::uint64_t
{
    Texture_target_options options{};
    return build_bake_pass_dag(pass, options).ok ? Texture_graph_node::get_bake_pass_texels(pass) : 0u;
}

auto Texture_material_output_node::request_bake_pass_programs(Texture_renderer& renderer, const std::size_t pass) -> Texture_program_state
{
    Texture_target_options    options{};
    const Texture_compose_dag dag = build_bake_pass_dag(pass, options);
    return dag.ok
        ? request_dag_program(renderer, dag, (pass == c_orm_bake) ? m_orm_target : m_separate[pass].target, options)
        : Texture_program_state::ready; // an unlinked channel renders nothing
}

void Texture_material_output_node::collect_bakes(std::vector<Node_bake>& out) const
{
    const int size = render_target_size();
    const std::shared_ptr<erhe::primitive::Material> material = m_assign_to_material ? get_material() : std::shared_ptr<erhe::primitive::Material>{};
    erhe::primitive::Material_values values{};
    if (material) {
        values = material->get_values();
        apply_source_layout(*material, values);
    }
    const auto add = [&](const std::size_t index, const char* const channel, const Texture_compose_dag& dag, const Texture_target_options& options, const std::span<const Bake_slot> slots) -> void {
        Node_bake& bake = out.emplace_back();
        bake.index = index;
        bake.key = Bake_key{.channel = channel, .size = size, .format = options.format, .key = make_bake_key(dag, options)};
        if (m_bake_current[index]) {
            bake.source      = Bake_source{.texture = get_slot_bake(slots.front()), .stored = m_released[index]};
            bake.bake_serial = m_bake_serial;
        }
        for (const Bake_slot slot : slots) {
            // Before a bake: the slots it will be bound into.
            Bake_source bound;
            const bool  samples = m_bake_current[index]
                ? (material && get_export_bake(*material, slot, bound))
                : (material && ((slot != Bake_slot::occlusion) || (pick_channel(c_pin_occlusion).source.source_node != nullptr)));
            if (samples) {
                bake.uses.push_back(Bake_use{.slot = slot, .channels = get_bake_source_channels(values, slot), .mip = get_bake_mip_choice(m_mip_settings, slot), .encoder = get_bake_encoder(), .variance = get_bake_variance(slot)});
            }
        }
    };
    const auto add_separate = [&](const Separate_channel channel, const char* const name, const std::size_t first_pin, const Bake_slot slot) -> void {
        const Texture_input input = pick_channel(first_pin);
        if (input.source.source_node != nullptr) {
            const Material_channel_kind    kind = (channel == Separate_channel::normal) ? Material_channel_kind::normal : Material_channel_kind::color;
            const std::array<Bake_slot, 1> slots{slot};
            add(static_cast<std::size_t>(channel), name, build_channel_dag(input, kind), get_channel_target_options(kind), slots);
        }
    };
    add_separate(Separate_channel::albedo,   "albedo",   c_pin_albedo,   Bake_slot::base_color);
    add_separate(Separate_channel::normal,   "normal",   c_pin_normal,   Bake_slot::normal);
    add_separate(Separate_channel::emissive, "emissive", c_pin_emissive, Bake_slot::emissive);
    if (get_orm_bake() != Orm_bake::none) {
        static constexpr std::array<Bake_slot, 2> slots{Bake_slot::metallic_roughness, Bake_slot::occlusion};
        add(c_orm_bake, "orm", build_current_orm_dag(), c_orm_target_options, slots);
    }
}

void Texture_material_output_node::install_bakes(App_context& context, Texture_renderer& renderer, const std::span<const Installed_bake> bakes)
{
    // As collect_bakes() lists them: the channels that bake only.
    std::size_t next = 0;
    const auto take = [this, &next, bakes](const std::size_t index, const bool connected) -> void {
        if (connected && (next < bakes.size())) {
            m_installed[index] = &bakes[next++];
        }
    };
    const auto is_connected = [this](const std::size_t first_pin) -> bool { return pick_channel(first_pin).source.source_node != nullptr; };
    take(static_cast<std::size_t>(Separate_channel::albedo),   is_connected(c_pin_albedo));
    take(static_cast<std::size_t>(Separate_channel::normal),   is_connected(c_pin_normal));
    take(static_cast<std::size_t>(Separate_channel::emissive), is_connected(c_pin_emissive));
    take(c_orm_bake, get_orm_bake() != Orm_bake::none);
    render_products(context, renderer);
    m_installed.fill(nullptr);
}

void Texture_material_output_node::resolve_bake_references()
{
    resolve_reference();
}

auto Texture_material_output_node::has_compression() const -> bool
{
    return std::any_of(m_compressed.begin(), m_compressed.end(), [](const std::shared_ptr<erhe::graphics::Texture>& texture) -> bool { return static_cast<bool>(texture); });
}

auto Texture_material_output_node::get_compressed_family() const -> std::optional<Block_family>
{
    for (const std::shared_ptr<erhe::graphics::Texture>& texture : m_compressed) {
        if (texture) {
            return get_format_block_family(texture->get_pixelformat()); // one compression makes them all
        }
    }
    return std::nullopt;
}

auto Texture_material_output_node::get_compressed_encoder() const -> std::optional<Graph_bake_encoder>
{
    return has_compression() ? std::optional<Graph_bake_encoder>{m_compressed_encoder} : std::nullopt;
}

auto Texture_material_output_node::get_released_bakes() const -> std::span<const std::shared_ptr<const Stored_bake>>
{
    return m_released;
}

void Texture_material_output_node::release_bake(const std::size_t index, const std::shared_ptr<const Stored_bake>& stored)
{
    if (samples_uncompressed(index)) {
        return;
    }
    if (index == c_orm_bake) {
        unregister_orm();
        m_orm_target.reset();
    } else {
        unregister_texture(m_separate[index]);
        m_separate[index].target.reset();
    }
    m_released[index] = stored;
    update_preview_texture();
}

void Texture_material_output_node::restore_bake(const std::size_t index, const std::shared_ptr<erhe::graphics::Texture>& texture)
{
    static constexpr std::array<const char*, 3> suffixes{"Albedo", "Normal", "Emissive"}; // by Separate_channel
    m_released[index].reset();
    if (index == c_orm_bake) {
        m_orm_target = texture;
        register_orm();
    } else {
        m_separate[index].target = texture;
        register_texture(m_separate[index], fmt::format("{} {}", m_base_name, suffixes[index]));
    }
    update_preview_texture();
}

void Texture_material_output_node::leave_compression()
{
    if (!has_compression()) {
        return;
    }
    if (!m_context.texture_graph_baker->restore_uncompressed(*this)) {
        request_preview_render(); // a stored copy is gone
    }
    drop_compression();
}

auto Texture_material_output_node::get_slot_bake(const Bake_slot slot) const -> const std::shared_ptr<erhe::graphics::Texture>&
{
    switch (slot) {
        case Bake_slot::emissive:           return m_separate[static_cast<std::size_t>(Separate_channel::emissive)].target;
        case Bake_slot::normal:             return m_separate[static_cast<std::size_t>(Separate_channel::normal)].target;
        case Bake_slot::metallic_roughness: return m_orm_target;
        case Bake_slot::occlusion:          return m_orm_target;
        case Bake_slot::base_color:
        default:                            return m_separate[static_cast<std::size_t>(Separate_channel::albedo)].target;
    }
}

void Texture_material_output_node::compress(Bake_compressor& compressor)
{
    if (has_compression()) {
        for (const Bake_slot slot : c_bake_slots) {
            if (const std::shared_ptr<erhe::graphics::Texture>& texture = m_compressed[static_cast<std::size_t>(slot)]; texture) {
                compressor.note_compressed(slot, *texture);
            }
        }
        return;
    }
    const std::shared_ptr<erhe::primitive::Material> material = get_material();
    if (!m_assign_to_material || !material) {
        return;
    }

    // The bake channels the material reads, taken before any slot changes its layout.
    std::array<std::array<erhe::primitive::Texture_channel, 2>, c_bake_slots.size()> channels{};
    for (const Bake_slot slot : c_bake_slots) {
        channels[static_cast<std::size_t>(slot)] = get_bake_source_channels(*material, slot);
    }

    std::array<Slot_blocks, c_bake_slots.size()> blocks{};
    for (const Bake_slot slot : c_bake_slots) {
        const std::size_t                               i    = static_cast<std::size_t>(slot);
        const std::shared_ptr<erhe::graphics::Texture>& bake = get_slot_bake(slot);
        if (!holds(get_bake_slot_sampler(*material, slot), bake.get())) {
            continue; // unconnected channel, or the slot holds another texture
        }
        const Bake_use use{.slot = slot, .channels = channels[i], .mip = get_bake_mip_choice(m_mip_settings, slot), .encoder = get_bake_encoder(), .variance = get_bake_variance(slot)};
        blocks[i] = compressor.find_blocks(*bake, use, fmt::format("{} {} compressed", m_base_name, c_str(slot)), m_bake_refusals, m_bake_serial);
    }

    // The slots change together, once every encode is done.
    if (std::any_of(blocks.begin(), blocks.end(), [](const Slot_blocks& entry) -> bool { return entry.state == Slot_blocks_state::pending; })) {
        return;
    }

    for (const Bake_slot slot : c_bake_slots) {
        const std::shared_ptr<erhe::graphics::Texture> compressed = compressor.make_texture(blocks[static_cast<std::size_t>(slot)]);
        if (compressed) {
            hold_compressed(slot, compressed);
            bind_slot(material, slot);
        }
    }
}

auto Texture_material_output_node::is_orm_linked() const -> bool
{
    return
        (pick_channel(c_pin_occlusion).source.source_node != nullptr) ||
        (pick_channel(c_pin_roughness).source.source_node != nullptr) ||
        (pick_channel(c_pin_metallic ).source.source_node != nullptr);
}

auto Texture_material_output_node::widens_roughness() const -> bool
{
    return m_assign_to_material && (m_normal_variance_roughness > 0.0f) && (pick_channel(c_pin_normal).source.source_node != nullptr);
}

auto Texture_material_output_node::get_orm_bake() const -> Orm_bake
{
    if (is_orm_linked()) {
        return widens_roughness() ? Orm_bake::widened : Orm_bake::channels;
    }
    return widens_roughness() ? Orm_bake::unlinked : Orm_bake::none;
}

auto Texture_material_output_node::build_current_orm_dag() const -> Texture_compose_dag
{
    const Texture_payload occlusion = pick_channel(c_pin_occlusion).source;
    const Texture_payload roughness = pick_channel(c_pin_roughness).source;
    const Texture_payload metallic  = pick_channel(c_pin_metallic).source;
    switch (get_orm_bake()) {
        case Orm_bake::widened:  return build_widened_orm_dag(occlusion, roughness, metallic, m_roughness);
        case Orm_bake::unlinked: return build_texture_combiner_dag(unlinked_orm_descriptor(), {});
        default:                 return build_orm_dag(occlusion, roughness, metallic);
    }
}

auto Texture_material_output_node::make_bake_key(const Texture_compose_dag& dag, const Texture_target_options& options) const -> std::optional<erhe::hash::Content_hash>
{
    if (shows_held_image()) {
        return std::nullopt;
    }
    return Bake_key_builder{}.get_target_key(dag, render_target_size(), options);
}

auto Texture_material_output_node::get_bake_variance(const Bake_slot slot) const -> std::optional<Bake_variance_use>
{
    if ((slot != Bake_slot::metallic_roughness) || !widens_roughness()) {
        return std::nullopt;
    }
    constexpr std::size_t normal_index = static_cast<std::size_t>(Separate_channel::normal);
    // After a render both bakes are of it: a channel whose render failed keeps an older one, of any size.
    const bool current = m_bake_current[normal_index] && m_bake_current[c_orm_bake] && (m_orm_bake != Orm_bake::channels);
    if ((m_bake_serial != 0) && !current) {
        return std::nullopt;
    }
    constexpr Material_channel_kind kind = Material_channel_kind::normal;
    Bake_variance_use variance{
        .normal_key   = make_bake_key(build_channel_dag(pick_channel(c_pin_normal), kind), get_channel_target_options(kind)),
        .normal       = {},
        .normal_scale = m_normal_scale,
        .strength     = m_normal_variance_roughness
    };
    if (m_bake_current[normal_index]) {
        variance.normal = Bake_source{.texture = get_slot_bake(Bake_slot::normal), .stored = m_released[normal_index]};
    }
    return variance;
}

auto Texture_material_output_node::get_export_bake(
    const erhe::primitive::Material& material,
    const Bake_slot                  slot,
    Bake_source&                     out_bake
) const -> bool
{
    if (!m_assign_to_material || (get_material().get() != &material)) {
        return false;
    }
    const std::shared_ptr<erhe::graphics::Texture>&  bake    = get_slot_bake(slot);
    const erhe::primitive::Material_texture_sampler& sampler = get_bake_slot_sampler(material, slot);
    if (!holds(sampler, m_compressed[static_cast<std::size_t>(slot)].get()) && !holds(sampler, bake.get())) {
        return false;
    }
    out_bake = Bake_source{.texture = bake, .stored = m_released[get_bake_index(slot)]};
    return true;
}

void Texture_material_output_node::apply_source_layout(const erhe::primitive::Material& material, erhe::primitive::Material_values& values) const
{
    m_layout_snapshot.apply_captured(material, values);
}

auto Texture_material_output_node::get_bake_serial() const -> std::uint64_t
{
    return m_bake_serial;
}

auto Texture_material_output_node::get_bake_hash_cache() -> Bake_layout_hash_cache&
{
    return m_bake_hash_cache;
}

void Texture_material_output_node::drop_compression()
{
    for (const Bake_slot slot : c_bake_slots) {
        drop_slot_compression(slot);
    }
}

void Texture_material_output_node::drop_slot_compression(const Bake_slot slot)
{
    std::shared_ptr<erhe::graphics::Texture>& compressed = m_compressed[static_cast<std::size_t>(slot)];
    if (!compressed) {
        return;
    }
    // The material the compression was applied to, which the reference may no longer name.
    const std::shared_ptr<erhe::primitive::Material> material = m_layout_snapshot.get_material();
    detach_bake(compressed);
    if (material && holds(get_bake_slot_sampler(*material, slot), compressed.get())) {
        material->set_slot_texture(get_bake_slot_sampler(*material, slot), get_slot_bake(slot));
    }
    compressed.reset();
    m_layout_snapshot.restore(slot);
    if (!has_compression()) {
        m_layout_snapshot.restore();
    }
}

auto Texture_material_output_node::build_channel_exports() const -> std::vector<Material_channel_export>
{
    std::vector<Material_channel_export> exports;

    const Texture_input albedo    = pick_channel(c_pin_albedo);
    const Texture_input normal    = pick_channel(c_pin_normal);
    const Texture_input emissive  = pick_channel(c_pin_emissive);
    const Texture_input occlusion = pick_channel(c_pin_occlusion);
    const Texture_input roughness = pick_channel(c_pin_roughness);
    const Texture_input metallic  = pick_channel(c_pin_metallic);

    auto push_separate = [&exports](const char* suffix, const Texture_input& input, const Material_channel_kind kind) {
        Material_channel_export entry{};
        if (compose_channel(input, kind, entry)) {
            entry.suffix = suffix;
            exports.push_back(std::move(entry));
        }
    };
    push_separate("albedo",    albedo,    Material_channel_kind::color);
    push_separate("normal",    normal,    Material_channel_kind::normal);
    push_separate("emissive",  emissive,  Material_channel_kind::color);
    push_separate("occlusion", occlusion, Material_channel_kind::color);

    Material_channel_export orm{};
    if (is_orm_linked() && compose_export(build_orm_dag(occlusion.source, roughness.source, metallic.source), orm)) {
        orm.suffix = "metallic_roughness";
        exports.push_back(std::move(orm));
    }
    return exports;
}

void Texture_material_output_node::imgui()
{
    // Base name (committed on defocus).
    graph_line();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputText("##base_name", &m_base_name);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        mark_dirty();
    }

    graph_parameter_row("Size");
    if (imgui_enum_combo("size", m_size_index, c_size_names, 4, content_scale())) {
        request_target_sizes();
        mark_dirty();
    }

    // Scene selection (only when several scenes exist).
    const std::vector<std::shared_ptr<Scene_root>>& scene_roots = m_context.app_scenes->get_scene_roots();
    if (scene_roots.size() > 1) {
        const std::shared_ptr<Scene_root> current_scene_root = resolve_scene_root();
        graph_parameter_row("Scene");
        std::shared_ptr<Scene_root> picked_scene_root{};
        if (imgui_item_combo("scene", scene_roots, current_scene_root, current_scene_root ? current_scene_root->get_name().c_str() : "(no scene)", picked_scene_root, content_scale())) {
            leave_compression(); // against the old material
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

        // Create a fresh material and select it (not undoable; a content-library
        // edit, like the geometry output node's assignment side effects).
        if (library) {
            graph_line();
        }
        if (library && ImGui::Button("New Material") && !m_context.operation_stack->refuse_during_play("New Material")) {
            std::shared_ptr<erhe::primitive::Material> new_material = m_context.asset_manager->create<erhe::primitive::Material>(
                *selection_root,
                erhe::primitive::Material_create_info{.name = m_base_name}
            );
            library->add(new_material);
            leave_compression(); // against the old material
            m_material_reference.adopt(*m_context.asset_manager, new_material);
            mark_dirty();
        }
    }

    graph_parameter_row("Assign to material");
    if (ImGui::Checkbox("##assign_to_material", &m_assign_to_material)) {
        mark_dirty();
    }

    graph_parameter_row("Albedo color");
    if (imgui_color_edit("##albedo_color", m_albedo_color.data(), content_scale())) {
        mark_dirty();
    }
    const auto factor_row = [this](const char* label, const char* id, float& value, const float max_value) {
        graph_parameter_row(label);
        if (ImGui::DragFloat(id, &value, 0.01f, 0.0f, max_value)) {
            value = std::clamp(value, 0.0f, max_value);
            mark_dirty();
        }
    };
    factor_row("Metallic",           "##metallic",         m_metallic,         1.0f);
    factor_row("Roughness",          "##roughness",        m_roughness,        1.0f);
    factor_row("Emission energy",    "##emission_energy",  m_emission_energy,  100.0f);
    factor_row("Normal scale",       "##normal_scale",     m_normal_scale,     10.0f);
    factor_row("Occlusion on light", "##occlusion_direct", m_occlusion_direct, 1.0f);
    constexpr std::array<Bake_filter_class, 3> classes{Bake_filter_class::color, Bake_filter_class::normal, Bake_filter_class::data};
    if (imgui_bake_mip_rows(m_mip_settings, classes, content_scale())) {
        leave_compression();
        mark_dirty();
    }
    if (imgui_normal_variance_row(m_normal_variance_roughness)) {
        leave_compression();
        mark_dirty();
    }
    imgui_bake_refusals(m_bake_refusals, m_bake_serial);
}

void Texture_material_output_node::write_parameters(nlohmann::json& out) const
{
    out["name"]   = m_base_name;
    out["size"]   = render_target_size();
    out["assign"] = m_assign_to_material;
    out["albedo_color"]     = nlohmann::json::array({m_albedo_color[0], m_albedo_color[1], m_albedo_color[2], m_albedo_color[3]});
    out["metallic"]         = m_metallic;
    out["roughness"]        = m_roughness;
    out["emission_energy"]  = m_emission_energy;
    out["normal_scale"]     = m_normal_scale;
    out["occlusion_direct"] = m_occlusion_direct;
    write_bake_mip_settings(out, m_mip_settings);
    write_normal_variance(out, m_normal_variance_roughness);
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

void Texture_material_output_node::read_parameters(const nlohmann::json& in)
{
    if (has_compression() && names_other_target(*this, in)) {
        leave_compression(); // against the material and scene before the parameters change them
    }
    m_base_name = in.value("name", m_base_name);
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
    if (const auto color = in.find("albedo_color"); (color != in.end()) && color->is_array() && (color->size() >= 3)) {
        for (std::size_t i = 0; i < std::min<std::size_t>(color->size(), 4); ++i) {
            if ((*color)[i].is_number()) {
                m_albedo_color[i] = (*color)[i].get<float>();
            }
        }
    }
    const float former_roughness    = m_roughness;
    const float former_normal_scale = m_normal_scale;
    m_metallic         = std::clamp(in.value("metallic",         m_metallic),         0.0f, 1.0f);
    m_roughness        = std::clamp(in.value("roughness",        m_roughness),        0.0f, 1.0f);
    m_emission_energy  = std::max  (in.value("emission_energy",  m_emission_energy),  0.0f);
    m_normal_scale     = std::max  (in.value("normal_scale",     m_normal_scale),     0.0f);
    m_occlusion_direct = std::clamp(in.value("occlusion_direct", m_occlusion_direct), 0.0f, 1.0f);
    const bool mips_changed     = read_bake_mip_settings(in, m_mip_settings);
    const bool strength_changed = read_normal_variance(in, m_normal_variance_roughness);
    const bool factors_changed  = widens_roughness() && ((m_roughness != former_roughness) || (m_normal_scale != former_normal_scale));
    if (mips_changed || strength_changed || factors_changed) {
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
