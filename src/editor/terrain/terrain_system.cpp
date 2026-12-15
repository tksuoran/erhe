#include "terrain/terrain_system.hpp"
#include "terrain/terrain_texture_map_job.hpp"
#include "terrain/terrain.hpp"

#include "app_context.hpp"
#include "assets/asset_manager.hpp"
#include "config/generated/navigation_settings.hpp"
#include "config/generated/scene_export_settings.hpp"
#include "editor_log.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "scene/joint_system.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_root.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_physics/transform.hpp"
#include "erhe_item/item_host.hpp"
#include "erhe_primitive/buffer_info.hpp"
#include "erhe_primitive/indexed_edge_lines.hpp"
#include "erhe_primitive/lod.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_task/task.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_walkability.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

namespace editor {

namespace {

using erhe::terrain::Chunk_mesh_buffers;

// The terrain's edge lists are copied field by field into erhe::primitive's form (doc/erhe/primitive.md "Indexed edge lines").
static_assert(erhe::terrain::chunk_edge_no_vertex == erhe::primitive::indexed_edge_no_vertex);
static_assert(erhe::terrain::chunk_level_count <= erhe::primitive::max_lod_levels);

// A chunk with surface weights or the walkability class uses the layer weight vertex format, any other the plain one.
[[nodiscard]] auto has_layer_weight_stream(const Chunk_mesh_buffers& buffers) -> bool
{
    return !buffers.surface_weights_low.empty() || !buffers.walkability.empty();
}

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
    // With a palette or the walkability class the layer weight stream: the weights (zero without a palette,
    // doc/editor/terrain.md "Surface materials") and the class (zero while no view shows the overlay).
    const bool has_weights      = !buffers.surface_weights_low.empty();
    const bool has_walkability  = !buffers.walkability.empty();
    const bool has_layer_stream = has_layer_weight_stream(buffers);
    if (has_layer_stream) {
        stream.emplace_back(Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_low);
        stream.emplace_back(Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_high);
        stream.emplace_back(Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_terrain_walkability);
    }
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
        if (has_layer_stream) {
            std::uint8_t* const bytes = out + (2 * sizeof(glm::vec3)) + sizeof(glm::vec4) + sizeof(glm::vec2);
            const glm::u8vec4   zero{0, 0, 0, 0};
            std::memcpy(bytes,                             has_weights     ? &buffers.surface_weights_low [i] : &zero, sizeof(glm::u8vec4));
            std::memcpy(bytes + sizeof(glm::u8vec4),       has_weights     ? &buffers.surface_weights_high[i] : &zero, sizeof(glm::u8vec4));
            std::memcpy(bytes + (2 * sizeof(glm::u8vec4)), has_walkability ? &buffers.walkability[i]          : &zero, sizeof(glm::u8vec4));
        }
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

// The chunk build of the terrain's look: the weights of its palette's entries when it has one, and the walkability
// class when it is asked for and the parameters are within the terrain's limits.
[[nodiscard]] auto make_chunk_build_settings(
    const Terrain&                                              terrain,
    const std::optional<erhe::terrain::Walkability_parameters>& walkability
) -> erhe::terrain::Chunk_build_settings
{
    const bool emit_walkability = walkability.has_value() && erhe::terrain::is_valid_walkability_parameters(terrain.get_data(), walkability.value());
    return erhe::terrain::Chunk_build_settings{
        .snow_height     = terrain.get_snow_height(),
        .surface_weights = has_palette_entry(terrain.get_palette()) ? erhe::terrain::Chunk_surface_weights::emit : erhe::terrain::Chunk_surface_weights::none,
        .surface_rule    = terrain.get_surface_rule(),
        .set_entries     = terrain.get_set_entries(),
        .walkability     = emit_walkability ? erhe::terrain::Chunk_walkability::emit : erhe::terrain::Chunk_walkability::none,
        .walkability_parameters = emit_walkability ? walkability.value() : erhe::terrain::Walkability_parameters{}
    };
}

} // anonymous namespace

Terrain_system::Terrain_system(Scene_root& scene_root)
    : m_scene_root{scene_root}
{
}

Terrain_system::~Terrain_system() noexcept = default;

void Terrain_system::register_terrain(Terrain& terrain)
{
    // A scene opens with its settings applied before its terrains enter; an edit later reaches on_export_settings_changed().
    if (m_terrains.empty()) {
        m_walkability_parameters = get_walkability_parameters();
    }
    if (std::find(m_terrains.begin(), m_terrains.end(), &terrain) == m_terrains.end()) {
        m_terrains.push_back(&terrain);
        if (terrain.has_written_surface()) {
            queue_written_surface(terrain);
        }
    }
}

void Terrain_system::queue_written_surface(Terrain& terrain)
{
    m_written_surfaces.push_back(&terrain);
}

void Terrain_system::apply_written_surfaces(App_context& context)
{
    for (Terrain* const terrain : m_written_surfaces) {
        terrain->apply_written_surface(context);
    }
    m_written_surfaces.clear();
}

void Terrain_system::unregister_terrain(Terrain& terrain)
{
    std::erase(m_terrains, &terrain);
    std::erase(m_written_surfaces, &terrain);
    terrain.forget_stored();
    // A result would land in a terrain outside every scene; the removal's undo brings it back without the job.
    const std::shared_ptr<Texture_map_job>& job = terrain.get_texture_map_job();
    if (job && (job->get_state() != Texture_map_job_state::finished)) {
        job->request_cancel("the terrain left its scene");
    }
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

auto Terrain_system::make_chunk_primitive(
    App_context&                                     context,
    const Terrain&                                   terrain,
    std::shared_ptr<erhe::primitive::Triangle_soup>& out_soup
) -> std::shared_ptr<erhe::primitive::Primitive>
{
    const std::shared_ptr<erhe::primitive::Triangle_soup> soup = make_chunk_soup(m_chunk_buffers);
    out_soup = soup;
    erhe::primitive::Stored_lod_chain stored = make_chunk_lod_chain(m_chunk_buffers);
    // An empty std::string allocates nothing: the success path pays no allocation here.
    const std::string invalid = erhe::primitive::validate_stored_lod_chain(stored, soup->get_vertex_count());
    if (!invalid.empty()) {
        log_terrain->error("Terrain '{}' chunk ({}, {}): level of detail chain rejected: {}", terrain.get_name(), m_chunk_buffers.chunk.x, m_chunk_buffers.chunk.y, invalid);
    }
    ERHE_VERIFY(invalid.empty());

    // The draw list renderer reads a chain from the optimized variant only, so a chunk holds both variants
    // (doc/editor/terrain.md "Chunks"); the edge lines are its shape's shared list, so neither build has an edge-line stream.
    std::shared_ptr<erhe::primitive::Primitive> primitive = std::make_shared<erhe::primitive::Primitive>(soup);
    erhe::primitive::Buffer_info buffer_info = has_layer_weight_stream(m_chunk_buffers)
        ? context.mesh_memory->make_layer_weights_primitive_buffer_info()
        : context.mesh_memory->make_primitive_buffer_info();
    buffer_info.edge_line_vertex_stream = nullptr;
    buffer_info.edge_line_joint_stream  = nullptr;
    buffer_info.edge_line_wind_stream   = nullptr;
    if (!primitive->make_renderable_mesh(buffer_info)) {
        log_terrain->error("Terrain '{}' chunk ({}, {}): the buffer mesh did not build", terrain.get_name(), m_chunk_buffers.chunk.x, m_chunk_buffers.chunk.y);
        return {};
    }
    primitive->render_shape->get_mutable_renderable_mesh().has_vertex_colors = true;
    // Set before the primitive is published, so no other thread reads the shape yet.
    primitive->render_shape->set_indexed_edge_lines(get_shape_edge_lines(buffer_info, m_chunk_buffers.shape));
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
    return primitive;
}

auto Terrain_system::get_shape_edge_lines(
    const erhe::primitive::Buffer_info& buffer_info,
    const erhe::terrain::Chunk_shape&   shape
) -> std::shared_ptr<const erhe::primitive::Indexed_edge_lines>
{
    Shape_edge_lines* free_entry = nullptr;
    for (Shape_edge_lines& entry : m_shape_edge_lines) {
        if (entry.shape == shape) {
            std::shared_ptr<const erhe::primitive::Indexed_edge_lines> lines = entry.lines.lock();
            if (lines) {
                return lines;
            }
            free_entry = &entry;
            break;
        }
        if ((free_entry == nullptr) && entry.lines.expired()) {
            free_entry = &entry;
        }
    }

    // First use of the shape: the uploads go through the chunk's own sink, in the same order rule as its buffers.
    erhe::terrain::Chunk_edge_list list{};
    erhe::terrain::make_chunk_edge_list(shape, list);
    std::array<erhe::primitive::Indexed_edge_range, erhe::terrain::chunk_level_count> levels{};
    for (std::size_t level = 0; level < erhe::terrain::chunk_level_count; ++level) {
        levels[level] = erhe::primitive::Indexed_edge_range{.first = list.levels[level].first, .count = list.levels[level].count};
    }
    std::vector<erhe::primitive::Indexed_edge> edges;
    edges.reserve(list.edges.size());
    for (const erhe::terrain::Chunk_edge& edge : list.edges) {
        edges.push_back(erhe::primitive::Indexed_edge{.a = edge.a, .b = edge.b, .third_a = edge.third_a, .third_b = edge.third_b});
    }
    std::shared_ptr<const erhe::primitive::Indexed_edge_lines> lines = erhe::primitive::make_indexed_edge_lines(
        buffer_info, std::span<const erhe::primitive::Indexed_edge>{edges}, std::span<const erhe::primitive::Indexed_edge_range>{levels}
    );
    if (!lines) {
        log_terrain->error(
            "Terrain chunk shape x_end {} z_end {} corner_missing {} split_low_x {} split_low_z {}: the edge lines did not build",
            shape.x_end, shape.z_end, shape.corner_missing, shape.split_low_x, shape.split_low_z
        );
        return {};
    }
    if (free_entry != nullptr) {
        free_entry->shape = shape;
        free_entry->lines = lines;
    } else {
        m_shape_edge_lines.push_back(Shape_edge_lines{.shape = shape, .lines = lines});
    }
    log_terrain->debug(
        "Terrain chunk shape x_end {} z_end {} corner_missing {} split_low_x {} split_low_z {}: edge lines of {} edges built",
        shape.x_end, shape.z_end, shape.corner_missing, shape.split_low_x, shape.split_low_z, edges.size()
    );
    return lines;
}

auto Terrain_system::make_collision_surface(const Terrain& terrain, std::shared_ptr<erhe::primitive::Triangle_soup> soup) const -> Terrain_collision_surface
{
    const erhe::terrain::Chunk_level& level = m_chunk_buffers.levels[static_cast<std::size_t>(terrain.get_collision_level())];
    Terrain_collision_surface surface{.soup = std::move(soup), .indices = {}, .index_count = level.surface_index_count};
    // Level 0 reads the soup's own index list. A new list each time: the body surface may still hold the previous one.
    if (terrain.get_collision_level() != 0) {
        surface.indices = std::make_shared<const std::vector<std::uint32_t>>(
            level.indices.begin(), level.indices.begin() + static_cast<std::ptrdiff_t>(level.surface_index_count)
        );
    }
    return surface;
}

auto Terrain_system::update_chunks(
    App_context&                                           context,
    Terrain&                                               terrain,
    const std::span<const erhe::terrain::Sample_rectangle> changed_samples,
    const Terrain_chunk_change                             change
) -> std::size_t
{
    ERHE_VERIFY(terrain.get_item_host() == &m_scene_root);
    ERHE_VERIFY(context.mesh_memory != nullptr);

    const bool walkability_built = is_walkability_class_built();
    const int  walkability_reach = (walkability_built && erhe::terrain::is_valid_walkability_parameters(terrain.get_data(), m_walkability_parameters))
        ? erhe::terrain::get_walkability_reach(terrain.get_data(), m_walkability_parameters)
        : 0;
    m_dirty_chunks.clear();
    for (const erhe::terrain::Sample_rectangle& changed : changed_samples) {
        // Surface weights, the painted walkability and the tint read no neighbour sample: the narrower rule. A
        // height's walkability class reads the heights within the smoothing reach.
        const bool narrow = (change == Terrain_chunk_change::surface) || (change == Terrain_chunk_change::walkability) || (change == Terrain_chunk_change::color);
        const erhe::terrain::Sample_rectangle chunks = narrow
            ? erhe::terrain::get_surface_dirty_chunk_rectangle(changed)
            : erhe::terrain::get_dirty_chunk_rectangle(changed.expand(walkability_reach));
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
    const erhe::terrain::Chunk_build_settings settings = make_chunk_build_settings(
        terrain,
        walkability_built ? std::optional<erhe::terrain::Walkability_parameters>{m_walkability_parameters} : std::nullopt
    );
    std::size_t removed_count = 0;
    m_chunk_builds.clear();
    for (const glm::ivec2 chunk : m_dirty_chunks) {
        const bool has_quads = erhe::terrain::build_chunk_mesh(terrain.get_data(), chunk, settings, m_chunk_buffers);
        const Terrain_chunk_map::iterator existing = terrain.m_chunks.find(chunk);
        if (!has_quads) {
            if (existing == terrain.m_chunks.end()) {
                continue;
            }
            const std::shared_ptr<erhe::scene::Mesh> mesh = existing->second.mesh;
            terrain.m_chunks.erase(existing);
            // Its body leaves with the node, which wakes what rested on it.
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

        std::shared_ptr<erhe::primitive::Triangle_soup> soup;
        std::shared_ptr<erhe::primitive::Primitive>     primitive = make_chunk_primitive(context, terrain, soup);
        if (!primitive) {
            continue;
        }
        m_chunk_builds.push_back(
            Chunk_build{
                .coordinate                 = chunk,
                .origin                     = m_chunk_buffers.origin,
                .height_range               = glm::vec2{m_chunk_buffers.surface_min_height, m_chunk_buffers.surface_max_height},
                .level0_surface_index_count = m_chunk_buffers.levels[0].surface_index_count,
                .surface                    = make_collision_surface(terrain, std::move(soup)),
                .primitive                  = std::move(primitive)
            }
        );
    }

    // Straight from the soup: the BVH is all a chunk's raytrace needs, and no Geometry is made for it.
    erhe::task::for_each_index(*context.foreground_executor, m_chunk_builds.size(), [this, &terrain](const std::size_t i) {
        const Chunk_build& build = m_chunk_builds[i];
        if (!build.primitive->make_soup_raytrace()) {
            log_terrain->error("Terrain '{}' chunk ({}, {}): the raytrace did not build", terrain.get_name(), build.coordinate.x, build.coordinate.y);
        }
    });

    for (Chunk_build& build : m_chunk_builds) {
        const glm::ivec2                  chunk    = build.coordinate;
        const Terrain_chunk_map::iterator existing = terrain.m_chunks.find(chunk);
        if (existing != terrain.m_chunks.end()) {
            m_mesh_primitives.clear();
            m_mesh_primitives.emplace_back(build.primitive, terrain.get_material());
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_scene_root.item_host_mutex};
            swap_mesh_primitives(existing->second.mesh, m_mesh_primitives);
            Terrain_chunk& kept = existing->second;
            kept.height_range               = build.height_range;
            kept.surface                    = std::move(build.surface);
            kept.level0_surface_index_count = build.level0_surface_index_count;
            // The chunks rebuilt for the walkability reach alone keep their bodies.
            if ((change == Terrain_chunk_change::heights) && is_height_dirty_chunk(chunk, changed_samples)) {
                kept.collision_dirty = true;
                // A changed sample changes the triangles of the quads around it.
                const erhe::terrain::Sample_rectangle chunk_samples = erhe::terrain::get_chunk_sample_rectangle(chunk);
                for (const erhe::terrain::Sample_rectangle& changed : changed_samples) {
                    kept.collision_changed.include(changed.expand(1).intersect(chunk_samples));
                }
            }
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
        mesh->add_primitive(build.primitive, terrain.get_material());
        {
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_scene_root.item_host_mutex};
            mesh->set_parent(chunk_root);
            mesh->set_parent_from_node(erhe::scene::Trs_transform{build.origin});
            seal_terrain_part(*mesh);
        }
        terrain.m_chunks.emplace(
            chunk,
            Terrain_chunk{
                .mesh                       = std::move(mesh),
                .height_range               = build.height_range,
                .surface                    = std::move(build.surface),
                .body_surface               = Terrain_collision_surface{},
                .collision_dirty            = true,
                .collision_changed          = {},
                .level0_surface_index_count = build.level0_surface_index_count
            }
        );
    }
    const std::size_t built_count = m_chunk_builds.size();
    m_chunk_builds.clear();
    log_terrain->debug("Terrain '{}': {} chunks built, {} removed", terrain.get_name(), built_count, removed_count);
    return built_count;
}

void Terrain_system::set_collision_indices(Terrain& terrain)
{
    // Only the index lists are read: no walkability class.
    const erhe::terrain::Chunk_build_settings settings = make_chunk_build_settings(terrain, std::nullopt);
    for (auto& [coordinate, chunk] : terrain.m_chunks) {
        const bool has_quads = erhe::terrain::build_chunk_mesh(terrain.get_data(), coordinate, settings, m_chunk_buffers);
        ERHE_VERIFY(has_quads);
        chunk.surface                    = make_collision_surface(terrain, chunk.surface.soup);
        chunk.level0_surface_index_count = m_chunk_buffers.levels[0].surface_index_count;
        chunk.collision_dirty   = true;
        chunk.collision_changed = erhe::terrain::get_chunk_sample_rectangle(coordinate);
    }
}

auto Terrain_system::detach_chunks(App_context& context, Terrain& terrain) -> Terrain_chunk_map
{
    ERHE_VERIFY(terrain.get_item_host() == &m_scene_root);
    Terrain_chunk_map detached = std::move(terrain.m_chunks);
    terrain.m_chunks.clear();
    // Their bodies leave with the nodes, which wakes what rested on them.
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_scene_root.item_host_mutex};
    for (const auto& [coordinate, chunk] : detached) {
        if (context.asset_manager != nullptr) {
            context.asset_manager->note_item_detached(chunk.mesh);
        }
        chunk.mesh->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    }
    log_terrain->debug("Terrain '{}': {} chunks detached", terrain.get_name(), detached.size());
    return detached;
}

auto Terrain_system::get_walkability_parameters() const -> erhe::terrain::Walkability_parameters
{
    // Without export settings the defaults of the navigation settings.
    const Navigation_settings defaults{};
    const std::optional<Scene_export_settings>& export_settings = m_scene_root.get_scene_settings().export_settings;
    const Navigation_settings& navigation = export_settings.has_value() ? export_settings->navigation : defaults;
    return erhe::terrain::Walkability_parameters{
        .slope_limit      = glm::radians(navigation.agent_max_slope),
        .smoothing_radius = navigation.terrain_slope_radius
    };
}

auto Terrain_system::on_export_settings_changed(App_context& context) -> std::size_t
{
    // Without the class no chunk reads the parameters: the first view of the overlay takes them.
    if (!is_walkability_class_built()) {
        return 0;
    }
    const erhe::terrain::Walkability_parameters parameters = get_walkability_parameters();
    if ((parameters.slope_limit == m_walkability_parameters.slope_limit) && (parameters.smoothing_radius == m_walkability_parameters.smoothing_radius)) {
        return 0;
    }
    // The class of every sample may change: every chunk mesh of every terrain, no body.
    m_walkability_parameters = parameters;
    const std::size_t built_count = rebuild_for_walkability_class(context);
    log_terrain->info("Terrain walkability overlay: slope limit {} degrees, smoothing radius {} m; {} chunks rebuilt",
        glm::degrees(parameters.slope_limit), parameters.smoothing_radius, built_count);
    return built_count;
}

void Terrain_system::add_walkability_view(App_context& context)
{
    ++m_walkability_view_count;
    if (m_walkability_view_count > 1) {
        return;
    }
    m_walkability_parameters = get_walkability_parameters();
    const std::size_t built_count = rebuild_for_walkability_class(context);
    log_terrain->info("Terrain walkability overlay on in scene '{}': {} chunks rebuilt with the walkability class", m_scene_root.get_name(), built_count);
}

void Terrain_system::remove_walkability_view(App_context& context)
{
    ERHE_VERIFY(m_walkability_view_count > 0);
    --m_walkability_view_count;
    if (m_walkability_view_count > 0) {
        return;
    }
    // The chunks of a closing scene are drawn no more.
    if (m_scene_root.is_close_requested()) {
        log_terrain->info("Terrain walkability overlay off in closing scene '{}': no chunk rebuilt", m_scene_root.get_name());
        return;
    }
    const std::size_t built_count = rebuild_for_walkability_class(context);
    log_terrain->info("Terrain walkability overlay off in scene '{}': {} chunks rebuilt without the walkability class", m_scene_root.get_name(), built_count);
}

auto Terrain_system::get_walkability_view_count() const -> std::size_t
{
    return m_walkability_view_count;
}

auto Terrain_system::is_walkability_class_built() const -> bool
{
    return m_walkability_view_count > 0;
}

auto Terrain_system::rebuild_for_walkability_class(App_context& context) -> std::size_t
{
    // A look change: the meshes only, every body kept.
    std::size_t built_count = 0;
    for (Terrain* const terrain : m_terrains) {
        built_count += terrain->update_all_chunks(context);
    }
    return built_count;
}

void Terrain_system::on_navigation_content_changed(const Terrain& terrain)
{
    m_scene_root.on_terrain_content_changed(terrain);
}

auto Terrain_system::is_height_dirty_chunk(const glm::ivec2 chunk, const std::span<const erhe::terrain::Sample_rectangle> changed_samples) const -> bool
{
    for (const erhe::terrain::Sample_rectangle& changed : changed_samples) {
        if (erhe::terrain::get_dirty_chunk_rectangle(changed).contains(chunk)) {
            return true;
        }
    }
    return false;
}

auto Terrain_system::update_collision(App_context& context, Terrain& terrain) -> std::size_t
{
    const float chunk_size = static_cast<float>(erhe::terrain::chunk_quad_count) * terrain.get_data().get_sample_spacing();
    // The surface the rebuilt chunk's previous body was built from.
    return build_collision(
        context,
        terrain,
        [this, chunk_size](const glm::vec2 local) -> std::optional<float> {
            const glm::ivec2 coordinate{static_cast<int>(std::floor(local.x / chunk_size)), static_cast<int>(std::floor(local.y / chunk_size))};
            const std::vector<Built_chunk>::const_iterator built = std::find_if(
                m_collision_built.begin(), m_collision_built.end(),
                [coordinate](const Built_chunk& candidate) -> bool { return candidate.coordinate == coordinate; }
            );
            if ((built == m_collision_built.end()) || built->previous_surface.is_empty()) {
                return {}; // a first build buries nothing
            }
            return built->previous_surface.get_height(local - (glm::vec2{coordinate} * chunk_size));
        }
    );
}

auto Terrain_system::update_swapped_collision(
    App_context&             context,
    Terrain&                 terrain,
    const Terrain_chunk_map& previous_chunks,
    const float              previous_spacing
) -> std::size_t
{
    const float chunk_size = static_cast<float>(erhe::terrain::chunk_quad_count) * previous_spacing;
    // Every chunk is new, so the previous surface is that of the detached chunk of the previous grid.
    return build_collision(
        context,
        terrain,
        [&previous_chunks, chunk_size](const glm::vec2 local) -> std::optional<float> {
            const glm::ivec2 coordinate{static_cast<int>(std::floor(local.x / chunk_size)), static_cast<int>(std::floor(local.y / chunk_size))};
            const Terrain_chunk_map::const_iterator previous = previous_chunks.find(coordinate);
            if ((previous == previous_chunks.end()) || previous->second.body_surface.is_empty()) {
                return {};
            }
            return previous->second.body_surface.get_height(local - (glm::vec2{coordinate} * chunk_size));
        }
    );
}

template <typename Previous_height>
auto Terrain_system::build_collision(App_context& context, Terrain& terrain, const Previous_height& previous_height) -> std::size_t
{
    ERHE_VERIFY(terrain.get_item_host() == &m_scene_root);
    if (!m_scene_root.has_physics_world()) {
        // A scene without a physics world has no bodies to build.
        terrain.discard_collision_changes();
        return 0;
    }
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    Node_physics_system& node_physics = m_scene_root.get_node_physics_system();
    m_collision_built.clear();
    m_collision_builds.clear();
    for (auto& [coordinate, chunk] : terrain.m_chunks) {
        if (chunk.collision_dirty) {
            m_collision_builds.push_back(Collision_build{.coordinate = coordinate, .chunk = &chunk, .shape = {}});
        }
    }
    erhe::task::for_each_index(*context.foreground_executor, m_collision_builds.size(), [this](const std::size_t i) {
        Collision_build&                      build   = m_collision_builds[i];
        const Terrain_collision_surface&      surface = build.chunk->surface;
        const erhe::primitive::Triangle_soup& soup    = *surface.soup;
        // Positions are the first attribute of the soup's one stream.
        build.shape = erhe::physics::ICollision_shape::create_mesh_shape_shared(
            reinterpret_cast<const float*>(soup.vertex_data.data()),
            static_cast<int>(soup.get_vertex_count()),
            static_cast<int>(soup.vertex_format.streams.front().stride),
            surface.get_indices(),
            static_cast<int>(surface.index_count / 3)
        );
    });
    for (const Collision_build& build : m_collision_builds) {
        Terrain_chunk&                                          chunk = *build.chunk;
        const std::shared_ptr<erhe::physics::ICollision_shape>& shape = build.shape;
        chunk.collision_dirty = false;
        {
            // Item host, then physics step, the order of Scene_root::apply_pending_shape_scales(). The node physics
            // system wakes the bodies over the changed samples.
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> item_host_lock{m_scene_root.item_host_mutex};
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> physics_step_lock{m_scene_root.get_physics_step_mutex()};
            if (carries_node_physics(*chunk.mesh)) {
                node_physics.set_static_collision_shape(*chunk.mesh, shape, get_changed_bounds(terrain, chunk.collision_changed));
            } else {
                node_physics.set_collision_shape(*chunk.mesh, shape);
                // The terrain's own write to its sealed part; the shape is set first, so the body is made from it.
                chunk.mesh->set_lock_edit(false);
                chunk.mesh->set_value(Node_physics::motion_mode_property, erhe::physics::Motion_mode::e_static);
                chunk.mesh->set_lock_edit(true);
            }
        }
        chunk.collision_changed = erhe::terrain::Sample_rectangle{};
        m_collision_built.push_back(Built_chunk{.coordinate = build.coordinate, .previous_surface = std::move(chunk.body_surface)});
        chunk.body_surface = chunk.surface;
    }
    m_collision_builds.clear();
    // A stopped scene's bodies stand at their nodes: the next play's start lifts them (lift_sunken_bodies()).
    const std::size_t lifted_count = m_scene_root.is_physics_simulation_running() ? lift_buried_bodies(terrain, previous_height) : 0;
    const std::size_t built_count  = m_collision_built.size();
    m_collision_built.clear(); // releases the previous surfaces
    if (built_count > 0) {
        const double elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        log_terrain->info(
            "Terrain '{}': collision of {} chunks built in {:.2f} ms, {} bodies lifted", terrain.get_name(), built_count, elapsed_ms, lifted_count
        );
    }
    return built_count;
}

auto Terrain_system::get_changed_bounds(const Terrain& terrain, const erhe::terrain::Sample_rectangle& changed) const -> erhe::math::Aabb
{
    if (changed.is_empty()) {
        return erhe::math::Aabb{};
    }
    // Every height of the changed columns: a body anywhere above or below them may have lost or gained support.
    // Grown by one cell of the collision level: a changed sample moves the triangles of its cell.
    const float     spacing = terrain.get_data().get_sample_spacing();
    const float     cell    = spacing * static_cast<float>(1 << terrain.get_collision_level());
    const glm::vec3 low     = terrain.transform_point_from_local_to_world(glm::vec3{(changed.min.x * spacing) - cell, -max_terrain_height, (changed.min.y * spacing) - cell});
    const glm::vec3 high    = terrain.transform_point_from_local_to_world(glm::vec3{((changed.max.x - 1) * spacing) + cell, max_terrain_height, ((changed.max.y - 1) * spacing) + cell});
    return erhe::math::Aabb{.min = low, .max = high};
}

template <typename Previous_height>
auto Terrain_system::lift_buried_bodies(const Terrain& terrain, const Previous_height& previous_height) -> std::size_t
{
    if (m_collision_built.empty()) {
        return 0;
    }
    // A one-sided surface raised past a resting body lets it fall. A dynamic body whose bounds' centre was above the
    // previous collision surface of a rebuilt chunk rises by as much as the surface rose under that centre.
    constexpr float min_rise   = 1.0e-4f;
    // Deepest a resting body sits in a surface: Jolt's penetration slop (0.02 m); Box3D's linear slop is 0.005 m.
    constexpr float resting_contact_depth = 0.02f;
    const float     chunk_size = static_cast<float>(erhe::terrain::chunk_quad_count) * terrain.get_data().get_sample_spacing();
    std::size_t     lifted_count = 0;
    erhe::physics::IWorld& world = m_scene_root.get_physics_world();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> physics_step_lock{m_scene_root.get_physics_step_mutex()};
    for (Node_physics_entry* const entry : m_scene_root.get_node_physics_system().get_bodies()) {
        erhe::physics::IRigid_body* const body = entry->rigid_body.get();
        if ((body == nullptr) || (body->get_motion_mode() != erhe::physics::Motion_mode::e_dynamic)) {
            continue;
        }
        const erhe::math::Aabb bounds = body->get_world_bounds();
        if (!bounds.is_valid_3d()) {
            continue;
        }
        const glm::vec3  centre = bounds.center();
        const glm::vec3  local  = terrain.transform_point_from_world_to_local(centre);
        const glm::ivec2 chunk_coordinate{
            static_cast<int>(std::floor(local.x / chunk_size)),
            static_cast<int>(std::floor(local.z / chunk_size))
        };
        const Terrain_chunk_map::const_iterator chunk = terrain.m_chunks.find(chunk_coordinate);
        if (chunk == terrain.m_chunks.end()) {
            continue;
        }
        const glm::vec2 chunk_position{local.x - (chunk_coordinate.x * chunk_size), local.z - (chunk_coordinate.y * chunk_size)};
        const std::optional<float> previous = previous_height(glm::vec2{local.x, local.z});
        const std::optional<float> current  = chunk->second.surface.get_height(chunk_position);
        if (!previous.has_value() || !current.has_value() || (local.y <= previous.value())) {
            continue;
        }
        const float rise = current.value() - previous.value();
        if (rise <= min_rise) {
            continue;
        }
        // A body whose underside is clear of the new surface, or rests on it (a box an undo left on the raised position), stays;
        // a buried one rises by the whole rise, so a stack stays a stack.
        const float surface_world_y = current.value() + (centre.y - local.y);
        if (bounds.min.y >= (surface_world_y - resting_contact_depth)) {
            continue;
        }
        glm::mat4 transform = body->get_world_transform();
        transform[3].y += rise; // the terrain keeps world axes and unit scale
        body->teleport(erhe::physics::Transform{transform});
        body->set_linear_velocity (glm::vec3{0.0f});
        body->set_angular_velocity(glm::vec3{0.0f});
        world.activate_bodies_in_box(body->get_world_bounds());
        ++lifted_count;
    }
    return lifted_count;
}

auto Terrain_system::get_collision_surface_height(const Terrain& terrain, const glm::vec3& position) const -> std::optional<float>
{
    const float      chunk_size = static_cast<float>(erhe::terrain::chunk_quad_count) * terrain.get_data().get_sample_spacing();
    const glm::vec3  local      = terrain.transform_point_from_world_to_local(position);
    const glm::ivec2 coordinate{static_cast<int>(std::floor(local.x / chunk_size)), static_cast<int>(std::floor(local.z / chunk_size))};
    const Terrain_chunk_map::const_iterator chunk = terrain.m_chunks.find(coordinate);
    if ((chunk == terrain.m_chunks.end()) || chunk->second.body_surface.is_empty() || (get_node_rigid_body(*chunk->second.mesh) == nullptr)) {
        return {};
    }
    const std::optional<float> height = chunk->second.body_surface.get_height(glm::vec2{local.x, local.z} - (glm::vec2{coordinate} * chunk_size));
    // The terrain keeps world axes and unit scale.
    return height.has_value() ? std::optional<float>{height.value() + (position.y - local.y)} : std::optional<float>{};
}

namespace {

// A dynamic body at a play's start; the bodies it rests on or is jointed to are its group, which rises as one.
class Sunken_body_candidate
{
public:
    Node_physics_entry* entry  {nullptr};
    erhe::math::Aabb    bounds {};
    const Terrain*      terrain{nullptr}; // the one whose surface is next above the bounds' centre
    float               rise   {0.0f};    // puts the bounds' underside on that surface
    std::size_t         group  {0};       // the index of another member, its own at the group's root
    bool                is_held{false};   // by something that does not rise
};

[[nodiscard]] auto find_group_root(const std::vector<Sunken_body_candidate>& candidates, std::size_t index) -> std::size_t
{
    while (candidates[index].group != index) {
        index = candidates[index].group;
    }
    return index;
}

// The body `candidate` rests on, or nullptr.
[[nodiscard]] auto find_support(erhe::physics::IWorld& world, const Sunken_body_candidate& candidate) -> erhe::physics::IRigid_body*
{
    constexpr float support_reach  = 0.05f;
    constexpr float min_support_up = 0.5f; // a touching neighbour's side is no support
    const erhe::physics::IRigid_body& body = *candidate.entry->rigid_body;
    const erhe::physics::Scene_query_filter filter{
        .ignored_body     = &body,
        .collision_filter = body.get_collision_filter(),
        .characters       = erhe::physics::Query_characters::ignore
    };
    erhe::physics::Scene_query_hit hit{};
    const glm::vec3 centre = candidate.bounds.center();
    const glm::vec3 down{0.0f, -(centre.y - candidate.bounds.min.y) - support_reach, 0.0f};
    if (world.cast_ray(centre, down, filter, hit)) {
        return hit.rigid_body;
    }
    // A body over a gap rests on what its ends touch.
    const std::shared_ptr<erhe::physics::ICollision_shape> shape = body.get_collision_shape();
    if (
        shape &&
        world.cast_shape(*shape, erhe::physics::Transform{body.get_world_transform()}, glm::vec3{0.0f, -support_reach, 0.0f}, filter, hit) &&
        (hit.normal.y >= min_support_up)
    ) {
        return hit.rigid_body;
    }
    return nullptr;
}

// The terrain a body is a chunk of, or nullptr.
[[nodiscard]] auto get_body_terrain(const erhe::physics::IRigid_body& body) -> const Terrain*
{
    const erhe::scene::Mesh* const mesh = dynamic_cast<const erhe::scene::Mesh*>(Node_physics_system::get_rigid_body_node(body));
    return (mesh != nullptr) ? find_chunk_terrain(*mesh) : nullptr;
}

} // anonymous namespace

auto Terrain_system::lift_sunken_bodies() -> std::size_t
{
    if (m_terrains.empty() || !m_scene_root.has_physics_world()) {
        return 0;
    }
    erhe::physics::IWorld& world = m_scene_root.get_physics_world();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> physics_step_lock{m_scene_root.get_physics_step_mutex()};

    std::vector<Sunken_body_candidate> candidates;
    bool                               any_sunken = false;
    for (Node_physics_entry* const entry : m_scene_root.get_node_physics_system().get_bodies()) {
        if (!entry->rigid_body || (entry->rigid_body->get_motion_mode() != erhe::physics::Motion_mode::e_dynamic)) {
            continue;
        }
        Sunken_body_candidate candidate{.entry = entry, .bounds = entry->rigid_body->get_world_bounds(), .group = candidates.size()};
        if (!candidate.bounds.is_valid_3d()) {
            continue;
        }
        const glm::vec3 centre = candidate.bounds.center();
        for (const Terrain* const terrain : m_terrains) {
            const std::optional<float> height = get_collision_surface_height(*terrain, centre);
            if (!height.has_value() || (height.value() <= centre.y)) {
                continue; // a body sunk by less than half its height is the solver's to push out
            }
            const float rise = height.value() - candidate.bounds.min.y;
            if ((candidate.terrain == nullptr) || (rise < candidate.rise)) {
                candidate.terrain = terrain;
                candidate.rise    = rise;
                any_sunken        = true;
            }
        }
        candidates.push_back(candidate);
    }
    if (!any_sunken) {
        return 0;
    }

    std::unordered_map<const erhe::physics::IRigid_body*, std::size_t> index_of_body;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        index_of_body.emplace(candidates[i].entry->rigid_body.get(), i);
    }
    const auto join = [&candidates](const std::size_t lhs, const std::size_t rhs) -> void {
        candidates[find_group_root(candidates, lhs)].group = find_group_root(candidates, rhs);
    };
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const erhe::physics::IRigid_body* const support = find_support(world, candidates[i]);
        if (support == nullptr) {
            continue;
        }
        const auto supporting = index_of_body.find(support);
        if (supporting != index_of_body.end()) {
            join(i, supporting->second);
        } else if ((candidates[i].terrain != nullptr) && (get_body_terrain(*support) != candidates[i].terrain)) {
            candidates[i].is_held = true; // content below the terrain, on a floor of its own
        }
    }
    for (const std::unique_ptr<Joint_entry>& joint : m_scene_root.get_joint_system().get_entries()) {
        if (!joint->constraint) {
            continue;
        }
        const auto a = index_of_body.find(joint->rigid_body_a);
        const auto b = index_of_body.find(joint->rigid_body_b);
        if ((a != index_of_body.end()) && (b != index_of_body.end())) {
            join(a->second, b->second);
        } else if (a != index_of_body.end()) {
            candidates[a->second].is_held = true;
        } else if (b != index_of_body.end()) {
            candidates[b->second].is_held = true;
        }
    }
    // The root carries its group's highest rise and whether a member is held.
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        Sunken_body_candidate& root = candidates[find_group_root(candidates, i)];
        root.rise    = std::max(root.rise, candidates[i].rise);
        root.is_held = root.is_held || candidates[i].is_held;
    }
    std::size_t lifted_count = 0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const Sunken_body_candidate& root = candidates[find_group_root(candidates, i)];
        if (root.is_held || (root.rise <= 0.0f)) {
            continue;
        }
        erhe::physics::IRigid_body& body      = *candidates[i].entry->rigid_body;
        glm::mat4                   transform = body.get_world_transform();
        transform[3].y += root.rise;
        body.teleport(erhe::physics::Transform{transform});
        ++lifted_count;
    }
    if (lifted_count > 0) {
        log_terrain->info("Scene '{}': {} bodies below a terrain's surface lifted onto it", m_scene_root.get_name(), lifted_count);
    }
    return lifted_count;
}

