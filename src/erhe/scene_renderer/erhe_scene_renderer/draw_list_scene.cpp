#include "erhe_scene_renderer/draw_list_scene.hpp"
#include "erhe_scene_renderer/cull_lanes.hpp"
#include "erhe_scene_renderer/draw_indirect_buffer.hpp"
#include "erhe_scene_renderer/cull_frame_registry.hpp"
#include "erhe_scene_renderer/gpu_cull_classifier.hpp"
#include "erhe_scene_renderer/light_buffer.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/pvs_gpu_database.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"

#include "erhe_graphics/draw_indirect.hpp"
#include "erhe_hash/hash.hpp"
#include "erhe_graphics/gpu_timer.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/render_pipeline_state.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/color_blend_state.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_item/item.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/pvs_database.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_task/task.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <iterator>

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <glm/gtx/matrix_operation.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <sstream>
#include <utility>

namespace erhe::scene_renderer {

namespace {

// Classification of one primitive for one purpose. Mirrors bucket_primitives()
// (mesh_memory.cpp): same skips, same key derivation minus environment.
class Primitive_classification
{
public:
    bool                                accepted    {false};
    bool                                double_sided{false};
    const erhe::primitive::Buffer_mesh* buffer_mesh {nullptr};
    erhe::primitive::Mesh_variant       variant     {erhe::primitive::Mesh_variant::original};
    erhe::primitive::Blending_class     blending   {erhe::primitive::Blending_class::opaque};
    Shadow_caster_class                 caster_class{Shadow_caster_class::occluder};
    Buffer_set                          buffer_set {};
    Shader_key                          key        {};
    erhe::primitive::Index_range        index_range{};
};

[[nodiscard]] auto classify_primitive(
    const Mesh_memory&                    mesh_memory,
    const erhe::scene::Mesh&              mesh,
    const erhe::scene::Mesh_primitive&    mesh_primitive,
    const erhe::primitive::Primitive_mode primitive_mode,
    const Draw_purpose                    purpose,
    const bool                            exclude_unlit_from_shadows,
    const Shadow_tint                     shadow_tint,
    const Vertex_space                    vertex_space
) -> Primitive_classification
{
    Primitive_classification result{};

    const erhe::primitive::Primitive* primitive = mesh_primitive.primitive.get();
    if (primitive == nullptr) {
        return result;
    }
    if (primitive->render_shape == nullptr) {
        return result;
    }
    // Registration bakes draw parameters, so the variant choice is made here
    // and recorded on the entry. Draw lists are content rendering, so they
    // prefer the optimized variant; the ID pass does not use draw lists.
    const std::pair<erhe::primitive::Mesh_variant, const erhe::primitive::Buffer_mesh*> resolved =
        primitive->get_resolved_renderable_mesh(erhe::primitive::Mesh_variant::optimized, primitive_mode);
    result.variant = resolved.first;
    const erhe::primitive::Buffer_mesh* buffer_mesh = resolved.second;
    if (buffer_mesh == nullptr) {
        return result;
    }
    result.index_range = buffer_mesh->index_range(primitive_mode);
    if (result.index_range.index_count == 0) {
        return result;
    }

    const erhe::primitive::Material* material = mesh_primitive.material.get();

    // Blending classification (R1/R7): the one classification
    // bucket_primitives() applies through Shader_key::get_blending_class()
    // (no material classifies as the opaque default material record).
    result.blending = erhe::primitive::get_blending_class(material);

    // glTF material.doubleSided or USD UsdGeomGprim.doubleSided, through the
    // one helper both the draw lists and the render buckets ask.
    result.double_sided = erhe::scene::is_double_sided(mesh, mesh_primitive);

    // Shadow lists take the occluders (opaque: the position-only caster
    // variants have no alpha test) and, with tint maps, the tint casters
    // (doc/erhe/shadows.md "Transparent shadows").
    if (purpose == Draw_purpose::shadow) {
        result.caster_class = get_shadow_caster_class(material, shadow_tint);
        if (result.caster_class == Shadow_caster_class::none) {
            return result;
        }
    }

    // Unlit (KHR_materials_unlit) primitives are backdrop geometry, not
    // occluders: keep them out of the shadow lists when the editor setting
    // asks for it (Draw_list_scene::set_exclude_unlit_from_shadows, which
    // rebuilds the lists when the flag changes).
    if (
        (purpose == Draw_purpose::shadow) &&
        exclude_unlit_from_shadows &&
        (material != nullptr) &&
        (material->get_bxdf_model() == erhe::primitive::Bxdf_model::unlit)
    ) {
        return result;
    }

    const Vertex_input_entry& vertex_input_entry = mesh_memory.get_vertex_input(buffer_mesh->vertex_input_key);
    const Vertex_motion       vertex_motion      = get_vertex_motion(mesh);

    switch (purpose) {
        case Draw_purpose::color: {
            // Primitive-derived components only: derive from an empty
            // environment key. The pass environment is combined at
            // resolution time (R17/R21).
            result.key = Shader_key{}.derive(material, &vertex_input_entry.vertex_format, vertex_space, vertex_motion);
            break;
        }
        case Draw_purpose::shadow: {
            // R4: shadow variants are position-only passes; the only
            // primitive-derived components that matter are the ones that
            // describe how to *get to* a position. Derive with a null material
            // so no material bits leak in, then keep exactly those axes:
            // skinning, and how a_position is encoded - without the latter a
            // quantized mesh would rasterize its caster from raw [-1,1]
            // positions while the lit pass decodes correctly. The wind moves
            // the caster as it moves the lit surface.
            if (result.caster_class == Shadow_caster_class::tint) {
                // The tint caster evaluates the material up to the color
                // pass's discard: the key is the color key.
                result.key = Shader_key{}.derive(material, &vertex_input_entry.vertex_format, vertex_space, vertex_motion);
                break;
            }
            // Derived from buffer_mesh->vertex_input_key, while the variant is
            // compiled against buffer_set.vertex_input_key (the *expanded* format
            // for solid wireframe). Those agree for every mode even with the
            // per-variant encoding split (doc/erhe/meshoptimizer_integration.md,
            // requirements 9-10): a draw resolved to the optimized variant is
            // fill-only, where the bound key IS buffer_mesh's own; every other
            // mode resolves to the original variant, whose content and expanded
            // formats are both float3 (encoding 0). A variant whose non-fill
            // modes could bind a differently-encoded format would have to derive
            // from the bound key instead.
            result.key = make_shadow_occluder_key(&vertex_input_entry.vertex_format, vertex_space, vertex_motion);
            break;
        }
        default: {
            ERHE_FATAL("bad Draw_purpose");
        }
    }

    result.buffer_set.vertex_input_key = bucket_vertex_input_key(*buffer_mesh, primitive_mode);
    result.buffer_set.index_buffer     = Pool_buffer_identity{
        buffer_mesh->index_buffer_range.pool_id,
        buffer_mesh->index_buffer_range.buffer_id
    };
    for (const erhe::primitive::Buffer_range& vertex_range : bucket_vertex_ranges(*buffer_mesh, primitive_mode)) {
        result.buffer_set.vertex_buffers.emplace_back(vertex_range.pool_id, vertex_range.buffer_id);
    }

    result.buffer_mesh = buffer_mesh;
    result.accepted    = true;
    return result;
}

// The index range an entry draws for the requested level: the level of the
// optimized variant's LOD chain, clamped to the chain. Level 0, a variant
// without chain and the base variant (which never has one) draw the
// classification's fill range, exactly as without LOD. A level never changes
// base_vertex, the vertex format or the quantization affines, so the range is
// the only thing that moves (doc/erhe/meshoptimizer_integration.md "Level of
// detail").
[[nodiscard]] auto select_lod_index_range(const Primitive_classification& classification, const std::size_t level) -> erhe::primitive::Index_range
{
    if ((level == 0) || (classification.variant != erhe::primitive::Mesh_variant::optimized) || (classification.buffer_mesh == nullptr)) {
        return classification.index_range;
    }
    const erhe::primitive::Lod_chain& chain = classification.buffer_mesh->lod_chain;
    if (chain.is_empty()) {
        return classification.index_range;
    }
    return chain.levels[chain.get_clamped_level(level)].index_range;
}

// The pieces an entry of this classification draws one of (doc/erhe/
// primitive.md "Pieces"): the optimized variant's fill pieces; empty for
// the other modes and variants (one entry draws the whole range).
[[nodiscard]] auto get_entry_pieces(const Primitive_classification& classification, const erhe::primitive::Primitive_mode primitive_mode) -> std::span<const erhe::primitive::Buffer_mesh_piece>
{
    if (
        (primitive_mode != erhe::primitive::Primitive_mode::polygon_fill) ||
        (classification.variant != erhe::primitive::Mesh_variant::optimized) ||
        (classification.buffer_mesh == nullptr)
    ) {
        return {};
    }
    return std::span<const erhe::primitive::Buffer_mesh_piece>{classification.buffer_mesh->pieces};
}

// select_lod_index_range() of one piece: the piece's range at the chain's
// clamped level (level 0 without a chain).
[[nodiscard]] auto select_piece_index_range(const Primitive_classification& classification, const erhe::primitive::Buffer_mesh_piece& piece, const std::size_t level) -> erhe::primitive::Index_range
{
    const erhe::primitive::Lod_chain& chain = classification.buffer_mesh->lod_chain;
    return piece.levels[chain.get_clamped_level(level)];
}

// The level count of the chain an entry of this classification draws from:
// the optimized variant's chain, 0 for a variant without one and for the
// base variant (doc/plans/lod_gpu_selection.md section 3).
[[nodiscard]] auto get_lod_level_count(const Primitive_classification& classification) -> std::size_t
{
    if ((classification.variant != erhe::primitive::Mesh_variant::optimized) || (classification.buffer_mesh == nullptr)) {
        return 0;
    }
    return classification.buffer_mesh->lod_chain.level_count;
}

// The largest axis scale of a node's world_from_node: what an object space
// error is scaled by in world space (doc/plans/lod.md section 2.3).
[[nodiscard]] auto get_max_axis_scale(const erhe::scene::Node& node) -> float
{
    const glm::mat4 world_from_node = node.world_from_node();
    return std::max(
        std::max(glm::length(glm::vec3{world_from_node[0]}), glm::length(glm::vec3{world_from_node[1]})),
        glm::length(glm::vec3{world_from_node[2]})
    );
}

// FNV-1a over the words of a level table row block (the content key of
// Draw_list_scene::acquire_lod_table_block()).
[[nodiscard]] auto hash_lod_rows(const std::span<const glm::uvec4> rows) -> uint64_t
{
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const glm::uvec4& row : rows) {
        for (int i = 0; i < 4; ++i) {
            hash = (hash ^ static_cast<uint64_t>(row[i])) * 0x100000001b3ull;
        }
    }
    return hash;
}

[[nodiscard]] auto material_identity_hash(const erhe::primitive::Material* material) -> uint64_t
{
    // Material-derived Shader_key components only (no vertex format, no
    // skinning): the exact inputs whose change alters draw list identity.
    // derive() with a null vertex format drops every has_<attribute> gate,
    // which hides use_aniso_control, the layer materials, their height blend, their wetness and
    // their texgen mode (each only visible together with its vertex attributes) - fold them in explicitly.
    uint64_t hash = Shader_key{}.derive(material, nullptr, Vertex_space::node, Vertex_motion::rest).get_hash();
    if ((material != nullptr) && material->get_use_aniso_control()) {
        hash = erhe::hash::hash(static_cast<uint8_t>(1u), hash);
    }
    if ((material != nullptr) && material->has_layer_materials()) {
        hash = erhe::hash::hash(static_cast<uint8_t>(2u), hash);
        if (material->get_layer_height_blend() && material->get_detail_blend_texture()) {
            hash = erhe::hash::hash(static_cast<uint8_t>(3u), hash);
        }
        if (material->get_layer_wetness().source == erhe::primitive::Layer_wetness_source::vertex_alpha) {
            hash = erhe::hash::hash(static_cast<uint8_t>(4u), hash);
        }
        hash = erhe::hash::hash(static_cast<uint64_t>(erhe::primitive::to_uint32(material->get_data().texture_samplers.base_color.texgen_mode)), hash);
    }
    return hash;
}

[[nodiscard]] auto sample_negative_determinant(const erhe::scene::Mesh& mesh) -> bool
{
    // R10b: sample from the node's current world transform, not from
    // Item_flags::negative_determinant, which is maintained by
    // handle_transform_update() and lags behind when a mesh is parented.
    const erhe::scene::Node* node = &mesh;
    if (node == nullptr) {
        return false;
    }
    return glm::determinant(node->world_from_node()) < 0.0f;
}

} // anonymous namespace

auto c_str(const Shadow_sub_variant sub_variant) -> const char*
{
    switch (sub_variant) {
        case Shadow_sub_variant::depth_only:          return "depth_only";
        case Shadow_sub_variant::depth_only_distance: return "depth_only_distance";
        case Shadow_sub_variant::cube:                return "cube";
        case Shadow_sub_variant::tint_depth:          return "tint_depth";
        case Shadow_sub_variant::tint_distance:       return "tint_distance";
        case Shadow_sub_variant::tint_cube:           return "tint_cube";
        default:                                      return "?";
    }
}

auto get_shadow_caster_class(const Shadow_sub_variant sub_variant) -> Shadow_caster_class
{
    switch (sub_variant) {
        case Shadow_sub_variant::tint_depth:
        case Shadow_sub_variant::tint_distance:
        case Shadow_sub_variant::tint_cube: {
            return Shadow_caster_class::tint;
        }
        default: {
            return Shadow_caster_class::occluder;
        }
    }
}

auto c_str(const Color_sub_variant sub_variant) -> const char*
{
    switch (sub_variant) {
        case Color_sub_variant::standard:   return "standard";
        case Color_sub_variant::depth_only: return "depth_only";
        default:                            return "?";
    }
}

auto c_str(const Pvs_sub_variant sub_variant) -> const char*
{
    switch (sub_variant) {
        case Pvs_sub_variant::depth: return "pvs_depth";
        case Pvs_sub_variant::id:    return "pvs_id";
        default:                     return "?";
    }
}

Draw_list_scene::Draw_list_scene(const Draw_list_scene_create_info& create_info)
    : m_material_set           {create_info.material_set_create_info}
    , m_mesh_memory            {*create_info.mesh_memory}
    , m_shader_variant_cache   {*create_info.shader_variant_cache}
    , m_primitive_interface    {*create_info.primitive_interface}
    , m_primitive_record_stride{create_info.primitive_interface->primitive_struct.get_size_bytes()}
    , m_multiview_view_counts  {create_info.multiview_view_counts.begin(), create_info.multiview_view_counts.end()}
    , m_owner_thread_id        {std::this_thread::get_id()}
    , m_exclude_unlit_from_shadows{create_info.exclude_unlit_from_shadows}
    , m_shadow_tint            {create_info.shadow_tint}
    , m_gpu_cull_classifier    {create_info.gpu_cull_classifier}
    , m_cull_frame_registry    {*create_info.cull_frame_registry}
    , m_pvs_read_executor      {create_info.pvs_read_executor}
    , m_draw_pipeline_batch    {create_info.pipeline_executor}
    , m_content_pipelines_callback{create_info.content_pipelines_callback}
{
    ERHE_VERIFY(create_info.cull_frame_registry  != nullptr);
    ERHE_VERIFY(create_info.mesh_memory          != nullptr);
    ERHE_VERIFY(create_info.shader_variant_cache != nullptr);
    ERHE_VERIFY(create_info.primitive_interface  != nullptr);
    ERHE_VERIFY(m_primitive_record_stride > 0);
    // Shared shadow records need commands that name their record
    // (Record_indexing::first_instance); the device logs its indexing.
    m_record_upload = (m_primitive_interface.record_indexing == erhe::graphics::Record_indexing::first_instance)
        ? Record_upload::shared
        : Record_upload::per_pass;
    m_gpu_cull_check = make_gpu_cull_check();
    m_occlusion_check = make_gpu_occlusion_check();
    // Draw_list_content_changes::scene_instance: unique for the process, so a cache
    // keyed on content serials never mistakes another scene's serial for
    // this one's.
    {
        static std::mutex s_instance_mutex;
        static uint64_t   s_last_instance{0};
        const std::lock_guard<std::mutex> lock{s_instance_mutex};
        m_scene_instance = ++s_last_instance;
    }
    m_shader_variant_cache.add_listener(*this);
}

Draw_list_scene::~Draw_list_scene() noexcept
{
    m_shader_variant_cache.remove_listener(*this);
    for (Draw_list_resolutions& resolutions : m_resolutions) {
        release_resolutions(resolutions);
    }
}

void Draw_list_scene::assert_render_phase()
{
    // Drawing reads the lists publish() published in M2; it runs in the
    // render phase, on the render thread (doc/editor/render_thread.md
    // section 2.7).
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);
}

void Draw_list_scene::assert_main_thread() const
{
    ERHE_VERIFY(std::this_thread::get_id() == m_owner_thread_id);
}

// --- Object storage ---------------------------------------------------------

auto Draw_list_scene::allocate_object() -> uint32_t
{
    if (!m_free_object_indices.empty()) {
        const uint32_t index = m_free_object_indices.back();
        m_free_object_indices.pop_back();
        Draw_list_object& object = m_objects[index];
        ERHE_VERIFY(!object.alive);
        object.alive = true;
        return index;
    }
    const uint32_t index = static_cast<uint32_t>(m_objects.size());
    m_objects.emplace_back();
    m_objects.back().alive = true;
    return index;
}

void Draw_list_scene::release_object(const uint32_t object_index)
{
    Draw_list_object& object = m_objects[object_index];
    ERHE_VERIFY(object.alive);
    ERHE_VERIFY(object.locations.empty());
    object.info             = Draw_list_object_create_info{};
    object.transform_serial = 0u;
    object.joint_slot       = 0u;
    object.world_aabb       = erhe::math::Aabb{};
    object.has_world_aabb   = false;
    object.published_pose.clear();
    object.has_published_pose = false;
    object.alive            = false;
    ++object.generation;
    m_free_object_indices.push_back(object_index);
    mark_shadow_bounds_changed();
}

auto Draw_list_scene::get_or_create_draw_list(const Draw_list_key& key) -> uint32_t
{
    const std::unordered_map<Draw_list_key, uint32_t, Draw_list_key_hash>::const_iterator it = m_draw_list_index_by_key.find(key);
    if (it != m_draw_list_index_by_key.end()) {
        return it->second;
    }
    const uint32_t index = static_cast<uint32_t>(m_draw_lists.size());
    m_draw_lists.emplace_back();
    Draw_list& draw_list = m_draw_lists.back();
    draw_list.key      = key;
    draw_list.identity = ++m_draw_list_identity;
    draw_list.serial   = ++m_draw_list_serial;
    m_draw_list_index_by_key.emplace(key, index);
    return index;
}

auto Draw_list_scene::edit_draw_list(const uint32_t draw_list_index) -> Draw_list&
{
    ERHE_VERIFY(draw_list_index < m_draw_lists.size());
    Draw_list& draw_list = m_draw_lists[draw_list_index];
    draw_list.serial = ++m_draw_list_serial;
    return draw_list;
}

void Draw_list_scene::add_entries(const uint32_t object_index)
{
    ERHE_PROFILE_FUNCTION();

    Draw_list_object& object = m_objects[object_index];
    ERHE_VERIFY(object.alive);
    ERHE_VERIFY(object.locations.empty());
    mark_shadow_bounds_changed();
    // The entries' positions in the lists change (the occlusion bits of an
    // earlier frame no longer name these entries).
    ++m_entry_layout_serial;
    // No entries carry bounds yet: write_object_bounds() below records the
    // new ones only.
    object.has_world_aabb = false;
    const erhe::scene::Mesh* mesh = object.info.mesh.get();
    ERHE_VERIFY(mesh != nullptr);

    constexpr erhe::primitive::Primitive_mode primitive_mode = erhe::primitive::Primitive_mode::polygon_fill;
    constexpr Draw_purpose purposes[] = { Draw_purpose::color, Draw_purpose::shadow };

    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    if (primitives.size() > 0xffffu) {
        log_draw_list->error("Mesh '{}' has {} primitives, exceeds Draw_list_entry limit of 65535; not registered", mesh->get_name(), primitives.size());
        return;
    }
    // The level every entry of the mesh draws until automatic selection
    // exists: the forced level of its Lod record, 0 otherwise (doc/plans/lod.md
    // step 2). Read here, at registration, so the draw path reads only the
    // index range copied into the entry.
    const erhe::scene::Lod_data lod              = get_mesh_lod(mesh);
    const std::size_t           forced_lod_level = erhe::scene::get_forced_lod_level(lod);
    // The level table rows of one chain (doc/plans/lod_gpu_selection.md
    // section 3), the ranges select_lod_index_range() copies for each level.
    std::array<glm::uvec4, erhe::primitive::max_lod_levels> lod_rows{};
    for (std::size_t i = 0, count = primitives.size(); i < count; ++i) {
        for (const Draw_purpose purpose : purposes) {
            const Primitive_classification classification = classify_primitive(
                m_mesh_memory, *mesh, primitives[i], primitive_mode, purpose, m_exclude_unlit_from_shadows, m_shadow_tint, get_vertex_space(object.mobility)
            );
            if (!classification.accepted) {
                continue;
            }
            Draw_list_key key{};
            key.purpose              = purpose;
            key.mobility             = object.mobility;
            key.blending             = classification.blending;
            key.negative_determinant = object.negative_determinant;
            key.double_sided         = classification.double_sided;
            key.caster_class         = classification.caster_class;
            key.primitive_mode       = primitive_mode;
            key.layer_id             = object.layer_id;
            key.buffer_set           = classification.buffer_set;
            key.primitive_key        = classification.key;
            key.primitive_key_hash   = classification.key.get_hash();

            const uint32_t draw_list_index = get_or_create_draw_list(key);
            Draw_list&     draw_list       = edit_draw_list(draw_list_index);

            const erhe::primitive::Buffer_mesh& buffer_mesh = *classification.buffer_mesh;
            // One entry per piece of a split fill (doc/erhe/primitive.md
            // "Pieces"), each with the piece's ranges and, from
            // write_object_bounds(), its box; one entry otherwise.
            const std::span<const erhe::primitive::Buffer_mesh_piece> pieces = get_entry_pieces(classification, primitive_mode);
            const std::size_t entry_count = pieces.empty() ? 1 : pieces.size();
            for (std::size_t piece_index = 0; piece_index < entry_count; ++piece_index) {
                const erhe::primitive::Buffer_mesh_piece* const piece = pieces.empty() ? nullptr : &pieces[piece_index];
                const auto range_of = [&](const std::size_t level) -> erhe::primitive::Index_range {
                    return (piece != nullptr) ? select_piece_index_range(classification, *piece, level) : select_lod_index_range(classification, level);
                };
                const erhe::primitive::Index_range index_range = range_of(forced_lod_level);
                Draw_list_entry entry{};
                entry.object_index         = object_index;
                entry.mesh_primitive_index = static_cast<uint16_t>(i);
                entry.variant              = classification.variant;
                entry.flag_bits            = object.flag_bits;
                entry.index_count          = static_cast<uint32_t>(index_range.index_count);
                entry.first_index          = static_cast<uint32_t>(index_range.first_index) + buffer_mesh.base_index();
                entry.base_vertex          = (primitive_mode == erhe::primitive::Primitive_mode::solid_wireframe)
                    ? buffer_mesh.expanded_base_vertex()
                    : buffer_mesh.base_vertex();
                entry.piece_index          = (piece != nullptr) ? static_cast<uint32_t>(piece_index) : piece_index_none;
                // world_aabb: write_object_bounds() below, once per object.
                // The entry's chain in the level table and its packed Lod record
                // (doc/plans/lod_gpu_selection.md section 3).
                const std::size_t lod_level_count = get_lod_level_count(classification);
                if (lod_level_count > 0) {
                    ERHE_VERIFY(lod_level_count <= lod_rows.size());
                    for (std::size_t level = 0; level < lod_level_count; ++level) {
                        const erhe::primitive::Index_range level_range = range_of(level);
                        lod_rows[level] = glm::uvec4{
                            static_cast<uint32_t>(level_range.index_count),
                            static_cast<uint32_t>(level_range.first_index) + buffer_mesh.base_index(),
                            std::bit_cast<uint32_t>(classification.buffer_mesh->lod_chain.levels[level].error),
                            0u
                        };
                    }
                    entry.lod_table_index = acquire_lod_table_block(std::span<const glm::uvec4>{lod_rows.data(), lod_level_count});
                    ++m_lod_chain_entry_count;
                }
                entry.lod_word = make_lod_word(lod, lod_level_count);

                object.locations.push_back(
                    Draw_list_entry_location{
                        .draw_list_index = draw_list_index,
                        .entry_index     = static_cast<uint32_t>(draw_list.entries.size())
                    }
                );
                draw_list.entries.push_back(entry);
                // The entry's PVS column (doc/plans/pvs.md "Runtime
                // consumption"), looked up once, at registration; the pieces
                // of a primitive share its column.
                const uint32_t pvs_column = find_pvs_column(object, static_cast<uint32_t>(i));
                draw_list.pvs_columns.push_back(pvs_column);
                add_pvs_column_entry(pvs_column);
                ERHE_VERIFY(draw_list.pvs_columns.size() == draw_list.entries.size());
                ERHE_VERIFY(draw_list.primitive_records.size() == (draw_list.entries.size() - 1) * m_primitive_record_stride);
                draw_list.primitive_records.resize(draw_list.entries.size() * m_primitive_record_stride);
                // The bounds: write_object_bounds() below, as for world_aabb.
                draw_list.bounds.resize(draw_list.entries.size());
                write_entry_record(object, entry, draw_list.key, get_record(object.locations.back()));
                // The shader stages resolve in the render phase, at the list's
                // first draw (R17): the color environment they combine with is
                // the render phase's.
            }
        }
    }
    write_object_bounds(object_index);
}

void Draw_list_scene::remove_entry(const Draw_list_entry_location& location)
{
    Draw_list& draw_list = edit_draw_list(location.draw_list_index);
    ERHE_VERIFY(location.entry_index < draw_list.entries.size());
    ++m_entry_layout_serial;
    ERHE_VERIFY(draw_list.pvs_columns.size() == draw_list.entries.size());
    remove_pvs_column_entry(draw_list.pvs_columns[location.entry_index]);
    const uint32_t lod_table_index = draw_list.entries[location.entry_index].lod_table_index;
    if (lod_table_index != lod_table_index_none) {
        release_lod_table_block(lod_table_index);
        ERHE_VERIFY(m_lod_chain_entry_count > 0);
        --m_lod_chain_entry_count;
    }
    const uint32_t last_index = static_cast<uint32_t>(draw_list.entries.size() - 1);
    if (location.entry_index != last_index) {
        // Swap-remove: the moved entry's owner must be told its new index.
        const Draw_list_entry& moved = draw_list.entries[last_index];
        // The moved entry draws at another position of its list: a shadow
        // pass it reaches may resolve depth ties differently.
        Draw_list_object&      owner = m_objects[moved.object_index];
        if (draw_list.key.purpose == Draw_purpose::shadow) {
            record_changed_object_bounds(owner);
        }
        bool patched = false;
        for (Draw_list_entry_location& owner_location : owner.locations) {
            if ((owner_location.draw_list_index == location.draw_list_index) && (owner_location.entry_index == last_index)) {
                owner_location.entry_index = location.entry_index;
                patched = true;
                break;
            }
        }
        ERHE_VERIFY(patched);
        draw_list.entries[location.entry_index] = moved;
        draw_list.bounds.move(last_index, location.entry_index);
        draw_list.pvs_columns[location.entry_index] = draw_list.pvs_columns[last_index];
        std::memcpy(
            draw_list.primitive_records.data() + static_cast<std::size_t>(location.entry_index) * m_primitive_record_stride,
            draw_list.primitive_records.data() + static_cast<std::size_t>(last_index)           * m_primitive_record_stride,
            m_primitive_record_stride
        );
    }
    draw_list.entries.pop_back();
    draw_list.pvs_columns.pop_back();
    draw_list.primitive_records.resize(draw_list.entries.size() * m_primitive_record_stride);
    draw_list.bounds.resize(draw_list.entries.size());
}

// --- Primitive records ---------------------------------------------------------

auto Draw_list_scene::get_record(const Draw_list_entry_location& location) -> std::byte*
{
    Draw_list& draw_list = edit_draw_list(location.draw_list_index);
    ERHE_VERIFY(location.entry_index < draw_list.entries.size());
    ERHE_VERIFY(draw_list.primitive_records.size() == draw_list.entries.size() * m_primitive_record_stride);
    return draw_list.primitive_records.data() + static_cast<std::size_t>(location.entry_index) * m_primitive_record_stride;
}

auto Draw_list_scene::get_entry_material_index(const Draw_list_entry_location& location) const -> uint32_t
{
    ERHE_VERIFY(location.draw_list_index < m_draw_lists.size());
    const Draw_list& draw_list = m_draw_lists[location.draw_list_index];
    ERHE_VERIFY(location.entry_index < draw_list.entries.size());
    ERHE_VERIFY(draw_list.primitive_records.size() == draw_list.entries.size() * m_primitive_record_stride);
    const std::byte* record = draw_list.primitive_records.data() +
        static_cast<std::size_t>(location.entry_index) * m_primitive_record_stride;
    uint32_t material_index = 0;
    std::memcpy(&material_index, record + m_primitive_interface.offsets.material_index, sizeof(uint32_t));
    return material_index;
}

