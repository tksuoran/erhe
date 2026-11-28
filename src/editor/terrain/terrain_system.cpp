#include "terrain/terrain_system.hpp"
#include "terrain/terrain.hpp"

#include "app_context.hpp"
#include "assets/asset_manager.hpp"
#include "editor_log.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "scene/scene_root.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_item/item_host.hpp"
#include "erhe_primitive/buffer_info.hpp"
#include "erhe_primitive/lod.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace editor {

namespace {

using erhe::terrain::Chunk_mesh_buffers;

[[nodiscard]] auto make_chunk_soup(const Chunk_mesh_buffers& buffers) -> std::shared_ptr<erhe::primitive::Triangle_soup>
{
    using erhe::dataformat::Format;
    using erhe::dataformat::Vertex_attribute_usage;
    std::shared_ptr<erhe::primitive::Triangle_soup> soup = std::make_shared<erhe::primitive::Triangle_soup>();
    erhe::dataformat::Vertex_stream stream{0};
    stream.emplace_back(Format::format_32_vec3_float, Vertex_attribute_usage::position, 0);
    stream.emplace_back(Format::format_32_vec3_float, Vertex_attribute_usage::normal,   0);
    stream.emplace_back(Format::format_32_vec4_float, Vertex_attribute_usage::color,    0);
    stream.emplace_back(Format::format_32_vec2_float, Vertex_attribute_usage::tex_coord, 0);
    stream.finalize_stride();
    const std::size_t stride = stream.stride;
    soup->vertex_format.streams.push_back(std::move(stream));

    const std::size_t vertex_count = buffers.positions.size();
    soup->vertex_data.resize(vertex_count * stride);
    std::uint8_t* out = soup->vertex_data.data();
    for (std::size_t i = 0; i < vertex_count; ++i) {
        std::memcpy(out,                                         &buffers.positions[i], sizeof(glm::vec3));
        std::memcpy(out + sizeof(glm::vec3),                     &buffers.normals[i],   sizeof(glm::vec3));
        std::memcpy(out + (2 * sizeof(glm::vec3)),               &buffers.colors[i],    sizeof(glm::vec4));
        std::memcpy(out + (2 * sizeof(glm::vec3)) + sizeof(glm::vec4), &buffers.texcoords[i], sizeof(glm::vec2));
        out += stride;
    }
    soup->index_data = buffers.levels[0].indices;
    return soup;
}

// Levels 1 .. 4 as a stored chain over the soup's vertices; level 0 is the soup's own index list.
[[nodiscard]] auto make_chunk_lod_chain(const Chunk_mesh_buffers& buffers) -> erhe::primitive::Stored_lod_chain
{
    erhe::primitive::Stored_lod_chain stored{};
    std::size_t index_count = 0;
    for (std::size_t level = 1; level < erhe::terrain::chunk_level_count; ++level) {
        index_count += buffers.levels[level].indices.size();
    }
    // Reserved, not reused: the build takes the chain by move and frees it.
    stored.chain.indices.reserve(index_count);
    stored.chain.levels.reserve(erhe::terrain::chunk_level_count - 1);
    for (std::size_t level = 1; level < erhe::terrain::chunk_level_count; ++level) {
        const erhe::terrain::Chunk_level& source = buffers.levels[level];
        stored.chain.levels.push_back(
            erhe::primitive::Lod_chain_indices::Level{
                .first_index = stored.chain.indices.size(),
                .index_count = source.indices.size(),
                .error       = source.error
            }
        );
        stored.chain.indices.insert(stored.chain.indices.end(), source.indices.begin(), source.indices.end());
    }
    return stored;
}

} // anonymous namespace

Terrain_system::Terrain_system(Scene_root& scene_root)
    : m_scene_root{scene_root}
{
}

Terrain_system::~Terrain_system() noexcept = default;

void Terrain_system::register_terrain(Terrain& terrain)
{
    if (std::find(m_terrains.begin(), m_terrains.end(), &terrain) == m_terrains.end()) {
        m_terrains.push_back(&terrain);
    }
}

void Terrain_system::unregister_terrain(Terrain& terrain)
{
    std::erase(m_terrains, &terrain);
    terrain.forget_stored();
}

void Terrain_system::set_unreadable_container(const std::filesystem::path& container, const std::string_view reason)
{
    m_unreadable_containers[container] = std::string{reason};
}