auto Terrain_collision_surface::is_empty() const -> bool
{
    return !soup;
}

auto Terrain_collision_surface::get_indices() const -> const std::uint32_t*
{
    return indices ? indices->data() : soup->index_data.data();
}

auto Terrain_collision_surface::get_height(const glm::vec2 chunk_position) const -> std::optional<float>
{
    const std::size_t          stride = soup->vertex_format.streams.front().stride;
    const std::uint32_t* const list   = get_indices();
    const auto position = [&](const std::uint32_t index) -> glm::vec3 {
        glm::vec3 p{0.0f};
        std::memcpy(&p, soup->vertex_data.data() + (static_cast<std::size_t>(index) * stride), sizeof(glm::vec3));
        return p;
    };
    for (std::size_t t = 0; (t + 2) < index_count; t += 3) {
        const glm::vec3 a = position(list[t + 0]);
        const glm::vec3 b = position(list[t + 1]);
        const glm::vec3 c = position(list[t + 2]);
        // Barycentric weights in (x, z).
        const float det = ((b.z - c.z) * (a.x - c.x)) + ((c.x - b.x) * (a.z - c.z));
        if (det == 0.0f) {
            continue;
        }
        const float wa = (((b.z - c.z) * (chunk_position.x - c.x)) + ((c.x - b.x) * (chunk_position.y - c.z))) / det;
        const float wb = (((c.z - a.z) * (chunk_position.x - c.x)) + ((a.x - c.x) * (chunk_position.y - c.z))) / det;
        const float wc = 1.0f - wa - wb;
        constexpr float slack = -1.0e-5f;
        if ((wa >= slack) && (wb >= slack) && (wc >= slack)) {
            return (wa * a.y) + (wb * b.y) + (wc * c.y);
        }
    }
    return {};
}

} // namespace editor