namespace {

// Same math as Primitive_buffer::write_primitive(): the normal matrix is the
// transposed adjugate, mirrored for negative-determinant nodes (the node
// flag is maintained by Node::update_transform()).
void write_transform_fields(std::byte* record, const Primitive_struct& offsets, const erhe::scene::Mesh& mesh)
{
    const erhe::scene::Node& node = mesh;
    const glm::mat4 world_from_node      = node.world_from_node();
    const bool      negative_determinant = (node.get_flag_bits() & erhe::Item_flags::negative_determinant) == erhe::Item_flags::negative_determinant;
    constexpr glm::mat4 invert_normal{
        -1.0f,  0.0f,  0.0f, 0.0f,
         0.0f, -1.0f,  0.0f, 0.0f,
         0.0f,  0.0f, -1.0f, 0.0f,
         0.0f,  0.0f,  0.0f, 1.0f
    };
    const glm::mat4 normal_transform_ = glm::transpose(glm::adjugate(world_from_node));
    const glm::mat4 normal_transform  = negative_determinant
        ? invert_normal * normal_transform_
        : normal_transform_;
    std::memcpy(record + offsets.world_from_node,  &world_from_node,  sizeof(glm::mat4));
    std::memcpy(record + offsets.normal_transform, &normal_transform, sizeof(glm::mat4));
    // The level 0 resonance follows the node scale.
    const glm::vec4 wind_record = get_wind_record(mesh, world_from_node);
    std::memcpy(record + offsets.wind_response, &wind_record, sizeof(glm::vec4));
}

// The material slot comes from the OBJECT, not from the set: membership was
// established before any record write (R3, D1a), so the primitive's material
// is in the object's own list and the id it holds IS the slot. A miss means R3
// was violated for a registered object - a plan bug - and rendering the wrong
// material silently is exactly the class of failure this design removes, so it
// aborts rather than falling back. A primitive with no material names one of
// the set's reserved default slots: the vertex-colored one when its mesh
// authored vertex colors (they are then its albedo), the plain one otherwise.
void write_slot_fields(
    std::byte*                          record,
    const Primitive_struct&             offsets,
    const Draw_list_object&             object,
    const Material_set&                 material_set,
    const erhe::scene::Mesh&            mesh,
    const erhe::scene::Mesh_primitive&  mesh_primitive,
    const erhe::primitive::Buffer_mesh* buffer_mesh
)
{
    const erhe::primitive::Material* material       = mesh_primitive.material.get();
    uint32_t                         material_index = ((buffer_mesh != nullptr) && buffer_mesh->has_vertex_colors)
        ? Material_set::vertex_colored_default_material_slot_index
        : Material_set::default_material_slot_index;
    if (material != nullptr) {
        bool found = false;
        for (const Material_slot_id& id : object.material_slots) {
            if (material_set.get_material(id) == material) {
                material_index = id.index;
                found          = true;
                break;
            }
        }
        ERHE_VERIFY(found);
    }
    const std::shared_ptr<erhe::scene::Skin>& skin    = mesh.skin;
    const float                               skinning_factor  = skin ? 1.0f : 0.0f;
    const uint32_t                            base_joint_index = skin ? skin->skin_data.joint_buffer_index : 0u;
    std::memcpy(record + offsets.material_index,   &material_index,   sizeof(uint32_t));
    std::memcpy(record + offsets.skinning_factor,  &skinning_factor,  sizeof(float));
    std::memcpy(record + offsets.base_joint_index, &base_joint_index, sizeof(uint32_t));
}

// The dequantization affine is static per Buffer_mesh, so it belongs in the
// cached record next to base_vertex. write_entry_record() memsets the record
// and Primitive_buffer::update()'s fast path memcpys it verbatim, patching only
// color and size - so a quantized draw that is not written here would decode
// every position against scale = offset = 0.
//
// buffer_mesh may be null: classify_primitive() guarantees one at registration,
// but refresh_object_records() replays entries against a scene that may have
// been mutated since. Fall back to the identity affine rather than aborting -
// the same shape as the queued-op-vs-mutated-scene abort that
// write_entry_record() has produced before.
void write_position_quantization_fields(
    std::byte*                          record,
    const Primitive_struct&             offsets,
    const erhe::scene::Mesh&            mesh,
    const erhe::primitive::Buffer_mesh* buffer_mesh
)
{
    const Position_quantization quantization = (buffer_mesh != nullptr)
        ? buffer_mesh->position_quantization
        : Position_quantization{};
    std::memcpy(record + offsets.position_scale,  &quantization.scale,  sizeof(glm::vec4));
    std::memcpy(record + offsets.position_offset, &quantization.offset, sizeof(glm::vec4));

    // Texcoord affine, same fallback rule.
    const erhe::primitive::Texcoord_quantization texcoord_quantization = (buffer_mesh != nullptr)
        ? buffer_mesh->texcoord_quantization
        : erhe::primitive::Texcoord_quantization{};
    std::memcpy(record + offsets.texcoord_scale,  &texcoord_quantization.scale,  sizeof(glm::vec4));
    std::memcpy(record + offsets.texcoord_offset, &texcoord_quantization.offset, sizeof(glm::vec4));

    // The wind extent the variant's wind stream was encoded against.
    const glm::vec4 wind_branch_record = get_wind_branch_record(mesh, (buffer_mesh != nullptr) ? buffer_mesh->wind_extent : 0.0f);
    std::memcpy(record + offsets.wind_branch, &wind_branch_record, sizeof(glm::vec4));
}

} // anonymous namespace

void Draw_list_scene::write_entry_record(const Draw_list_object& object, const Draw_list_entry& entry, const Draw_list_key& key, std::byte* record) const
{
    const Primitive_struct&  offsets = m_primitive_interface.offsets;
    const erhe::scene::Mesh* mesh    = object.info.mesh.get();
    ERHE_VERIFY(mesh != nullptr);
    const std::vector<erhe::scene::Mesh_primitive>& mesh_primitives = mesh->get_primitives();
    ERHE_VERIFY(entry.mesh_primitive_index < mesh_primitives.size());
    const erhe::scene::Mesh_primitive& mesh_primitive = mesh_primitives[entry.mesh_primitive_index];

    std::memset(record, 0, m_primitive_record_stride);
    write_transform_fields(record, offsets, *mesh);
    // color / size: pass-dependent, patched by Primitive_buffer::update() per
    // draw; zero here.
    std::memcpy(record + offsets.lightmap_scale_offset, &mesh_primitive.lightmap_uv_scale_offset, sizeof(glm::vec4));
    const erhe::primitive::Primitive*   primitive   = mesh_primitive.primitive.get();
    // The variant the entry's draw parameters were baked from, not a fresh
    // choice: the quantization AABB has to match the vertices being drawn.
    const erhe::primitive::Buffer_mesh* buffer_mesh = (primitive != nullptr) ? primitive->get_renderable_mesh(entry.variant) : nullptr;
    write_slot_fields(record, offsets, object, m_material_set, *mesh, mesh_primitive, buffer_mesh);
    std::memcpy(record + offsets.base_vertex, &entry.base_vertex, sizeof(uint32_t));
    // The list's key is the primitive part of every key its draws resolve, so its words are theirs (D5.1).
    const Shader_axis_words primitive_axes = pack_primitive_axes(key.primitive_key);
    std::memcpy(record + offsets.variant_axes_0, &primitive_axes[0], sizeof(uint32_t));
    std::memcpy(record + offsets.variant_axes_1, &primitive_axes[1], sizeof(uint32_t));
    write_position_quantization_fields(record, offsets, *mesh, buffer_mesh);
}

// The culling box of one entry: its piece's box under the node's transform
// (doc/erhe/primitive.md "Pieces"), the mesh's world box for an entry
// drawing a whole primitive (and every skinned entry, which carries none).
auto Draw_list_scene::get_entry_world_aabb(const Draw_list_object& object, const Draw_list_entry& entry, const erhe::math::Aabb& mesh_world_aabb) const -> erhe::math::Aabb
{
    if ((entry.piece_index == piece_index_none) || (object.mobility == Draw_mobility::skinned)) {
        return mesh_world_aabb;
    }
    const erhe::scene::Mesh* mesh = object.info.mesh.get();
    ERHE_VERIFY(mesh != nullptr);
    const std::vector<erhe::scene::Mesh_primitive>& mesh_primitives = mesh->get_primitives();
    ERHE_VERIFY(entry.mesh_primitive_index < mesh_primitives.size());
    const erhe::primitive::Primitive* const primitive = mesh_primitives[entry.mesh_primitive_index].primitive.get();
    ERHE_VERIFY(primitive != nullptr);
    const erhe::primitive::Buffer_mesh* const buffer_mesh = primitive->get_renderable_mesh(entry.variant);
    ERHE_VERIFY((buffer_mesh != nullptr) && (entry.piece_index < buffer_mesh->pieces.size()));
    // A swaying mesh's piece moves as far as any vertex of its primitive.
    const erhe::math::Aabb& piece_aabb = buffer_mesh->pieces[entry.piece_index].bounding_box;
    const glm::vec3         pad{mesh->get_wind_node_padding(*primitive)};
    return erhe::math::Aabb{.min = piece_aabb.min - pad, .max = piece_aabb.max + pad}.transformed_by(mesh->world_from_node());
}

void Draw_list_scene::write_object_bounds(const uint32_t object_index)
{
    Draw_list_object&        object = m_objects[object_index];
    const erhe::scene::Mesh* mesh   = object.info.mesh.get();
    ERHE_VERIFY(mesh != nullptr);
    // Skinned entries carry no bounds: they are never culled, and the shadow
    // fit bounds the object from its posed joints at gather time.
    const erhe::math::Aabb world_aabb = (object.mobility == Draw_mobility::skinned) ? erhe::math::Aabb{} : mesh->get_render_aabb_world();
    // A skinned object's geometry changed (a rebuilt primitive, a vertex
    // edit growing its joint boxes): the old posed bounds are recorded here
    // and the next publish records the new ones from the current joint
    // boxes (record_skinned_pose_changes()), whatever the pose.
    if (has_shadow_entries(object)) {
        if (object.has_world_aabb) {
            record_changed_object_bounds(object);
        }
        if (object.mobility != Draw_mobility::skinned) {
            record_changed_bounds(world_aabb);
        }
    }
    if (object.mobility == Draw_mobility::skinned) {
        object.has_published_pose = false;
    }
    const float max_axis_scale = get_max_axis_scale(*mesh);
    for (const Draw_list_entry_location& location : object.locations) {
        Draw_list&             draw_list  = edit_draw_list(location.draw_list_index);
        Draw_list_entry&       entry      = draw_list.entries[location.entry_index];
        const erhe::math::Aabb entry_aabb = get_entry_world_aabb(object, entry, world_aabb);
        entry.world_aabb = entry_aabb;
        draw_list.bounds.set(location.entry_index, entry_aabb);
        draw_list.bounds.set_max_axis_scale(location.entry_index, max_axis_scale);
    }
    object.world_aabb     = world_aabb;
    object.has_world_aabb = true;
    check_pvs_object(object, world_aabb);
    // The caster vertex shader's node-space input bound (Caster_vertex_extent).
    glm::vec3 node_abs_extent{0.0f};
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
        if (!mesh_primitive.primitive) {
            continue;
        }
        const erhe::math::Aabb node_aabb = mesh->get_primitive_node_aabb(*mesh_primitive.primitive);
        if (!node_aabb.is_valid_3d()) {
            continue;
        }
        node_abs_extent = glm::max(node_abs_extent, glm::max(glm::abs(node_aabb.min), glm::abs(node_aabb.max)));
    }
    object.node_abs_extent = node_abs_extent;
    mark_shadow_bounds_changed();
}

// --- Potentially visible sets (doc/plans/pvs.md "Runtime consumption") -------

auto Draw_list_scene::find_pvs_column(const Draw_list_object& object, const uint32_t mesh_primitive_index) const -> uint32_t
{
    if (!m_pvs_database || !object.info.mesh) {
        return erhe::scene::Pvs_database::untracked_column;
    }
    // Dynamic content (a skinned or swaying mesh) is never culled by the PVS, whatever the bake held.
    if (!erhe::scene::is_static_shape(*object.info.mesh)) {
        return erhe::scene::Pvs_database::untracked_column;
    }
    const std::string_view uid = m_pvs_identity_function
        ? m_pvs_identity_function(*object.info.mesh)
        : std::string_view{object.info.mesh->get_gltf_uid()};
    if (uid.empty()) {
        return erhe::scene::Pvs_database::untracked_column;
    }
    return m_pvs_database->find_column(std::string{uid}, mesh_primitive_index);
}

void Draw_list_scene::set_pvs_identity_function(std::function<std::string_view(const erhe::scene::Mesh&)> function)
{
    m_pvs_identity_function = std::move(function);
}

void Draw_list_scene::check_pvs_object(const Draw_list_object& object, const erhe::math::Aabb& world_aabb)
{
    if (!m_pvs_database || m_pvs_stale_reported || !object.info.mesh) {
        return;
    }
    // Every primitive of a node has its node's transform and bounds: the
    // first tracked entry speaks for the object.
    uint32_t column = erhe::scene::Pvs_database::untracked_column;
    for (const Draw_list_entry_location& location : object.locations) {
        const uint32_t entry_column = m_draw_lists[location.draw_list_index].pvs_columns[location.entry_index];
        if (entry_column != erhe::scene::Pvs_database::untracked_column) {
            column = entry_column;
            break;
        }
    }
    if (column == erhe::scene::Pvs_database::untracked_column) {
        return;
    }
    const std::vector<erhe::scene::Pvs_column>& columns = m_pvs_database->get_columns();
    ERHE_VERIFY(column < columns.size());
    const uint64_t hash = erhe::scene::compute_pvs_transform_hash(object.info.mesh->world_from_node(), world_aabb);
    if (hash != columns[column].transform_hash) {
        log_draw_list->info("PVS: baked mesh '{}' moved or changed its bounds since the bake", object.info.mesh->get_name());
        report_pvs_stale("a baked entry moved or changed its bounds");
    }
}

void Draw_list_scene::add_pvs_column_entry(const uint32_t column)
{
    if (column >= m_pvs_column_entry_counts.size()) {
        return; // untracked
    }
    ++m_pvs_column_entry_counts[column];
}

void Draw_list_scene::remove_pvs_column_entry(const uint32_t column)
{
    if (column >= m_pvs_column_entry_counts.size()) {
        return; // untracked
    }
    ERHE_VERIFY(m_pvs_column_entry_counts[column] > 0);
    --m_pvs_column_entry_counts[column];
    if (m_pvs_column_entry_counts[column] == 0) {
        m_pvs_dropped_columns.push_back(column);
    }
}

void Draw_list_scene::check_pvs_dropped_columns()
{
    for (const uint32_t column : m_pvs_dropped_columns) {
        if ((column < m_pvs_column_entry_counts.size()) && (m_pvs_column_entry_counts[column] == 0)) {
            report_pvs_stale("a baked entry was removed");
            break;
        }
    }
    m_pvs_dropped_columns.clear();
}

void Draw_list_scene::report_pvs_stale(const char* const reason)
{
    if (m_pvs_stale_reported) {
        return;
    }
    if (m_pvs_database->get_state() != erhe::scene::Pvs_state::ready) {
        m_pvs_stale_reported = true;
        return;
    }
    m_pvs_stale_reported = true;
    log_draw_list->info("PVS database stale: {}", reason);
    if (m_pvs_stale_callback) {
        m_pvs_stale_callback();
    }
}

void Draw_list_scene::set_pvs_stale_callback(std::function<void()> callback)
{
    assert_main_thread();
    m_pvs_stale_callback = std::move(callback);
}

void Draw_list_scene::detach_pvs_database()
{
    assert_main_thread();
    {
        const std::lock_guard<std::mutex> lock{m_pending_mutex};
        m_pending.erase(
            std::remove_if(
                m_pending.begin(),
                m_pending.end(),
                [](const Pending_op& op) { return op.kind == Pending_op::Kind::set_pvs_database; }
            ),
            m_pending.end()
        );
    }
    m_pvs_stale_callback = {};
    set_pvs_database({});
}

void Draw_list_scene::set_pvs_database(std::shared_ptr<const erhe::scene::Pvs_database> database)
{
    ERHE_PROFILE_FUNCTION();
    assert_main_thread();
    if (database == m_pvs_database) {
        return;
    }
    m_pvs_database       = std::move(database);
    m_pvs_stale_reported = false;
    m_pvs_dropped_columns.clear();
    m_pvs_column_entry_counts.assign(m_pvs_database ? m_pvs_database->get_column_count() : 0u, uint32_t{0});
    // The resident set starts empty for the new database (doc/plans/pvs.md
    // "Residency and streaming"): the views' next registrations request
    // their pages.
    rebuild_pvs_residency();

    // Every live entry's column, once; a list is changed (its serial
    // bumped, so the next publish copies it and its GPU columns) only when
    // one of its entries' columns changed.
    for (uint32_t list_index = 0, list_end = static_cast<uint32_t>(m_draw_lists.size()); list_index < list_end; ++list_index) {
        const Draw_list& draw_list = m_draw_lists[list_index];
        ERHE_VERIFY(draw_list.pvs_columns.size() == draw_list.entries.size());
        bool changed = false;
        for (std::size_t i = 0, end = draw_list.entries.size(); i < end; ++i) {
            const Draw_list_entry& entry  = draw_list.entries[i];
            const uint32_t         column = find_pvs_column(m_objects[entry.object_index], entry.mesh_primitive_index);
            add_pvs_column_entry(column);
            changed = changed || (column != draw_list.pvs_columns[i]);
        }
        if (!changed) {
            continue;
        }
        Draw_list& edited = edit_draw_list(list_index);
        for (std::size_t i = 0, end = edited.entries.size(); i < end; ++i) {
            const Draw_list_entry& entry = edited.entries[i];
            edited.pvs_columns[i] = find_pvs_column(m_objects[entry.object_index], entry.mesh_primitive_index);
        }
    }
    if (!m_pvs_database) {
        return;
    }
    log_draw_list->info(
        "PVS database set: {} columns, {} cells, state {}",
        m_pvs_database->get_column_count(), m_pvs_database->get_cell_count(), erhe::scene::c_str(m_pvs_database->get_state())
    );
    // The staleness rule against the registered state (a database baked
    // or saved before an edit).
    for (const Draw_list_object& object : m_objects) {
        if (object.alive && object.has_world_aabb && (object.mobility != Draw_mobility::skinned)) {
            check_pvs_object(object, object.world_aabb);
        }
    }
}

void Draw_list_scene::write_object_transform(const uint32_t object_index)
{
    Draw_list_object&        object = m_objects[object_index];
    const erhe::scene::Mesh* mesh   = object.info.mesh.get();
    ERHE_VERIFY(mesh != nullptr);
    const erhe::scene::Node* node = mesh;
    const Primitive_struct& offsets = m_primitive_interface.offsets;
    // The world bounds move with the node: keep the entries' culling AABB
    // current from the same hook (skinned entries are not culled).
    const erhe::math::Aabb world_aabb = (object.mobility == Draw_mobility::skinned) ? erhe::math::Aabb{} : mesh->get_render_aabb_world();
    if (has_shadow_entries(object)) {
        record_changed_object_bounds(object);
        if (object.mobility != Draw_mobility::skinned) {
            record_changed_bounds(world_aabb);
        }
    }
    object.world_aabb     = world_aabb;
    object.has_world_aabb = true;
    const float max_axis_scale = get_max_axis_scale(*node);
    for (const Draw_list_entry_location& location : object.locations) {
        write_transform_fields(get_record(location), offsets, *mesh);
        Draw_list&             draw_list  = edit_draw_list(location.draw_list_index);
        Draw_list_entry&       entry      = draw_list.entries[location.entry_index];
        const erhe::math::Aabb entry_aabb = get_entry_world_aabb(object, entry, world_aabb);
        entry.world_aabb = entry_aabb;
        draw_list.bounds.set(location.entry_index, entry_aabb);
        draw_list.bounds.set_max_axis_scale(location.entry_index, max_axis_scale);
    }
    check_pvs_object(object, world_aabb);
    object.transform_serial = node->node_data.transforms.world_from_node_serial;
    mark_shadow_bounds_changed();
}

void Draw_list_scene::write_object_gpu_slots(const uint32_t object_index)
{
    Draw_list_object&        object = m_objects[object_index];
    const erhe::scene::Mesh* mesh   = object.info.mesh.get();
    ERHE_VERIFY(mesh != nullptr);
    const Primitive_struct& offsets = m_primitive_interface.offsets;
    const std::vector<erhe::scene::Mesh_primitive>& mesh_primitives = mesh->get_primitives();
    for (const Draw_list_entry_location& location : object.locations) {
        const Draw_list_entry& entry = m_draw_lists[location.draw_list_index].entries[location.entry_index];
        ERHE_VERIFY(entry.mesh_primitive_index < mesh_primitives.size());
        const erhe::scene::Mesh_primitive&  mesh_primitive = mesh_primitives[entry.mesh_primitive_index];
        const erhe::primitive::Primitive*   primitive      = mesh_primitive.primitive.get();
        const erhe::primitive::Buffer_mesh* buffer_mesh    = (primitive != nullptr) ? primitive->get_renderable_mesh(entry.variant) : nullptr;
        write_slot_fields(get_record(location), offsets, object, m_material_set, *mesh, mesh_primitive, buffer_mesh);
    }
    object.joint_slot = mesh->skin ? mesh->skin->skin_data.joint_buffer_index : 0u;
}

void Draw_list_scene::refresh_object_records(const uint32_t object_index)
{
    Draw_list_object& object = m_objects[object_index];
    // A registered object keeps its mesh (register_object() verifies it,
    // release_object() is the only reset), so a queued refresh that flushes
    // after the mesh left its scene still finds it; the unregister queued
    // behind it removes the entries.
    ERHE_VERIFY(object.info.mesh != nullptr);
    // Before the rewrite: this replays
    // entries against a scene that may have mutated since the refresh was
    // enqueued, so the records may be about to name materials the object did
    // not have. Syncing before the early return would instead release a
    // dropped material while the un-rewritten records still name it.
    sync_object_materials(object_index);
    for (const Draw_list_entry_location& location : object.locations) {
        const Draw_list&       draw_list = m_draw_lists[location.draw_list_index];
        const Draw_list_entry& entry     = draw_list.entries[location.entry_index];
        write_entry_record(object, entry, draw_list.key, get_record(location));
    }
    // The records now hold the node's current transform and claim its
    // serial below, so a transform op of the same flush skips
    // write_object_transform(): the bounds (and the node extent) follow the
    // records here, which also records the old and new bounds as a change.
    write_object_bounds(object_index);
    const erhe::scene::Mesh* mesh = object.info.mesh.get();
    const erhe::scene::Node* node = mesh;
    object.transform_serial = (node != nullptr) ? node->node_data.transforms.world_from_node_serial : 0u;
    object.joint_slot       = ((mesh != nullptr) && mesh->skin) ? mesh->skin->skin_data.joint_buffer_index : 0u;
    ++m_refresh_count;
}

void Draw_list_scene::update_object_transform(const uint32_t object_index)
{
    Draw_list_object&        object = m_objects[object_index];
    const erhe::scene::Mesh* mesh   = object.info.mesh.get();
    const erhe::scene::Node* node   = mesh;
    if (mesh == nullptr) {
        return;
    }
    // Several transform updates of one node within a frame (tools, physics
    // writeback, subtree propagation) enqueue several ops; the serial makes
    // the rewrite happen once. Serial 0 means "update needed": never skip.
    const uint64_t serial = node->node_data.transforms.world_from_node_serial;
    if ((serial != 0u) && (serial == object.transform_serial)) {
        return;
    }
    write_object_transform(object_index);
    ++m_transform_update_count;
}

void Draw_list_scene::sync_joint_slots()
{
    ERHE_PROFILE_FUNCTION();

    // Materials need no sync: a cached record's material_index is this
    // scene's own Material_set slot, assigned before the record was written
    // and held for as long as the record exists (R2, R3). What is left is the
    // joint half: Joint_poses::capture() assigns each skin's slot when it
    // captures the frame's poses, which the caller did before publish().
    for (const uint32_t object_index : m_skinned_object_indices) {
        const Draw_list_object& object = m_objects[object_index];
        ERHE_VERIFY(object.alive);
        const erhe::scene::Mesh* mesh = object.info.mesh.get();
        const uint32_t joint_slot = ((mesh != nullptr) && mesh->skin) ? mesh->skin->skin_data.joint_buffer_index : 0u;
        if (joint_slot != object.joint_slot) {
            write_object_gpu_slots(object_index);
            ++m_slot_sync_count;
        }
    }
}

void Draw_list_scene::remove_entries(const uint32_t object_index)
{
    ERHE_PROFILE_FUNCTION();

    Draw_list_object& object = m_objects[object_index];
    mark_shadow_bounds_changed();
    if (has_shadow_entries(object)) {
        record_changed_object_bounds(object);
    }
    object.has_world_aabb     = false;
    object.has_published_pose = false;
    // Remove in reverse so that swap-removes inside the same list never
    // move an entry that this object still has to remove.
    while (!object.locations.empty()) {
        const Draw_list_entry_location location = object.locations.back();
        object.locations.pop_back();
        remove_entry(location);
    }
}

// --- Main-thread API ---------------------------------------------------------

auto Draw_list_scene::register_object(const Draw_list_object_create_info& create_info) -> Draw_list_object_id
{
    ERHE_PROFILE_FUNCTION();
    assert_main_thread();

    ERHE_VERIFY(create_info.mesh);
    // Copy first: create_info may alias a registered object's own info, which
    // unregister_object() below resets.
    const Draw_list_object_create_info info = create_info;
    const erhe::scene::Mesh* mesh = info.mesh.get();

    const std::unordered_map<const erhe::scene::Mesh*, uint32_t>::const_iterator existing = m_object_index_by_mesh.find(mesh);
    if (existing != m_object_index_by_mesh.end()) {
        unregister_object(Draw_list_object_id{existing->second, m_objects[existing->second].generation});
    }

    // A draw list object exists only for a mesh that is in a scene: every
    // record field is written from the mesh's world transform. Registration
    // arrives through the pending queue (enqueue_register), so the mesh can
    // have left the scene again between the enqueue and this flush - the queue
    // then also holds the matching unregister, but this register op is
    // processed first. The controller placeholder mesh does exactly that: it
    // is added at Controller_visualization construction and removed in the
    // same frame, once the real controller render model has loaded. Decline it
    // here; the add that puts the mesh back in a scene enqueues a fresh
    // registration.
    if (mesh->get_scene() == nullptr) {
        log_draw_list->trace("Not registering mesh '{}': not in a scene", mesh->get_name());
        return Draw_list_object_id{};
    }

    const uint32_t    object_index = allocate_object();
    Draw_list_object& object       = m_objects[object_index];
    object.info                 = info;
    object.mobility             = get_draw_mobility(*mesh, info.mobility);
    object.negative_determinant = sample_negative_determinant(*mesh);
    object.layer_id             = mesh->layer_id;
    object.flag_bits            = mesh->get_flag_bits();
    m_object_index_by_mesh.emplace(mesh, object_index);
    ++m_alive_object_count;

    // Membership first: add_entries() writes records that name these slots,
    // and a slot must be assigned before a record can name it (R3).
    sync_object_materials(object_index);
    add_entries(object_index);
    // add_entries() wrote the records from the live node / slots; remember
    // what they were written from for the transform dedup / slot sync.
    {
        const erhe::scene::Node* node = mesh;
        object.transform_serial = (node != nullptr) ? node->node_data.transforms.world_from_node_serial : 0u;
        object.joint_slot       = mesh->skin ? mesh->skin->skin_data.joint_buffer_index : 0u;
        if (object.mobility == Draw_mobility::skinned) {
            m_skinned_object_indices.push_back(object_index);
        }
    }

    return Draw_list_object_id{object_index, object.generation};
}

void Draw_list_scene::sync_object_materials(const uint32_t object_index)
{
    Draw_list_object& object = m_objects[object_index];

    // Already on the main thread, inside this scene's own flush, so the set's
    // direct (non-enqueued) form is the right one.
    std::vector<std::shared_ptr<erhe::primitive::Material>> materials;
    for (const erhe::scene::Mesh_primitive& mesh_primitive : object.info.mesh->get_primitives()) {
        if (mesh_primitive.material) {
            materials.push_back(mesh_primitive.material);
        }
    }
    m_material_set.sync_object_materials(
        static_cast<uint64_t>(object_index),
        std::span<const std::shared_ptr<erhe::primitive::Material>>{materials}
    );

    // The object's own resolution table, rebuilt from the set the diff just
    // settled. Distinct materials only, in first-use order.
    object.material_slots.clear();
    for (const std::shared_ptr<erhe::primitive::Material>& material : materials) {
        const Material_slot_id id = m_material_set.find(material.get());
        ERHE_VERIFY(id.is_valid());
        bool seen = false;
        for (const Material_slot_id& known : object.material_slots) {
            if (known == id) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            object.material_slots.push_back(id);
        }
    }

    // Identity hashes for check_material_changes(); a material this object is
    // the first to use gets its baseline here, at the serial it was derived
    // at.
    for (const std::shared_ptr<erhe::primitive::Material>& material : materials) {
        m_material_identity_hashes.try_emplace(
            material.get(),
            Material_identity{
                .hash   = material_identity_hash(material.get()),
                .serial = material->get_change_serial()
            }
        );
    }
}

void Draw_list_scene::release_object_materials(const uint32_t object_index)
{
    Draw_list_object& object = m_objects[object_index];
    m_material_set.release_object_materials(static_cast<uint64_t>(object_index));
    object.material_slots.clear();
}