auto Terrain_system::find_unreadable_reason(const std::filesystem::path& container) const -> const std::string*
{
    const std::map<std::filesystem::path, std::string>::const_iterator i = m_unreadable_containers.find(container);
    return (i != m_unreadable_containers.end()) ? &i->second : nullptr;
}

void Terrain_system::add_known_storage_id(const std::filesystem::path& container, const std::uint64_t storage_id)
{
    m_known_storage_ids[container].insert(storage_id);
}

auto Terrain_system::get_known_storage_ids(const std::filesystem::path& container) const -> std::set<std::uint64_t>
{
    const std::map<std::filesystem::path, std::set<std::uint64_t>>::const_iterator i = m_known_storage_ids.find(container);
    return (i != m_known_storage_ids.end()) ? i->second : std::set<std::uint64_t>{};
}

void Terrain_system::set_container_token(const std::filesystem::path& container, const std::string_view token)
{
    if (token.empty()) {
        m_container_tokens.erase(container);
    } else {
        m_container_tokens[container] = std::string{token};
    }
}

auto Terrain_system::get_container_token(const std::filesystem::path& container) const -> std::string
{
    const std::map<std::filesystem::path, std::string>::const_iterator i = m_container_tokens.find(container);
    return (i != m_container_tokens.end()) ? i->second : std::string{};
}

auto Terrain_system::get_terrains() const -> std::span<Terrain* const>
{
    return std::span<Terrain* const>{m_terrains};
}

auto Terrain_system::make_chunk_primitive(App_context& context, const Terrain& terrain) -> std::shared_ptr<erhe::primitive::Primitive>
{
    const std::shared_ptr<erhe::primitive::Triangle_soup> soup = make_chunk_soup(m_chunk_buffers);
    erhe::primitive::Stored_lod_chain stored = make_chunk_lod_chain(m_chunk_buffers);
    // An empty std::string allocates nothing: the success path pays no allocation here.
    const std::string invalid = erhe::primitive::validate_stored_lod_chain(stored, soup->get_vertex_count());
    if (!invalid.empty()) {
        log_terrain->error("Terrain '{}' chunk ({}, {}): level of detail chain rejected: {}", terrain.get_name(), m_chunk_buffers.chunk.x, m_chunk_buffers.chunk.y, invalid);
    }
    ERHE_VERIFY(invalid.empty());

    // The draw list renderer reads a chain from the optimized variant only, so a chunk holds both variants
    // (doc/editor/terrain.md "Chunks"); a terrain draws no edge lines, so neither build has an edge-line stream.
    std::shared_ptr<erhe::primitive::Primitive> primitive = std::make_shared<erhe::primitive::Primitive>(soup);
    erhe::primitive::Buffer_info buffer_info = context.mesh_memory->make_primitive_buffer_info();
    buffer_info.edge_line_vertex_stream = nullptr;
    buffer_info.edge_line_joint_stream  = nullptr;
    buffer_info.edge_line_wind_stream   = nullptr;
    if (!primitive->make_renderable_mesh(buffer_info)) {
        log_terrain->error("Terrain '{}' chunk ({}, {}): the buffer mesh did not build", terrain.get_name(), m_chunk_buffers.chunk.x, m_chunk_buffers.chunk.y);
        return {};
    }
    primitive->render_shape->get_mutable_renderable_mesh().has_vertex_colors = true;
    if (buffer_info.optimize_meshes && (buffer_info.optimized_vertex_format != nullptr)) {
        const erhe::primitive::Buffer_info optimized_buffer_info{
            .normal_style       = buffer_info.normal_style,
            .index_type         = buffer_info.index_type,
            .vertex_format      = *buffer_info.optimized_vertex_format,
            .vertex_buffer_sink = buffer_info.vertex_buffer_sink,
            .index_buffer_sink  = buffer_info.index_buffer_sink,
            .vertex_input_key   = buffer_info.optimized_vertex_input_key
        };
        std::shared_ptr<erhe::primitive::Primitive_render_shape> optimized =
            std::make_shared<erhe::primitive::Primitive_render_shape>(soup, erhe::primitive::Element_mappings{});
        if (optimized->make_buffer_mesh(optimized_buffer_info, std::move(stored.chain))) {
            optimized->get_mutable_renderable_mesh().has_vertex_colors = true;
            primitive->publish_optimized_render_shape(std::move(optimized));
        } else {
            log_terrain->error("Terrain '{}' chunk ({}, {}): the optimized buffer mesh did not build", terrain.get_name(), m_chunk_buffers.chunk.x, m_chunk_buffers.chunk.y);
        }
    }
    // Straight from the soup: the BVH is all a chunk's raytrace needs, and no Geometry is made for it.
    if (!primitive->make_soup_raytrace()) {
        log_terrain->error("Terrain '{}' chunk ({}, {}): the raytrace did not build", terrain.get_name(), m_chunk_buffers.chunk.x, m_chunk_buffers.chunk.y);
    }
    return primitive;
}

