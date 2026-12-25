#include "brushes/brush.hpp"
#include "editor_item_bits.hpp"
#include "brushes/brush_geometry_queue.hpp"
#include "brushes/brush_placement.hpp"

#include "app_context.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "editor_log.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>

using erhe::geometry::make_convex_hull;
using erhe::geometry::get_pointf;

namespace editor {

auto Brush_data::get_name() const -> const std::string&
{
    if (name.empty() && geometry) {
        return geometry->get_name();
    }
    return name;
}

const erhe::property::Property<erhe::property::Object_reference> Brush::material_property =
    erhe::property::Property<erhe::property::Object_reference>::register_member(
        "material", Brush::property_owner_type(), &Brush::m_material,
        erhe::property::Property_metadata{
            .ui = erhe::property::Property_ui{
                .label                = "Material",
                .reference_item_types = erhe::Item_type::material,
                .show_clear_button    = false
            }
        }
    );

namespace {

// The volume in the ratio of the two shapes; the volume as it was when they do not tell one.
[[nodiscard]] auto get_moved_volume(
    const float                                  volume,
    const erhe::physics::ICollision_shape* const before,
    const erhe::physics::ICollision_shape* const after
) -> float
{
    const float mass_before = (before != nullptr) ? before->get_mass_properties().mass : 0.0f;
    const float mass_after  = (after  != nullptr) ? after ->get_mass_properties().mass : 0.0f;
    return ((mass_before > 0.0f) && (mass_after > 0.0f)) ? (volume * (mass_after / mass_before)) : volume;
}

} // anonymous namespace

Brush::Brush(const Brush_data& create_info)
    : Item           {create_info.get_name()}
    , m_data         {create_info}
    , m_geometry_slot{create_info.geometry, create_info.geometry_generator}
{
    // The slot owns the geometry and the generator from here on; the copies in
    // m_data would be a second, stale source of truth.
    const std::shared_ptr<erhe::geometry::Geometry> initial_geometry = m_data.geometry;
    m_data.geometry           = {};
    m_data.geometry_generator = {};

    enable_flag_bits(editor::Editor_item_flags::brush | erhe::Item_flags::show_in_ui);

    m_geometry_slot.set_prepared_callback(
        [this](const erhe::geometry::Geometry& geometry) -> void
        {
            update_facet_statistics(geometry);
        }
    );

    // A brush constructed with a finished geometry is ready right away, so its
    // statistics are filled here instead of by the prepared callback.
    if (initial_geometry) {
        update_facet_statistics(*initial_geometry);
    }
}

auto Brush::get_max_corner_count() -> GEO::index_t
{
    // Tier 1: the statistics exist only once the geometry has been prepared.
    static_cast<void>(get_geometry());
    return m_max_corner_count;
}

auto Brush::get_material() const -> const std::shared_ptr<erhe::primitive::Material>&
{
    return m_material;
}

auto Brush::get_density() const -> float
{
    return m_data.density;
}

auto Brush::get_normal_style() const -> erhe::primitive::Normal_style
{
    return m_data.normal_style;
}

void Brush::set_material(const std::shared_ptr<erhe::primitive::Material>& material)
{
    set_value(material_property, erhe::property::Object_reference{material});
}

auto Brush::make_with_material(const std::shared_ptr<erhe::primitive::Material>& material) const -> std::shared_ptr<Brush>
{
    Brush_data data_copy = m_data;
    data_copy.name = get_name() + " (" + material->get_name() + ")";
    // The fork shares the geometry when this brush is ready and repeats the
    // recipe otherwise, the way a copy of the create info used to.
    data_copy.geometry           = m_geometry_slot.get_geometry_if_ready();
    data_copy.geometry_generator = data_copy.geometry ? Geometry_generator{} : m_geometry_slot.get_generator();
    std::shared_ptr<Brush> result = std::make_shared<Brush>(data_copy);
    result->set_material(material);
    return result;
}

auto Brush::make_shared_payload_copy() const -> std::shared_ptr<Brush>
{
    // Per-library copy: fresh item identity (id, Item_host), same name,
    // sharing the expensive immutable payload (geometry, GPU primitive,
    // collision shapes, scaled entries) by reference - each content library
    // owns its own Brush item while the payload is built only once. The
    // material is intentionally NOT carried over: it would point into the
    // source scene's content library; the destination scene supplies
    // materials at placement time.
    Brush_data data_copy = m_data;
    data_copy.geometry           = m_geometry_slot.get_geometry_if_ready();
    data_copy.geometry_generator = data_copy.geometry ? Geometry_generator{} : m_geometry_slot.get_generator();
    std::shared_ptr<Brush> result = std::make_shared<Brush>(data_copy);
    result->m_primitive        = m_primitive;
    result->m_part_primitives  = m_part_primitives;
    result->m_reference_frames = m_reference_frames;
    result->m_scaled_entries   = m_scaled_entries;
    return result;
}

void Brush::update_facet_statistics(const erhe::geometry::Geometry& geometry)
{
    m_corner_count_to_facets.clear();
    m_max_corner_count = 0;
    const GEO::Mesh& geo_mesh = geometry.get_mesh();
    for (GEO::index_t facet : geo_mesh.facets) {
        const GEO::index_t corner_count = geo_mesh.facets.nb_corners(facet);
        m_max_corner_count = std::max(m_max_corner_count, corner_count);
        m_corner_count_to_facets[corner_count].push_back(facet);
    }
}

auto Brush::get_corner_count_to_facets() -> const std::map<GEO::index_t, std::vector<GEO::index_t>>&
{
    // Tier 1: the statistics are filled during preparation. A failed brush
    // keeps the empty map.
    static_cast<void>(get_geometry());
    return m_corner_count_to_facets;
}

void Brush::late_initialize()
{
    const auto geometry = get_geometry();
    if (!geometry) {
        log_brush->warn("Brush '{}' has no geometry: not initialized", get_name());
        return;
    }
    if (!m_primitive) {
        m_primitive = std::make_shared<erhe::primitive::Primitive>(geometry);
    }
    if (!m_primitive->has_renderable_triangles()) {
        bool brush_renderable_mesh_ok = m_primitive->make_renderable_mesh(m_data.build_info, m_data.normal_style);
        if (!brush_renderable_mesh_ok) {
            log_brush->warn("Brush has no renderable mesh. This is likely due to memory configuration.");
        }
    }
    ERHE_VERIFY(m_primitive->render_shape);
    const std::shared_ptr<erhe::primitive::Primitive_render_shape>& render_shape = m_primitive->render_shape;

    if (!render_shape->has_raytrace_triangles()) {
        render_shape->make_raytrace();
    }

    if (m_part_primitives.empty() && !m_data.part_geometries.empty()) {
        for (const std::shared_ptr<erhe::geometry::Geometry>& part_geometry : m_data.part_geometries) {
            std::shared_ptr<erhe::primitive::Primitive> part = std::make_shared<erhe::primitive::Primitive>(
                part_geometry, m_data.build_info, m_data.normal_style
            );
            part->render_shape->make_raytrace();
            m_part_primitives.push_back(std::move(part));
        }
    }

    if (
        (m_data.body == Brush_body::from_geometry) &&
        !m_data.collision_shape &&
        !m_data.collision_shape_generator
    ) {
        ERHE_PROFILE_SCOPE("make brush convex hull collision shape");

        GEO::Mesh convex_hull{};
        // A geometry with no volume (a flat or degenerate brush) has no convex
        // hull; make_convex_hull() logs the reason and the brush stays without
        // a collision shape.
        const bool convex_hull_ok = make_convex_hull(geometry->get_mesh(), convex_hull);
        if (convex_hull_ok) {
            std::vector<float> coordinates;
            coordinates.resize(convex_hull.vertices.nb() * 3);
            for (GEO::index_t vertex : convex_hull.vertices) {
                const GEO::vec3f p = get_pointf(convex_hull.vertices, vertex);
                coordinates[3 * vertex + 0] = p.x;
                coordinates[3 * vertex + 1] = p.y;
                coordinates[3 * vertex + 2] = p.z;
            }

            m_data.collision_shape = erhe::physics::ICollision_shape::create_convex_hull_shape_shared(
                coordinates.data(),
                static_cast<int>(convex_hull.vertices.nb()),
                static_cast<int>(3 * sizeof(float))
            );
        }
    }

    if ((m_data.volume == 0.0f) && m_data.collision_volume_calculator) {
        ERHE_PROFILE_SCOPE("calculate brush volume");

        m_data.volume = m_data.collision_volume_calculator(1.0);
    }
}

auto Brush::get_reference_frame(const GEO::index_t corner_count, const GEO::index_t in_face_offset, const GEO::index_t corner_offset) -> Reference_frame
{
    for (const auto& reference_frame : m_reference_frames) {
        if (
            (reference_frame.m_corner_count   == corner_count  ) &&
            (reference_frame.m_face_offset    == in_face_offset) &&
            (reference_frame.m_corner_offset0 == corner_offset)
        ) {
            return reference_frame;
        }
    }

    const auto geometry = get_geometry();
    if (!geometry) {
        log_brush->warn("Brush '{}' has no geometry: no reference frame", get_name());
        return Reference_frame{};
    }
    GEO::Mesh& geo_mesh = geometry->get_mesh();

    GEO::index_t face_offset = 0;
    GEO::index_t selected_facet = 0;
    const GEO::index_t facet_end = geo_mesh.facets.nb();
    for (GEO::index_t facet : geo_mesh.facets) {
        const GEO::index_t facet_corner_count = geo_mesh.facets.nb_corners(facet);
        if ((corner_count == 0) || (facet_corner_count == corner_count) || (facet + 1 == facet_end)) {
            selected_facet = facet;
            if (face_offset == in_face_offset) {
                break;
            }
            ++face_offset;
        }
    }
    return m_reference_frames.emplace_back(geo_mesh, selected_facet, in_face_offset, corner_offset, Frame_orientation::in);
}

auto Brush::get_scaled(const double scale) -> const Scaled*
{
    if (!m_primitive || !m_primitive->render_shape) {
        late_initialize();
    }
    if (!m_primitive || !m_primitive->render_shape) {
        // late_initialize() has already named the brush in the log.
        return nullptr;
    }
    const int scale_key = static_cast<int>(scale * c_scale_factor);
    for (const auto& scaled : m_scaled_entries) {
        if (scaled.scale_key == scale_key) {
            return &scaled;
        }
    }
    Scaled& scaled = m_scaled_entries.emplace_back(create_scaled(scale_key));

    const std::shared_ptr<erhe::primitive::Primitive_render_shape>& scaled_render_shape = scaled.primitive->render_shape;
    if (!scaled_render_shape->has_raytrace_triangles()) {
        scaled_render_shape->make_raytrace();
    }
    return &scaled;
}

auto Brush::find_scaled(const std::shared_ptr<erhe::primitive::Primitive>& primitive) const -> const Scaled*
{
    for (const Scaled& scaled : m_scaled_entries) {
        if (scaled.primitive == primitive) {
            return &scaled;
        }
        for (const std::shared_ptr<erhe::primitive::Primitive>& part : scaled.part_primitives) {
            if (part == primitive) {
                return &scaled;
            }
        }
    }
    return nullptr;
}

auto Brush::uses_geometry(const erhe::geometry::Geometry& geometry) const -> bool
{
    const auto is_built_from = [&geometry](const std::shared_ptr<erhe::primitive::Primitive>& primitive) -> bool {
        return primitive && primitive->render_shape && (primitive->render_shape->get_geometry_const().get() == &geometry);
    };
    const auto is_given = [&geometry](const std::shared_ptr<erhe::geometry::Geometry>& part) -> bool { return part.get() == &geometry; };
    return
        is_given(m_geometry_slot.get_geometry_if_ready()) ||
        std::any_of(m_data.part_geometries.begin(), m_data.part_geometries.end(), is_given) ||
        std::any_of(m_scaled_entries.begin(), m_scaled_entries.end(), [&is_built_from](const Scaled& scaled) {
            return
                (scaled.scale_key != c_outdated_scale_key) &&
                (is_built_from(scaled.primitive) || std::any_of(scaled.part_primitives.begin(), scaled.part_primitives.end(), is_built_from));
        });
}

void Brush::replace_primitive(
    const std::shared_ptr<erhe::primitive::Primitive>&                      rebuilt,
    const std::function<std::shared_ptr<erhe::physics::ICollision_shape>()>& get_moved_collision_shape
)
{
    const erhe::geometry::Geometry* const geometry = rebuilt->render_shape->get_geometry_const().get();
    const auto replace = [&rebuilt, geometry](std::shared_ptr<erhe::primitive::Primitive>& primitive) -> bool {
        if (!primitive || !primitive->render_shape || (primitive->render_shape->get_geometry_const().get() != geometry)) {
            return false;
        }
        primitive = rebuilt;
        return true;
    };
    const auto is_given = [geometry](const std::shared_ptr<erhe::geometry::Geometry>& part) -> bool { return part.get() == geometry; };
    const bool is_whole = is_given(m_geometry_slot.get_geometry_if_ready());
    if (!is_whole && std::none_of(m_data.part_geometries.begin(), m_data.part_geometries.end(), is_given)) {
        // The geometry of one scale: that scale alone has the edit.
        for (Scaled& scaled : m_scaled_entries) {
            const bool is_scaled_whole = replace(scaled.primitive);
            for (std::shared_ptr<erhe::primitive::Primitive>& part : scaled.part_primitives) {
                static_cast<void>(replace(part));
            }
            if (is_scaled_whole && get_moved_collision_shape && scaled.collision_shape) {
                const std::shared_ptr<erhe::physics::ICollision_shape> moved = get_moved_collision_shape();
                scaled.volume          = get_moved_volume(scaled.volume, scaled.collision_shape.get(), moved.get());
                scaled.collision_shape = moved;
                scaled.local_inertia   = glm::mat4{0.0f};
                if (moved) {
                    moved->calculate_local_inertia(m_data.density * scaled.volume, scaled.local_inertia);
                }
            }
        }
        return;
    }

    static_cast<void>(replace(m_primitive));
    for (std::shared_ptr<erhe::primitive::Primitive>& part : m_part_primitives) {
        static_cast<void>(replace(part));
    }
    if (is_whole) {
        m_data.normal_style = rebuilt->render_shape->get_normal_style();
    }
    if (get_moved_collision_shape) {
        m_reference_frames.clear();
        // A brush that is not built yet and has no shape of its own makes one of the moved geometry when it is.
        const bool makes_body = m_primitive && (m_data.body == Brush_body::from_geometry);
        if (is_whole && (m_data.collision_shape || m_data.collision_shape_generator || makes_body)) {
            set_moved_collision_shape(get_moved_collision_shape());
        }
    }

    // The other scales are copies of the geometry from before the edit.
    std::erase_if(m_scaled_entries, [](const Scaled& scaled) {
        const std::ptrdiff_t own_uses = 1 + std::count(scaled.part_primitives.begin(), scaled.part_primitives.end(), scaled.primitive);
        return (scaled.scale_key == c_outdated_scale_key) && (scaled.part_primitives.size() == 1) && (scaled.primitive.use_count() <= own_uses);
    });
    for (Scaled& scaled : m_scaled_entries) {
        if (scaled.scale_key == static_cast<int>(c_scale_factor)) {
            scaled = create_scaled(scaled.scale_key);
        } else {
            scaled.scale_key = c_outdated_scale_key;
        }
    }
}

void Brush::set_moved_collision_shape(const std::shared_ptr<erhe::physics::ICollision_shape>& collision_shape)
{
    if ((m_data.volume == 0.0f) && m_data.collision_volume_calculator) {
        m_data.volume = m_data.collision_volume_calculator(1.0f);
    }
    const std::shared_ptr<erhe::physics::ICollision_shape> before = (!m_data.collision_shape && m_data.collision_shape_generator)
        ? m_data.collision_shape_generator(1.0f)
        : m_data.collision_shape;
    m_data.volume                      = get_moved_volume(m_data.volume, before.get(), collision_shape.get());
    m_data.collision_shape             = collision_shape;
    m_data.collision_shape_generator   = {};
    m_data.collision_volume_calculator = {};
}

auto Brush::capture_shape() const -> std::shared_ptr<const Brush_shape>
{
    return std::make_shared<const Brush_shape>(
        Brush_shape{
            .primitive                   = m_primitive,
            .part_primitives             = m_part_primitives,
            .reference_frames            = m_reference_frames,
            .scaled_entries              = m_scaled_entries,
            .normal_style                = m_data.normal_style,
            .volume                      = m_data.volume,
            .collision_volume_calculator = m_data.collision_volume_calculator,
            .collision_shape             = m_data.collision_shape,
            .collision_shape_generator   = m_data.collision_shape_generator
        }
    );
}

void Brush::restore_shape(const Brush_shape& shape)
{
    m_primitive                        = shape.primitive;
    m_part_primitives                  = shape.part_primitives;
    m_reference_frames                 = shape.reference_frames;
    m_scaled_entries                   = shape.scaled_entries;
    m_data.normal_style                = shape.normal_style;
    m_data.volume                      = shape.volume;
    m_data.collision_volume_calculator = shape.collision_volume_calculator;
    m_data.collision_shape             = shape.collision_shape;
    m_data.collision_shape_generator   = shape.collision_shape_generator;
}

auto Brush::get_part_count() const -> std::size_t
{
    return std::max<std::size_t>(1, m_data.part_geometries.size());
}

auto Brush::make_part_primitives(const float scale, const std::shared_ptr<erhe::primitive::Primitive>& whole) const -> std::vector<std::shared_ptr<erhe::primitive::Primitive>>
{
    if (m_part_primitives.empty()) {
        return {whole};
    }
    if (scale == 1.0f) {
        return m_part_primitives;
    }
    std::vector<std::shared_ptr<erhe::primitive::Primitive>> result;
    for (const std::shared_ptr<erhe::primitive::Primitive>& part : m_part_primitives) {
        std::shared_ptr<erhe::geometry::Geometry> scaled_geometry = std::make_shared<erhe::geometry::Geometry>();
        scaled_geometry->copy_with_transform(*part->render_shape->get_geometry().get(), GEO::create_scaling_matrix(scale));
        scaled_geometry->set_name(fmt::format("{} scaled by {}", part->get_name(), scale));
        std::shared_ptr<erhe::primitive::Primitive> scaled_part = std::make_shared<erhe::primitive::Primitive>(
            scaled_geometry, m_data.build_info, part->render_shape->get_normal_style()
        );
        scaled_part->render_shape->make_raytrace();
        result.push_back(std::move(scaled_part));
    }
    return result;
}

auto Brush::create_scaled(const int scale_key) -> Scaled
{
    ERHE_PROFILE_FUNCTION();

    const float scale = static_cast<float>(scale_key) / c_scale_factor;
    if (scale == 1.0f) {
        glm::mat4 local_inertia{0.0f};
        if (m_data.collision_shape) {
            ERHE_VERIFY(m_data.collision_shape->is_convex());
            const float mass = m_data.density * m_data.volume;
            m_data.collision_shape->calculate_local_inertia(mass, local_inertia);
            return Scaled{
                .scale_key       = scale_key,
                .primitive       = m_primitive,
                .collision_shape = m_data.collision_shape,
                .volume          = m_data.volume,
                .local_inertia   = local_inertia,
                .part_primitives = make_part_primitives(scale, m_primitive)
            };
        } else if (m_data.collision_shape_generator) {
            const std::shared_ptr<erhe::physics::ICollision_shape> generated_collision_shape = m_data.collision_shape_generator(scale);
            const float mass = m_data.density * m_data.volume;
            generated_collision_shape->calculate_local_inertia(mass, local_inertia);
            return Scaled{
                .scale_key       = scale_key,
                .primitive       = m_primitive,
                .collision_shape = generated_collision_shape,
                .volume          = m_data.volume,
                .local_inertia   = local_inertia,
                .part_primitives = make_part_primitives(scale, m_primitive)
            };
        }
        return Scaled{
            .scale_key       = scale_key,
            .primitive       = m_primitive,
            .collision_shape = {},
            .volume          = m_data.volume,
            .local_inertia   = local_inertia,
            .part_primitives = make_part_primitives(scale, m_primitive)
        };
    }

    log_brush->trace("create_scaled() scale = {}", scale);

    // Must create transformed copy for Geometry to deal with Geometry::m_edge_to_facets for example
    auto scaled_geometry = std::make_shared<erhe::geometry::Geometry>();
    scaled_geometry->copy_with_transform(*m_primitive->render_shape->get_geometry().get(), GEO::create_scaling_matrix(scale));
    scaled_geometry->set_name(fmt::format("{} scaled by {}", m_primitive->get_name(), scale));

    std::shared_ptr<erhe::primitive::Primitive> scaled_primitive = std::make_shared<erhe::primitive::Primitive>(
        scaled_geometry,
        m_data.build_info,
        m_data.normal_style
    );

    glm::mat4 local_inertia{0.0f};
    if (m_data.collision_shape) {
        ERHE_VERIFY(m_data.collision_shape->is_convex());
        const auto scaled_volume          = m_data.volume * scale * scale * scale;
        const auto mass                   = m_data.density * scaled_volume;
        auto       scaled_collision_shape = erhe::physics::ICollision_shape::create_uniform_scaling_shape_shared(
            m_data.collision_shape,
            scale
        );
        scaled_collision_shape->calculate_local_inertia(mass, local_inertia);
        return Scaled{
            .scale_key       = scale_key,
            .primitive       = scaled_primitive,
            .collision_shape = scaled_collision_shape,
            .volume          = scaled_volume,
            .local_inertia   = local_inertia,
            .part_primitives = make_part_primitives(scale, scaled_primitive)
        };
    } else if (m_data.collision_shape_generator) {
        const std::shared_ptr<erhe::physics::ICollision_shape> scaled_collision_shape = m_data.collision_shape_generator(scale);
        const float scaled_volume = m_data.collision_volume_calculator
            ? m_data.collision_volume_calculator(scale)
            : m_data.volume * scale * scale * scale;
        const float mass = m_data.density * scaled_volume;
        scaled_collision_shape->calculate_local_inertia(mass, local_inertia);
        return Scaled{
            .scale_key       = scale_key,
            .primitive       = scaled_primitive,
            .collision_shape = scaled_collision_shape,
            .volume          = scaled_volume,
            .local_inertia   = local_inertia,
            .part_primitives = make_part_primitives(scale, scaled_primitive)
        };
    }
    return Scaled{
        .scale_key       = scale_key,
        .primitive       = scaled_primitive,
        .collision_shape = {},
        .volume          = m_data.volume * scale * scale * scale,
        .local_inertia   = local_inertia,
        .part_primitives = make_part_primitives(scale, scaled_primitive)
    };
}

const std::string empty_string = {};

auto Brush::get_geometry() -> std::shared_ptr<erhe::geometry::Geometry>
{
    return m_geometry_slot.get_geometry(get_name());
}

auto Brush::request_geometry() -> Brush_geometry_request_outcome
{
    const Brush_geometry_request_outcome outcome = m_geometry_slot.request();
    if (outcome == Brush_geometry_request_outcome::not_applicable) {
        return outcome;
    }
    // `newly_queued` puts the brush in the queue, `already_queued` moves it to
    // the front (R5). A brush whose queue is gone, or that no shared_ptr owns,
    // stays `queued` until a tier 1 consumer prepares it on its own thread.
    const std::shared_ptr<Brush_geometry_queue_state> queue = m_data.geometry_queue.lock();
    if (!queue) {
        return outcome;
    }
    const std::shared_ptr<erhe::Item_base> self_item = weak_from_this().lock();
    const std::shared_ptr<Brush>           self      = std::dynamic_pointer_cast<Brush>(self_item);
    if (!self) {
        return outcome;
    }
    queue->request(self, get_name());
    return outcome;
}

auto Brush::prepare_geometry_if_queued(const std::string_view name) -> Brush_geometry_worker_outcome
{
    return m_geometry_slot.prepare_if_queued(name);
}

auto Brush::get_geometry_state() const -> Brush_geometry_state
{
    return m_geometry_slot.get_state();
}

auto Brush::get_geometry_if_ready() const -> std::shared_ptr<erhe::geometry::Geometry>
{
    return m_geometry_slot.get_geometry_if_ready();
}

auto Brush::make_instance(const Instance_create_info& instance_create_info) -> std::shared_ptr<erhe::scene::Node>
{
    ERHE_PROFILE_FUNCTION();

    late_initialize();

    const Scaled* scaled_pointer = get_scaled(instance_create_info.scale);
    if (scaled_pointer == nullptr) {
        log_brush->warn("Brush '{}' has no geometry: not placed in the scene", get_name());
        return {};
    }
    const Scaled& scaled = *scaled_pointer;

    const std::string_view name = this->get_name();

    log_scene->trace(
        "creating {} with material {}",
        name,
        instance_create_info.material ? instance_create_info.material->get_name() : std::string{}
    );

    // The instance prim IS the mesh (doc/erhe/usd_compatibility_design.md C5): it
    // carries the instance transform, the node flags and the physics body.
    auto mesh = std::make_shared<erhe::scene::Mesh>(name);
    const std::shared_ptr<erhe::scene::Node>& node = mesh;
    for (std::size_t part = 0, end = scaled.part_primitives.size(); part < end; ++part) {
        const std::span<const std::shared_ptr<erhe::primitive::Material>> part_materials = instance_create_info.part_materials;
        const std::shared_ptr<erhe::primitive::Material>& part_material =
            ((part < part_materials.size()) && part_materials[part]) ? part_materials[part] : instance_create_info.material;
        mesh->add_primitive(scaled.part_primitives[part], part_material);
    }

    ERHE_VERIFY(instance_create_info.scene_root != nullptr);

    mesh->layer_id = instance_create_info.scene_root->layers().content()->id;
    // lock_edit seals the prim against value writes, so it is enabled last,
    // after every value this instance authors (P8: the rigid body is values of
    // the prim, and the sealed floor instance would otherwise carry none).
    const uint64_t sealing_flags   = erhe::Item_flags::lock_edit;
    const uint64_t deferred_flags  = (instance_create_info.mesh_flags | instance_create_info.node_flags) & sealing_flags;
    mesh->enable_flag_bits   (instance_create_info.mesh_flags & ~sealing_flags);
    if (instance_create_info.mesh_shadow_cast) {
        mesh->set_value(erhe::scene::Mesh::shadow_cast_property, true);
    }
    if (instance_create_info.mesh_lightmapped) {
        mesh->set_value(erhe::scene::Mesh::lightmapped_property, true);
    }
    node->set_world_from_node(instance_create_info.world_from_node);
    node->enable_flag_bits   (instance_create_info.node_flags & ~sealing_flags);

    if (instance_create_info.scene_root->has_physics_world()) {
        if (m_data.collision_shape || m_data.collision_shape_generator) {
            ERHE_PROFILE_SCOPE("make brush node physics");

            // Without a mass value the body's mass is its shape volume times the material density, at the node's world
            // scale (doc/editor/physics.md "Collision shapes follow the node's scale"); a brush of the default density
            // writes none. Another density writes its mass at the placed scale, and a massless brush (density 0, the
            // floor) none: it is only valid as a static body, and the mass property rejects 0.
            std::optional<float> mass{};
            if (instance_create_info.mass_override.has_value()) {
                mass = instance_create_info.mass_override.value();
            } else if ((m_data.density != erhe::physics::c_default_density) && (m_data.density > 0.0f)) {
                const glm::vec3 world_scale = glm::abs(erhe::scene::Trs_transform{instance_create_info.world_from_node}.get_scale());
                mass = m_data.density * scaled.volume * world_scale.x * world_scale.y * world_scale.z;
            }
            const erhe::physics::IRigid_body_create_info rigid_body_create_info{
                .collision_shape  = scaled.collision_shape,
                .mass             = mass,
                .debug_label      = std::string{name},
                .motion_mode      = instance_create_info.motion_mode,
            };
            // The shape is runtime state of the node's physics system, which scales it to the node's world scale; the
            // create info's fields become values of the node (D1).
            // The instance is not in the scene yet, so the system is named
            // through the destination scene root rather than through the node.
            instance_create_info.scene_root->get_node_physics_system().set_collision_shape(
                *node.get(), scaled.collision_shape
            );
            write_node_physics_create_info(*node.get(), rigid_body_create_info);
        }
    }

    if (deferred_flags != 0u) {
        node->enable_flag_bits(deferred_flags);
    }

    return node;
}

auto Brush::get_bounding_box() -> erhe::math::Aabb
{
    if (
        !m_primitive ||
        !m_primitive->has_renderable_triangles() ||
        !m_primitive->render_shape->get_renderable_mesh().bounding_box.is_valid_3d() // TODO is this condition needed?
    ) {
        late_initialize();
    }
    if (!m_primitive) {
        // late_initialize() has already named the brush in the log.
        return erhe::math::Aabb{};
    }
    return m_primitive->get_bounding_box();
}

auto make_brush_instance_insert(
    App_context&                                      context,
    Brush&                                            brush,
    Scene_root&                                       scene_root,
    const glm::mat4&                                  world_from_node,
    const std::span<const std::shared_ptr<erhe::primitive::Material>> materials,
    double                                            scale,
    erhe::physics::Motion_mode                        motion_mode,
    std::shared_ptr<erhe::Hierarchy>                  parent,
    std::size_t                                       index_in_parent,
    std::optional<float>                              mass_override
) -> Brush_instance_insert
{
    constexpr uint64_t mesh_flags =
        erhe::Item_flags::content     |
        erhe::Item_flags::id          |
        erhe::Item_flags::show_in_ui;
    constexpr uint64_t node_flags =
        erhe::Item_flags::content     |
        editor::Editor_item_flags::expand      |
        erhe::Item_flags::show_in_ui;

    const Instance_create_info create_info{
        .node_flags      = node_flags,
        .mesh_flags      = mesh_flags,
        .scene_root      = &scene_root,
        .world_from_node = world_from_node,
        .material        = materials.empty() ? std::shared_ptr<erhe::primitive::Material>{} : materials.front(),
        .part_materials  = materials,
        .scale           = scale,
        .motion_mode     = motion_mode,
        .mass_override   = mass_override,
    };

    std::shared_ptr<erhe::scene::Node> instance_node = brush.make_instance(create_info);
    if (!instance_node) {
        // make_instance() has already named the brush in the log.
        return {};
    }

    std::shared_ptr<Brush> shared_brush = std::dynamic_pointer_cast<Brush>(brush.shared_from_this());
    set_brush_placement(*instance_node.get(), shared_brush, GEO::NO_FACET, GEO::NO_CORNER);

    if (!parent) {
        parent = scene_root.get_scene().get_root_node();
    }

    std::shared_ptr<Operation> operation = std::make_shared<Item_insert_remove_operation>(
        Item_insert_remove_operation::Parameters{
            .context         = context,
            .item            = instance_node,
            .parent          = parent,
            .mode            = Item_insert_remove_operation::Mode::insert,
            .index_in_parent = index_in_parent
        }
    );
    return Brush_instance_insert{.node = instance_node, .operation = operation};
}

auto place_brush_in_scene(
    App_context&                                      context,
    Brush&                                            brush,
    Scene_root&                                       scene_root,
    const glm::mat4&                                  world_from_node,
    const std::shared_ptr<erhe::primitive::Material>& material,
    double                                            scale,
    erhe::physics::Motion_mode                        motion_mode,
    std::shared_ptr<erhe::Hierarchy>                  parent,
    std::size_t                                       index_in_parent,
    std::optional<float>                              mass_override
) -> std::shared_ptr<erhe::scene::Node>
{
    const Brush_instance_insert insert = make_brush_instance_insert(
        context, brush, scene_root, world_from_node, std::span<const std::shared_ptr<erhe::primitive::Material>>{&material, 1},
        scale, motion_mode, parent, index_in_parent, mass_override
    );
    if (!insert.node) {
        return {};
    }
    context.operation_stack->queue(insert.operation);
    return insert.node;
}

void set_copied_brush_collision_shapes(Scene_root& scene_root, erhe::Hierarchy& subtree)
{
    erhe::scene::Mesh* const mesh = dynamic_cast<erhe::scene::Mesh*>(&subtree);
    if ((mesh != nullptr) && carries_node_physics(*mesh) && !mesh->get_primitives().empty()) {
        const std::optional<Brush_placement_data> placement = read_brush_placement(*mesh);
        const Brush::Scaled* const scaled = (placement.has_value() && placement.value().brush)
            ? placement.value().brush->find_scaled(mesh->get_primitives().front().primitive)
            : nullptr;
        if ((scaled != nullptr) && scaled->collision_shape) {
            // The copy is not in the scene yet, so the system is named through the destination (as make_instance()),
            // which scales the shape to the copy's world scale when the copy enters the scene.
            scene_root.get_node_physics_system().set_collision_shape(*mesh, scaled->collision_shape);
        }
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : subtree.get_children()) {
        set_copied_brush_collision_shapes(scene_root, *child);
    }
}

}