void Draw_list_scene::check_material_changes()
{
    ERHE_PROFILE_FUNCTION();

    // Prune first, and by set membership: a material that has left the set has
    // lost its last strong reference and may already be destroyed, so its key
    // must not be dereferenced. Looking it up compares pointers in a hash map
    // and dereferences nothing, which is what makes this safe to do here
    // rather than at the moment the reference was dropped.
    for (
        std::unordered_map<const erhe::primitive::Material*, Material_identity>::iterator i = m_material_identity_hashes.begin();
        i != m_material_identity_hashes.end();
    ) {
        i = m_material_set.find(i->first).is_valid() ? std::next(i) : m_material_identity_hashes.erase(i);
    }

    // A Shader_key derivation per watched material per frame is what this used
    // to cost. Every input the derivation reads is a property of the material,
    // and every write to one advances its change serial, so an entry whose
    // serial did not move still carries the hash the derivation would produce.
    std::vector<const erhe::primitive::Material*> changed;
    for (std::unordered_map<const erhe::primitive::Material*, Material_identity>::value_type& entry : m_material_identity_hashes) {
        const uint64_t serial = entry.first->get_change_serial();
        if (serial == entry.second.serial) {
            continue;
        }
        entry.second.serial = serial;
        const uint64_t hash = material_identity_hash(entry.first);
        if (hash != entry.second.hash) {
            entry.second.hash = hash;
            changed.push_back(entry.first);
        }
    }
    if (changed.empty()) {
        return;
    }
    ++m_material_change_count;
    // Rare event: scan objects for users of the changed materials and
    // re-register them (their list identity may have changed).
    std::vector<Draw_list_object_id> to_reregister;
    for (std::size_t i = 0, end = m_objects.size(); i < end; ++i) {
        const Draw_list_object& object = m_objects[i];
        if (!object.alive) {
            continue;
        }
        bool uses_changed = false;
        for (const Material_slot_id& id : object.material_slots) {
            const erhe::primitive::Material* material = m_material_set.get_material(id);
            for (const erhe::primitive::Material* changed_material : changed) {
                if (material == changed_material) {
                    uses_changed = true;
                    break;
                }
            }
            if (uses_changed) {
                break;
            }
        }
        if (uses_changed) {
            to_reregister.push_back(Draw_list_object_id{static_cast<uint32_t>(i), object.generation});
        }
    }
    log_draw_list->info("{} material(s) changed identity; re-registering {} object(s)", changed.size(), to_reregister.size());
    for (const Draw_list_object_id id : to_reregister) {
        static_cast<void>(reregister_object(id));
    }
}

void Draw_list_scene::unregister_object(const Draw_list_object_id id)
{
    ERHE_PROFILE_FUNCTION();
    assert_main_thread();

    if (!id.is_valid() || (id.index >= m_objects.size())) {
        return;
    }
    Draw_list_object& object = m_objects[id.index];
    if (!object.alive || (object.generation != id.generation)) {
        return;
    }
    remove_entries(id.index);
    release_object_materials(id.index);
    m_object_index_by_mesh.erase(object.info.mesh.get());
    --m_alive_object_count;
    if (object.mobility == Draw_mobility::skinned) {
        const std::vector<uint32_t>::iterator it = std::find(m_skinned_object_indices.begin(), m_skinned_object_indices.end(), id.index);
        ERHE_VERIFY(it != m_skinned_object_indices.end());
        m_skinned_object_indices.erase(it);
    }
    release_object(id.index);
    // Empty draw lists are intentionally kept (see header).
}

void Draw_list_scene::unregister_object(const erhe::scene::Mesh* mesh)
{
    unregister_object(find_object(mesh));
}

auto Draw_list_scene::reregister_object(const Draw_list_object_id id) -> Draw_list_object_id
{
    assert_main_thread();
    const Draw_list_object* object = get_object(id);
    if (object == nullptr) {
        return Draw_list_object_id{};
    }
    const Draw_list_object_create_info create_info = object->info; // copy: unregister releases it
    unregister_object(id);
    return register_object(create_info);
}

auto Draw_list_scene::try_material_slot_update(const uint32_t object_index) -> bool
{
    ERHE_PROFILE_FUNCTION();

    Draw_list_object&        object = m_objects[object_index];
    const erhe::scene::Mesh* mesh   = object.info.mesh.get();
    if (mesh == nullptr) {
        return false;
    }

    // Same enumeration order as add_entries(), so the n-th acceptance
    // corresponds to the n-th entry location.
    constexpr erhe::primitive::Primitive_mode primitive_mode = erhe::primitive::Primitive_mode::polygon_fill;
    constexpr Draw_purpose purposes[] = { Draw_purpose::color, Draw_purpose::shadow };

    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    std::size_t location_index = 0;
    for (std::size_t i = 0, count = primitives.size(); i < count; ++i) {
        for (const Draw_purpose purpose : purposes) {
            const Primitive_classification classification = classify_primitive(
                m_mesh_memory, *mesh, primitives[i], primitive_mode, purpose, m_exclude_unlit_from_shadows, m_shadow_tint, get_vertex_space(object.mobility)
            );
            if (!classification.accepted) {
                continue;
            }
            if (location_index >= object.locations.size()) {
                return false; // more entries than the object has: re-register
            }
            const Draw_list_entry_location& location  = object.locations[location_index];
            const Draw_list&                draw_list = m_draw_lists[location.draw_list_index];
            const Draw_list_entry&          entry     = draw_list.entries[location.entry_index];

            Draw_list_key key{};
            key.purpose              = purpose;
            key.mobility             = object.mobility;
            key.blending             = classification.blending;
            key.negative_determinant = object.negative_determinant;
            key.double_sided         = classification.double_sided;
            key.caster_class         = classification.caster_class;
            key.primitive_mode       = primitive_mode;
            key.layer_id             = object.layer_id;
            key.buffer_set           = classification.buffer_set;
            key.primitive_key        = classification.key;
            key.primitive_key_hash   = classification.key.get_hash();
            if (!(key == draw_list.key)) {
                return false;
            }
            // The variant decides base_vertex and the index range baked into
            // the entry, so a change there is a re-register even under an
            // equal key.
            if ((entry.variant != classification.variant) || (entry.mesh_primitive_index != static_cast<uint16_t>(i))) {
                return false;
            }
            ++location_index;
        }
    }
    if (location_index != object.locations.size()) {
        return false; // fewer entries than the object has: re-register
    }

    sync_object_materials(object_index);
    write_object_gpu_slots(object_index);
    // A tint caster draws with the new material; an occluder reads none.
    if (has_shadow_entries(object, Shadow_caster_class::tint)) {
        record_changed_object_bounds(object);
    }
    return true;
}

void Draw_list_scene::set_object_flags(const Draw_list_object_id id, const uint64_t item_flag_bits)
{
    assert_main_thread();
    if (!id.is_valid() || (id.index >= m_objects.size())) {
        return;
    }
    Draw_list_object& object = m_objects[id.index];
    if (!object.alive || (object.generation != id.generation)) {
        return;
    }
    if (object.flag_bits == item_flag_bits) {
        return;
    }
    if (has_shadow_entries(object)) {
        // A skinned object's posed bounds are tested without the caster
        // filter (skinned_changed_bounds).
        if (object.mobility == Draw_mobility::skinned) {
            record_changed_object_bounds(object);
        } else {
            record_flags_change(object, object.flag_bits, item_flag_bits);
        }
    }
    object.flag_bits = item_flag_bits;
    for (const Draw_list_entry_location& location : object.locations) {
        edit_draw_list(location.draw_list_index).entries[location.entry_index].flag_bits = item_flag_bits;
    }
    mark_shadow_bounds_changed();
    // The filters of the passes select other entries (and maybe other lists).
    ++m_flag_serial;
}

void Draw_list_scene::set_object_flags(const erhe::scene::Mesh* mesh, const uint64_t item_flag_bits)
{
    set_object_flags(find_object(mesh), item_flag_bits);
}

void Draw_list_scene::set_exclude_unlit_from_shadows(const bool value)
{
    assert_main_thread();

    if (m_exclude_unlit_from_shadows == value) {
        return;
    }
    m_exclude_unlit_from_shadows = value;
    // Shadow list membership is baked into the cached entries; the flag only
    // takes effect once they are re-classified.
    //
    // ENQUEUED, not applied here (D1d): the next flush_pending() rebuilds,
    // ahead of its queued register / unregister / refresh ops and before
    // that frame's material set update, so every cached record and material
    // slot of the frame comes from one classification.
    log_draw_list->info("Draw_list_scene: exclude unlit from shadows = {}; queueing draw list rebuild", value);
    enqueue_rebuild_all();
}

void Draw_list_scene::set_shadow_tint(const Shadow_tint value)
{
    assert_main_thread();

    if (m_shadow_tint == value) {
        return;
    }
    m_shadow_tint = value;
    // Enqueued, as set_exclude_unlit_from_shadows().
    log_draw_list->info("Draw_list_scene: shadow tint = {}; queueing draw list rebuild", value == Shadow_tint::enabled);
    enqueue_rebuild_all();
}

auto Draw_list_scene::has_shadow_tint_casters(const uint64_t frame_index) const -> bool
{
    assert_render_phase();
    for (const Draw_list& draw_list : get_published_draw_lists(frame_index)) {
        if (
            (draw_list.key.purpose == Draw_purpose::shadow) &&
            (draw_list.key.caster_class == Shadow_caster_class::tint) &&
            !draw_list.entries.empty()
        ) {
            return true;
        }
    }
    return false;
}

void Draw_list_scene::rebuild_all()
{
    ERHE_PROFILE_FUNCTION();
    assert_main_thread();

    for (Draw_list_object& object : m_objects) {
        object.locations.clear();
        object.has_world_aabb     = false;
        object.has_published_pose = false;
    }
    // Every list is recreated: the dropped entries are not named.
    m_changes_unbounded = true;
    ++m_entry_layout_serial;
    // Full rebuild is the one place lists are dropped (also compacts away
    // lists left empty by unregistration). The entries' PVS columns are
    // counted again by add_entries() below.
    std::fill(m_pvs_column_entry_counts.begin(), m_pvs_column_entry_counts.end(), uint32_t{0});
    // The level table is rebuilt by add_entries() below as well.
    m_lod_table_rows.clear();
    m_lod_table_blocks.clear();
    m_lod_table_blocks_by_hash.clear();
    m_lod_table_free_blocks.clear();
    m_lod_chain_entry_count = 0;
    ++m_lod_table_serial;
    m_draw_lists.clear();
    m_draw_list_index_by_key.clear();
    m_skinned_object_indices.clear();
    for (std::size_t i = 0, end = m_objects.size(); i < end; ++i) {
        Draw_list_object& object = m_objects[i];
        if (!object.alive) {
            continue;
        }
        const erhe::scene::Mesh* mesh = object.info.mesh.get();
        object.mobility             = get_draw_mobility(*mesh, object.info.mobility);
        object.negative_determinant = sample_negative_determinant(*mesh);
        object.layer_id             = mesh->layer_id;
        object.flag_bits            = mesh->get_flag_bits();
        // Before add_entries(), and a diff rather than release-then-take: the
        // old sequence dropped every reference to zero for an instant, freeing
        // slots the records written one line earlier already named.
        sync_object_materials(static_cast<uint32_t>(i));
        add_entries(static_cast<uint32_t>(i));
        const erhe::scene::Node* node = mesh;
        object.transform_serial = (node != nullptr) ? node->node_data.transforms.world_from_node_serial : 0u;
        object.joint_slot       = mesh->skin ? mesh->skin->skin_data.joint_buffer_index : 0u;
        if (object.mobility == Draw_mobility::skinned) {
            m_skinned_object_indices.push_back(static_cast<uint32_t>(i));
        }
    }
}

auto Draw_list_scene::find_object(const erhe::scene::Mesh* mesh) const -> Draw_list_object_id
{
    const std::unordered_map<const erhe::scene::Mesh*, uint32_t>::const_iterator it = m_object_index_by_mesh.find(mesh);
    if (it == m_object_index_by_mesh.end()) {
        return Draw_list_object_id{};
    }
    return Draw_list_object_id{it->second, m_objects[it->second].generation};
}

auto Draw_list_scene::get_object(const Draw_list_object_id id) const -> const Draw_list_object*
{
    if (!id.is_valid() || (id.index >= m_objects.size())) {
        return nullptr;
    }
    const Draw_list_object& object = m_objects[id.index];
    if (!object.alive || (object.generation != id.generation)) {
        return nullptr;
    }
    return &object;
}

auto Draw_list_scene::get_draw_lists() const -> const std::vector<Draw_list>&
{
    return m_draw_lists;
}

auto Draw_list_scene::get_object_count() const -> std::size_t
{
    return m_alive_object_count;
}

auto Draw_list_scene::get_entry_count() const -> std::size_t
{
    std::size_t count = 0;
    for (const Draw_list& draw_list : m_draw_lists) {
        count += draw_list.entries.size();
    }
    return count;
}

auto Draw_list_scene::describe() const -> std::string
{
    std::stringstream ss;
    std::size_t non_empty = 0;
    for (const Draw_list& draw_list : m_draw_lists) {
        if (!draw_list.entries.empty()) {
            ++non_empty;
        }
    }
    ss << fmt::format(
        "Draw_list_scene: {} objects, {} draw lists ({} non-empty), {} entries, {} pending, {} determinant flips\n",
        m_alive_object_count,
        m_draw_lists.size(),
        non_empty,
        get_entry_count(),
        get_pending_count(),
        m_determinant_flip_count
    );
    for (std::size_t i = 0, end = m_draw_lists.size(); i < end; ++i) {
        const Draw_list& draw_list = m_draw_lists[i];
        if (draw_list.entries.empty()) {
            continue;
        }
        ss << fmt::format("  [{}] entries={} {}\n", i, draw_list.entries.size(), draw_list.key.describe());
    }
    return ss.str();
}

// --- Any-thread API ------------------------------------------------------------

void Draw_list_scene::enqueue_register(const Draw_list_object_create_info& create_info)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::register_, .mesh = create_info.mesh, .mobility = create_info.mobility});
}

void Draw_list_scene::enqueue_unregister(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::unregister, .mesh = mesh});
}

void Draw_list_scene::enqueue_reregister(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::reregister, .mesh = mesh});
}

void Draw_list_scene::enqueue_set_flags(const std::shared_ptr<erhe::scene::Mesh>& mesh, const uint64_t item_flag_bits)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::set_flags, .mesh = mesh, .flag_bits = item_flag_bits});
}

void Draw_list_scene::enqueue_transform_update(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::transform, .mesh = mesh});
}

void Draw_list_scene::enqueue_refresh(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::refresh, .mesh = mesh});
}

void Draw_list_scene::enqueue_bounds_update(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::bounds, .mesh = mesh});
}

auto Draw_list_scene::get_pending_count() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    return m_pending.size();
}

void Draw_list_scene::enqueue_set_lod(const std::shared_ptr<erhe::scene::Mesh>& mesh, const erhe::scene::Lod_data& lod)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::set_lod, .mesh = mesh, .lod = lod});
}

auto Draw_list_scene::get_mesh_lod(const erhe::scene::Mesh* mesh) const -> erhe::scene::Lod_data
{
    const std::unordered_map<const erhe::scene::Mesh*, erhe::scene::Lod_data>::const_iterator i = m_lod_by_mesh.find(mesh);
    return (i != m_lod_by_mesh.end()) ? i->second : erhe::scene::Lod_data{};
}

void Draw_list_scene::apply_lod(const std::shared_ptr<erhe::scene::Mesh>& mesh, const erhe::scene::Lod_data& lod)
{
    const std::size_t old_level = erhe::scene::get_forced_lod_level(get_mesh_lod(mesh.get()));
    const std::size_t new_level = erhe::scene::get_forced_lod_level(lod);
    if (lod == erhe::scene::Lod_data{}) {
        m_lod_by_mesh.erase(mesh.get());
    } else {
        m_lod_by_mesh.insert_or_assign(mesh.get(), lod);
    }
    if (old_level == new_level) {
        // The entries already draw this level (a bias, mode or min / max
        // edit): the selection inputs in lod_word change
        // (doc/plans/lod_gpu_selection.md section 3).
        const Draw_list_object_id id = find_object(mesh.get());
        if (id.is_valid()) {
            rewrite_lod_words(id.index);
        }
        return;
    }
    // A property edit, so the full re-register is the right cost: the list
    // serial moves (a list copy, a GPU bounds rewrite, a shadow cache content
    // change) and the entries keep their PVS columns, which the registration
    // looks up again.
    const Draw_list_object_id id = find_object(mesh.get());
    if (id.is_valid()) {
        reregister_object(id);
    }
}

void Draw_list_scene::rewrite_lod_words(const uint32_t object_index)
{
    Draw_list_object& object = m_objects[object_index];
    ERHE_VERIFY(object.alive);
    const erhe::scene::Lod_data lod = get_mesh_lod(object.info.mesh.get());
    bool changed = false;
    for (const Draw_list_entry_location& location : object.locations) {
        const Draw_list_entry& entry    = m_draw_lists[location.draw_list_index].entries[location.entry_index];
        const uint32_t         lod_word = make_lod_word(lod, decode_lod_word(entry.lod_word).level_count);
        if (lod_word == entry.lod_word) {
            continue;
        }
        edit_draw_list(location.draw_list_index).entries[location.entry_index].lod_word = lod_word;
        changed = true;
    }
    // A shadow pass the object reaches may draw other levels of it.
    if (changed && has_shadow_entries(object) && object.has_world_aabb) {
        record_changed_object_bounds(object);
    }
}

auto Draw_list_scene::acquire_lod_table_block(const std::span<const glm::uvec4> rows) -> uint32_t
{
    ERHE_VERIFY(!rows.empty());
    const uint64_t hash = hash_lod_rows(rows);
    std::vector<uint32_t>& same_hash = m_lod_table_blocks_by_hash[hash];
    for (const uint32_t first_row : same_hash) {
        Lod_table_block& block = m_lod_table_blocks.at(first_row);
        if (
            (block.row_count == rows.size()) &&
            std::equal(rows.begin(), rows.end(), m_lod_table_rows.begin() + first_row)
        ) {
            ++block.references;
            return first_row;
        }
    }
    uint32_t first_row = static_cast<uint32_t>(m_lod_table_rows.size());
    const std::vector<uint32_t>::iterator free_block = std::find_if(
        m_lod_table_free_blocks.begin(),
        m_lod_table_free_blocks.end(),
        [this, &rows](const uint32_t free_first_row) -> bool {
            return m_lod_table_blocks.at(free_first_row).row_count == rows.size();
        }
    );
    if (free_block != m_lod_table_free_blocks.end()) {
        first_row = *free_block;
        m_lod_table_free_blocks.erase(free_block);
    } else {
        m_lod_table_rows.resize(m_lod_table_rows.size() + rows.size());
        m_lod_table_blocks.emplace(first_row, Lod_table_block{.row_count = static_cast<uint32_t>(rows.size()), .references = 0});
    }
    std::copy(rows.begin(), rows.end(), m_lod_table_rows.begin() + first_row);
    Lod_table_block& block = m_lod_table_blocks.at(first_row);
    block.references = 1;
    same_hash.push_back(first_row);
    ++m_lod_table_serial;
    return first_row;
}

void Draw_list_scene::release_lod_table_block(const uint32_t first_row)
{
    Lod_table_block& block = m_lod_table_blocks.at(first_row);
    ERHE_VERIFY(block.references > 0);
    --block.references;
    if (block.references > 0) {
        return;
    }
    // The rows stay (nothing names them); the block is reused by the next
    // block of the same length.
    const std::span<const glm::uvec4> rows{m_lod_table_rows.data() + first_row, block.row_count};
    const std::unordered_map<uint64_t, std::vector<uint32_t>>::iterator same_hash = m_lod_table_blocks_by_hash.find(hash_lod_rows(rows));
    ERHE_VERIFY(same_hash != m_lod_table_blocks_by_hash.end());
    std::vector<uint32_t>& first_rows = same_hash->second;
    const std::vector<uint32_t>::iterator i = std::find(first_rows.begin(), first_rows.end(), first_row);
    ERHE_VERIFY(i != first_rows.end());
    first_rows.erase(i);
    if (first_rows.empty()) {
        m_lod_table_blocks_by_hash.erase(same_hash);
    }
    m_lod_table_free_blocks.push_back(first_row);
}

void Draw_list_scene::enqueue_material_update(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::material_update, .mesh = mesh});
}

void Draw_list_scene::enqueue_set_pvs_database(std::shared_ptr<const erhe::scene::Pvs_database> database)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::set_pvs_database, .pvs_database = std::move(database)});
}

void Draw_list_scene::enqueue_rebuild_all()
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.kind = Pending_op::Kind::rebuild_all});
}

void Draw_list_scene::flush_pending()
{
    ERHE_PROFILE_FUNCTION();
    assert_main_thread();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);

    std::vector<Pending_op>& ops = m_flushing;
    {
        const std::lock_guard<std::mutex> lock{m_pending_mutex};
        ERHE_VERIFY(ops.empty());
        ops.swap(m_pending);
    }
    // A queued rebuild runs FIRST, ahead of this flush's register / unregister
    // / refresh ops, so it cannot undo them (D1d). Several enqueued rebuilds
    // collapse into one - the rebuild is over the whole object table either
    // way.
    {
        const bool rebuild_queued = std::any_of(
            ops.begin(),
            ops.end(),
            [](const Pending_op& op) { return op.kind == Pending_op::Kind::rebuild_all; }
        );
        if (rebuild_queued) {
            rebuild_all();
        }
    }
    for (const Pending_op& op : ops) {
        switch (op.kind) {
            case Pending_op::Kind::rebuild_all: {
                break; // already applied above
            }
            case Pending_op::Kind::register_: {
                register_object(Draw_list_object_create_info{.mesh = op.mesh, .mobility = op.mobility});
                break;
            }
            case Pending_op::Kind::unregister: {
                unregister_object(op.mesh.get());
                // The mesh left the host: its Lod record goes with it, and a
                // re-entry hands it back (Scene_host::on_mesh_lod_changed).
                m_lod_by_mesh.erase(op.mesh.get());
                break;
            }
            case Pending_op::Kind::reregister: {
                const Draw_list_object_id id = find_object(op.mesh.get());
                if (id.is_valid()) {
                    reregister_object(id);
                }
                break;
            }
            case Pending_op::Kind::material_update: {
                const Draw_list_object_id id = find_object(op.mesh.get());
                if (!id.is_valid()) {
                    break;
                }
                // The full re-register is always correct; the cheap path is
                // taken only when the object's entries provably belong where
                // they already are.
                if (try_material_slot_update(id.index)) {
                    ++m_material_slot_update_count;
                } else {
                    reregister_object(id);
                }
                break;
            }
            case Pending_op::Kind::set_flags: {
                const Draw_list_object_id id = find_object(op.mesh.get());
                if (!id.is_valid()) {
                    break; // flags set before attach / after detach: ignore
                }
                // Item_flags::world_space set (bake) or dropped (moved off the
                // identity): the entries move to the other mobility's lists.
                {
                    const Draw_list_object& object = m_objects[id.index];
                    const erhe::scene::Mesh* mesh  = object.info.mesh.get();
                    if ((mesh != nullptr) && (get_draw_mobility(*mesh, object.info.mobility) != object.mobility)) {
                        reregister_object(id);
                        break;
                    }
                }
                // The object was mirrored since its registration (R10b): its
                // entries move to the lists of the other winding.
                const bool observed_negative_determinant = (op.flag_bits & erhe::Item_flags::negative_determinant) != 0u;
                if (observed_negative_determinant != m_objects[id.index].negative_determinant) {
                    ++m_determinant_flip_count;
                    reregister_object(id);
                    break;
                }
                set_object_flags(id, op.flag_bits);
                break;
            }
            case Pending_op::Kind::transform: {
                const Draw_list_object_id id = find_object(op.mesh.get());
                if (id.is_valid()) {
                    update_object_transform(id.index);
                }
                break;
            }
            case Pending_op::Kind::refresh: {
                const Draw_list_object_id id = find_object(op.mesh.get());
                if (id.is_valid()) {
                    refresh_object_records(id.index);
                }
                break;
            }
            case Pending_op::Kind::bounds: {
                const Draw_list_object_id id = find_object(op.mesh.get());
                if (id.is_valid() && (m_objects[id.index].info.mesh != nullptr)) {
                    write_object_bounds(id.index);
                }
                break;
            }
            case Pending_op::Kind::set_pvs_database: {
                set_pvs_database(op.pvs_database);
                break;
            }
            case Pending_op::Kind::set_lod: {
                apply_lod(op.mesh, op.lod);
                break;
            }
            default: {
                ERHE_FATAL("bad Pending_op kind");
            }
        }
    }
    ops.clear();

    // A baked entry unregistered by this flush and not registered back
    // (a re-registration keeps its column alive) is a removed baked entry.
    check_pvs_dropped_columns();
    check_material_changes();
}

// --- Publishing (prepare phase) -------------------------------------------------

void Draw_list_scene::publish(
    const uint64_t                    frame_index,
    const std::size_t                 frames_in_flight,
    const Cull_classification         classification,
    const Occlusion_culling           occlusion,
    const Pvs_culling                 pvs,
    const Lod_frame_settings&         lod,
    const std::span<const Joint_pose> joint_poses
)
{
    ERHE_PROFILE_FUNCTION();
    assert_main_thread();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    ERHE_VERIFY(frames_in_flight > 0);

    // The joint slots first: the rewrite bumps the serials of the lists it
    // touches, so the copy below carries the frame's base_joint_index.
    sync_joint_slots();

    // The slot count is the device's frames in flight, fixed for the
    // device's lifetime: sized once, so the render phase indexes a vector
    // that never reallocates.
    if (m_draw_list_slots.empty()) {
        m_draw_list_slots.resize(frames_in_flight);
    }
    ERHE_VERIFY(m_draw_list_slots.size() == frames_in_flight);

    Draw_list_slot& slot = m_draw_list_slots[frame_index % frames_in_flight];
    slot.frame_index = frame_index;
    slot.published   = true;

    // The GPU classification needs the device's support (doc/plans/
    // culling.md "Two complete paths"); without it the CPU path classifies.
    Cull_classification effective_classification = classification;
    if (
        (classification == Cull_classification::gpu) &&
        ((m_gpu_cull_classifier == nullptr) || !m_gpu_cull_classifier->is_supported())
    ) {
        if (!m_gpu_cull_refusal_logged) {
            log_draw_list->info("GPU culling classification is not available on this device; the CPU path classifies");
            m_gpu_cull_refusal_logged = true;
        }
        effective_classification = Cull_classification::cpu;
    }
    slot.classification             = effective_classification;
    m_published_cull_classification = effective_classification;

    // The occlusion test runs inside the GPU classification, on a device
    // whose classifier supports it (fragment storage writes and atomics).
    Occlusion_culling effective_occlusion = Occlusion_culling::off;
    if (occlusion == Occlusion_culling::on) {
        if (effective_classification != Cull_classification::gpu) {
            effective_occlusion = Occlusion_culling::off;
        } else if (!m_gpu_cull_classifier->is_occlusion_supported()) {
            if (!m_occlusion_refusal_logged) {
                log_draw_list->warn("GPU occlusion culling is not available on this device; no occlusion test runs");
                m_occlusion_refusal_logged = true;
            }
        } else {
            effective_occlusion = Occlusion_culling::on;
        }
    }
    slot.occlusion                = effective_occlusion;
    m_published_occlusion_culling = effective_occlusion;

    // The PVS rule needs a ready database: absent or stale culls nothing
    // (doc/plans/pvs.md D4). Both classification paths apply it.
    const bool pvs_on =
        (pvs == Pvs_culling::on) &&
        m_pvs_database &&
        (m_pvs_database->get_state() == erhe::scene::Pvs_state::ready);
    slot.pvs = pvs_on ? Pvs_culling::on : Pvs_culling::off;
    if (pvs_on) {
        slot.pvs_database = m_pvs_database;
    } else {
        slot.pvs_database.reset();
    }
    m_published_pvs_culling = slot.pvs;
    // The PVS page streaming: a finished read placed (at most one upload),
    // the next read requested, the frame's page table.
    publish_pvs_residency(slot, frame_index, frames_in_flight);

    // A changed pose is a content change: it moves the content serial (no
    // list is copied for it).
    if (record_skinned_pose_changes(joint_poses)) {
        ++m_draw_list_serial;
    }

    // The changes since the previous publish (Draw_list_content_changes); the
    // accumulation restarts (capacity kept).
    slot.change_base_serial = m_published_draw_list_serial;
    slot.changes_unbounded  = m_changes_unbounded;
    slot.changed_bounds.assign(m_changed_bounds);
    slot.flag_changed_bounds.assign(m_flag_changed_bounds);
    slot.skinned_changed_bounds.assign(m_skinned_changed_bounds);
    slot.flag_changed_old_bits.assign(m_flag_changed_old_bits.begin(), m_flag_changed_old_bits.end());
    slot.flag_changed_new_bits.assign(m_flag_changed_new_bits.begin(), m_flag_changed_new_bits.end());
    m_changed_bounds.resize(0);
    m_flag_changed_bounds.resize(0);
    m_skinned_changed_bounds.resize(0);
    m_flag_changed_old_bits.clear();
    m_flag_changed_new_bits.clear();
    m_changes_unbounded          = false;
    m_published_draw_list_serial = m_draw_list_serial;

    if ((slot.serial != m_draw_list_serial) || (slot.lists.size() != m_draw_lists.size())) {
        copy_to_slot(slot);
    }
    slot.entry_layout_serial = m_entry_layout_serial;
    slot.flag_serial         = m_flag_serial;

    // Level of detail (doc/plans/lod_gpu_selection.md section 3): the
    // frame's settings, whether its lod_header is active, and the level
    // table when it changed since the slot's copy.
    slot.lod_settings = lod;
    slot.lod_active   = (lod.selection == Lod_selection::on) && (m_lod_chain_entry_count > 0);
    // The CPU lanes leave the per-frame path only where the compaction
    // writes the commands (the GPU classification; doc/plans/
    // lod_gpu_selection.md section 9, decisions 5 and 6).
    if (lod.cpu_selection == Lod_cpu_selection::on_demand) {
        if (effective_classification != Cull_classification::gpu) {
            if (!m_lod_cpu_selection_refusal_logged) {
                log_draw_list->info("LOD CPU selection on_demand needs the GPU culling classification; the CPU lanes select every frame");
                m_lod_cpu_selection_refusal_logged = true;
            }
            slot.lod_settings.cpu_selection = Lod_cpu_selection::every_frame;
        } else if (!m_lod_cpu_selection_on_demand_logged) {
            log_draw_list->info("LOD CPU selection on_demand: the GPU classification selects the levels, the CPU consumers read the newest completed frame's levels");
            m_lod_cpu_selection_on_demand_logged = true;
        }
    }
    if (slot.lod_table_serial != m_lod_table_serial) {
        slot.lod_table.assign(m_lod_table_rows.begin(), m_lod_table_rows.end());
        slot.lod_table_serial = m_lod_table_serial;
    }
    m_published_lod_settings = slot.lod_settings;
    m_published_lod_active   = slot.lod_active;

    if (effective_classification == Cull_classification::gpu) {
        publish_gpu_bounds(slot);
        publish_gpu_pvs_page_table(slot);
        publish_gpu_lod_table(slot);
    }
}