auto Terrain_system::update_chunks(App_context& context, Terrain& terrain, const std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t
{
    ERHE_VERIFY(terrain.get_item_host() == &m_scene_root);
    ERHE_VERIFY(context.mesh_memory != nullptr);

    m_dirty_chunks.clear();
    for (const erhe::terrain::Sample_rectangle& changed : changed_samples) {
        const erhe::terrain::Sample_rectangle chunks = erhe::terrain::get_dirty_chunk_rectangle(changed);
        for (int cz = chunks.min.y; cz < chunks.max.y; ++cz) {
            for (int cx = chunks.min.x; cx < chunks.max.x; ++cx) {
                m_dirty_chunks.push_back(glm::ivec2{cx, cz});
            }
        }
    }
    const erhe::terrain::Region_coordinate_less less{};
    std::sort(m_dirty_chunks.begin(), m_dirty_chunks.end(), less);
    m_dirty_chunks.erase(
        std::unique(m_dirty_chunks.begin(), m_dirty_chunks.end()),
        m_dirty_chunks.end()
    );

    const std::shared_ptr<erhe::scene::Node>& chunk_root = terrain.get_chunk_root();
    const erhe::terrain::Chunk_build_settings settings{.snow_height = terrain.get_snow_height()};
    std::size_t built_count   = 0;
    std::size_t removed_count = 0;
    for (const glm::ivec2 chunk : m_dirty_chunks) {
        const bool has_quads = erhe::terrain::build_chunk_mesh(terrain.get_data(), chunk, settings, m_chunk_buffers);
        const Terrain_chunk_map::iterator existing = terrain.m_chunks.find(chunk);
        if (!has_quads) {
            if (existing == terrain.m_chunks.end()) {
                continue;
            }
            const std::shared_ptr<erhe::scene::Mesh> mesh = existing->second.mesh;
            terrain.m_chunks.erase(existing);
            {
                const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_scene_root.item_host_mutex};
                if (context.asset_manager != nullptr) {
                    context.asset_manager->note_item_detached(mesh);
                }
                mesh->set_parent(std::shared_ptr<erhe::Hierarchy>{});
            }
            ++removed_count;
            continue;
        }

        const std::shared_ptr<erhe::primitive::Primitive> primitive = make_chunk_primitive(context, terrain);
        if (!primitive) {
            continue;
        }
        ++built_count;
        if (existing != terrain.m_chunks.end()) {
            m_mesh_primitives.clear();
            m_mesh_primitives.emplace_back(primitive, terrain.get_material());
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_scene_root.item_host_mutex};
            swap_mesh_primitives(existing->second.mesh, m_mesh_primitives);
            existing->second.height_range = glm::vec2{m_chunk_buffers.surface_min_height, m_chunk_buffers.surface_max_height};
            m_mesh_primitives.clear();
            continue;
        }

        std::shared_ptr<erhe::scene::Mesh> mesh = std::make_shared<erhe::scene::Mesh>(
            fmt::format("chunk {} {}", chunk.x, chunk.y)
        );
        // Derived content: drawn, picked and shadowed, never listed, saved or exported (D7).
        mesh->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::id | erhe::Item_flags::session_only);
        mesh->disable_flag_bits(erhe::Item_flags::show_in_ui);
        mesh->set_value(erhe::scene::Mesh::shadow_cast_property, true);
        mesh->layer_id = Mesh_layer_id::content;
        mesh->add_primitive(primitive, terrain.get_material());
        {
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_scene_root.item_host_mutex};
            mesh->set_parent(chunk_root);
            mesh->set_parent_from_node(erhe::scene::Trs_transform{m_chunk_buffers.origin});
            seal_terrain_part(*mesh);
        }
        terrain.m_chunks.emplace(
            chunk,
            Terrain_chunk{.mesh = std::move(mesh), .height_range = glm::vec2{m_chunk_buffers.surface_min_height, m_chunk_buffers.surface_max_height}}
        );
    }
    log_terrain->debug("Terrain '{}': {} chunks built, {} removed", terrain.get_name(), built_count, removed_count);
    return built_count;
}

} // namespace editor