void Draw_list_scene::copy_to_slot(Draw_list_slot& slot)
{
    slot.serial = m_draw_list_serial;

    // Lists are only ever appended, except by rebuild_all(), which recreates
    // them all (new identities and serials, so every one is copied below).
    // A grown slot list starts at serial 0, which no working list carries.
    slot.lists.resize(m_draw_lists.size());
    for (std::size_t i = 0, end = m_draw_lists.size(); i < end; ++i) {
        const Draw_list& source      = m_draw_lists[i];
        Draw_list&       destination = slot.lists[i];
        if (destination.serial == source.serial) {
            continue;
        }
        // The key is the list's identity: it changes only with the identity.
        if (destination.identity != source.identity) {
            destination.key      = source.key;
            destination.identity = source.identity;
        }
        // assign() reuses the capacity the slot's copy already has.
        destination.entries          .assign(source.entries.begin(),           source.entries.end());
        destination.primitive_records.assign(source.primitive_records.begin(), source.primitive_records.end());
        destination.bounds.assign(source.bounds);
        destination.pvs_columns.assign(source.pvs_columns.begin(), source.pvs_columns.end());
        destination.serial = source.serial;
        ++m_published_list_copy_count;
    }

    // The lists back to back: the GPU bounds and mask layout
    // (publish_gpu_bounds(), cull_classify.comp).
    slot.entry_offsets.resize(slot.lists.size());
    uint32_t entry_offset = 0;
    for (std::size_t i = 0, end = slot.lists.size(); i < end; ++i) {
        slot.entry_offsets[i] = entry_offset;
        entry_offset += static_cast<uint32_t>(slot.lists[i].entries.size());
    }
    slot.entry_count = entry_offset;
}

auto Draw_list_scene::get_published_slot(const uint64_t frame_index) const -> const Draw_list_slot&
{
    ERHE_VERIFY(!m_draw_list_slots.empty());
    const Draw_list_slot& slot = m_draw_list_slots[frame_index % m_draw_list_slots.size()];
    ERHE_VERIFY(slot.published && (slot.frame_index == frame_index));
    return slot;
}

auto Draw_list_scene::get_published_content_changes(const uint64_t frame_index) const -> Draw_list_content_changes
{
    const Draw_list_slot& slot = get_published_slot(frame_index);
    return Draw_list_content_changes{
        .scene_instance = m_scene_instance,
        .serial         = slot.serial,
        .base_serial    = slot.change_base_serial,
        .unbounded             = slot.changes_unbounded,
        .changed_bounds        = &slot.changed_bounds,
        .flag_changed_bounds   = &slot.flag_changed_bounds,
        .flag_changed_old_bits = slot.flag_changed_old_bits,
        .flag_changed_new_bits = slot.flag_changed_new_bits,
        .skinned_changed_bounds = &slot.skinned_changed_bounds
    };
}

auto Draw_list_scene::has_shadow_entries(const Draw_list_object& object) const -> bool
{
    for (const Draw_list_entry_location& location : object.locations) {
        if (m_draw_lists[location.draw_list_index].key.purpose == Draw_purpose::shadow) {
            return true;
        }
    }
    return false;
}

auto Draw_list_scene::has_shadow_entries(const Draw_list_object& object, const Shadow_caster_class caster_class) const -> bool
{
    for (const Draw_list_entry_location& location : object.locations) {
        const Draw_list_key& key = m_draw_lists[location.draw_list_index].key;
        if ((key.purpose == Draw_purpose::shadow) && (key.caster_class == caster_class)) {
            return true;
        }
    }
    return false;
}

void Draw_list_scene::record_changed_object_bounds(const Draw_list_object& object)
{
    // A skinned object's entries carry no bounds: what its shadow entries
    // drew is bounded by the pose they were last published with; never
    // published, they drew nothing.
    if (object.mobility == Draw_mobility::skinned) {
        if (object.has_published_pose) {
            record_skinned_changed_bounds(object.published_pose_aabb);
        }
        return;
    }
    // Entries whose bounds were never written carry the no-bounds sentinel.
    record_changed_bounds(object.has_world_aabb ? object.world_aabb : erhe::math::Aabb{});
}

void Draw_list_scene::record_skinned_changed_bounds(const erhe::math::Aabb& aabb)
{
    if (!reserve_changed_box()) {
        return;
    }
    const std::size_t count = m_skinned_changed_bounds.extent_x.size();
    m_skinned_changed_bounds.resize(count + 1);
    m_skinned_changed_bounds.set(count, aabb);
}

namespace {

// The world bounds of a skinned mesh posed by poses (its skin's joints in
// order): per primitive, each joint's bind-space box of the vertices it
// influences, posed by the joint's world_from_bind. A skinned vertex is a
// convex combination of its joints' posed positions, each inside its
// joint's posed box, so it lies inside the union's AABB (the primitive
// builder normalizes the weights, erhe::primitive::normalize_joint_weights()).
// Invalid (the no-bounds sentinel: every view) when a primitive has no joint
// boxes (built without joint attributes, or through the triangle-soup path)
// or a box names a joint the skin does not have.
[[nodiscard]] auto get_posed_aabb(const erhe::scene::Mesh& mesh, const std::span<const Joint_pose> poses) -> erhe::math::Aabb
{
    erhe::math::Aabb aabb;
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh.get_primitives()) {
        const erhe::primitive::Primitive* primitive = mesh_primitive.primitive.get();
        if ((primitive == nullptr) || !primitive->render_shape) {
            return erhe::math::Aabb{};
        }
        const std::vector<erhe::math::Aabb>& joint_boxes = primitive->render_shape->get_renderable_mesh().joint_bounding_boxes;
        bool primitive_bounded = false;
        for (std::size_t i = 0, end = joint_boxes.size(); i < end; ++i) {
            if (!joint_boxes[i].is_valid_3d()) {
                continue; // the joint influences no vertex of the primitive
            }
            if (i >= poses.size()) {
                return erhe::math::Aabb{}; // a joint index past the skin's joints
            }
            aabb.include(joint_boxes[i].transformed_by(poses[i].world_from_bind));
            primitive_bounded = true;
        }
        if (!primitive_bounded) {
            return erhe::math::Aabb{};
        }
    }
    return aabb;
}

[[nodiscard]] auto same_pose(const std::vector<glm::mat4>& published, const std::span<const Joint_pose> poses) -> bool
{
    if (published.size() != poses.size()) {
        return false;
    }
    for (std::size_t i = 0, end = poses.size(); i < end; ++i) {
        if (std::memcmp(&published[i], &poses[i].world_from_bind, sizeof(glm::mat4)) != 0) {
            return false;
        }
    }
    return true;
}

} // anonymous namespace

auto Draw_list_scene::record_skinned_pose_changes(const std::span<const Joint_pose> joint_poses) -> bool
{
    ERHE_PROFILE_FUNCTION();

    // The poses are what the frame's shadow passes draw the skinned objects
    // with, and they are a function of the joints' world transforms and of
    // the skin's own data. Joint node transforms carry a change serial
    // (Node_transforms::world_from_node_serial), but edits of a skin's joint
    // list and inverse bind matrices have no change notification, so a
    // compare against the last published copy is the change detection
    // (the AGENTS.md exception for state without a notification). It is
    // O(joints of shadow-casting skins) memcmp per frame with no allocation,
    // next to the capture that already visits every joint each frame.
    bool changed = false;
    for (const uint32_t object_index : m_skinned_object_indices) {
        Draw_list_object& object = m_objects[object_index];
        if (!has_shadow_entries(object)) {
            continue;
        }
        const erhe::scene::Mesh* mesh = object.info.mesh.get();
        // A registered object has its mesh, and its mobility is skinned
        // exactly when the mesh had a skin at registration; skins are set
        // before a mesh is registered (imports, rigid skin creation).
        ERHE_VERIFY((mesh != nullptr) && mesh->skin);
        const erhe::scene::Skin& skin  = *mesh->skin;
        const std::size_t        first = skin.skin_data.joint_buffer_index;
        const std::size_t        count = skin.skin_data.joints.size();
        if ((first + count) > joint_poses.size()) {
            // No poses of this frame for the object (its skin is not among
            // the skins the frame captured): nothing bounds what its entries
            // draw, so every frame forgets every pass.
            if (!m_skinned_pose_missing_logged) {
                log_draw_list->warn(
                    "Draw_list_scene: skinned mesh '{}' has no captured joint poses this frame (skin '{}' not in the captured skins); the shadow map cache forgets every pass while it lasts",
                    mesh->get_name(),
                    skin.get_name()
                );
                m_skinned_pose_missing_logged = true;
            }
            record_changed_object_bounds(object);
            record_skinned_changed_bounds(erhe::math::Aabb{});
            object.has_published_pose = false;
            changed = true;
            continue;
        }
        const std::span<const Joint_pose> poses = joint_poses.subspan(first, count);
        if (object.has_published_pose && same_pose(object.published_pose, poses)) {
            continue;
        }
        record_changed_object_bounds(object); // the old pose, when published
        object.published_pose.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            object.published_pose[i] = poses[i].world_from_bind;
        }
        object.published_pose_aabb = get_posed_aabb(*mesh, poses);
        object.has_published_pose  = true;
        record_skinned_changed_bounds(object.published_pose_aabb);
        changed = true;
    }
    return changed;
}

auto Draw_list_scene::reserve_changed_box() -> bool
{
    // A bounded list: past this many boxes between two publishes (a scene
    // load, a large selection edit) the change names no boxes.
    constexpr std::size_t max_changed_boxes = 1024;
    if (m_changes_unbounded) {
        return false;
    }
    if ((m_changed_bounds.extent_x.size() + m_flag_changed_bounds.extent_x.size() + m_skinned_changed_bounds.extent_x.size()) >= max_changed_boxes) {
        m_changes_unbounded = true;
        m_changed_bounds.resize(0);
        m_flag_changed_bounds.resize(0);
        m_skinned_changed_bounds.resize(0);
        m_flag_changed_old_bits.clear();
        m_flag_changed_new_bits.clear();
        return false;
    }
    return true;
}

void Draw_list_scene::record_changed_bounds(const erhe::math::Aabb& aabb)
{
    if (!reserve_changed_box()) {
        return;
    }
    const std::size_t count = m_changed_bounds.extent_x.size();
    m_changed_bounds.resize(count + 1);
    m_changed_bounds.set(count, aabb);
}

void Draw_list_scene::record_flags_change(const Draw_list_object& object, const uint64_t old_flag_bits, const uint64_t new_flag_bits)
{
    if (!reserve_changed_box()) {
        return;
    }
    const std::size_t count = m_flag_changed_bounds.extent_x.size();
    m_flag_changed_bounds.resize(count + 1);
    m_flag_changed_bounds.set(count, object.has_world_aabb ? object.world_aabb : erhe::math::Aabb{});
    m_flag_changed_old_bits.push_back(old_flag_bits);
    m_flag_changed_new_bits.push_back(new_flag_bits);
}


auto Draw_list_scene::get_published_draw_lists(const uint64_t frame_index) const -> const std::vector<Draw_list>&
{
    // The prepare phase of this frame published the slot (and the prepare
    // phase of no later frame has reused it yet).
    return get_published_slot(frame_index).lists;
}

// --- Resolution (render phase) --------------------------------------------------

auto Draw_list_scene::get_resolutions(const std::size_t draw_list_index, const Draw_list& draw_list) -> Draw_list_resolutions&
{
    // Grows with the list count (lists are appended in the prepare phase);
    // capacity is kept, so a steady state allocates nothing.
    if (m_resolutions.size() <= draw_list_index) {
        m_resolutions.resize(draw_list_index + 1);
    }
    Draw_list_resolutions& resolutions = m_resolutions[draw_list_index];
    if (resolutions.identity != draw_list.identity) {
        resolutions.identity      = draw_list.identity;
        release_resolutions(resolutions);
        resolutions.color_failed  = false;
        resolutions.shadow_failed = false;
        resolutions.pvs_failed    = false;
        resolutions.failed_pipelines.clear();
    }
    return resolutions;
}

void Draw_list_scene::release_resolution(Shader_variant_resolution& resolution)
{
    if (resolution.variant != nullptr) {
        note_resolutions_changed();
    }
    m_shader_variant_cache.release(resolution.variant);
    resolution = Shader_variant_resolution{};
}

void Draw_list_scene::release_color(Draw_list_resolutions& resolutions)
{
    if (!resolutions.color.empty()) {
        note_resolutions_changed();
    }
    for (Draw_list_color_resolution& color : resolutions.color) {
        m_shader_variant_cache.release(color.resolution.variant);
    }
    resolutions.color.clear();
}

void Draw_list_scene::release_resolutions(Draw_list_resolutions& resolutions)
{
    release_color(resolutions);
    for (Shader_variant_resolution& resolution : resolutions.shadow) {
        release_resolution(resolution);
    }
    for (Shader_variant_resolution& resolution : resolutions.pvs) {
        release_resolution(resolution);
    }
}

void Draw_list_scene::note_drawn(const Shader_variant_resolution& resolution, const uint64_t frame_index)
{
    if (resolution.stand_in) {
        m_shader_variant_cache.note_drawn(resolution.variant, frame_index);
    }
}

auto Draw_list_scene::get_resolution_counts() const -> Draw_list_resolution_counts
{
    Draw_list_resolution_counts counts{};
    const auto count = [&counts](const Shader_variant_resolution& resolution) {
        if (resolution.variant != nullptr) {
            ++counts.held;
            if (resolution.stand_in) {
                ++counts.stand_in;
            }
        }
    };
    for (const Draw_list_resolutions& resolutions : m_resolutions) {
        for (const Draw_list_color_resolution& color : resolutions.color) {
            count(color.resolution);
        }
        for (const Shader_variant_resolution& resolution : resolutions.shadow) {
            count(resolution);
        }
        for (const Shader_variant_resolution& resolution : resolutions.pvs) {
            count(resolution);
        }
    }
    return counts;
}

void Draw_list_scene::on_variants_changed(const std::span<const Shader_variant_change> changes)
{
    if (m_resolutions.empty()) {
        return;
    }
    m_variant_changes.clear();
    for (const Shader_variant_change& change : changes) {
        m_variant_changes.push_back(&change);
    }
    const auto by_variant = [](const Shader_variant_change* const lhs, const Shader_variant_change* const rhs) -> bool {
        return std::less<const Shader_variant*>{}(lhs->variant, rhs->variant);
    };
    std::sort(m_variant_changes.begin(), m_variant_changes.end(), by_variant);
    const auto find_change = [this](const Shader_variant* const variant) -> const Shader_variant_change* {
        if (variant == nullptr) {
            return nullptr;
        }
        const std::vector<const Shader_variant_change*>::const_iterator it = std::lower_bound(
            m_variant_changes.begin(),
            m_variant_changes.end(),
            variant,
            [](const Shader_variant_change* const change, const Shader_variant* const value) -> bool {
                return std::less<const Shader_variant*>{}(change->variant, value);
            }
        );
        return ((it != m_variant_changes.end()) && ((*it)->variant == variant)) ? *it : nullptr;
    };
    // Re-resolves the changed keys alone: a switch replaces the stages, a drop empties the slot for the next draw.
    const auto apply = [this, &find_change](Shader_variant_resolution& resolution) {
        const Shader_variant_change* const change = find_change(resolution.variant);
        if (change == nullptr) {
            return;
        }
        if (change->kind == Shader_variant_change_kind::dropped) {
            release_resolution(resolution);
            return;
        }
        resolution.stages   = change->stages;
        resolution.stand_in = change->stand_in;
        note_resolutions_changed();
    };
    for (Draw_list_resolutions& resolutions : m_resolutions) {
        // A dropped color resolution leaves the vector: one without a variant reads as a cached failure.
        std::vector<Draw_list_color_resolution>& colors = resolutions.color;
        for (std::size_t i = 0; i < colors.size();) {
            Shader_variant_resolution& resolution = colors[i].resolution;
            const bool held = (resolution.variant != nullptr);
            apply(resolution);
            if (held && (resolution.variant == nullptr)) {
                colors[i] = colors.back();
                colors.pop_back();
            } else {
                ++i;
            }
        }
        for (Shader_variant_resolution& resolution : resolutions.shadow) {
            apply(resolution);
        }
        for (Shader_variant_resolution& resolution : resolutions.pvs) {
            apply(resolution);
        }
    }
}

auto Draw_list_scene::get_color_environment_change_count() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_resolution_counters_mutex};
    return m_color_environment_change_count;
}

auto Draw_list_scene::get_lazy_resolution_count() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_resolution_counters_mutex};
    return m_lazy_resolution_count;
}

void Draw_list_scene::count_lazy_resolution()
{
    const std::lock_guard<std::mutex> lock{m_resolution_counters_mutex};
    ++m_lazy_resolution_count;
}

void Draw_list_scene::set_color_environment(const Color_pass_environment& environment)
{
    // Compared by key: the resolutions depend on the key only, and in
    // clustered mode the per type light counts never reach it, so a light
    // edit that keeps the key keeps every cached resolution.
    const Shader_key environment_key = make_environment_key(environment);
    if (m_color_environment_set && (m_color_environment_key == environment_key)) {
        return;
    }
    m_color_environment_key = environment_key;
    m_color_environment_set = true;
    {
        const std::lock_guard<std::mutex> lock{m_resolution_counters_mutex};
        ++m_color_environment_change_count;
    }
    // R18/R21: only cached resolutions change - never list contents.
    for (Draw_list_resolutions& resolutions : m_resolutions) {
        release_color(resolutions);
        resolutions.color_failed = false;
    }
}

namespace {

// Whether the shader variant of key reads the pass-dependent fields of its
// primitive record (color and size, Primitive_buffer's per-pass patch):
// standard.vert under ERHE_VARIANT_POINTS and under ERHE_SOLID_WIREFRAME,
// standard.frag under ERHE_VARIANT_ID_RENDER (the shader debug variants
// read only per-primitive fields: skinning_factor, base_joint_index).
// No draw-list pass may (doc/erhe/draw_list_renderer.md "Record upload"):
// the draw-list path takes polygon fill passes only, and every pass of a
// frame over a list shares one record patch.
[[nodiscard]] auto reads_record_pass_fields(const Shader_key& key) -> bool
{
    return
        key.get(Shader_bool::VARIANT_POINTS)   ||
        key.get(Shader_bool::SOLID_WIREFRAME)  ||
        key.get(Shader_bool::VARIANT_ID_RENDER);
}

} // anonymous namespace

auto Draw_list_scene::resolve_color_stages(
    Draw_list_resolutions& resolutions,
    const Draw_list&       draw_list,
    const uint16_t         multiview_count,
    const Overdraw_count    overdraw,
    const Shader_debug      shader_debug,
    const Color_sub_variant sub_variant
) -> Shader_variant_resolution
{
    // A cost counting variant is current while the overdraw weights are (doc/plans/shader_cost.md B2).
    const uint64_t weight_serial = (overdraw == Overdraw_count::cost) ? m_shader_variant_cache.get_overdraw_weight_serial() : 0;
    Draw_list_color_resolution* stale = nullptr;
    for (Draw_list_color_resolution& resolution : resolutions.color) {
        if (
            (resolution.multiview_count == multiview_count) &&
            (resolution.overdraw        == overdraw) &&
            (resolution.shader_debug    == shader_debug) &&
            (resolution.sub_variant     == sub_variant)
        ) {
            if (resolution.weight_serial == weight_serial) {
                return resolution.resolution;
            }
            stale = &resolution;
        }
    }
    if (!m_color_environment_set) {
        return {}; // nothing to resolve against yet (before the first color draw)
    }

    // Combine (plan section 0.2): primitive-derived key from registration OR
    // environment bool bits (USE_DDGI, LIGHT_SHADING_CLUSTERED, USE_LIGHTMAP), environment int axes overwrite (the
    // primitive key never sets those axes when SHADER_DEBUG == 0), multiview
    // axis per view configuration, blending mode from the primitive key.
    Shader_key       key = draw_list.key.primitive_key;
    const Shader_key& env = m_color_environment_key;
    key.bool_mask |= env.bool_mask;
    for (std::size_t i = 0, end = key.int_values.size(); i < end; ++i) {
        if (env.int_values[i] != 0u) {
            key.int_values[i] = env.int_values[i];
        }
    }
    const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(draw_list.key.buffer_set.vertex_input_key);
    // The view's shader debug mode, with the varyings it shows, as
    // Shader_key::derive() applies an environment's mode on the bucket path;
    // before the two axes below, which follow the key's final bits.
    key.set(Shader_int::SHADER_DEBUG, static_cast<uint32_t>(shader_debug));
    if (shader_debug != Shader_debug::none) {
        apply_shader_debug_varyings(key, &vertex_input.vertex_format);
    }
    // The depth-only sub-variant: the bit the bucket path forces with
    // shader_key_boolean_mask_force_enable, set before the two axes below as
    // there (bucket_primitives()). No material sets it, so the material's
    // blending mode stays in the key and an alpha-tested list keeps its
    // discard (erhe_standard_variant.glsl). No shader debug mode and no
    // overdraw counting reach it (the bucket path drops overdraw for it too).
    if (sub_variant == Color_sub_variant::depth_only) {
        ERHE_VERIFY(shader_debug == Shader_debug::none);
        ERHE_VERIFY(overdraw == Overdraw_count::off);
        key.set(Shader_bool::VARIANT_DEPTH_ONLY, true);
    }
    // The specular anti-aliasing axis reaches only the keys whose shader
    // calls anisotropic_brdf().
    set_specular_anti_aliasing_axis(key, get_specular_anti_aliasing(env));
    // The fp16 paths reach only the lit color variants.
    set_fp16_paths_axis(key, get_fp16_paths(env));
    key.set(Shader_int::SHADER_MULTIVIEW_COUNT, static_cast<uint32_t>(multiview_count));
    key.set(Shader_int::OVERDRAW, static_cast<uint32_t>(overdraw));
    // The color passes share the frame's records of the list (Record
    // upload): exact only while the variant reads no pass-dependent field.
    ERHE_VERIFY(!reads_record_pass_fields(key));

    const Shader_variant_resolution variant_resolution = m_shader_variant_cache.acquire(key, &vertex_input.vertex_format);
    if ((variant_resolution.variant == nullptr) && m_shader_variant_cache.is_collecting()) {
        return {}; // a collected miss: the walk after the collect pass resolves it
    }
    if (variant_resolution.stages == nullptr) {
        if (!resolutions.color_failed) {
            log_draw_list->warn("No color shader variant for draw list: {}", draw_list.key.describe());
            resolutions.color_failed = true;
        }
    }
    const Draw_list_color_resolution resolution{.multiview_count = multiview_count, .overdraw = overdraw, .shader_debug = shader_debug, .sub_variant = sub_variant, .weight_serial = weight_serial, .resolution = variant_resolution};
    note_resolutions_changed();
    if (stale != nullptr) {
        m_shader_variant_cache.release(stale->resolution.variant);
        *stale = resolution;
    } else {
        resolutions.color.push_back(resolution);
    }
    return variant_resolution;
}

void Draw_list_scene::resolve_color_list(Draw_list_resolutions& resolutions, const Draw_list& draw_list)
{
    for (const uint32_t view_count : m_multiview_view_counts) {
        static_cast<void>(resolve_color_stages(resolutions, draw_list, static_cast<uint16_t>(view_count), Overdraw_count::off, Shader_debug::none, Color_sub_variant::standard));
    }
}

auto Draw_list_scene::resolve_shadow_stages(
    Draw_list_resolutions&   resolutions,
    const Draw_list&         draw_list,
    const Shadow_sub_variant sub_variant
) -> Shader_variant_resolution
{
    const std::size_t slot = static_cast<std::size_t>(sub_variant);
    ERHE_VERIFY(slot < resolutions.shadow.size());
    if (resolutions.shadow[slot].variant != nullptr) {
        return resolutions.shadow[slot];
    }
    // Shadow key: USE_SKINNING (from registration) plus the sub-variant's forced
    // bits, empty environment - as Shadow_renderer::draw_shadow_casters builds it.
    ERHE_VERIFY(draw_list.key.caster_class == get_shadow_caster_class(sub_variant));
    Shader_key key = draw_list.key.primitive_key;
    switch (sub_variant) {
        case Shadow_sub_variant::depth_only: {
            key.set(Shader_bool::VARIANT_DEPTH_ONLY, true);
            break;
        }
        case Shadow_sub_variant::depth_only_distance: {
            key.set(Shader_bool::VARIANT_DEPTH_ONLY,      true);
            key.set(Shader_bool::VARIANT_SHADOW_DISTANCE, true);
            break;
        }
        case Shadow_sub_variant::cube: {
            key.set(Shader_bool::VARIANT_SHADOW_CUBE, true);
            break;
        }
        case Shadow_sub_variant::tint_depth: {
            key.set(Shader_bool::VARIANT_SHADOW_TINT, true);
            break;
        }
        case Shadow_sub_variant::tint_distance: {
            key.set(Shader_bool::VARIANT_SHADOW_TINT,     true);
            key.set(Shader_bool::VARIANT_SHADOW_DISTANCE, true);
            break;
        }
        case Shadow_sub_variant::tint_cube: {
            key.set(Shader_bool::VARIANT_SHADOW_TINT, true);
            key.set(Shader_bool::VARIANT_SHADOW_CUBE, true);
            break;
        }
        default: {
            ERHE_FATAL("bad Shadow_sub_variant");
        }
    }
    // The shadow passes share the frame's records of the list (Record
    // upload): exact only while the variant reads no pass-dependent field.
    ERHE_VERIFY(!reads_record_pass_fields(key));
    const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(draw_list.key.buffer_set.vertex_input_key);
    const Shader_variant_resolution resolution = m_shader_variant_cache.acquire(key, &vertex_input.vertex_format);
    if ((resolution.variant == nullptr) && m_shader_variant_cache.is_collecting()) {
        return {}; // a collected miss: the walk after the collect pass resolves it
    }
    if (resolution.stages == nullptr) {
        if (!resolutions.shadow_failed) {
            log_draw_list->warn("No shadow shader variant ({}) for draw list: {}", c_str(sub_variant), draw_list.key.describe());
            resolutions.shadow_failed = true;
        }
    }
    // Held while it has an entry: a failed generic shader stays resolved until its specialized variant publishes.
    if (resolution.variant != nullptr) {
        count_lazy_resolution();
        note_resolutions_changed();
        resolutions.shadow[slot] = resolution;
    }
    return resolution;
}

auto Draw_list_scene::resolve_pvs_stages(
    Draw_list_resolutions& resolutions,
    const Draw_list&       draw_list,
    const Pvs_sub_variant  sub_variant
) -> Shader_variant_resolution
{
    const std::size_t slot = static_cast<std::size_t>(sub_variant);
    ERHE_VERIFY(slot < resolutions.pvs.size());
    if (resolutions.pvs[slot].variant != nullptr) {
        return resolutions.pvs[slot];
    }
    // PVS key: the color list's primitive key (its material axes: the
    // alpha-tested materials' discard needs them) plus the sub-variant's
    // forced bit, empty environment (no lights, no debug view), as the
    // shadow keys.
    Shader_key key = draw_list.key.primitive_key;
    switch (sub_variant) {
        case Pvs_sub_variant::depth: {
            key.set(Shader_bool::VARIANT_PVS_DEPTH, true);
            break;
        }
        case Pvs_sub_variant::id: {
            key.set(Shader_bool::VARIANT_PVS_ID, true);
            break;
        }
        default: {
            ERHE_FATAL("bad Pvs_sub_variant");
        }
    }
    const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(draw_list.key.buffer_set.vertex_input_key);
    const Shader_variant_resolution resolution = m_shader_variant_cache.acquire(key, &vertex_input.vertex_format);
    if (resolution.stages == nullptr) {
        if (!resolutions.pvs_failed) {
            log_draw_list->warn("No PVS shader variant ({}) for draw list: {}", c_str(sub_variant), draw_list.key.describe());
            resolutions.pvs_failed = true;
        }
    }
    if (resolution.variant != nullptr) {
        count_lazy_resolution();
        resolutions.pvs[slot] = resolution;
    }
    return resolution;
}

// --- Drawing -------------------------------------------------------------------

auto Draw_list_scene::is_layer_selected(const std::span<const erhe::scene::Layer_id> layers, const erhe::scene::Layer_id layer_id) -> bool
{
    if (layers.empty()) {
        return true;
    }
    for (const erhe::scene::Layer_id selected : layers) {
        if (selected == layer_id) {
            return true;
        }
    }
    return false;
}

void Draw_list_scene::draw_list_gpu_chunks(
    const Draw_list&                        draw_list,
    erhe::graphics::Render_command_encoder& render_encoder,
    erhe::graphics::Render_pipeline&        render_pipeline,
    Primitive_buffer&                       primitive_buffer,
    const std::size_t                       draw_list_index,
    const uint32_t                          first_gpu_job,
    const Gpu_pass_draws&                   pass_draws,
    const uint64_t                          frame_index,
    Draw_statistics&                        statistics
)
{
    // Every chunk draws its job's commands with the GPU-written count (a
    // zero count draws nothing): no per-entry work on the CPU. The pass's
    // entry and culled counts come from the count readback
    // (get_retired_gpu_shadow_counts(), get_retired_gpu_color_counts()).
    const std::size_t max_per_chunk = get_records_per_chunk(primitive_buffer);
    const std::size_t entry_count   = draw_list.entries.size();
    // The jobs were prepared as triangle draws (shadow casters, polygon
    // fill color passes).
    ERHE_VERIFY(render_pipeline.get_create_info().base.input_assembly.primitive_topology == erhe::graphics::Primitive_type::triangle);
    // The pass's set covers the list's jobs; job j of the frame is job
    // j - first_job of the set.
    ERHE_VERIFY((pass_draws.set != nullptr) && (pass_draws.set->draws != nullptr));
    statistics.gpu_generated = true;

    // The prepared draw binds the job's index buffer and the command buffer
    // itself.
    render_encoder.set_render_pipeline(render_pipeline);
    for (std::size_t stream_index = 0, stream_end = draw_list.key.buffer_set.vertex_buffers.size(); stream_index < stream_end; ++stream_index) {
        erhe::graphics::Buffer* vertex_buffer = m_mesh_memory.get_vertex_buffer(draw_list.key.buffer_set.vertex_buffers[stream_index]);
        render_encoder.set_vertex_buffer(vertex_buffer, 0, static_cast<uint32_t>(stream_index));
    }

    for (std::size_t begin = 0, chunk = 0; begin < entry_count; begin += max_per_chunk, ++chunk) {
        const std::size_t end       = std::min(entry_count, begin + max_per_chunk);
        const std::size_t job_index = static_cast<std::size_t>(first_gpu_job) + chunk;
        ERHE_VERIFY(job_index < m_gpu_jobs.size());
        const Gpu_cull_job& job = m_gpu_jobs[job_index];
        ERHE_VERIFY(job.entry_count == (end - begin));
        const erhe::graphics::Ring_buffer_range& shared_range = shared_records(draw_list, draw_list_index, begin, end, max_per_chunk, primitive_buffer, frame_index);
        primitive_buffer.bind(render_encoder, shared_range);
        ERHE_VERIFY((job_index >= pass_draws.first_job) && (job_index < (pass_draws.first_job + pass_draws.job_count)));
        render_encoder.multi_draw_indexed_primitives_indirect_count(*pass_draws.set, static_cast<uint32_t>(job_index - pass_draws.first_job));
        statistics.draw_call_count += 1;
    }
    statistics.draw_list_count += 1;
}

auto Draw_list_scene::get_records_per_chunk(const Primitive_buffer& primitive_buffer) -> std::size_t
{
    return std::max<std::size_t>(std::size_t{1}, primitive_buffer.get_max_primitive_count());
}

auto Draw_list_scene::has_view_entries(
    const Draw_list&         draw_list,
    const std::size_t        draw_list_index,
    const Cull_view          cull_view,
    const erhe::Item_filter& filter
) const -> bool
{
    ERHE_VERIFY(cull_view != Cull_view::none);
    const std::size_t entry_count = draw_list.entries.size();
    const std::size_t view_index  = static_cast<std::size_t>(cull_view);
    ERHE_VERIFY(draw_list_index < m_cull_masks.size());
    const std::vector<uint64_t>& masks = m_cull_masks[draw_list_index];
    ERHE_VERIFY(masks.size() >= (((view_index / 64) + 1) * entry_count));
    const uint64_t* const view_masks = masks.data() + ((view_index / 64) * entry_count);
    const uint64_t        view_bit   = uint64_t{1} << (view_index % 64);
    for (std::size_t i = 0; i < entry_count; ++i) {
        if (((view_masks[i] & view_bit) != 0) && filter(draw_list.entries[i].flag_bits)) {
            return true;
        }
    }
    return false;
}

void Draw_list_scene::draw_list_chunks(
    const Draw_list&                         draw_list,
    erhe::graphics::Render_command_encoder&  render_encoder,
    erhe::graphics::Render_pipeline&         render_pipeline,
    Primitive_buffer&                        primitive_buffer,
    Draw_indirect_buffer&                    draw_indirect_buffer,
    const Primitive_interface_settings&      primitive_settings,
    const erhe::Item_filter&                 filter,
    const std::size_t                        draw_list_index,
    const Cull_view                          cull_view,
    const Draw_record_layout                 record_layout,
    const Draw_command_source                command_source,
    const Command_selection_id               command_selection,
    const uint64_t                           frame_index,
    Draw_statistics&                         statistics
)
{
    // P3a: chunk entries so no multi-draw exceeds the primitive block capacity
    // (ERHE_PRIMITIVE_INDEX indexes the primitives[] array of one chunk).
    const std::size_t max_per_chunk = get_records_per_chunk(primitive_buffer);
    const std::size_t entry_count   = draw_list.entries.size();
    bool list_drew = false;

    // GPU-generated commands (doc/plans/culling.md phase 6): the list's jobs
    // for this pass's view (shadow) or selection (color), one per chunk, cut
    // with the same chunk size.
    if (command_source == Draw_command_source::gpu_generated) {
        ERHE_VERIFY(record_layout == Draw_record_layout::chunk_entries);
        ERHE_VERIFY(cull_view != Cull_view::none);
        ERHE_VERIFY((m_gpu_command_buffer != nullptr) && (m_gpu_count_buffer != nullptr));
        ERHE_VERIFY(draw_list_index < m_gpu_job_list_count);
        uint32_t       first_gpu_job = c_no_gpu_job;
        Gpu_pass_draws pass_draws{};
        if (command_selection == Command_selection_id::none) {
            // The jobs were cut with the chunk size of this same buffer.
            ERHE_VERIFY(&primitive_buffer == m_shadow_selection_primitive_buffer);
            const std::size_t lookup_index = (static_cast<std::size_t>(cull_view) * m_gpu_job_list_count) + draw_list_index;
            ERHE_VERIFY(lookup_index < m_gpu_shadow_job_lookup.size());
            first_gpu_job = m_gpu_shadow_job_lookup[lookup_index];
            // The pass prepared its view's jobs (prepare_gpu_shadow_pass()).
            ERHE_VERIFY(m_gpu_pass_cull_view == cull_view);
            pass_draws = Gpu_pass_draws{.set = &m_gpu_indirect_count_draw_set, .first_job = m_gpu_pass_jobs.first_job, .job_count = m_gpu_pass_jobs.job_count};
        } else {
            const std::size_t selection_index = static_cast<std::size_t>(command_selection);
            ERHE_VERIFY(selection_index < m_color_selections.size());
            ERHE_VERIFY(&primitive_buffer == m_color_selections[selection_index].primitive_buffer);
            const std::size_t lookup_index = (selection_index * m_gpu_job_list_count) + draw_list_index;
            ERHE_VERIFY(lookup_index < m_gpu_color_job_lookup.size());
            first_gpu_job = m_gpu_color_job_lookup[lookup_index];
            pass_draws = Gpu_pass_draws{.set = &m_gpu_color_indirect_count_draw_set, .first_job = m_gpu_color_jobs.first_job, .job_count = m_gpu_color_jobs.job_count};
        }
        // Every list the selection's purpose, blending and layers select
        // has jobs for its view.
        ERHE_VERIFY(first_gpu_job != c_no_gpu_job);
        draw_list_gpu_chunks(draw_list, render_encoder, render_pipeline, primitive_buffer, draw_list_index, first_gpu_job, pass_draws, frame_index, statistics);
        return;
    }

    // One pass decision per entry, shared by the record and the command
    // writer so the records the commands name are the passing entries' (the
    // packed layout writes only those): the filter on the mirrored
    // flag bits, then the pass's culling view bit of the entry's mask, which
    // classify_cull_views() wrote (skinned entries and entries without
    // bounds have the bit of every view of their purpose set).
    const uint64_t* view_masks = nullptr;
    uint64_t        view_bit   = 0;
    if (cull_view != Cull_view::none) {
        const std::size_t view_index = static_cast<std::size_t>(cull_view);
        ERHE_VERIFY(draw_list_index < m_cull_masks.size());
        const std::vector<uint64_t>& masks = m_cull_masks[draw_list_index];
        ERHE_VERIFY(masks.size() >= (((view_index / 64) + 1) * entry_count));
        view_masks = masks.data() + ((view_index / 64) * entry_count);
        view_bit   = uint64_t{1} << (view_index % 64);
    }
    // The levels of detail the classification selected for the view's LOD
    // column (doc/plans/lod_gpu_selection.md section 3); a view without a
    // column draws every entry's own range (the template).
    Draw_list_lod_levels        lod_levels{};
    const Draw_list_lod_levels* lod_levels_used = nullptr;
    const uint32_t              lod_column      = get_cull_view_lod_column(frame_index, cull_view);
    if ((lod_column != lod_column_none) && m_lod_levels_retired) {
        // An on_demand frame without CPU lanes: the newest completed
        // frame's GPU levels in its column with the view's lod_key (none:
        // the template range), the GPU region's layout.
        const Draw_list_slot& slot           = get_published_slot(frame_index);
        const uint32_t        retired_column = find_retired_lod_column(slot, get_lod_level_slot(frame_index).column_keys[lod_column]);
        if (retired_column != lod_column_none) {
            ERHE_VERIFY(draw_list_index < slot.entry_offsets.size());
            const std::size_t first_word = ((retired_column / 8) * static_cast<std::size_t>(m_lod_retired_levels.entry_count)) + slot.entry_offsets[draw_list_index];
            ERHE_VERIFY((first_word + entry_count) <= m_lod_retired_levels.words.size());
            lod_levels = Draw_list_lod_levels{
                .level_words  = std::span<const uint32_t>{m_lod_retired_levels.words.data() + first_word, entry_count},
                .nibble_shift = 4u * (retired_column % 8),
                .lod_table    = slot.lod_table
            };
            lod_levels_used = &lod_levels;
        }
    } else if (lod_column != lod_column_none) {
        const Lod_level_slot& level_slot = get_lod_level_slot(frame_index);
        ERHE_VERIFY(draw_list_index < level_slot.lists.size());
        const std::vector<uint32_t>& words      = level_slot.lists[draw_list_index];
        const std::size_t            first_word = (lod_column / 8) * entry_count;
        ERHE_VERIFY((first_word + entry_count) <= words.size());
        lod_levels = Draw_list_lod_levels{
            .level_words  = std::span<const uint32_t>{words.data() + first_word, entry_count},
            .nibble_shift = 4u * (lod_column % 8),
            .lod_table    = get_published_slot(frame_index).lod_table
        };
        lod_levels_used = &lod_levels;
    }

    m_entry_passes.resize(entry_count);
    for (std::size_t i = 0; i < entry_count; ++i) {
        const Draw_list_entry& entry = draw_list.entries[i];
        bool passes = filter(entry.flag_bits);
        if (passes && (view_masks != nullptr) && ((view_masks[i] & view_bit) == 0)) {
            passes = false;
            ++statistics.culled_count;
        }
        m_entry_passes[i] = passes ? 1 : 0;
    }
    const std::span<const std::uint8_t> entry_passes{m_entry_passes};

    erhe::graphics::Buffer* index_buffer = m_mesh_memory.get_index_buffer(draw_list.key.buffer_set.index_buffer);
    const erhe::dataformat::Format index_format = m_mesh_memory.get_index_format(draw_list.key.buffer_set.index_buffer);
    bool buffers_bound = false;
    // The list's pipeline, index and vertex buffers, once, at its first draw.
    const auto bind_list_buffers = [&]() {
        if (buffers_bound) {
            return;
        }
        render_encoder.set_render_pipeline(render_pipeline);
        render_encoder.set_index_buffer(index_buffer);
        for (std::size_t stream_index = 0, stream_end = draw_list.key.buffer_set.vertex_buffers.size(); stream_index < stream_end; ++stream_index) {
            erhe::graphics::Buffer* vertex_buffer = m_mesh_memory.get_vertex_buffer(draw_list.key.buffer_set.vertex_buffers[stream_index]);
            render_encoder.set_vertex_buffer(vertex_buffer, 0, static_cast<uint32_t>(stream_index));
        }
        buffers_bound = true;
    };

    for (std::size_t begin = 0; begin < entry_count; begin += max_per_chunk) {
        const std::size_t end = std::min(entry_count, begin + max_per_chunk);

        // Skip chunks with no passing entries without acquiring ring buffer
        // space (e.g. the "selected" passes when nothing is selected).
        bool any_passing = false;
        for (std::size_t i = begin; i < end; ++i) {
            if (entry_passes[i] != 0) {
                any_passing = true;
                break;
            }
        }
        if (!any_passing) {
            continue;
        }


        // Packed: this pass's own records, one per passing entry, released
        // after the draw. Chunk entries: the chunk's shared records, which
        // stay acquired until the frame's release_frame_records().
        erhe::graphics::Ring_buffer_range        pass_primitive_range{};
        const erhe::graphics::Ring_buffer_range* primitive_range = &pass_primitive_range;
        std::size_t                              primitive_count = 0;
        if (record_layout == Draw_record_layout::packed) {
            pass_primitive_range = primitive_buffer.update(draw_list, begin, end, entry_passes, primitive_settings, primitive_count);
            if (primitive_count == 0) {
                pass_primitive_range.release();
                continue;
            }
        } else {
            primitive_range = &shared_records(draw_list, draw_list_index, begin, end, max_per_chunk, primitive_buffer, frame_index);
        }
        Draw_indirect_buffer_range draw_indirect_range = draw_indirect_buffer.update(draw_list, begin, end, entry_passes, record_layout, lod_levels_used, &statistics.lod_counts);
        if (record_layout == Draw_record_layout::packed) {
            ERHE_VERIFY(draw_indirect_range.draw_indirect_count == primitive_count);
        } else {
            primitive_count = draw_indirect_range.draw_indirect_count;
            ERHE_VERIFY(primitive_count > 0);
        }

        bind_list_buffers();

        primitive_buffer.bind(render_encoder, *primitive_range);
        draw_indirect_buffer.bind(render_encoder, draw_indirect_range.range);

        render_encoder.multi_draw_indexed_primitives_indirect(
            render_pipeline.get_create_info().base.input_assembly.primitive_topology,
            index_format,
            draw_indirect_range.range.get_byte_start_offset_in_buffer(),
            draw_indirect_range.draw_indirect_count,
            sizeof(erhe::graphics::Draw_indexed_primitives_indirect_command)
        );

        if (record_layout == Draw_record_layout::packed) {
            pass_primitive_range.release();
        }
        draw_indirect_range.range.release();

        statistics.entry_count     += primitive_count;
        statistics.draw_call_count += 1;
        list_drew = true;
    }
    if (list_drew) {
        statistics.draw_list_count += 1;
    }
}

auto Draw_list_scene::shared_records(
    const Draw_list&  draw_list,
    const std::size_t draw_list_index,
    const std::size_t begin,
    const std::size_t end,
    const std::size_t max_per_chunk,
    Primitive_buffer& primitive_buffer,
    const uint64_t    frame_index
) -> const erhe::graphics::Ring_buffer_range&
{
    ERHE_VERIFY(m_record_upload == Record_upload::shared);
    // The ranges are released in the frame that acquired them
    // (release_frame_records()).
    if (!m_shared_records_open) {
        ERHE_VERIFY(m_shared_record_lists.empty());
        m_shared_records_open       = true;
        m_shared_record_frame_index = frame_index;
        m_cull_frame_registry.add_record_scene(*this, frame_index);
    } else {
        ERHE_VERIFY(m_shared_record_frame_index == frame_index);
    }
    if (m_shared_records.size() <= draw_list_index) {
        m_shared_records.resize(draw_list_index + 1);
    }
    Shared_list_records& shared      = m_shared_records[draw_list_index];
    const std::size_t    chunk_count = (draw_list.entries.size() + max_per_chunk - 1) / max_per_chunk;
    const std::size_t    chunk_index = begin / max_per_chunk;
    ERHE_VERIFY((begin % max_per_chunk) == 0);
    // Every pass of the frame over one list binds the ranges of one
    // Primitive_buffer (one chunk size).
    if (shared.primitive_buffer == nullptr) {
        shared.primitive_buffer = &primitive_buffer;
    } else {
        ERHE_VERIFY(shared.primitive_buffer == &primitive_buffer);
    }
    if (shared.chunks.size() < chunk_count) {
        shared.chunks.resize(chunk_count);
    }
    erhe::graphics::Ring_buffer_range& range = shared.chunks[chunk_index];
    if (range.get_buffer() == nullptr) {
        // The one record patch every pass of the frame shares: the default
        // settings' color and size. Exact for every draw-list pass, since no
        // draw-list shader variant reads a record's color or size
        // (reads_record_pass_fields(), verified where the variants resolve).
        range = primitive_buffer.update_records(draw_list, begin, end, Primitive_interface_settings{});
        if (!shared.in_release_list) {
            m_shared_record_lists.push_back(draw_list_index);
            shared.in_release_list = true;
        }
    }
    return range;
}

void Draw_list_scene::release_frame_records(const uint64_t frame_index)
{
    assert_render_phase();
    ERHE_VERIFY(m_shared_records_open);
    ERHE_VERIFY(m_shared_record_frame_index == frame_index);
    for (const std::size_t list_index : m_shared_record_lists) {
        Shared_list_records& shared = m_shared_records[list_index];
        for (erhe::graphics::Ring_buffer_range& range : shared.chunks) {
            if (range.get_buffer() != nullptr) {
                range.release();
                range = erhe::graphics::Ring_buffer_range{};
            }
        }
        shared.primitive_buffer = nullptr;
        shared.in_release_list  = false;
    }
    m_shared_record_lists.clear();
    m_shared_records_open = false;
}

namespace {

[[nodiscard]] auto same_sphere(const Cull_sphere& lhs, const Cull_sphere& rhs) -> bool
{
    // Bitwise per float (like the planes), never the vec3 object's bytes.
    const auto same_bits = [](const float a, const float b) -> bool {
        return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b);
    };
    return
        same_bits(lhs.center.x, rhs.center.x) &&
        same_bits(lhs.center.y, rhs.center.y) &&
        same_bits(lhs.center.z, rhs.center.z) &&
        same_bits(lhs.radius,   rhs.radius);
}

} // anonymous namespace

void Draw_list_scene::begin_cull_frame(const uint64_t frame_index)
{
    // A new frame starts a new view set; the frame's classifications write
    // the masks from zero.
    if (m_cull_frame_started && (m_cull_frame_index == frame_index)) {
        return;
    }
    // The previous frame's shared records were released in their frame
    // (release_frame_records()).
    ERHE_VERIFY(!m_shared_records_open);
    ERHE_VERIFY(m_shared_record_lists.empty());
    // The previous frame's views were classified in their frame
    // (classify_frame_cull_views()).
    ERHE_VERIFY(!m_cull_frame_started || m_cull_frame_classified);
    m_cull_frame_started    = true;
    m_cull_frame_classified = false;
    m_cull_frame_index      = frame_index;
    m_cull_views.clear();
    m_cull_view_survivors.clear();
    m_cull_view_lod_columns.clear();
    m_cull_view_lod_shadow_modes.clear();
    m_cull_view_lod_sampling.clear();
    m_lod_column_count          = 0;
    m_lod_color_column_count    = 0;
    m_lod_column_overflow_count = 0;
    m_cull_pvs_view_cells.clear();
    m_cull_pvs_view_counts.clear();
    m_cull_pvs_frame = false;
    // The previous frame's GPU commands belong to that frame.
    m_gpu_command_buffer      = nullptr;
    m_gpu_command_byte_offset = 0;
    m_gpu_count_buffer        = nullptr;
    m_gpu_count_byte_offset   = 0;
    m_gpu_indirect_count_draw_set = erhe::graphics::Indirect_count_draw_set{};
    m_gpu_pass_cull_view          = Cull_view::none;
    m_gpu_pass_jobs               = Gpu_job_range{};
    m_gpu_color_indirect_count_draw_set = erhe::graphics::Indirect_count_draw_set{};
    m_gpu_color_jobs              = Gpu_job_range{};
    m_color_selections.clear();
    m_color_selection_layers.clear();
    m_occlusion_views.clear();
    m_occlusion_frame_active = false;
    m_gpu_jobs.clear();
    m_gpu_job_infos.clear();
    for (std::vector<uint64_t>& masks : m_cull_masks) {
        masks.clear();
    }
    // The classification of the frame: Cull_frame_registry::classify_frame()
    // classifies every scene that started a view set.
    m_cull_frame_registry.add_frame_scene(*this, frame_index);
}

auto Draw_list_scene::append_cull_view(const Draw_purpose purpose, const Cull_view_kind kind) -> Cull_view_tests&
{
    ERHE_VERIFY(m_cull_views.size() < static_cast<std::size_t>(Cull_view::none));
    Cull_view_tests& view = m_cull_views.emplace_back();
    view.purpose = purpose;
    view.kind    = kind;
    m_cull_view_survivors.push_back(0);
    m_cull_view_lod_columns.push_back(lod_column_none);
    m_cull_view_lod_shadow_modes.push_back(Lod_shadow_mode::none);
    m_cull_view_lod_sampling.push_back(Lod_sampling_views{});
    m_cull_pvs_view_counts.push_back(Pvs_view_counts{});
    return view;
}

void Draw_list_scene::Lod_sampling_views::add(const uint64_t sampling_view_key)
{
    for (uint32_t i = 0; i < count; ++i) {
        if (keys[i] == sampling_view_key) {
            return;
        }
    }
    // More distinct sampling views than color columns: some sampling view
    // has no column, which makes the view's shadow mode template_range.
    if (count == keys.size()) {
        overflow = true;
        return;
    }
    keys[count] = sampling_view_key;
    ++count;
}

auto Draw_list_scene::add_cull_view(
    const uint64_t                   frame_index,
    const Draw_purpose               purpose,
    const std::span<const glm::vec4> planes,
    const glm::vec3&                 pvs_query_min,
    const glm::vec3&                 pvs_query_max,
    const std::optional<Lod_view>&   lod_view,
    const erhe::Item_filter&         caster_filter
) -> Cull_view
{
    assert_render_phase();
    ERHE_VERIFY(planes.size() <= 6);
    if (planes.empty()) {
        return Cull_view::none;
    }
    // A shadow view's Lod_view names the color view sampling its map; a
    // color view's names none (doc/plans/lod_gpu_selection.md section 4).
    ERHE_VERIFY(!lod_view.has_value() || ((purpose == Draw_purpose::shadow) == (lod_view.value().sampling_view_key != 0)));
    begin_cull_frame(frame_index);
    // Every view of the frame is added before its classification.
    ERHE_VERIFY(!m_cull_frame_classified);
    // The passes of one viewport share its camera: one view for all of them.
    // The PVS query box is part of the identity: a scene image capture
    // from the viewport's camera (no box) is another view.
    for (std::size_t i = 0, end = m_cull_views.size(); i < end; ++i) {
        const Cull_view_tests& view = m_cull_views[i];
        if (
            (view.purpose == purpose) &&
            (view.kind == Cull_view_kind::planes) &&
            (view.plane_count == planes.size()) &&
            (std::memcmp(view.planes.data(), planes.data(), planes.size_bytes()) == 0) &&
            (std::memcmp(&view.pvs_query_min, &pvs_query_min, sizeof(glm::vec3)) == 0) &&
            (std::memcmp(&view.pvs_query_max, &pvs_query_max, sizeof(glm::vec3)) == 0) &&
            (view.lod_view.has_value() == lod_view.has_value()) &&
            (!lod_view.has_value() || view.lod_view.value().is_same(lod_view.value())) &&
            (view.caster_filter == caster_filter)
        ) {
            // The sampling views of every caller sharing the view.
            if (lod_view.has_value() && (purpose == Draw_purpose::shadow)) {
                m_cull_view_lod_sampling[i].add(lod_view.value().sampling_view_key);
            }
            return static_cast<Cull_view>(i);
        }
    }
    Cull_view_tests& view = append_cull_view(purpose, Cull_view_kind::planes);
    view.plane_count = static_cast<uint32_t>(planes.size());
    std::copy(planes.begin(), planes.end(), view.planes.begin());
    view.pvs_query_min = pvs_query_min;
    view.pvs_query_max = pvs_query_max;
    view.lod_view      = lod_view;
    view.caster_filter = caster_filter;
    if (lod_view.has_value() && (purpose == Draw_purpose::shadow)) {
        m_cull_view_lod_sampling.back().add(lod_view.value().sampling_view_key);
    }
    return static_cast<Cull_view>(m_cull_views.size() - 1);
}

auto Draw_list_scene::add_point_light_cull_views(
    const uint64_t                 frame_index,
    const Draw_purpose             purpose,
    const Cull_sphere&             range_sphere,
    const std::optional<Lod_view>& lod_view,
    const erhe::Item_filter&       caster_filter
) -> std::array<Cull_view, 6>
{
    assert_render_phase();
    // A range sphere of zero radius would cull every caster (a point light
    // with range <= 0 has no shadow, Light::is_active()).
    ERHE_VERIFY(range_sphere.radius > 0.0f);
    ERHE_VERIFY(!lod_view.has_value() || ((purpose == Draw_purpose::shadow) == (lod_view.value().sampling_view_key != 0)));
    begin_cull_frame(frame_index);
    // Every view of the frame is added before its classification.
    ERHE_VERIFY(!m_cull_frame_classified);
    std::array<Cull_view, 6> views{};
    // The six faces of a light are appended together, face 0 first.
    for (std::size_t i = 0, end = m_cull_views.size(); i < end; ++i) {
        const Cull_view_tests& view = m_cull_views[i];
        if (
            (view.purpose == purpose) &&
            (view.kind == Cull_view_kind::cube_face) &&
            (view.cube_face == 0) &&
            same_sphere(view.sphere, range_sphere) &&
            (view.lod_view.has_value() == lod_view.has_value()) &&
            (!lod_view.has_value() || view.lod_view.value().is_same(lod_view.value())) &&
            (view.caster_filter == caster_filter)
        ) {
            ERHE_VERIFY((i + 6) <= end);
            for (std::size_t face = 0; face < 6; ++face) {
                views[face] = static_cast<Cull_view>(i + face);
            }
            // The sampling views of every caller sharing the light, kept
            // on face 0 (the view of the faces' column).
            if (lod_view.has_value() && (purpose == Draw_purpose::shadow)) {
                m_cull_view_lod_sampling[i].add(lod_view.value().sampling_view_key);
            }
            return views;
        }
    }
    for (std::size_t face = 0; face < 6; ++face) {
        Cull_view_tests& view = append_cull_view(purpose, Cull_view_kind::cube_face);
        view.sphere    = range_sphere;
        view.cube_face = static_cast<uint32_t>(face);
        view.lod_view      = lod_view;
        view.caster_filter = caster_filter;
        views[face]        = static_cast<Cull_view>(m_cull_views.size() - 1);
    }
    if (lod_view.has_value() && (purpose == Draw_purpose::shadow)) {
        m_cull_view_lod_sampling[static_cast<std::size_t>(views[0])].add(lod_view.value().sampling_view_key);
    }
    return views;
}

void Draw_list_scene::set_shadow_command_selection(const uint64_t frame_index, const Shadow_command_selection& selection)
{
    assert_render_phase();
    ERHE_VERIFY(selection.primitive_buffer != nullptr);
    // Given with the frame's views, before their classification.
    ERHE_VERIFY(!(m_cull_frame_started && (m_cull_frame_index == frame_index) && m_cull_frame_classified));
    if (m_shadow_selection_set && (m_shadow_selection_frame_index == frame_index)) {
        // Every shadow renderer of the frame draws with the same selection.
        ERHE_VERIFY(std::ranges::equal(selection.layers, m_shadow_selection_layers));
        ERHE_VERIFY(selection.primitive_buffer == m_shadow_selection_primitive_buffer);
        return;
    }
    m_shadow_selection_set          = true;
    m_shadow_selection_frame_index  = frame_index;
    m_shadow_selection_layers.assign(selection.layers.begin(), selection.layers.end());
    m_shadow_selection_primitive_buffer = selection.primitive_buffer;
}

auto Draw_list_scene::add_color_command_selection(const uint64_t frame_index, const Color_command_selection& selection) -> Command_selection_id
{
    assert_render_phase();
    ERHE_VERIFY(selection.primitive_buffer != nullptr);
    if (selection.cull_view == Cull_view::none) {
        return Command_selection_id::none;
    }
    // Given with the frame's views, before their classification.
    ERHE_VERIFY(m_cull_frame_started && (m_cull_frame_index == frame_index) && !m_cull_frame_classified);
    ERHE_VERIFY(static_cast<std::size_t>(selection.cull_view) < m_cull_views.size());
    ERHE_VERIFY(m_cull_views[static_cast<std::size_t>(selection.cull_view)].purpose == Draw_purpose::color);
    // Only a frame published for the GPU classification (on a device with
    // the GPU path: draw indirect count) generates commands.
    if (get_published_slot(frame_index).classification != Cull_classification::gpu) {
        return Command_selection_id::none;
    }
    // A pass Draw_list_renderer::render() skips (no entry of its layers and
    // blending classes passes its filter) gets no jobs: they would reserve
    // indirect command space for nothing (the selected-entry passes while
    // nothing is selected).
    if (!has_drawable_entries(frame_index, Draw_purpose::color, selection.layers, selection.blending, selection.filter)) {
        return Command_selection_id::none;
    }
    m_color_selections.push_back(
        Color_selection_record{
            .cull_view        = selection.cull_view,
            .filter           = selection.filter,
            .layer_begin      = static_cast<uint32_t>(m_color_selection_layers.size()),
            .layer_count      = static_cast<uint32_t>(selection.layers.size()),
            .blending         = selection.blending,
            .primitive_buffer = selection.primitive_buffer,
            .key              = selection.key
        }
    );
    m_color_selection_layers.insert(m_color_selection_layers.end(), selection.layers.begin(), selection.layers.end());
    return static_cast<Command_selection_id>(m_color_selections.size() - 1);
}

auto Draw_list_scene::get_retired_gpu_color_counts(const Gpu_command_key& key) const -> std::optional<Retired_gpu_color_counts>
{
    assert_render_phase();
    if (!m_has_retired_gpu_shadow_counts) {
        return {};
    }
    for (const Retired_color_selection_counts& counts : m_retired_gpu_color_counts) {
        if (counts.key == key) {
            return Retired_gpu_color_counts{
                .frame_index = m_retired_gpu_shadow_counts.frame_index,
                .drawn       = counts.drawn,
                .filtered    = counts.filtered,
                .lod_counts  = counts.lod_counts
            };
        }
    }
    return {};
}

auto Draw_list_scene::has_gpu_shadow_commands(const uint64_t frame_index) const -> bool
{
    // The frame generated commands, and its shadow selection gave the shadow
    // passes jobs (color selections alone generate color jobs only).
    return
        m_cull_frame_started &&
        (m_cull_frame_index == frame_index) &&
        m_cull_frame_classified &&
        (m_gpu_command_buffer != nullptr) &&
        m_shadow_selection_set &&
        (m_shadow_selection_frame_index == frame_index);
}

auto Draw_list_scene::get_retired_gpu_shadow_counts() const -> const Retired_gpu_shadow_counts*
{
    assert_render_phase();
    return m_has_retired_gpu_shadow_counts ? &m_retired_gpu_shadow_counts : nullptr;
}

auto Draw_list_scene::has_cull_view_survivors(const uint64_t frame_index, const Cull_view cull_view) -> bool
{
    assert_render_phase();
    if (cull_view == Cull_view::none) {
        return true;
    }
    verify_cull_view_classified(frame_index, cull_view);
    return m_cull_view_survivors[static_cast<std::size_t>(cull_view)] > 0;
}

auto Draw_list_scene::get_cull_view_tests(const uint64_t frame_index, const Cull_view cull_view) const -> Cull_view_tests
{
    if (cull_view == Cull_view::none) {
        return Cull_view_tests{};
    }
    verify_cull_view_classified(frame_index, cull_view);
    return m_cull_views[static_cast<std::size_t>(cull_view)];
}

auto Draw_list_scene::get_cull_view_pvs_counts(const uint64_t frame_index, const Cull_view cull_view) const -> Pvs_view_counts
{
    if (cull_view == Cull_view::none) {
        return Pvs_view_counts{};
    }
    verify_cull_view_classified(frame_index, cull_view);
    return m_cull_pvs_view_counts[static_cast<std::size_t>(cull_view)];
}

void Draw_list_scene::verify_cull_view_classified(const uint64_t frame_index, const Cull_view cull_view) const
{
    if (cull_view == Cull_view::none) {
        return;
    }
    // A view of this frame's set, added before the frame's classification
    // (doc/plans/culling.md phase 6a): a view added at draw time is a defect.
    ERHE_VERIFY(m_cull_frame_started && (m_cull_frame_index == frame_index));
    ERHE_VERIFY(static_cast<std::size_t>(cull_view) < m_cull_views.size());
    ERHE_VERIFY(m_cull_frame_classified);
}

void Draw_list_scene::classify_frame_cull_views(const uint64_t frame_index, erhe::graphics::Command_buffer& command_buffer)
{
    assert_render_phase();
    if (!m_cull_frame_started || (m_cull_frame_index != frame_index)) {
        return;
    }
    ERHE_VERIFY(!m_cull_frame_classified);
    m_cull_frame_classified = true;
    // The PVS pages placed for this frame and the frames before it, into
    // the resident slots the classification reads.
    apply_pvs_uploads(frame_index, command_buffer);
    decode_retired_gpu_counts(frame_index);
    decode_retired_occlusion(frame_index);
    decode_completed_lod_levels(frame_index);
    classify_cull_views();
    if (get_published_slot(frame_index).classification == Cull_classification::gpu) {
        dispatch_gpu_cull_views(frame_index, command_buffer);
    }
}

void Draw_list_scene::classify_cull_views()
{
    ERHE_PROFILE_FUNCTION();

    const uint64_t    frame_index = m_cull_frame_index;
    const std::size_t first_view  = 0;
    const std::size_t end_view    = m_cull_views.size();
    const std::size_t group_count = (end_view + 63) / 64;

    // The purposes the views of the set cull for: a list of another
    // purpose is never drawn through them and is not classified.
    std::array<bool, 2> batch_has_purpose{false, false};
    for (std::size_t view_index = first_view; view_index < end_view; ++view_index) {
        batch_has_purpose[static_cast<std::size_t>(m_cull_views[view_index].purpose)] = true;
    }

    const Draw_list_slot&         slot       = get_published_slot(frame_index);
    const std::vector<Draw_list>& draw_lists = slot.lists;
    if (m_cull_masks.size() < draw_lists.size()) {
        m_cull_masks.resize(draw_lists.size());
    }

    // Level of detail selection (doc/plans/lod_gpu_selection.md sections 1
    // and 3): the frame's LOD columns and the frame slot's level region,
    // whose words the CPU command writer reads (draw_list_chunks()).
    if (m_lod_level_slots.size() != m_draw_list_slots.size()) {
        m_lod_level_slots.resize(m_draw_list_slots.size());
    }
    Lod_level_slot& level_slot = m_lod_level_slots[frame_index % m_lod_level_slots.size()];
    assign_lod_columns(slot, level_slot);
    // A requested classification check records the first frame classified
    // on the GPU after the request (dispatch_gpu_cull_views() records its
    // GPU half); decided here, so the CPU lanes of an on_demand frame run
    // for it.
    const bool check_frame = (slot.classification == Cull_classification::gpu) && begin_gpu_cull_check_frame(frame_index);
    // Lod_cpu_selection::on_demand (published only under the GPU
    // classification): the CPU lanes run for a check's frame only; the
    // other frames' CPU consumers read the newest completed frame's GPU
    // levels (decode_completed_lod_levels()).
    m_lod_frame_on_demand = slot.lod_active && (slot.lod_settings.cpu_selection == Lod_cpu_selection::on_demand) && (m_lod_column_count > 0);
    const bool run_lod_lanes = !m_lod_frame_on_demand || check_frame;
    m_lod_levels_retired     = !run_lod_lanes;
    level_slot.frame_index         = frame_index;
    level_slot.classified          = true;
    level_slot.levels_written      = run_lod_lanes;
    level_slot.entry_layout_serial = slot.entry_layout_serial;
    level_slot.classification      = slot.classification;
    if (level_slot.lists.size() < draw_lists.size()) {
        level_slot.lists.resize(draw_lists.size());
    }
    const std::size_t lod_group_count = (static_cast<std::size_t>(m_lod_column_count) + 7) / 8;
    // The frame's threshold squared and coarsening threshold squared, the
    // values the GPU's lod_header carries.
    const float       lod_threshold2         = slot.lod_settings.threshold_pixels * slot.lod_settings.threshold_pixels;
    const float       lod_coarsen_threshold2 = cull_lanes::get_lod_coarsen_threshold2(slot.lod_settings.threshold_pixels, slot.lod_settings.hysteresis_band);
    // Hysteresis (section 6): the previous frame's level region (its own
    // slot, the CPU's levels) and the column matching by lod_key; a single
    // frame slot keeps no previous region (selection starts fresh).
    std::fill(m_lod_previous_columns.begin(), m_lod_previous_columns.end(), lod_column_none);
    const Lod_level_slot* previous_level_slot = nullptr;
    if ((m_lod_column_count > 0) && (frame_index > 0) && (m_lod_level_slots.size() >= 2)) {
        const Lod_level_slot& candidate = m_lod_level_slots[(frame_index - 1) % m_lod_level_slots.size()];
        // A classification check's frame is a restart point in both
        // Lod_cpu_selection modes (doc/erhe/draw_list_renderer.md R1c
        // "Hysteresis"): its columns match no previous column on either
        // path, so its levels do not depend on the CPU lanes' history (an
        // on_demand frame has none). The GPU takes the same previous
        // columns. A frame running lanes after a frame without CPU levels
        // (a switch from on_demand) starts fresh too.
        if (candidate.classified && !check_frame && (!run_lod_lanes || candidate.levels_written)) {
            cull_lanes::match_lod_previous_columns(
                candidate.get_history(),
                level_slot.get_history(),
                std::span<uint32_t>{m_lod_previous_columns.data(), m_lod_column_count}
            );
            previous_level_slot = &candidate;
        }
    }
    if (m_lod_column_count > 0) {
        bool any_matched = false;
        bool any_shifted = false;
        for (uint32_t column = 0; column < m_lod_column_count; ++column) {
            const uint32_t previous_column = m_lod_previous_columns[column];
            any_matched = any_matched || (previous_column != lod_column_none);
            any_shifted = any_shifted || ((previous_column != lod_column_none) && (previous_column != column));
        }
        if (!any_matched) {
            ++m_lod_history_restart_count;
        }
        if (any_shifted) {
            ++m_lod_history_shift_count;
        }
    }

    // The PVS rule (doc/plans/pvs.md "Runtime consumption"): per color view
    // with a query box, the cells of the box's corners in the frame's
    // database (the same cells cull_classify.comp computes per entry).
    m_cull_pvs_frame = (slot.pvs == Pvs_culling::on) && slot.pvs_database;
    m_cull_pvs_view_cells.resize(end_view);
    // The frame's resident pages (doc/plans/pvs.md "Residency and
    // streaming"): a cell in a page without a slot keeps every entry.
    const cull_lanes::Pvs_resident_pages resident_pages = (m_cull_pvs_frame && (slot.pvs_residency_database == slot.pvs_database))
        ? get_pvs_resident_pages(slot)
        : cull_lanes::Pvs_resident_pages{};
    for (std::size_t view_index = first_view; view_index < end_view; ++view_index) {
        const Cull_view_tests& view = m_cull_views[view_index];
        cull_lanes::Pvs_query_cells& cells = m_cull_pvs_view_cells[view_index];
        cells = cull_lanes::Pvs_query_cells{};
        if (m_cull_pvs_frame && (view.purpose == Draw_purpose::color) && view.has_pvs_query()) {
            cull_lanes::make_pvs_query_cells(*slot.pvs_database, resident_pages, view.pvs_query_min, view.pvs_query_max, cells);
        }
    }
    if (m_cull_pvs_frame && (m_cull_pvs_culled_masks.size() < draw_lists.size())) {
        m_cull_pvs_culled_masks.resize(draw_lists.size());
    }
    for (std::size_t list_index = 0, list_end = draw_lists.size(); list_index < list_end; ++list_index) {
        const Draw_list&       draw_list   = draw_lists[list_index];
        const std::size_t      entry_count = draw_list.entries.size();
        std::vector<uint64_t>& masks       = m_cull_masks[list_index];
        // The masks start at zero (cleared when the frame's set started).
        if (masks.size() < (group_count * entry_count)) {
            masks.resize(group_count * entry_count, uint64_t{0});
        }
        // The bits the PVS rule removes from this list (check diagnostics,
        // mask layout), from zero.
        std::vector<uint64_t>* const pvs_culled_masks = m_cull_pvs_frame ? &m_cull_pvs_culled_masks[list_index] : nullptr;
        if (pvs_culled_masks != nullptr) {
            pvs_culled_masks->assign(group_count * entry_count, uint64_t{0});
        }
        const Draw_purpose purpose = draw_list.key.purpose;
        // The list's level words: every list of a frame with columns, from
        // zero (a color list's entries in the color columns, a shadow list's
        // in every column; doc/plans/lod_gpu_selection.md section 4).
        std::vector<uint32_t>& level_words = level_slot.lists[list_index];
        if ((m_lod_column_count > 0) && run_lod_lanes) {
            level_words.assign(lod_group_count * entry_count, 0u);
        } else {
            level_words.clear();
        }
        // The masks first: a shadow column selects the light's own level
        // only for the entries its view keeps (doc/plans/lod_gpu_selection.md
        // section 9, decision 4).
        if ((entry_count > 0) && batch_has_purpose[static_cast<std::size_t>(purpose)]) {
            classify_list_cull_masks(draw_list, masks, pvs_culled_masks);
        }
        // Every entry of the list gets a level in every column of its
        // purpose, skinned entries and entries without bounds their template
        // level (section 8), and a shadow entry also in every color column,
        // whether or not a shadow view of the frame names it, so its color
        // rows keep the color entry's history (section 6). A shadow column's
        // level of an entry its view does not keep is 0 (section 4).
        if (!level_words.empty() && (entry_count > 0)) {
            select_list_lod_levels(slot, list_index, previous_level_slot, lod_threshold2, lod_coarsen_threshold2, level_words);
        }
    }

    // The columns' level changes since the frame before (the shadow map
    // cache's level test, doc/plans/lod_gpu_selection.md section 4; the
    // changed entries counted by select_list_lod_levels()): a column
    // without a previous column starts fresh and counts as changed.
    for (uint32_t column = 0; column < m_lod_column_count; ++column) {
        Lod_column& lod_column = m_lod_columns[column];
        lod_column.change =
            ((m_lod_previous_columns[column] == lod_column_none) || (lod_column.changed_entries > 0))
                ? Lod_column_change::changed
                : Lod_column_change::unchanged;
    }

    // The residency check (doc/plans/pvs.md "Residency and streaming"): a
    // view that culled by PVS read cells whose page table slot must hold
    // that very page (written by apply_pvs_uploads() of this frame or an
    // earlier one). A failure is a defect, counted for get_pvs_status.
    if (m_cull_pvs_frame) {
        uint64_t failed_views  = 0;
        uint64_t failed_culled = 0;
        for (std::size_t view_index = first_view; view_index < end_view; ++view_index) {
            if (!check_pvs_query_cells(m_cull_pvs_view_cells[view_index])) {
                ++failed_views;
                failed_culled += m_cull_pvs_view_counts[view_index].culled;
            }
        }
        if (failed_views > 0) {
            const std::lock_guard<std::mutex> lock{m_pvs_render_counters_mutex};
            m_pvs_nonresident_views  += failed_views;
            m_pvs_nonresident_culled += failed_culled;
            if (!m_pvs_nonresident_logged) {
                m_pvs_nonresident_logged = true;
                log_draw_list->error("PVS: frame {} culled through {} view(s) whose cells' pages are not resident in their slots", frame_index, failed_views);
            }
        }
    }

    // The lag of the levels the on_demand frame's CPU consumers read.
    if (m_lod_frame_on_demand) {
        if (m_lod_retired_levels.valid) {
            const uint64_t lag = frame_index - m_lod_retired_levels.frame_index;
            const uint64_t measured = m_lod_lag_frames - m_lod_lag_none;
            m_lod_lag_min = (measured == 0) ? lag : std::min(m_lod_lag_min, lag);
            m_lod_lag_max = (measured == 0) ? lag : std::max(m_lod_lag_max, lag);
            m_lod_lag_sum += lag;
        } else {
            ++m_lod_lag_none;
        }
        ++m_lod_lag_frames;
        if (m_lod_lag_frames == lod_lag_log_frames) {
            const uint64_t measured = m_lod_lag_frames - m_lod_lag_none;
            log_draw_list->info(
                "LOD on_demand: retired level lag over {} frames (frame {}): min {} max {} mean {:.2f} frames, {} frames without retired levels",
                m_lod_lag_frames, frame_index, m_lod_lag_min, m_lod_lag_max,
                (measured > 0) ? (static_cast<double>(m_lod_lag_sum) / static_cast<double>(measured)) : 0.0,
                m_lod_lag_none
            );
            m_lod_lag_frames = 0;
            m_lod_lag_sum    = 0;
            m_lod_lag_min    = 0;
            m_lod_lag_max    = 0;
            m_lod_lag_none   = 0;
        }
    }

    capture_lod_levels(slot, level_slot);
}

void Draw_list_scene::classify_list_cull_masks(
    const Draw_list&             draw_list,
    std::vector<uint64_t>&       masks,
    std::vector<uint64_t>* const pvs_culled_masks
)
{
    const std::size_t  first_view  = 0;
    const std::size_t  end_view    = m_cull_views.size();
    const std::size_t  entry_count = draw_list.entries.size();
    const Draw_purpose purpose     = draw_list.key.purpose;
    const Draw_list_bounds& bounds = draw_list.bounds;
    ERHE_VERIFY(bounds.extent_x.size() == entry_count);
    ERHE_VERIFY(draw_list.pvs_columns.size() == entry_count);

    // Skinned entries carry no bounds (they follow the joints): never
    // culled.
    if (draw_list.key.mobility == Draw_mobility::skinned) {
        for (std::size_t view_index = first_view; view_index < end_view; ++view_index) {
            if (m_cull_views[view_index].purpose != purpose) {
                continue;
            }
            cull_lanes::set_view_bit_lanes(masks.data() + ((view_index / 64) * entry_count), entry_count, uint64_t{1} << (view_index % 64));
            m_cull_view_survivors[view_index] += entry_count;
        }
        return;
    }

    // Views outside, entries inside: per view, each test is one
    // branch-free lane-wise loop over the SoA bounds (vectorized by the
    // compiler), narrowing the per-entry inside flags; entries with an
    // invalid AABB are kept in every view.
    m_cull_unbounded.resize(entry_count);
    m_cull_inside.resize(entry_count);
    m_cull_sphere_inside.resize(entry_count);
    m_cull_sphere_distance2.resize(entry_count);
    m_cull_sphere_gap_x.resize(entry_count);
    m_cull_sphere_gap_y.resize(entry_count);
    m_cull_sphere_gap_z.resize(entry_count);
    uint32_t* const              unbounded        = m_cull_unbounded.data();
    uint32_t* const   inside           = m_cull_inside.data();
    uint32_t* const   sphere_inside    = m_cull_sphere_inside.data();
    float* const      sphere_distance2 = m_cull_sphere_distance2.data();
    const cull_lanes::Sphere_gaps sphere_gaps{
        .x = m_cull_sphere_gap_x.data(),
        .y = m_cull_sphere_gap_y.data(),
        .z = m_cull_sphere_gap_z.data()
    };
    cull_lanes::mark_unbounded_lanes(bounds, entry_count, unbounded);

    // The range sphere result in sphere_inside and the gaps belong to
    // this view's sphere (the six faces of one point light follow each
    // other, so their shared sphere is tested once per list).
    const Cull_view_tests* sphere_view = nullptr;
    for (std::size_t view_index = first_view; view_index < end_view; ++view_index) {
        const Cull_view_tests& view = m_cull_views[view_index];
        if (view.purpose != purpose) {
            continue;
        }
        if (view.kind == Cull_view_kind::cube_face) {
            if ((sphere_view == nullptr) || !same_sphere(sphere_view->sphere, view.sphere)) {
                cull_lanes::sphere_lanes(view.sphere, bounds, entry_count, sphere_gaps, sphere_distance2, sphere_inside);
                sphere_view = &view;
            }
            // Face f looks along axis f / 2, toward + for even f.
            const uint32_t    axis      = view.cube_face / 2;
            const float       direction = ((view.cube_face % 2) == 0) ? 1.0f : -1.0f;
            const float*      gaps[3]   {sphere_gaps.x, sphere_gaps.y, sphere_gaps.z};
            const float*      centers[3]{bounds.center_x.data(), bounds.center_y.data(), bounds.center_z.data()};
            const float*      extents[3]{bounds.extent_x.data(), bounds.extent_y.data(), bounds.extent_z.data()};
            cull_lanes::cube_face_lanes(
                centers[axis],
                extents[axis],
                view.sphere.center[static_cast<glm::length_t>(axis)],
                direction,
                gaps[(axis + 1) % 3],
                gaps[(axis + 2) % 3],
                sphere_inside,
                entry_count,
                inside
            );
        } else {
            std::fill(inside, inside + entry_count, uint32_t{1});
            for (uint32_t plane_index = 0; plane_index < view.plane_count; ++plane_index) {
                cull_lanes::plane_lanes(view.planes[plane_index], bounds, entry_count, inside);
            }
            // The PVS rule after the frustum (a view without it keeps
            // every entry: keep_all).
            const cull_lanes::Pvs_query_cells& pvs_cells = m_cull_pvs_view_cells[view_index];
            if (!pvs_cells.keep_all) {
                ERHE_VERIFY(pvs_culled_masks != nullptr);
                m_cull_pvs_culled.resize(entry_count);
                uint32_t culled_count = 0;
                const uint32_t tested = cull_lanes::pvs_lanes(
                    pvs_cells, draw_list.pvs_columns.data(), unbounded, entry_count, inside, m_cull_pvs_culled.data(), culled_count
                );
                m_cull_pvs_view_counts[view_index].tested += tested;
                m_cull_pvs_view_counts[view_index].culled += culled_count;
                if (culled_count > 0) {
                    uint64_t* const view_masks = pvs_culled_masks->data() + ((view_index / 64) * entry_count);
                    const uint64_t  view_bit   = uint64_t{1} << (view_index % 64);
                    for (std::size_t i = 0; i < entry_count; ++i) {
                        if (m_cull_pvs_culled[i] != 0u) {
                            view_masks[i] |= view_bit;
                        }
                    }
                }
            }
        }
        m_cull_view_survivors[view_index] += cull_lanes::write_view_bit_lanes(inside, unbounded, entry_count, masks.data() + ((view_index / 64) * entry_count), static_cast<uint32_t>(view_index % 64));
    }
}

void Draw_list_scene::select_list_lod_levels(
    const Draw_list_slot&       slot,
    const std::size_t           list_index,
    const Lod_level_slot* const previous_level_slot,
    const float                 lod_threshold2,
    const float                 lod_coarsen_threshold2,
    std::vector<uint32_t>&      level_words
)
{
    ERHE_PROFILE_SCOPE("lod_lanes");
    const Draw_list&        draw_list   = slot.lists[list_index];
    const std::size_t       entry_count = draw_list.entries.size();
    const Draw_list_bounds& bounds      = draw_list.bounds;
    const bool              shadow_list = (draw_list.key.purpose == Draw_purpose::shadow);
    ERHE_VERIFY(bounds.extent_x.size() == entry_count);
    m_lod_gap.resize(entry_count);
    m_lod_distance2.resize(entry_count);
    if (shadow_list) {
        m_lod_unbounded.resize(entry_count);
        cull_lanes::mark_unbounded_lanes(bounds, entry_count, m_lod_unbounded.data());
    }
    // A shadow list's frustum flags per color column (section 4), filled
    // while the color columns (which come first) are selected.
    std::array<const uint32_t*, max_lod_color_columns> color_inside{};
    for (uint32_t column = 0; column < m_lod_column_count; ++column) {
        Lod_column& lod_column = m_lod_columns[column];
        // A color entry has levels in the color columns only.
        if ((lod_column.purpose == Draw_purpose::shadow) && !shadow_list) {
            continue;
        }
        const Cull_view_tests& view     = m_cull_views[lod_column.view];
        const Lod_view&        lod_view = view.lod_view.value();
        const cull_lanes::Lod_lane_view lane_view{
            .origin             = lod_view.origin,
            .projection_scale   = lod_view.projection_scale,
            .projection         = lod_view.projection,
            .threshold2         = lod_threshold2,
            .coarsen_threshold2 = lod_coarsen_threshold2,
            .global_bias        = slot.lod_settings.bias
        };
        // The matched previous column's words of this list: the same
        // entries (same entry layout), the previous frame's group count.
        const uint32_t  previous_column = m_lod_previous_columns[column];
        const uint32_t* previous_words  = nullptr;
        if (previous_column != lod_column_none) {
            ERHE_VERIFY(previous_level_slot != nullptr);
            const std::vector<uint32_t>& previous_list_words = previous_level_slot->lists[list_index];
            const std::size_t previous_group_count = (static_cast<std::size_t>(previous_level_slot->column_count) + 7) / 8;
            ERHE_VERIFY(previous_list_words.size() == (previous_group_count * entry_count));
            previous_words = previous_list_words.data() + ((previous_column / 8) * entry_count);
        }
        uint32_t* const words                 = level_words.data() + ((column / 8) * entry_count);
        const uint32_t  nibble_shift          = 4u * (column % 8);
        const uint32_t  previous_nibble_shift = 4u * (previous_column % 8);
        if (lod_column.purpose == Draw_purpose::color) {
            cull_lanes::lod_lanes(
                lane_view,
                bounds,
                draw_list.entries,
                slot.lod_table,
                entry_count,
                m_lod_gap.data(),
                m_lod_distance2.data(),
                words,
                nibble_shift,
                previous_words,
                previous_nibble_shift
            );
            if (shadow_list) {
                ERHE_VERIFY(column < max_lod_color_columns);
                std::vector<uint32_t>& inside = m_lod_color_inside[column];
                inside.resize(entry_count);
                cull_lanes::frustum_inside_lanes(
                    std::span<const glm::vec4>{view.planes.data(), view.plane_count},
                    bounds,
                    m_lod_unbounded.data(),
                    entry_count,
                    inside.data()
                );
                color_inside[column] = inside.data();
            }
            continue;
        }
        // The entries the shadow column's pass draws: the mask bit of its
        // view, or of any of a point light's six face views (the frame's
        // masks of this list, classify_list_cull_masks()).
        const std::size_t view_count = (view.kind == Cull_view_kind::cube_face) ? 6 : 1;
        ERHE_VERIFY((lod_column.view + view_count) <= m_cull_views.size());
        const std::vector<uint64_t>& masks = m_cull_masks[list_index];
        m_lod_kept.assign(entry_count, 0u);
        for (std::size_t face = 0; face < view_count; ++face) {
            const std::size_t view_index = lod_column.view + face;
            ERHE_VERIFY(masks.size() >= (((view_index / 64) + 1) * entry_count));
            const uint64_t* const view_masks = masks.data() + ((view_index / 64) * entry_count);
            const uint64_t        view_bit   = uint64_t{1} << (view_index % 64);
            for (std::size_t i = 0; i < entry_count; ++i) {
                m_lod_kept[i] |= ((view_masks[i] & view_bit) != 0) ? 1u : 0u;
            }
        }
        // Not kept: level 0 (doc/plans/lod_gpu_selection.md section 9,
        // decision 4). Kept and inside a sampling view's frustum: the finest
        // of those views' levels (decisions 1 and 2; the color columns share
        // the first word). Else the light's own selection.
        cull_lanes::shadow_lod_lanes(
            lane_view,
            bounds,
            draw_list.entries,
            slot.lod_table,
            m_lod_kept.data(),
            color_inside,
            lod_column.color_column_mask,
            level_words.data(),
            entry_count,
            words,
            nibble_shift,
            previous_words,
            previous_nibble_shift
        );
        // The shadow map cache's level test (section 4): the entries the
        // pass draws whose level differs from the matched previous
        // column's. While a cached pass is kept its view does not change,
        // so the entries it draws change only by content changes, which the
        // cache tests.
        if (previous_words != nullptr) {
            lod_column.changed_entries += cull_lanes::count_lod_level_changes(
                words, nibble_shift, previous_words, previous_nibble_shift, m_lod_kept.data(), entry_count
            );
        }
    }
}

auto Draw_list_scene::Lod_level_slot::get_history() const -> cull_lanes::Lod_history_frame
{
    return cull_lanes::Lod_history_frame{
        .frame_index         = frame_index,
        .entry_layout_serial = entry_layout_serial,
        .classification      = classification,
        .column_keys         = std::span<const uint64_t>{column_keys.data(), column_count}
    };
}

void Draw_list_scene::assign_lod_columns(const Draw_list_slot& slot, Lod_level_slot& level_slot)
{
    // The color columns first, one per color view with a Lod_view in view
    // order, then one per 2D shadow view with a Lod_view and one per point
    // light (its six faces share it), while the limits allow
    // (doc/plans/lod_gpu_selection.md section 3 "Columns"); a view past
    // them draws the template range. A shadow view whose sampling views all
    // have a color column selects (section 4); one with a sampling view
    // without a column draws the template range and gets no column. The
    // level slot records each column's lod_key (section 6).
    m_lod_column_count          = 0;
    m_lod_color_column_count    = 0;
    m_lod_column_overflow_count = 0;
    level_slot.column_count     = 0;
    std::fill(m_cull_view_lod_columns.begin(), m_cull_view_lod_columns.end(), lod_column_none);
    std::fill(m_cull_view_lod_shadow_modes.begin(), m_cull_view_lod_shadow_modes.end(), Lod_shadow_mode::none);
    if (!slot.lod_active) {
        return;
    }
    const auto add_column = [&](const std::size_t view_index, const Draw_purpose purpose, const uint32_t color_column_mask) {
        const uint32_t column = m_lod_column_count;
        m_lod_columns[column] = Lod_column{
            .view              = static_cast<uint32_t>(view_index),
            .purpose           = purpose,
            .color_column_mask = color_column_mask,
            .changed_entries   = 0,
            .change            = Lod_column_change::changed
        };
        m_cull_view_lod_columns[view_index] = column;
        level_slot.column_keys[column]      = m_cull_views[view_index].lod_view.value().lod_key;
        // The history and retired-level lookups find a column by its key.
        if (purpose == Draw_purpose::shadow) {
            for (uint32_t other = 0; other < column; ++other) {
                ERHE_VERIFY(level_slot.column_keys[other] != level_slot.column_keys[column]);
            }
        }
        ++m_lod_column_count;
    };
    for (std::size_t view_index = 0, end = m_cull_views.size(); view_index < end; ++view_index) {
        const Cull_view_tests& view = m_cull_views[view_index];
        if ((view.purpose != Draw_purpose::color) || (view.kind != Cull_view_kind::planes) || !view.lod_view.has_value()) {
            continue;
        }
        if ((m_lod_color_column_count >= max_lod_color_columns) || (m_lod_column_count >= max_lod_columns)) {
            ++m_lod_column_overflow_count;
            continue;
        }
        add_column(view_index, Draw_purpose::color, 0u);
        ++m_lod_color_column_count;
    }
    for (std::size_t view_index = 0, end = m_cull_views.size(); view_index < end; ++view_index) {
        const Cull_view_tests& view = m_cull_views[view_index];
        if ((view.purpose != Draw_purpose::shadow) || !view.lod_view.has_value()) {
            continue;
        }
        // The six faces of a point light are consecutive, face 0 first
        // (add_point_light_cull_views()): faces 1..5 take face 0's column
        // and mode.
        if ((view.kind == Cull_view_kind::cube_face) && (view.cube_face != 0)) {
            ERHE_VERIFY(view_index >= view.cube_face);
            const std::size_t face_0 = view_index - view.cube_face;
            ERHE_VERIFY((m_cull_views[face_0].kind == Cull_view_kind::cube_face) && (m_cull_views[face_0].cube_face == 0));
            m_cull_view_lod_columns     [view_index] = m_cull_view_lod_columns     [face_0];
            m_cull_view_lod_shadow_modes[view_index] = m_cull_view_lod_shadow_modes[face_0];
            continue;
        }
        // The sampling views' color columns (section 4): every sampling
        // view needs one, else the receivers it draws are at the template
        // range and so are the casters.
        const Lod_sampling_views& sampling = m_cull_view_lod_sampling[view_index];
        ERHE_VERIFY(sampling.count > 0);
        bool     all_sampled       = !sampling.overflow;
        uint32_t color_column_mask = 0;
        for (uint32_t i = 0; i < sampling.count; ++i) {
            bool found = false;
            for (uint32_t column = 0; column < m_lod_color_column_count; ++column) {
                if (level_slot.column_keys[column] == sampling.keys[i]) {
                    color_column_mask |= (1u << column);
                    found = true;
                }
            }
            all_sampled = all_sampled && found;
        }
        if (!all_sampled) {
            m_cull_view_lod_shadow_modes[view_index] = Lod_shadow_mode::template_range;
            continue;
        }
        if (m_lod_column_count >= max_lod_columns) {
            ++m_lod_column_overflow_count;
            m_cull_view_lod_shadow_modes[view_index] = Lod_shadow_mode::template_range;
            continue;
        }
        add_column(view_index, Draw_purpose::shadow, color_column_mask);
        m_cull_view_lod_shadow_modes[view_index] = Lod_shadow_mode::select;
    }
    level_slot.column_count = m_lod_column_count;
    if ((m_lod_column_overflow_count > 0) && !m_lod_column_overflow_logged) {
        m_lod_column_overflow_logged = true;
        log_draw_list->warn(
            "LOD selection: frame {} has {} view(s) past the column limits ({} color columns, {} columns); they draw the template range",
            slot.frame_index, m_lod_column_overflow_count, max_lod_color_columns, max_lod_columns
        );
    }
}

auto Draw_list_scene::get_lod_level_slot(const uint64_t frame_index) const -> const Lod_level_slot&
{
    ERHE_VERIFY(!m_lod_level_slots.empty());
    const Lod_level_slot& level_slot = m_lod_level_slots[frame_index % m_lod_level_slots.size()];
    ERHE_VERIFY(level_slot.classified && (level_slot.frame_index == frame_index));
    return level_slot;
}

auto Draw_list_scene::get_cull_view_lod_column(const uint64_t frame_index, const Cull_view cull_view) const -> uint32_t
{
    if (cull_view == Cull_view::none) {
        return lod_column_none;
    }
    verify_cull_view_classified(frame_index, cull_view);
    return m_cull_view_lod_columns[static_cast<std::size_t>(cull_view)];
}

auto Draw_list_scene::get_cull_view_lod_shadow_mode(const uint64_t frame_index, const Cull_view cull_view) const -> Lod_shadow_mode
{
    if (cull_view == Cull_view::none) {
        return Lod_shadow_mode::none;
    }
    verify_cull_view_classified(frame_index, cull_view);
    return m_cull_view_lod_shadow_modes[static_cast<std::size_t>(cull_view)];
}

auto Draw_list_scene::get_lod_column_change(const uint64_t frame_index, const Cull_view cull_view) const -> Lod_column_change
{
    const uint32_t column = get_cull_view_lod_column(frame_index, cull_view);
    if (column == lod_column_none) {
        return Lod_column_change::none;
    }
    ERHE_VERIFY(column < m_lod_column_count);
    // Counted for the shadow columns only (select_list_lod_levels()).
    ERHE_VERIFY(m_lod_columns[column].purpose == Draw_purpose::shadow);
    if (!m_lod_levels_retired) {
        return m_lod_columns[column].change;
    }
    // An on_demand frame without CPU lanes (doc/plans/lod_gpu_selection.md
    // section 9, decision 5): this frame's selection starting fresh, or the
    // changes of the frames decoded at this frame's classification (each
    // frame's changes reach the cache once, when its frame completed). A
    // frame between decoded ones without a readback, and a decoded frame
    // without the column, count as changed.
    if ((m_lod_previous_columns[column] == lod_column_none) || m_lod_retired_gap) {
        return Lod_column_change::changed;
    }
    const uint64_t lod_key = get_lod_level_slot(frame_index).column_keys[column];
    for (std::size_t i = 0; i < m_lod_retired_change_frame_count; ++i) {
        const Lod_retired_change_frame& change_frame = m_lod_retired_change_frames[i];
        bool found = false;
        for (uint32_t retired_column = 0; retired_column < change_frame.column_count; ++retired_column) {
            if (change_frame.column_keys[retired_column] != lod_key) {
                continue;
            }
            found = true;
            if (change_frame.change[retired_column] != Lod_column_change::unchanged) {
                return Lod_column_change::changed;
            }
        }
        if (!found) {
            return Lod_column_change::changed;
        }
    }
    return Lod_column_change::unchanged;
}

auto Draw_list_scene::get_lod_level(
    const uint64_t    frame_index,
    const Cull_view   cull_view,
    const std::size_t list_index,
    const std::size_t entry_index
) const -> std::optional<Drawn_lod_level>
{
    const uint32_t column = get_cull_view_lod_column(frame_index, cull_view);
    if (column == lod_column_none) {
        return std::nullopt;
    }
    const Lod_level_slot&         level_slot  = get_lod_level_slot(frame_index);
    const std::vector<Draw_list>& draw_lists  = get_published_draw_lists(frame_index);
    ERHE_VERIFY(list_index < draw_lists.size());
    const std::size_t             entry_count = draw_lists[list_index].entries.size();
    ERHE_VERIFY(entry_index < entry_count);
    if (m_lod_levels_retired) {
        const Draw_list_slot& slot           = get_published_slot(frame_index);
        const uint32_t        retired_column = find_retired_lod_column(slot, level_slot.column_keys[column]);
        if (retired_column == lod_column_none) {
            return std::nullopt;
        }
        ERHE_VERIFY(list_index < slot.entry_offsets.size());
        const std::size_t word_index = ((retired_column / 8) * static_cast<std::size_t>(m_lod_retired_levels.entry_count)) + slot.entry_offsets[list_index] + entry_index;
        ERHE_VERIFY(word_index < m_lod_retired_levels.words.size());
        return Drawn_lod_level{
            .level  = (m_lod_retired_levels.words[word_index] >> (4u * (retired_column % 8))) & 0xfu,
            .source = Drawn_lod_level_source::retired
        };
    }
    const std::vector<uint32_t>&  words       = level_slot.lists[list_index];
    const std::size_t             word_index  = ((column / 8) * entry_count) + entry_index;
    ERHE_VERIFY(word_index < words.size());
    return Drawn_lod_level{.level = (words[word_index] >> (4u * (column % 8))) & 0xfu, .source = Drawn_lod_level_source::selected};
}

auto c_str(const Drawn_lod_level_source source) -> const char*
{
    switch (source) {
        case Drawn_lod_level_source::selected:       return "selected";
        case Drawn_lod_level_source::template_range: return "template";
        case Drawn_lod_level_source::retired:        return "retired";
        default:                                     return "?";
    }
}

auto Draw_list_scene::get_published_entry_lod_level(
    const uint64_t                   frame_index,
    const Cull_view                  cull_view,
    const Draw_list_published_entry& entry
) const -> Drawn_lod_level
{
    const std::vector<Draw_list>& draw_lists = get_published_draw_lists(frame_index);
    ERHE_VERIFY(entry.is_valid() && (entry.draw_list_index < draw_lists.size()));
    const Draw_list& draw_list = draw_lists[entry.draw_list_index];
    ERHE_VERIFY(draw_list.key.purpose == Draw_purpose::color);
    ERHE_VERIFY(entry.entry_index < draw_list.entries.size());
    const Draw_list_entry& list_entry = draw_list.entries[entry.entry_index];
    // find_published_color_entry() resolved the entry against this frame's
    // slot: it is the object's entry for the primitive.
    ERHE_VERIFY((list_entry.object_index == entry.object_index) && (list_entry.mesh_primitive_index == entry.mesh_primitive_index));
    const std::optional<Drawn_lod_level> selected = get_lod_level(frame_index, cull_view, entry.draw_list_index, entry.entry_index);
    if (selected.has_value()) {
        return selected.value();
    }
    return Drawn_lod_level{.level = cull_lanes::get_lod_template_level(list_entry.lod_word), .source = Drawn_lod_level_source::template_range};
}

auto Draw_list_scene::find_published_color_entry(
    const uint64_t                 frame_index,
    const erhe::scene::Mesh* const mesh,
    const std::size_t              primitive_index
) const -> Draw_list_published_entry
{
    assert_main_thread();
    const Draw_list_slot& slot = get_published_slot(frame_index);
    // The object's locations name the working lists; they name the slot's
    // lists while no entry was added or removed since the publish.
    ERHE_VERIFY(slot.entry_layout_serial == m_entry_layout_serial);
    const Draw_list_object_id     object_id = find_object(mesh);
    const Draw_list_object* const object    = get_object(object_id);
    if (object == nullptr) {
        return Draw_list_published_entry{};
    }
    const uint32_t object_index = object_id.index;
    for (const Draw_list_entry_location& location : object->locations) {
        ERHE_VERIFY(location.draw_list_index < slot.lists.size());
        const Draw_list& draw_list = slot.lists[location.draw_list_index];
        if (draw_list.key.purpose != Draw_purpose::color) {
            continue;
        }
        ERHE_VERIFY(location.entry_index < draw_list.entries.size());
        const Draw_list_entry& entry = draw_list.entries[location.entry_index];
        ERHE_VERIFY(entry.object_index == object_index);
        if (entry.mesh_primitive_index != primitive_index) {
            continue;
        }
        return Draw_list_published_entry{
            .draw_list_index      = location.draw_list_index,
            .entry_index          = location.entry_index,
            .object_index         = object_index,
            .mesh_primitive_index = entry.mesh_primitive_index
        };
    }
    return Draw_list_published_entry{};
}

void Draw_list_scene::request_lod_level_capture(const std::span<const Draw_list_object_id> objects, const std::optional<uint64_t> frame_index)
{
    assert_main_thread();
    const std::lock_guard<std::mutex> lock{m_lod_capture_mutex};
    m_lod_capture_requested    = true;
    m_lod_capture_complete     = false;
    m_lod_capture_awaits_gpu   = false;
    m_lod_capture_objects.assign(objects.begin(), objects.end());
    m_lod_capture_target_frame = frame_index;
}

auto Draw_list_scene::poll_lod_level_capture(Lod_level_capture& out) -> Cull_classification_check_state
{
    assert_main_thread();
    const std::lock_guard<std::mutex> lock{m_lod_capture_mutex};
    if (m_lod_capture_complete) {
        m_lod_capture_complete = false;
        out = std::move(m_lod_capture);
        m_lod_capture = Lod_level_capture{};
        return Cull_classification_check_state::complete;
    }
    return m_lod_capture_requested ? Cull_classification_check_state::pending : Cull_classification_check_state::idle;
}

void Draw_list_scene::capture_lod_levels(const Draw_list_slot& slot, const Lod_level_slot& level_slot)
{
    const std::lock_guard<std::mutex> lock{m_lod_capture_mutex};
    // An earlier frame's capture waiting for its GPU levels is the one.
    if (!m_lod_capture_requested || m_lod_capture_awaits_gpu) {
        return;
    }
    if (m_lod_capture_target_frame.has_value()) {
        if (level_slot.frame_index < m_lod_capture_target_frame.value()) {
            return;
        }
        if (level_slot.frame_index > m_lod_capture_target_frame.value()) {
            m_lod_capture_requested = false; // the frame passed unclassified: dropped
            return;
        }
    }
    // A diagnostic path: it may allocate.
    Lod_level_capture& capture = m_lod_capture;
    capture = Lod_level_capture{};
    capture.frame_index           = level_slot.frame_index;
    capture.active                = slot.lod_active;
    capture.settings              = slot.lod_settings;
    capture.column_overflow_count = m_lod_column_overflow_count;
    capture.history_restart_count = m_lod_history_restart_count;
    capture.history_shift_count   = m_lod_history_shift_count;
    capture.levels_from_gpu       = m_lod_levels_retired;
    capture.has_retired_frame     = m_lod_retired_levels.valid;
    capture.retired_frame_index   = m_lod_retired_levels.frame_index;
    for (uint32_t column = 0; column < m_lod_column_count; ++column) {
        const Lod_column& lod_column = m_lod_columns[column];
        capture.columns.push_back(
            Lod_level_capture_column{
                .column            = column,
                .view              = lod_column.view,
                .previous_column   = m_lod_previous_columns[column],
                .lod_view          = m_cull_views[lod_column.view].lod_view.value(),
                .purpose           = lod_column.purpose,
                .color_column_mask = lod_column.color_column_mask,
                .changed_entries   = lod_column.changed_entries,
                .change            = (lod_column.purpose == Draw_purpose::shadow) ? lod_column.change : Lod_column_change::none
            }
        );
    }
    for (std::size_t view_index = 0, end = m_cull_views.size(); view_index < end; ++view_index) {
        const Cull_view_tests& view = m_cull_views[view_index];
        if ((m_cull_view_lod_shadow_modes[view_index] == Lod_shadow_mode::template_range) && ((view.kind != Cull_view_kind::cube_face) || (view.cube_face == 0))) {
            capture.template_views.push_back(
                Lod_level_capture_template_view{
                    .view    = static_cast<uint32_t>(view_index),
                    .lod_key = view.lod_view.value().lod_key
                }
            );
        }
    }
    for (std::size_t list_index = 0, list_end = slot.lists.size(); list_index < list_end; ++list_index) {
        const Draw_list&             draw_list   = slot.lists[list_index];
        const std::size_t            entry_count = draw_list.entries.size();
        const std::vector<uint32_t>& words       = level_slot.lists[list_index];
        for (std::size_t i = 0; i < entry_count; ++i) {
            const Draw_list_entry& entry = draw_list.entries[i];
            const bool captured = std::ranges::any_of(
                m_lod_capture_objects,
                [&entry](const Draw_list_object_id& object) -> bool { return object.index == entry.object_index; }
            );
            if (!captured) {
                continue;
            }
            Lod_level_capture_entry& out = capture.entries.emplace_back();
            out.object_index         = entry.object_index;
            out.list_index           = static_cast<uint32_t>(list_index);
            out.entry_index          = static_cast<uint32_t>(i);
            out.global_entry_index   = slot.entry_offsets[list_index] + static_cast<uint32_t>(i);
            out.purpose              = draw_list.key.purpose;
            out.mesh_primitive_index = entry.mesh_primitive_index;
            out.center               = glm::vec3{draw_list.bounds.center_x[i], draw_list.bounds.center_y[i], draw_list.bounds.center_z[i]};
            out.extent               = glm::vec3{draw_list.bounds.extent_x[i], draw_list.bounds.extent_y[i], draw_list.bounds.extent_z[i]};
            out.max_axis_scale       = draw_list.bounds.max_axis_scale[i];
            out.lod_table_index      = entry.lod_table_index;
            out.lod_word             = entry.lod_word;
            // A list without level words (a frame without columns, or the
            // GPU's levels, filled in once the frame completed) has none
            // yet.
            if (words.empty()) {
                continue;
            }
            for (const Lod_level_capture_column& column : capture.columns) {
                const std::size_t word_index = ((column.column / 8) * entry_count) + i;
                ERHE_VERIFY(word_index < words.size());
                out.levels.push_back((words[word_index] >> (4u * (column.column % 8))) & 0xfu);
            }
        }
    }
    // The GPU's levels and changes of the frame, read back once it
    // completed (decode_completed_lod_levels()).
    if (m_lod_levels_retired) {
        m_lod_capture_awaits_gpu  = true;
        m_lod_capture_frame_index = level_slot.frame_index;
        return;
    }
    m_lod_capture_requested = false;
    m_lod_capture_complete  = true;
}

auto Draw_list_scene::has_drawable_entries(
    const uint64_t                               frame_index,
    const Draw_purpose                           purpose,
    const std::span<const erhe::scene::Layer_id> layers,
    const Draw_blending_selection                blending,
    const erhe::Item_filter&                     filter
) const -> bool
{
    assert_render_phase();
    for (const Draw_list& draw_list : get_published_draw_lists(frame_index)) {
        const Draw_list_key& key = draw_list.key;
        if ((key.purpose != purpose) || draw_list.entries.empty()) {
            continue;
        }
        if (!is_blending_class_selected(blending, key.blending)) {
            continue;
        }
        if (!is_layer_selected(layers, key.layer_id)) {
            continue;
        }
        for (const Draw_list_entry& entry : draw_list.entries) {
            if (filter(entry.flag_bits)) {
                return true;
            }
        }
    }
    return false;
}

auto Draw_list_scene::get_filtered_entry_count(
    const uint64_t                               frame_index,
    const Draw_purpose                           purpose,
    const std::span<const erhe::scene::Layer_id> layers,
    const erhe::Item_filter&                     filter
) const -> std::size_t
{
    assert_render_phase();
    std::size_t count = 0;
    for (const Draw_list& draw_list : get_published_draw_lists(frame_index)) {
        const Draw_list_key& key = draw_list.key;
        if ((key.purpose != purpose) || !is_layer_selected(layers, key.layer_id)) {
            continue;
        }
        for (const Draw_list_entry& entry : draw_list.entries) {
            if (filter(entry.flag_bits)) {
                ++count;
            }
        }
    }
    return count;
}

auto Draw_list_scene::draw_color(const Draw_color_parameters& parameters) -> Draw_statistics
{
    ERHE_PROFILE_FUNCTION();
    assert_render_phase();

    Draw_statistics statistics{};
    const Color_pipeline_selection& selection = parameters.selection;
    ERHE_VERIFY(selection.render_pass != nullptr);
    ERHE_VERIFY(selection.base_render_pipeline != nullptr);

    // Shared records (doc/erhe/draw_list_renderer.md "Record upload"): the
    // color passes bind the frame's shared records of each chunk like the
    // shadow passes; the pass's color and size settings reach no draw-list
    // shader variant (reads_record_pass_fields(), verified at resolution).
    const Draw_record_layout color_record_layout = (m_record_upload == Record_upload::shared)
        ? Draw_record_layout::chunk_entries
        : Draw_record_layout::packed;

    set_color_environment(selection.environment);
    const std::vector<Draw_list>& draw_lists = get_published_draw_lists(parameters.frame_index);
    verify_cull_view_classified(parameters.frame_index, parameters.cull_view);

    // The frame's GPU command generation covers the pass when it registered
    // a selection and the frame generated and prepared the color jobs
    // (Cull_classification::gpu on a device with draw indirect count): the
    // pass draws the selection's commands with the count draw.
    const bool gpu_commands =
        (parameters.command_selection != Command_selection_id::none) &&
        (m_gpu_command_buffer != nullptr) &&
        (m_gpu_color_indirect_count_draw_set.draws != nullptr);
    if (gpu_commands) {
        ERHE_VERIFY(color_record_layout == Draw_record_layout::chunk_entries);
        const std::size_t selection_index = static_cast<std::size_t>(parameters.command_selection);
        ERHE_VERIFY(selection_index < m_color_selections.size());
        const Color_selection_record& command_selection = m_color_selections[selection_index];
        ERHE_VERIFY(command_selection.cull_view == parameters.cull_view);
        ERHE_VERIFY(command_selection.filter == selection.filter);
        ERHE_VERIFY(command_selection.blending == selection.blending);
        ERHE_VERIFY(command_selection.primitive_buffer == &parameters.primitive_buffer);
        ERHE_VERIFY(std::ranges::equal(std::span<const erhe::scene::Layer_id>{m_color_selection_layers.data() + command_selection.layer_begin, command_selection.layer_count}, selection.layers));
    }
    const Draw_command_source command_source = gpu_commands ? Draw_command_source::gpu_generated : Draw_command_source::cpu_written;

    // Classes draw in erhe::primitive::blending_class_draw_order: every
    // discarding (alpha tested) list after every opaque one.
    for (const erhe::primitive::Blending_class blending : erhe::primitive::blending_class_draw_order) {
        if (!is_blending_class_selected(selection.blending, blending)) {
            continue;
        }
        for (std::size_t list_index = 0, list_end = draw_lists.size(); list_index < list_end; ++list_index) {
            const Shader_variant_resolution resolution = select_color_list(selection, parameters.frame_index, blending, list_index);
            const erhe::graphics::Reloadable_shader_stages* const stages = resolution.stages;
            if (stages == nullptr) {
                continue;
            }
            const Draw_list&     draw_list = draw_lists[list_index];
            const Draw_list_key& key       = draw_list.key;
            note_drawn(resolution, parameters.frame_index);
            const erhe::graphics::Render_pipeline_variant_arguments arguments = get_color_pipeline_arguments(selection, key, stages->shader_stages);
            erhe::graphics::Render_pipeline* render_pipeline = selection.base_render_pipeline->find_pipeline_for(arguments);
            if (render_pipeline == nullptr) {
                if (is_failed_pipeline(list_index, *selection.base_render_pipeline, stages->shader_stages, selection.base_render_pipeline->get_variant_key(arguments))) {
                    continue;
                }
                add_color_pipelines(selection, parameters.frame_index, m_draw_pipeline_batch);
                create_draw_pipelines(*selection.base_render_pipeline);
                render_pipeline = selection.base_render_pipeline->get_pipeline_for(arguments);
            }
            if (render_pipeline == nullptr) {
                add_failed_pipeline(list_index, *selection.base_render_pipeline, stages->shader_stages, selection.base_render_pipeline->get_variant_key(arguments));
                log_draw_list->warn("No render pipeline for draw list {}: {}", list_index, key.describe());
                continue;
            }
            // Keep the label cheap: Shader_key::describe() is a multi-line
            // define dump and would dominate the per-list CPU cost.
            m_list_label.clear();
            fmt::format_to(std::back_inserter(m_list_label), "draw list {} {} {} layer={} entries={}", list_index, c_str(key.mobility), c_str(key.blending), key.layer_id, draw_list.entries.size());
            erhe::graphics::Scoped_debug_group list_scope{parameters.render_encoder.get_command_buffer(), std::string_view{m_list_label}};
            draw_list_chunks(
                draw_list,
                parameters.render_encoder,
                *render_pipeline,
                parameters.primitive_buffer,
                parameters.draw_indirect_buffer,
                parameters.primitive_settings,
                selection.filter,
                list_index,
                parameters.cull_view,
                color_record_layout,
                command_source,
                gpu_commands ? parameters.command_selection : Command_selection_id::none,
                parameters.frame_index,
                statistics
            );
        }
    }
    return statistics;
}

auto Draw_list_scene::draw_shadow(const Draw_shadow_parameters& parameters) -> Draw_statistics
{
    ERHE_PROFILE_FUNCTION();
    assert_render_phase();

    Draw_statistics statistics{};
    const Shadow_pipeline_selection& selection = parameters.selection;
    ERHE_VERIFY(selection.render_pass != nullptr);
    ERHE_VERIFY(selection.base_render_pipeline != nullptr);
    ERHE_VERIFY(selection.color_blend != nullptr);
    const std::vector<Draw_list>& draw_lists = get_published_draw_lists(parameters.frame_index);
    verify_cull_view_classified(parameters.frame_index, parameters.cull_view);

    // The frame's GPU command generation covers every culled shadow pass
    // (doc/plans/culling.md phase 6): its commands were generated for the
    // selection set_shadow_command_selection() recorded, which this pass
    // must draw.
    const bool gpu_commands =
        has_gpu_shadow_commands(parameters.frame_index) &&
        (parameters.cull_view != Cull_view::none);
    // The view's commands and CPU classification are its casters'.
    if (parameters.cull_view != Cull_view::none) {
        ERHE_VERIFY(parameters.filter == m_cull_views[static_cast<std::size_t>(parameters.cull_view)].caster_filter);
    }
    if (gpu_commands) {
        ERHE_VERIFY(std::ranges::equal(selection.layers, m_shadow_selection_layers));
        ERHE_VERIFY(&parameters.primitive_buffer == m_shadow_selection_primitive_buffer);
    }
    const Draw_command_source command_source = gpu_commands ? Draw_command_source::gpu_generated : Draw_command_source::cpu_written;

    for (std::size_t list_index = 0, list_end = draw_lists.size(); list_index < list_end; ++list_index) {
        const Shader_variant_resolution resolution = select_shadow_list(selection, parameters.frame_index, list_index);
        const erhe::graphics::Reloadable_shader_stages* const stages = resolution.stages;
        if (stages == nullptr) {
            continue;
        }
        const Draw_list&     draw_list = draw_lists[list_index];
        const Draw_list_key& key       = draw_list.key;
        note_drawn(resolution, parameters.frame_index);
        const erhe::graphics::Render_pipeline_variant_arguments arguments = get_shadow_pipeline_arguments(selection, key, stages->shader_stages);
        erhe::graphics::Render_pipeline* render_pipeline = selection.base_render_pipeline->find_pipeline_for(arguments);
        if (render_pipeline == nullptr) {
            if (is_failed_pipeline(list_index, *selection.base_render_pipeline, stages->shader_stages, selection.base_render_pipeline->get_variant_key(arguments))) {
                continue;
            }
            add_shadow_pipelines(selection, parameters.frame_index, m_draw_pipeline_batch);
            create_draw_pipelines(*selection.base_render_pipeline);
            render_pipeline = selection.base_render_pipeline->get_pipeline_for(arguments);
        }
        if (render_pipeline == nullptr) {
            add_failed_pipeline(list_index, *selection.base_render_pipeline, stages->shader_stages, selection.base_render_pipeline->get_variant_key(arguments));
            log_draw_list->warn("No shadow render pipeline for draw list {}: {}", list_index, key.describe());
            continue;
        }
        m_list_label.clear();
        fmt::format_to(std::back_inserter(m_list_label), "shadow draw list {} {} {} layer={} entries={}", list_index, c_str(key.mobility), c_str(selection.sub_variant), key.layer_id, draw_list.entries.size());
        erhe::graphics::Scoped_debug_group list_scope{parameters.render_encoder.get_command_buffer(), std::string_view{m_list_label}};
        const std::size_t entry_count_before = statistics.entry_count;
        draw_list_chunks(
            draw_list,
            parameters.render_encoder,
            *render_pipeline,
            parameters.primitive_buffer,
            parameters.draw_indirect_buffer,
            Primitive_interface_settings{},
            parameters.filter,
            list_index,
            parameters.cull_view,
            (m_record_upload == Record_upload::shared) ? Draw_record_layout::chunk_entries : Draw_record_layout::packed,
            command_source,
            Command_selection_id::none,
            parameters.frame_index,
            statistics
        );
        if (key.primitive_key.get(Shader_bool::USE_WIND)) {
            // GPU-generated commands count nothing on the CPU: the CPU masks name the entries they draw.
            const bool drew = gpu_commands
                ? has_view_entries(draw_list, list_index, parameters.cull_view, parameters.filter)
                : (statistics.entry_count > entry_count_before);
            statistics.wind_casters = statistics.wind_casters || drew;
        }
    }
    return statistics;
}

auto Draw_list_scene::select_color_list(
    const Color_pipeline_selection&       selection,
    const uint64_t                        frame_index,
    const erhe::primitive::Blending_class blending,
    const std::size_t                     list_index
) -> Shader_variant_resolution
{
    const std::vector<Draw_list>& draw_lists = get_published_draw_lists(frame_index);
    const Draw_list&     draw_list = draw_lists[list_index];
    const Draw_list_key& key       = draw_list.key;
    if ((key.purpose != Draw_purpose::color) || (key.blending != blending) || draw_list.entries.empty()) {
        return {};
    }
    if (!is_layer_selected(selection.layers, key.layer_id)) {
        return {};
    }
    // R17 / R19: a list's first color draw (and the first after an
    // environment change) resolves every enumerated view configuration; a
    // configuration outside that set resolves lazily here, once.
    Draw_list_resolutions& resolutions = get_resolutions(list_index, draw_list);
    if (resolutions.color.empty()) {
        resolve_color_list(resolutions, draw_list);
    }
    const std::size_t resolution_count_before = resolutions.color.size();
    const Shader_variant_resolution resolution = resolve_color_stages(
        resolutions,
        draw_list,
        selection.multiview_count,
        selection.overdraw,
        is_layer_selected(selection.shader_debug_layers, key.layer_id) ? selection.shader_debug : Shader_debug::none,
        selection.sub_variant
    );
    if (resolutions.color.size() != resolution_count_before) {
        count_lazy_resolution();
    }
    return resolution;
}

auto Draw_list_scene::select_shadow_list(const Shadow_pipeline_selection& selection, const uint64_t frame_index, const std::size_t list_index) -> Shader_variant_resolution
{
    const std::vector<Draw_list>& draw_lists = get_published_draw_lists(frame_index);
    const Draw_list&     draw_list = draw_lists[list_index];
    const Draw_list_key& key       = draw_list.key;
    if ((key.purpose != Draw_purpose::shadow) || draw_list.entries.empty()) {
        return {};
    }
    if (key.caster_class != get_shadow_caster_class(selection.sub_variant)) {
        return {};
    }
    if (!is_layer_selected(selection.layers, key.layer_id)) {
        return {};
    }
    Draw_list_resolutions& resolutions = get_resolutions(list_index, draw_list);
    return resolve_shadow_stages(resolutions, draw_list, selection.sub_variant);
}

auto Draw_list_scene::get_color_pipeline_arguments(
    const Color_pipeline_selection&      selection,
    const Draw_list_key&                 key,
    const erhe::graphics::Shader_stages& stages
) const -> erhe::graphics::Render_pipeline_variant_arguments
{
    const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(key.buffer_set.vertex_input_key);
    return erhe::graphics::Render_pipeline_variant_arguments{
        .render_pass_desc = &selection.render_pass->get_descriptor(),
        .color_blend      = (key.blending == erhe::primitive::Blending_class::translucent)
            ? &erhe::graphics::Color_blend_state::color_blend_premultiplied
            : &erhe::graphics::Color_blend_state::color_blend_disabled,
        .shader_stages    = &stages,
        .vertex_input     = vertex_input.vertex_input.get(),
        .vertex_format    = &vertex_input.vertex_format,
        .front_face_flip  = key.negative_determinant ? erhe::graphics::Front_face_flip::enabled : erhe::graphics::Front_face_flip::disabled,
        .face_culling     = key.double_sided ? erhe::graphics::Face_culling::disabled : erhe::graphics::Face_culling::base,
        // The color passes can draw GPU-generated commands (as the shadow
        // passes do): on Metal their fragment functions read every texture
        // and sampler from argument buffers (doc/erhe/metal_backend.md "Two
        // Sampler Binding Paths").
        .indirect_count_draws = erhe::graphics::Indirect_count_draw_support::enabled
    };
}

auto Draw_list_scene::get_shadow_pipeline_arguments(
    const Shadow_pipeline_selection&     selection,
    const Draw_list_key&                 key,
    const erhe::graphics::Shader_stages& stages
) const -> erhe::graphics::Render_pipeline_variant_arguments
{
    const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(key.buffer_set.vertex_input_key);
    const bool flip = (key.negative_determinant != (selection.winding == Shadow_pass_winding::reversed));
    return erhe::graphics::Render_pipeline_variant_arguments{
        .render_pass_desc        = &selection.render_pass->get_descriptor(),
        .color_blend             = selection.color_blend,
        .shader_stages           = &stages,
        .vertex_input            = vertex_input.vertex_input.get(),
        .vertex_format           = &vertex_input.vertex_format,
        .front_face_flip         = flip ? erhe::graphics::Front_face_flip::enabled : erhe::graphics::Front_face_flip::disabled,
        .face_culling            = key.double_sided ? erhe::graphics::Face_culling::disabled : erhe::graphics::Face_culling::base,
        .indirect_count_draws    = erhe::graphics::Indirect_count_draw_support::disabled,
        .color_blend_attachments = selection.color_blend_attachments
    };
}

void Draw_list_scene::add_color_pipelines(const Color_pipeline_selection& selection, const uint64_t frame_index, Render_pipeline_batch& batch)
{
    ERHE_PROFILE_FUNCTION();
    const std::vector<Draw_list>& draw_lists = get_published_draw_lists(frame_index);
    bool has_pipelines = false;
    for (const erhe::primitive::Blending_class blending : erhe::primitive::blending_class_draw_order) {
        if (!is_blending_class_selected(selection.blending, blending)) {
            continue;
        }
        for (std::size_t list_index = 0, list_end = draw_lists.size(); list_index < list_end; ++list_index) {
            const Shader_variant_resolution resolution = select_color_list(selection, frame_index, blending, list_index);
            if (resolution.stages != nullptr) {
                batch.add(*selection.base_render_pipeline, get_color_pipeline_arguments(selection, draw_lists[list_index].key, resolution.stages->shader_stages));
                has_pipelines = true;
            }
        }
    }
    if (has_pipelines && m_content_pipelines_callback) {
        m_content_pipelines_callback();
    }
}

void Draw_list_scene::add_shadow_pipelines(const Shadow_pipeline_selection& selection, const uint64_t frame_index, Render_pipeline_batch& batch)
{
    ERHE_PROFILE_FUNCTION();
    const std::vector<Draw_list>& draw_lists = get_published_draw_lists(frame_index);
    for (std::size_t list_index = 0, list_end = draw_lists.size(); list_index < list_end; ++list_index) {
        const Shader_variant_resolution resolution = select_shadow_list(selection, frame_index, list_index);
        if (resolution.stages != nullptr) {
            batch.add(*selection.base_render_pipeline, get_shadow_pipeline_arguments(selection, draw_lists[list_index].key, resolution.stages->shader_stages));
        }
    }
}

auto Draw_list_scene::is_failed_pipeline(
    const std::size_t                           list_index,
    const erhe::graphics::Base_render_pipeline& base,
    const erhe::graphics::Shader_stages&        shader_stages,
    const uint64_t                              variant_key
) const -> bool
{
    const std::vector<Draw_list_failed_pipeline>& failed_pipelines = m_resolutions[list_index].failed_pipelines;
    return std::any_of(
        failed_pipelines.begin(), failed_pipelines.end(),
        [&base, &shader_stages, variant_key](const Draw_list_failed_pipeline& failed) -> bool {
            return
                (failed.base == &base) &&
                (failed.shader_stages == &shader_stages) &&
                (failed.variant_key == variant_key) &&
                (failed.reload_serial == shader_stages.get_reload_serial());
        }
    );
}

void Draw_list_scene::add_failed_pipeline(
    const std::size_t                           list_index,
    const erhe::graphics::Base_render_pipeline& base,
    const erhe::graphics::Shader_stages&        shader_stages,
    const uint64_t                              variant_key
)
{
    std::vector<Draw_list_failed_pipeline>& failed_pipelines = m_resolutions[list_index].failed_pipelines;
    std::erase_if(
        failed_pipelines,
        [&base, &shader_stages, variant_key](const Draw_list_failed_pipeline& failed) -> bool {
            return (failed.base == &base) && (failed.shader_stages == &shader_stages) && (failed.variant_key == variant_key); // of an earlier reload
        }
    );
    failed_pipelines.push_back(
        Draw_list_failed_pipeline{
            .base          = &base,
            .shader_stages = &shader_stages,
            .variant_key   = variant_key,
            .reload_serial = shader_stages.get_reload_serial()
        }
    );
}

void Draw_list_scene::create_draw_pipelines(const erhe::graphics::Base_render_pipeline& base)
{
    const Render_pipeline_batch_result result = m_draw_pipeline_batch.create();
    log_draw_list->info(
        "'{}': {} render pipeline(s) of a draw created {} in {:.1f} ms",
        base.data.debug_label.data(),
        result.count,
        result.together ? "together" : "in turn",
        result.ms
    );
}

auto Draw_list_scene::begin_collect_request(const uint64_t frame_index, const uint64_t selection_hash) -> bool
{
    // As begin_pipeline_request() decides for the walk after this collect pass, which has not begun its frame yet.
    const bool walk_began = (frame_index == m_pipeline_request_frame);
    if (frame_index != m_collect_request_frame) {
        m_collect_request_frame = frame_index;
        m_collect_request_index = 0;
        const Draw_list_slot& slot = get_published_slot(frame_index);
        const uint64_t list_serial = erhe::hash::hash(slot.flag_serial, slot.entry_layout_serial);
        m_collect_request_all =
            (list_serial != m_pipeline_walk_list_serial) ||
            (m_resolution_serial != m_pipeline_walk_resolution_serial);
    }
    const std::vector<uint64_t>& previous = walk_began ? m_previous_pipeline_request_hashes : m_pipeline_request_hashes;
    const std::size_t index = m_collect_request_index++;
    return
        m_collect_request_all ||
        (index >= previous.size()) ||
        (previous[index] != selection_hash);
}

auto Draw_list_scene::begin_pipeline_request(const uint64_t frame_index, const uint64_t selection_hash, const Pipeline_request_pass pass) -> bool
{
    if (pass == Pipeline_request_pass::collect) {
        return begin_collect_request(frame_index, selection_hash);
    }
    if (frame_index != m_pipeline_request_frame) {
        m_pipeline_request_frame = frame_index;
        std::swap(m_pipeline_request_hashes, m_previous_pipeline_request_hashes);
        m_pipeline_request_hashes.clear();
        // Every selection walks when the lists or their resolutions changed since the last walk.
        const Draw_list_slot& slot = get_published_slot(frame_index);
        const uint64_t list_serial = erhe::hash::hash(slot.flag_serial, slot.entry_layout_serial);
        m_pipeline_request_all =
            (list_serial != m_pipeline_walk_list_serial) ||
            (m_resolution_serial != m_pipeline_walk_resolution_serial);
    }
    const std::size_t index = m_pipeline_request_hashes.size();
    m_pipeline_request_hashes.push_back(selection_hash);
    // A selection the frame before did not make at this position walks.
    return
        m_pipeline_request_all ||
        (index >= m_previous_pipeline_request_hashes.size()) ||
        (m_previous_pipeline_request_hashes[index] != selection_hash);
}

void Draw_list_scene::end_pipeline_walk(const uint64_t frame_index, const Pipeline_request_pass pass)
{
    if (pass == Pipeline_request_pass::collect) {
        return;
    }
    const Draw_list_slot& slot = get_published_slot(frame_index);
    m_pipeline_walk_list_serial       = erhe::hash::hash(slot.flag_serial, slot.entry_layout_serial);
    m_pipeline_walk_resolution_serial = m_resolution_serial;
    ++m_pipeline_request_walk_count;
}

namespace {

[[nodiscard]] auto hash_layers(const std::span<const erhe::scene::Layer_id> layers, const uint64_t seed) -> uint64_t
{
    const uint64_t v = erhe::hash::hash(static_cast<uint64_t>(layers.size()), seed);
    return layers.empty() ? v : erhe::hash::hash(layers.data(), layers.size_bytes(), v);
}

[[nodiscard]] auto hash_render_pass_format(const erhe::graphics::Render_pass& render_pass, const uint64_t seed) -> uint64_t
{
    const erhe::graphics::Render_pass_format format = erhe::graphics::make_render_pass_format(render_pass.get_descriptor());
    uint64_t v = erhe::hash::hash(static_cast<uint64_t>(format.color_attachment_count), seed);
    v = erhe::hash::hash(format.color_attachment_formats.data(), sizeof(format.color_attachment_formats), v);
    v = erhe::hash::hash(static_cast<uint64_t>(format.depth_attachment_format), v);
    v = erhe::hash::hash(static_cast<uint64_t>(format.stencil_attachment_format), v);
    v = erhe::hash::hash(static_cast<uint64_t>(format.sample_count), v);
    v = erhe::hash::hash(static_cast<uint64_t>(format.view_mask), v);
    return erhe::hash::hash(static_cast<uint64_t>(format.fragment_density_map ? 1u : 0u), v);
}

[[nodiscard]] auto hash_filter(const erhe::Item_filter& filter, const uint64_t seed) -> uint64_t
{
    uint64_t v = erhe::hash::hash(filter.require_all_bits_set, seed);
    v = erhe::hash::hash(filter.require_at_least_one_bit_set, v);
    v = erhe::hash::hash(filter.require_all_bits_clear, v);
    return erhe::hash::hash(filter.require_at_least_one_bit_clear, v);
}

[[nodiscard]] auto hash_pointer(const void* const pointer, const uint64_t seed) -> uint64_t
{
    return erhe::hash::hash(static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)), seed);
}

} // anonymous namespace

void Draw_list_scene::request_color_pipelines(const Color_pipeline_selection& selection, const uint64_t frame_index, Render_pipeline_batch& batch)
{
    ERHE_PROFILE_FUNCTION();
    assert_render_phase();
    ERHE_VERIFY(selection.render_pass != nullptr);
    ERHE_VERIFY(selection.base_render_pipeline != nullptr);
    uint64_t v = erhe::hash::hash(uint64_t{1});
    v = hash_pointer(selection.base_render_pipeline, v);
    v = hash_render_pass_format(*selection.render_pass, v);
    v = hash_filter(selection.filter, v);
    v = hash_layers(selection.layers, v);
    v = erhe::hash::hash(static_cast<uint64_t>(selection.blending), v);
    v = erhe::hash::hash(static_cast<uint64_t>(selection.multiview_count), v);
    v = erhe::hash::hash(static_cast<uint64_t>(selection.overdraw), v);
    v = erhe::hash::hash(static_cast<uint64_t>(selection.shader_debug), v);
    v = hash_layers(selection.shader_debug_layers, v);
    v = erhe::hash::hash(static_cast<uint64_t>(selection.sub_variant), v);
    v = erhe::hash::hash(make_environment_key(selection.environment).get_hash(), v);
    if (!begin_pipeline_request(frame_index, v, batch.get_request_pass())) {
        return;
    }
    // As the draw: a pass none of whose entries passes its filter draws nothing (Draw_list_renderer::render()).
    if (has_drawable_entries(frame_index, Draw_purpose::color, selection.layers, selection.blending, selection.filter)) {
        set_color_environment(selection.environment);
        add_color_pipelines(selection, frame_index, batch);
    }
    end_pipeline_walk(frame_index, batch.get_request_pass());
}

void Draw_list_scene::request_shadow_pipelines(const Shadow_pipeline_selection& selection, const uint64_t frame_index, Render_pipeline_batch& batch)
{
    ERHE_PROFILE_FUNCTION();
    assert_render_phase();
    ERHE_VERIFY(selection.render_pass != nullptr);
    ERHE_VERIFY(selection.base_render_pipeline != nullptr);
    ERHE_VERIFY(selection.color_blend != nullptr);
    uint64_t v = erhe::hash::hash(uint64_t{2});
    v = hash_pointer(selection.base_render_pipeline, v);
    v = hash_render_pass_format(*selection.render_pass, v);
    v = hash_pointer(selection.color_blend, v);
    v = hash_pointer(selection.color_blend_attachments, v);
    v = hash_layers(selection.layers, v);
    v = erhe::hash::hash(static_cast<uint64_t>(selection.sub_variant), v);
    v = erhe::hash::hash(static_cast<uint64_t>(selection.winding), v);
    if (!begin_pipeline_request(frame_index, v, batch.get_request_pass())) {
        return;
    }
    add_shadow_pipelines(selection, frame_index, batch);
    end_pipeline_walk(frame_index, batch.get_request_pass());
}

auto Draw_list_scene::supports_pvs_faces() const -> bool
{
    return m_record_upload == Record_upload::shared;
}

void Draw_list_scene::get_published_pvs_entry_columns(const uint64_t frame_index, std::vector<uint32_t>& out) const
{
    assert_render_phase();
    const Draw_list_slot& slot = get_published_slot(frame_index);
    out.assign(slot.entry_count, erhe::scene::Pvs_database::untracked_column);
    ERHE_VERIFY(slot.entry_offsets.size() == slot.lists.size());
    for (std::size_t list_index = 0, end = slot.lists.size(); list_index < end; ++list_index) {
        const Draw_list& draw_list = slot.lists[list_index];
        const uint32_t   offset    = slot.entry_offsets[list_index];
        ERHE_VERIFY(draw_list.pvs_columns.size() == draw_list.entries.size());
        ERHE_VERIFY((static_cast<std::size_t>(offset) + draw_list.pvs_columns.size()) <= out.size());
        std::copy(draw_list.pvs_columns.begin(), draw_list.pvs_columns.end(), out.begin() + offset);
    }
}

auto Draw_list_scene::draw_pvs_face(const Draw_pvs_face_parameters& parameters) -> Draw_statistics
{
    ERHE_PROFILE_FUNCTION();
    assert_render_phase();

    Draw_statistics statistics{};
    ERHE_VERIFY(parameters.render_pass != nullptr);
    // The chunk_entries layout: a command names its record by first_instance
    // (the entry's index in the chunk), which the shader adds to the chunk's
    // first entry index.
    ERHE_VERIFY(supports_pvs_faces());
    const Draw_list_slot&         slot       = get_published_slot(parameters.frame_index);
    const std::vector<Draw_list>& draw_lists = slot.lists;
    verify_cull_view_classified(parameters.frame_index, parameters.cull_view);
    // The entry indices travel as exact floats (the records' color.x).
    ERHE_VERIFY(slot.entry_count < (uint32_t{1} << 24));

    const std::size_t max_per_chunk = get_records_per_chunk(parameters.primitive_buffer);
    // Every opaque list, then every alpha-tested one (the color passes'
    // erhe::primitive::blending_class_draw_order); translucent entries are
    // never in the static set (doc/plans/pvs.md D3).
    for (const erhe::primitive::Blending_class blending : erhe::primitive::blending_class_draw_order) {
        if (blending == erhe::primitive::Blending_class::translucent) {
            continue;
        }
        for (std::size_t list_index = 0, list_end = draw_lists.size(); list_index < list_end; ++list_index) {
            const Draw_list&     draw_list = draw_lists[list_index];
            const Draw_list_key& key       = draw_list.key;
            if ((key.purpose != Draw_purpose::color) || (key.blending != blending) || draw_list.entries.empty()) {
                continue;
            }
            if (!is_layer_selected(parameters.layers, key.layer_id)) {
                continue;
            }
            const std::size_t entry_count = draw_list.entries.size();
            ERHE_VERIFY(draw_list.pvs_columns.size() == entry_count);

            // The pass decision per entry: the filter, a tracked column (the
            // static set), and the face's view bit (classify_cull_views()).
            const uint64_t* view_masks = nullptr;
            uint64_t        view_bit   = 0;
            if (parameters.cull_view != Cull_view::none) {
                const std::size_t view_index = static_cast<std::size_t>(parameters.cull_view);
                ERHE_VERIFY(list_index < m_cull_masks.size());
                const std::vector<uint64_t>& masks = m_cull_masks[list_index];
                ERHE_VERIFY(masks.size() >= (((view_index / 64) + 1) * entry_count));
                view_masks = masks.data() + ((view_index / 64) * entry_count);
                view_bit   = uint64_t{1} << (view_index % 64);
            }
            m_entry_passes.resize(entry_count);
            bool any_passing = false;
            for (std::size_t i = 0; i < entry_count; ++i) {
                bool passes =
                    parameters.filter(draw_list.entries[i].flag_bits) &&
                    (draw_list.pvs_columns[i] != erhe::scene::Pvs_database::untracked_column);
                if (passes && (view_masks != nullptr) && ((view_masks[i] & view_bit) == 0)) {
                    passes = false;
                    ++statistics.culled_count;
                }
                m_entry_passes[i] = passes ? 1 : 0;
                any_passing = any_passing || passes;
            }
            if (!any_passing) {
                continue;
            }

            Draw_list_resolutions& resolutions = get_resolutions(list_index, draw_list);
            const Shader_variant_resolution resolution = resolve_pvs_stages(resolutions, draw_list, parameters.sub_variant);
            const erhe::graphics::Reloadable_shader_stages* const stages = resolution.stages;
            if (stages == nullptr) {
                continue;
            }
            note_drawn(resolution, parameters.frame_index);
            const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(key.buffer_set.vertex_input_key);
            erhe::graphics::Render_pipeline* render_pipeline = parameters.base_render_pipeline.get_pipeline_for(
                parameters.render_pass->get_descriptor(),
                &erhe::graphics::Color_blend_state::color_writes_disabled,
                &stages->shader_stages,
                vertex_input.vertex_input.get(),
                &vertex_input.vertex_format,
                key.negative_determinant,
                key.double_sided
            );
            if (render_pipeline == nullptr) {
                log_draw_list->warn("No PVS render pipeline for draw list {}: {}", list_index, key.describe());
                continue;
            }
            m_list_label.clear();
            fmt::format_to(std::back_inserter(m_list_label), "PVS draw list {} {} {} layer={} entries={}", list_index, c_str(parameters.sub_variant), c_str(key.blending), key.layer_id, entry_count);
            erhe::graphics::Scoped_debug_group list_scope{parameters.render_encoder.get_command_buffer(), std::string_view{m_list_label}};

            erhe::graphics::Render_command_encoder& render_encoder = parameters.render_encoder;
            render_encoder.set_render_pipeline(*render_pipeline);
            render_encoder.set_index_buffer(m_mesh_memory.get_index_buffer(key.buffer_set.index_buffer));
            for (std::size_t stream_index = 0, stream_end = key.buffer_set.vertex_buffers.size(); stream_index < stream_end; ++stream_index) {
                render_encoder.set_vertex_buffer(m_mesh_memory.get_vertex_buffer(key.buffer_set.vertex_buffers[stream_index]), 0, static_cast<uint32_t>(stream_index));
            }
            const erhe::dataformat::Format index_format = m_mesh_memory.get_index_format(key.buffer_set.index_buffer);
            bool list_drew = false;
            for (std::size_t begin = 0; begin < entry_count; begin += max_per_chunk) {
                const std::size_t end = std::min(entry_count, begin + max_per_chunk);
                bool chunk_passing = false;
                for (std::size_t i = begin; i < end; ++i) {
                    if (m_entry_passes[i] != 0) {
                        chunk_passing = true;
                        break;
                    }
                }
                if (!chunk_passing) {
                    continue;
                }
                // Every record of the chunk, entry i at record i - begin, with
                // the pass color set to the chunk's first frame-local entry
                // index (the color the shader reads as its entry base).
                const float chunk_base = static_cast<float>(slot.entry_offsets[list_index] + static_cast<uint32_t>(begin));
                Primitive_interface_settings settings{};
                settings.color_source    = Primitive_color_source::constant_color;
                settings.constant_color0 = glm::vec4{chunk_base, 0.0f, 0.0f, 0.0f};
                settings.constant_color1 = settings.constant_color0;
                erhe::graphics::Ring_buffer_range primitive_range = parameters.primitive_buffer.update_records(draw_list, begin, end, settings);
                Draw_indirect_buffer_range draw_indirect_range = parameters.draw_indirect_buffer.update(
                    draw_list, begin, end, std::span<const std::uint8_t>{m_entry_passes}, Draw_record_layout::chunk_entries
                );
                const std::size_t command_count = draw_indirect_range.draw_indirect_count;
                ERHE_VERIFY(command_count > 0);
                parameters.primitive_buffer.bind(render_encoder, primitive_range);
                parameters.draw_indirect_buffer.bind(render_encoder, draw_indirect_range.range);
                render_encoder.multi_draw_indexed_primitives_indirect(
                    render_pipeline->get_create_info().base.input_assembly.primitive_topology,
                    index_format,
                    draw_indirect_range.range.get_byte_start_offset_in_buffer(),
                    command_count,
                    sizeof(erhe::graphics::Draw_indexed_primitives_indirect_command)
                );
                primitive_range.release();
                draw_indirect_range.range.release();
                statistics.entry_count     += command_count;
                statistics.draw_call_count += 1;
                list_drew = true;
            }
            if (list_drew) {
                statistics.draw_list_count += 1;
            }
        }
    }
    return statistics;
}

void Draw_list_scene::prepare_shadow_bounds(
    const Shadow_bounds_selection& selection,
    const uint64_t                 frame_index,
    const std::size_t              frames_in_flight
)
{
    ERHE_PROFILE_FUNCTION();
    assert_main_thread();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    ERHE_VERIFY(frames_in_flight > 0);

    // The slot count is the device's frames in flight, fixed for the
    // device's lifetime: sized once per track, so the render phase indexes a
    // vector that never reallocates.
    Shadow_bounds_track* track = nullptr;
    for (std::size_t i = 0; i < m_shadow_bounds_track_count; ++i) {
        if (m_shadow_bounds_tracks[i].caster_filter == selection.caster_filter) {
            track = &m_shadow_bounds_tracks[i];
            break;
        }
    }
    if (track == nullptr) {
        ERHE_VERIFY(m_shadow_bounds_track_count < max_shadow_bounds_tracks);
        Shadow_bounds_track& added = m_shadow_bounds_tracks[m_shadow_bounds_track_count];
        added.caster_filter = selection.caster_filter;
        added.slots.resize(frames_in_flight);
        const std::lock_guard<std::mutex> lock{m_shadow_bounds_track_mutex};
        ++m_shadow_bounds_track_count;
        track = &added;
    }
    ERHE_VERIFY(track->slots.size() == frames_in_flight);

    Shadow_bounds_slot& slot = track->slots[frame_index % frames_in_flight];
    slot.frame_index = frame_index;
    slot.prepared    = true;

    const bool same_selection =
        (slot.caster_filter == selection.caster_filter) &&
        std::equal(slot.layers.begin(), slot.layers.end(), selection.layers.begin(), selection.layers.end());
    if (same_selection && (slot.serial == m_shadow_bounds_serial)) {
        if (update_skinned_shadow_bounds(slot)) {
            return;
        }
        // A skinned object's posed bounds became valid or invalid, which
        // adds or drops it: a change of what the gather reads, so every
        // slot gathers again and the extents identity moves.
        mark_shadow_bounds_changed();
    }
    gather_shadow_bounds(selection, *track, slot);
}

auto Draw_list_scene::get_shadow_bounds(const uint64_t frame_index, const erhe::Item_filter& caster_filter) const -> const Shadow_bounds&
{
    assert_render_phase();
    std::size_t track_count = 0;
    {
        const std::lock_guard<std::mutex> lock{m_shadow_bounds_track_mutex};
        track_count = m_shadow_bounds_track_count;
    }
    for (std::size_t i = 0; i < track_count; ++i) {
        const Shadow_bounds_track& track = m_shadow_bounds_tracks[i];
        if (track.caster_filter != caster_filter) {
            continue;
        }
        const Shadow_bounds_slot& slot = track.slots[frame_index % track.slots.size()];
        // The prepare phase of this frame filled the slot (and the prepare
        // phase of no later frame has reused it yet).
        ERHE_VERIFY(slot.prepared && (slot.frame_index == frame_index));
        return slot.bounds;
    }
    ERHE_FATAL("get_shadow_bounds(): no bounds were prepared for this caster filter");
}

void Draw_list_scene::gather_shadow_bounds(const Shadow_bounds_selection& selection, Shadow_bounds_track& track, Shadow_bounds_slot& slot)
{
    ERHE_PROFILE_FUNCTION();

    ++m_shadow_bounds_gather_count;
    slot.layers.assign(selection.layers.begin(), selection.layers.end());
    slot.caster_filter = selection.caster_filter;
    slot.serial        = m_shadow_bounds_serial;

    // The same state and selection gather the same extents (the slots of
    // the frames in flight each gather them): one identity for all of them.
    const bool same_extents =
        (track.extents_serial != 0) &&
        (track.extents_bounds_serial == m_shadow_bounds_serial) &&
        std::equal(track.extents_layers.begin(), track.extents_layers.end(), selection.layers.begin(), selection.layers.end());
    if (!same_extents) {
        track.extents_serial        = ++m_extents_serial;
        track.extents_bounds_serial = m_shadow_bounds_serial;
        track.extents_layers.assign(selection.layers.begin(), selection.layers.end());
    }
    slot.bounds.extents_identity = Caster_extents_identity{.scene_instance = m_scene_instance, .serial = track.extents_serial};

    Shadow_bounds& bounds = slot.bounds;
    bounds.caster_world_aabbs.clear();
    bounds.receiver_world_aabbs.clear();
    bounds.caster_vertex_extents.clear();
    slot.skinned_objects.clear();

    constexpr uint64_t visible_active = erhe::Item_flags::visible | erhe::Item_flags::active;
    for (uint32_t object_index = 0, end = static_cast<uint32_t>(m_objects.size()); object_index < end; ++object_index) {
        const Draw_list_object& object = m_objects[object_index];
        if (!object.alive || object.locations.empty()) {
            continue;
        }
        if (!is_layer_selected(selection.layers, object.layer_id)) {
            continue;
        }
        if ((object.flag_bits & visible_active) != visible_active) {
            continue;
        }
        // A caster holds at least one shadow entry: classification already
        // left out the primitives that never cast (unlit when excluded,
        // translucent), so a mesh made only of those is a receiver only.
        bool is_caster = false;
        if (selection.caster_filter(object.flag_bits)) {
            for (const Draw_list_entry_location& location : object.locations) {
                if (m_draw_lists[location.draw_list_index].key.purpose == Draw_purpose::shadow) {
                    is_caster = true;
                    break;
                }
            }
        }
        const erhe::scene::Mesh* mesh = object.info.mesh.get();
        ERHE_VERIFY(mesh != nullptr);
        // Every entry of an object carries the object's world AABB; a skinned
        // object's entries carry none (its bounds follow the joints), so it
        // is bounded here from its posed joints, and again by every
        // update_skinned_shadow_bounds().
        const bool                      skinned        = (object.mobility == Draw_mobility::skinned);
        const Draw_list_entry_location& first_location = object.locations.front();
        const erhe::math::Aabb aabb = skinned
            ? mesh->get_aabb_world()
            : m_draw_lists[first_location.draw_list_index].entries[first_location.entry_index].world_aabb;
        const bool valid = aabb.is_valid_3d();
        Shadow_bounds_skinned_object skinned_object{.object_index = object_index, .valid = valid};
        if (valid) {
            skinned_object.receiver_position = static_cast<uint32_t>(bounds.receiver_world_aabbs.size());
            bounds.receiver_world_aabbs.push_back(aabb);
            if (is_caster) {
                skinned_object.caster_position = static_cast<uint32_t>(bounds.caster_world_aabbs.size());
                bounds.caster_world_aabbs.push_back(aabb);
                const glm::mat4 world_from_node = mesh->world_from_node();
                bounds.caster_vertex_extents.push_back(
                    Caster_vertex_extent{
                        .world_from_node_linear = glm::mat3{world_from_node},
                        .world_translation      = glm::vec3{world_from_node[3]},
                        .node_abs_extent        = object.node_abs_extent
                    }
                );
            }
        }
        if (skinned) {
            slot.skinned_objects.push_back(skinned_object);
        }
    }
}

auto Draw_list_scene::update_skinned_shadow_bounds(Shadow_bounds_slot& slot) const -> bool
{
    ERHE_PROFILE_FUNCTION();

    Shadow_bounds& bounds = slot.bounds;
    for (const Shadow_bounds_skinned_object& skinned_object : slot.skinned_objects) {
        const Draw_list_object&  object = m_objects[skinned_object.object_index];
        const erhe::scene::Mesh* mesh   = object.info.mesh.get();
        ERHE_VERIFY(mesh != nullptr);
        const erhe::math::Aabb aabb = mesh->get_aabb_world();
        if (aabb.is_valid_3d() != skinned_object.valid) {
            return false;
        }
        if (skinned_object.receiver_position != Shadow_bounds_skinned_object::none) {
            bounds.receiver_world_aabbs[skinned_object.receiver_position] = aabb;
        }
        if (skinned_object.caster_position != Shadow_bounds_skinned_object::none) {
            bounds.caster_world_aabbs[skinned_object.caster_position] = aabb;
        }
    }
    return true;
}

} // namespace erhe::scene_renderer
