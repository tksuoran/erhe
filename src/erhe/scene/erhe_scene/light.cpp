// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_scene/light.hpp"
#include "erhe_scene/light_snapshot.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene_host.hpp"
#include "erhe_scene/scene_log.hpp"
#include "erhe_utility/bit_helpers.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace erhe::scene {

namespace {

using erhe::property::Dependency_object;
using erhe::property::Property;
using erhe::property::Property_changed_args;
using erhe::property::Property_flags;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

const erhe::property::Owner_type c_owner = Light::property_owner_type();

// Every field of KHR_lights_punctual plus ERHE_light's typed cast_shadow /
// infinite_range: the glTF exporter writes these natively (temperature has
// no glTF carrier and is not one of them).
constexpr uint32_t c_native            = Property_flags::serialize | Property_flags::native_gltf;
constexpr uint32_t c_animatable_native = c_native | Property_flags::animatable;

constexpr erhe::property::Enum_entry c_light_type_entries[] = {
    { "Directional", static_cast<int32_t>(Light_type::directional) },
    { "Point",       static_cast<int32_t>(Light_type::point)       },
    { "Spot",        static_cast<int32_t>(Light_type::spot)        }
};

auto is_spot(const Dependency_object& object) -> bool
{
    return static_cast<const Light&>(object).get_light_type() == Light_type::spot;
}

auto has_solid_angle(const Dependency_object& object) -> bool
{
    return static_cast<const Light&>(object).get_light_type() != Light_type::directional;
}

auto has_temperature(const Dependency_object& object) -> bool
{
    return static_cast<const Light&>(object).get_temperature() > 0.0f;
}

// A coerced float: clamped into [min_value, max_value] on every write, the animated layer included.
auto clamp_float(const float min_value, const float max_value) -> erhe::property::Coerce_callback
{
    return [min_value, max_value](const Dependency_object&, const erhe::property::Property_value& value) -> erhe::property::Property_value {
        return std::clamp(std::get<float>(value), min_value, max_value);
    };
}

auto log_slider(const float min, const float max, const std::string_view label, const std::string_view tooltip = {}, Property_ui::Visible_when visible_when = {}) -> Property_ui
{
    return Property_ui{.min = min, .max = max, .presentation = Property_ui::Presentation::slider, .logarithmic = true, .tooltip = tooltip, .label = label, .visible_when = std::move(visible_when)};
}

// Map texels available to the region a projection covers, per axis: the map
// size minus the coverage margin on both sides and minus snap_slack_texels on
// both sides (a snap that moves the covered region by less than one texel
// either way).
auto get_covered_texels(
    const Light_projection_parameters& parameters,
    const float                        snap_slack_texels
) -> glm::vec2
{
    const float     margin = parameters.shadow_map_footprint.get_coverage_margin_texels();
    const glm::vec2 viewport_size{
        static_cast<float>(parameters.shadow_map_viewport.width),
        static_cast<float>(parameters.shadow_map_viewport.height)
    };
    return glm::max(viewport_size - glm::vec2{2.0f * (margin + snap_slack_texels)}, glm::vec2{1.0f});
}

// Width and height of the stable directional projection: the shadow-range
// square (2 r) maps to the covered texels, so the square stays the coverage
// margin inside the map wherever the texel snap moves the projection centre.
auto get_stable_directional_extent(const Light_projection_parameters& parameters) -> glm::vec2
{
    const float     r                 = parameters.view_camera->get_shadow_range();
    const bool      texel_snap        = (parameters.fit_settings == nullptr) || parameters.fit_settings->texel_snap;
    const float     snap_slack_texels = texel_snap ? 1.0f : 0.0f;
    const glm::vec2 viewport_size{
        static_cast<float>(parameters.shadow_map_viewport.width),
        static_cast<float>(parameters.shadow_map_viewport.height)
    };
    return (2.0f * r) * viewport_size / get_covered_texels(parameters, snap_slack_texels);
}

} // anonymous namespace

auto Shadow_map_footprint::from_kernel_width(const unsigned int kernel_width) -> Shadow_map_footprint
{
    return Shadow_map_footprint{
        .tap_reach_texels = (kernel_width == 0) ? 0.5f : (0.5f * static_cast<float>(kernel_width))
    };
}

auto Shadow_map_footprint::get_border_texels() const -> int
{
    return std::max(1, static_cast<int>(std::ceil(tap_reach_texels)));
}

auto Shadow_map_footprint::get_coverage_margin_texels() const -> float
{
    return static_cast<float>(get_border_texels()) + tap_reach_texels - 0.5f;
}

const erhe::property::Enum_info c_light_type_enum_info{"Light_type", c_light_type_entries};

const Property<Light_type> Light::light_type_property = Property<Light_type>::register_property(
    "light_type", c_owner, c_light_type_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Light_type::directional), .property_changed = Light::on_light_property_changed, .inherits = true, .flags = c_native, .ui = Property_ui{.label = "Light Type"}}
);
const Property<glm::vec3> Light::color_property = Property<glm::vec3>::register_property(
    "color", c_owner,
    Property_metadata{.default_value = glm::vec3{1.0f, 1.0f, 1.0f}, .property_changed = Light::on_light_property_changed, .inherits = true, .flags = c_animatable_native, .ui = Property_ui{.presentation = Property_ui::Presentation::color, .tooltip = "Tint; modulated by the blackbody color while Temperature is positive", .label = "Color"}}
);
const Property<float> Light::intensity_property = Property<float>::register_property(
    "intensity", c_owner,
    Property_metadata{.default_value = 1.0f, .property_changed = Light::on_light_property_changed, .inherits = true, .flags = c_animatable_native, .ui = log_slider(0.01f, 20000.0f, "Intensity", "KHR_lights_punctual units: lux for directional lights, candela for point and spot lights")}
);
const Property<float> Light::flux_property = Property<float>::register_computed(
    "flux", c_owner,
    [](const Dependency_object& object) -> erhe::property::Property_value { return static_cast<const Light&>(object).get_luminous_flux(); },
    [](Dependency_object& object, const erhe::property::Property_value& value) { static_cast<Light&>(object).set_luminous_flux(std::get<float>(value)); },
    Light::intensity_property.get(),
    Property_metadata{.ui = log_slider(0.01f, 200000.0f, "Flux (lm)", "Luminous flux: intensity times the emission solid angle of a point or spot light; editing it writes Intensity", has_solid_angle)}
);
const Property<float> Light::temperature_property = Property<float>::register_property(
    "temperature", c_owner,
    Property_metadata{.default_value = 0.0f, .property_changed = Light::on_light_property_changed, .inherits = true, .flags = Property_flags::serialize | Property_flags::animatable, .ui = Property_ui{.min = 0.0f, .max = 12000.0f, .presentation = Property_ui::Presentation::slider, .tooltip = "Correlated color temperature in Kelvin; 0 disables the temperature contribution", .label = "Temperature"}}
);
const Property<glm::vec3> Light::blackbody_property = Property<glm::vec3>::register_computed(
    "blackbody", c_owner,
    [](const Dependency_object& object) -> erhe::property::Property_value { return Light::blackbody_color(static_cast<const Light&>(object).get_temperature()); },
    Property_metadata{.ui = Property_ui{.presentation = Property_ui::Presentation::color, .tooltip = "Chromaticity of a blackbody radiator at Temperature; multiplies Color", .label = "Blackbody", .visible_when = has_temperature}}
);
const Property<float> Light::range_property = Property<float>::register_property(
    "range", c_owner,
    Property_metadata{.default_value = 100.0f, .property_changed = Light::on_light_property_changed, .coerce = clamp_float(0.0f, std::numeric_limits<float>::max()), .inherits = true, .flags = c_animatable_native, .ui = log_slider(1.0f, 20000.0f, "Range", "Distance the light reaches; a point light with range 0 emits no light")}
);
const Property<float> Light::inner_spot_angle_property = Property<float>::register_property(
    "inner_spot_angle", c_owner,
    Property_metadata{.default_value = glm::pi<float>() * 0.4f, .property_changed = Light::on_light_property_changed, .coerce = clamp_float(0.0f, glm::pi<float>()), .inherits = true, .flags = c_animatable_native, .ui = Property_ui{.min = 0.0f, .max = glm::pi<float>(), .presentation = Property_ui::Presentation::angle_degrees, .label = "Inner Spot", .visible_when = is_spot}}
);
const Property<float> Light::outer_spot_angle_property = Property<float>::register_property(
    "outer_spot_angle", c_owner,
    Property_metadata{.default_value = glm::pi<float>() * 0.5f, .property_changed = Light::on_light_property_changed, .coerce = clamp_float(0.0f, glm::pi<float>()), .inherits = true, .flags = c_animatable_native, .ui = Property_ui{.min = 0.0f, .max = glm::pi<float>(), .presentation = Property_ui::Presentation::angle_degrees, .tooltip = "0 makes the spot light inactive", .label = "Outer Spot", .visible_when = is_spot}}
);
const Property<bool> Light::cast_shadow_property = Property<bool>::register_property(
    "cast_shadow", c_owner,
    Property_metadata{.default_value = true, .property_changed = Light::on_light_property_changed, .inherits = true, .flags = c_native, .ui = Property_ui{.label = "Cast Shadow"}}
);

auto Light::get_texture_from_clip(const erhe::math::Depth_range depth_range, const erhe::math::Coordinate_conventions& conventions) -> glm::mat4
{
    // Metal (top-left origin): y needs to be flipped: y_tex = -0.5 * y_ndc + 0.5
    // OpenGL (bottom-left origin): y_tex = 0.5 * y_ndc + 0.5
    const float y_scale = (conventions.framebuffer_origin == erhe::math::Framebuffer_origin::top_left) ? -0.5f : 0.5f;

    if (depth_range == erhe::math::Depth_range::zero_to_one) {
        // z already in [0,1], identity for z
        return glm::mat4{
            0.5f,    0.0f, 0.0f, 0.0f,
            0.0f, y_scale, 0.0f, 0.0f,
            0.0f,    0.0f, 1.0f, 0.0f,
            0.5f,    0.5f, 0.0f, 1.0f
        };
    } else {
        // negative_one_to_one: z in [-1,1], needs scale+bias to [0,1]
        return glm::mat4{
            0.5f,    0.0f, 0.0f, 0.0f,
            0.0f, y_scale, 0.0f, 0.0f,
            0.0f,    0.0f, 0.5f, 0.0f,
            0.5f,    0.5f, 0.5f, 1.0f
        };
    }
}

auto Light::get_clip_from_texture(const erhe::math::Depth_range depth_range, const erhe::math::Coordinate_conventions& conventions) -> glm::mat4
{
    const float y_scale = (conventions.framebuffer_origin == erhe::math::Framebuffer_origin::top_left) ? -2.0f : 2.0f;
    const float y_bias  = (conventions.framebuffer_origin == erhe::math::Framebuffer_origin::top_left) ?  1.0f : -1.0f;

    if (depth_range == erhe::math::Depth_range::zero_to_one) {
        // Inverse of zero_to_one texture_from_clip
        return glm::mat4{
             2.0f,    0.0f, 0.0f, 0.0f,
             0.0f, y_scale, 0.0f, 0.0f,
             0.0f,    0.0f, 1.0f, 0.0f,
            -1.0f,  y_bias, 0.0f, 1.0f
        };
    } else {
        // Inverse of negative_one_to_one texture_from_clip
        return glm::mat4{
             2.0f,    0.0f, 0.0f, 0.0f,
             0.0f, y_scale, 0.0f, 0.0f,
             0.0f,    0.0f, 2.0f, 0.0f,
            -1.0f,  y_bias,-1.0f, 1.0f
        };
    }
}

Light::~Light() noexcept = default;

// See Xform: the transform level owns children and a scene host, so a plain
// copy is not a clone; Light(src, for_clone) is the clone path.

Light::Light(const std::string_view name)
    : Item{name}
{
    refresh_values();
}

Light::Light(const Light& src, erhe::for_clone)
    : Item    {src, erhe::for_clone{}} // the property entries copy with the base (D10)
    , layer_id{src.layer_id}
{
    refresh_values();
}

void Light::refresh_values()
{
    m_values.light_type       = get_value(light_type_property);
    m_values.color            = get_value(color_property);
    m_values.intensity        = get_value(intensity_property);
    m_values.temperature      = get_value(temperature_property);
    m_values.range            = get_value(range_property);
    m_values.inner_spot_angle = get_value(inner_spot_angle_property);
    m_values.outer_spot_angle = get_value(outer_spot_angle_property);
    m_values.cast_shadow      = get_value(cast_shadow_property);
}

auto Light::get_effective_color() const -> glm::vec3
{
    return get_effective_color(get_color(), get_temperature());
}

auto Light::get_effective_color(const glm::vec3& color, const float temperature) -> glm::vec3
{
    return (temperature > 0.0f) ? color * blackbody_color(temperature) : color;
}

auto Light::blackbody_color(const float temperature_kelvin) -> glm::vec3
{
    // Planckian locus in CIE 1960 UCS via the Krystek (1985) rational
    // approximation, valid for 1000 K .. 15000 K.
    const float t  = std::clamp(temperature_kelvin, 1000.0f, 15000.0f);
    const float t2 = t * t;
    const float u  = (0.860117757f + 1.54118254e-4f * t + 1.28641212e-7f * t2) / (1.0f + 8.42420235e-4f * t + 7.08145163e-7f * t2);
    const float v  = (0.317398726f + 4.22806245e-5f * t + 4.20481691e-8f * t2) / (1.0f - 2.89741816e-5f * t + 1.61456053e-7f * t2);

    // CIE 1960 UCS -> CIE 1931 xy -> XYZ with Y = 1
    const float d = 2.0f * u - 8.0f * v + 4.0f;
    const float x = 3.0f * u / d;
    const float y = 2.0f * v / d;
    const float X = x / y;
    const float Z = (1.0f - x - y) / y;

    // XYZ -> linear sRGB (D65); Y contributes its column times 1
    glm::vec3 rgb{
         3.2404542f * X - 1.5371385f - 0.4985314f * Z,
        -0.9692660f * X + 1.8760108f + 0.0415560f * Z,
         0.0556434f * X - 0.2040259f + 1.0572252f * Z
    };
    rgb = glm::max(rgb, glm::vec3{0.0f});
    const float max_component = std::max(rgb.r, std::max(rgb.g, rgb.b));
    return (max_component > 0.0f) ? rgb / max_component : glm::vec3{1.0f};
}

auto Light::get_solid_angle() const -> float
{
    switch (get_light_type()) {
        case Type::point: return 4.0f * glm::pi<float>();
        case Type::spot:  return 2.0f * glm::pi<float>() * (1.0f - std::cos(get_outer_spot_angle() * 0.5f));
        default:          return 0.0f;
    }
}

auto Light::get_luminous_flux() const -> float
{
    const float solid_angle = get_solid_angle();
    const float intensity = get_intensity();
    return (solid_angle > 0.0f) ? intensity * solid_angle : intensity;
}

void Light::set_luminous_flux(const float lumens)
{
    const float solid_angle = get_solid_angle();
    set_intensity((solid_angle > 0.0f) ? lumens / solid_angle : lumens);
}

auto Light::get_light_frame() const -> Light_frame
{
    const glm::mat4 world_from_node = Xformable::world_from_node();

    // Node scale participates here: it is part of how the node axes end up
    // oriented in world space (non-uniform scale reorients them, negative scale
    // mirrors them). It must not survive the normalization / orthogonalization
    // below - see Light_frame.
    const glm::vec3 node_z = glm::vec3{world_from_node * glm::vec4{0.0f, 0.0f, 1.0f, 0.0f}};
    const glm::vec3 node_y = glm::vec3{world_from_node * glm::vec4{0.0f, 1.0f, 0.0f, 0.0f}};

    Light_frame frame{};
    frame.position = glm::vec3{world_from_node * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}};

    // Degenerate axes (zero scale component) fall back to a fixed frame rather
    // than producing NaNs downstream.
    constexpr float epsilon = 1e-8f;
    frame.direction = (glm::dot(node_z, node_z) > epsilon) ? glm::normalize(node_z) : glm::vec3{0.0f, 0.0f, 1.0f};

    // Gram-Schmidt: keep the node up vector, minus its component along the light
    // direction. Pick a substitute axis when the two are (near) parallel.
    glm::vec3 up = node_y - frame.direction * glm::dot(frame.direction, node_y);
    if (glm::dot(up, up) <= epsilon) {
        const glm::vec3 fallback = (std::abs(frame.direction.y) < 0.9f) ? glm::vec3{0.0f, 1.0f, 0.0f} : glm::vec3{1.0f, 0.0f, 0.0f};
        up = fallback - frame.direction * glm::dot(frame.direction, fallback);
    }
    frame.up    = glm::normalize(up);
    // Right-handed by construction, so a mirrored (negative determinant) light
    // node still yields a proper rotation - only the direction it mirrored to.
    frame.right = glm::cross(frame.up, frame.direction);

    frame.world_from_light = glm::mat4{
        glm::vec4{frame.right,     0.0f},
        glm::vec4{frame.up,        0.0f},
        glm::vec4{frame.direction, 0.0f},
        glm::vec4{frame.position,  1.0f}
    };
    // Rigid transform: inverse is transpose(rotation) with the rotated negative translation.
    const glm::mat3 rotation_transpose = glm::transpose(glm::mat3{frame.world_from_light});
    frame.light_from_world = glm::mat4{rotation_transpose};
    frame.light_from_world[3] = glm::vec4{-(rotation_transpose * frame.position), 1.0f};

    return frame;
}

void Light::handle_item_host_update(erhe::Item_host* const old_item_host, erhe::Item_host* const new_item_host)
{
    const auto shared_this = std::static_pointer_cast<Light>(shared_from_this()); // keep alive

    // The node registration first: the light layer below holds a light the
    // scene already knows as a node.
    Xformable::handle_item_host_update(old_item_host, new_item_host);

    Scene_host* old_scene_host = dynamic_cast<Scene_host*>(old_item_host);
    Scene_host* new_scene_host = dynamic_cast<Scene_host*>(new_item_host);

    if (old_scene_host) {
        old_scene_host->unregister_light(shared_this);
    }
    if (new_scene_host) {
        new_scene_host->register_light(shared_this);
    }
}

// D19: every Light property re-resolves the scene light set on change.
void Light::on_light_property_changed(Dependency_object& object, const Property_changed_args&)
{
    Light& light = static_cast<Light&>(object);
    // The mirror first: the computed rows below and every reader after this
    // change read the getters.
    light.refresh_values();
    // D26: the computed rows derive from the stored ones; an expression
    // reading them re-evaluates on the change (one null check each when
    // nothing reads them).
    light.invalidate_dependents(flux_property.get());
    light.invalidate_dependents(blackbody_property.get());
    light.notify_changed();
}

void Light::notify_changed()
{
    Scene_host* const scene_host = static_cast<Scene_host*>(get_item_host());
    if (scene_host == nullptr) {
        return;
    }
    const std::shared_ptr<Light> shared_this = std::static_pointer_cast<Light>(weak_from_this().lock());
    if (shared_this) {
        scene_host->on_light_changed(shared_this);
    }
}

auto Light::projection(const Light_projection_parameters& parameters) const -> Projection
{
    return Light_snapshot{*this}.projection(parameters);
}

auto Light::projection_transforms(const Light_projection_parameters& parameters) const -> Light_projection_transforms
{
    Light_projection_transforms transforms = Light_snapshot{*this}.projection_transforms(parameters, Light_shadow_use::shadow_mapped);
    transforms.light = nullptr; // the snapshot above does not outlive this call
    return transforms;
}

auto Light_snapshot::projection(const Light_projection_parameters& parameters) const -> Projection
{
    switch (get_light_type()) {
        case Light_type::directional: return stable_directional_light_projection(parameters);
        case Light_type::spot:        return spot_light_projection              (parameters);
        default: return {};
    }
}

auto Light_snapshot::stable_directional_light_projection(const Light_projection_parameters& parameters) const -> Projection
{
    ERHE_VERIFY(parameters.view_camera != nullptr);

    using glm::vec3;
    using glm::mat4;

    //// // View distance is radius of the view camera bounding volume
    //// const float r = parameters.view_camera->projection()->get_z_far();
    const float r = parameters.view_camera->get_shadow_range();

    // Directional light uses a box surrounding the view camera bounding cube
    // as projection frustum; laterally it is widened by the coverage margin
    // and the snap slack (get_stable_directional_extent()).
    const glm::vec2 extent = get_stable_directional_extent(parameters);
    return Projection{
        .projection_type     = Projection::Type::orthographic,
        .orthographic_z_near = 0.0f,
        .orthographic_z_far  = 2.0f * r,
        .ortho_width         = extent.x,
        .ortho_height        = extent.y
    };
}

auto Light_snapshot::spot_light_projection(const Light_projection_parameters& parameters) const -> Projection
{
    // The outer cone (full angle outer_spot_angle) is inscribed in the
    // covered texels: the frustum is widened so the cone's rim stays the
    // coverage margin inside the map (receivers outside the cone are not
    // lit, so only the cone needs coverage).
    const glm::vec2 viewport_size{
        static_cast<float>(parameters.shadow_map_viewport.width),
        static_cast<float>(parameters.shadow_map_viewport.height)
    };
    const glm::vec2 widen          = viewport_size / get_covered_texels(parameters, 0.0f);
    const float     tan_half_outer = std::tan(0.5f * get_outer_spot_angle());
    return Projection{
        .projection_type    = Projection::Type::perspective,
        .perspective_z_near = 0.04f, // TODO
        .perspective_z_far  = get_range(),
        .fov_x              = 2.0f * std::atan(tan_half_outer * widen.x),
        .fov_y              = 2.0f * std::atan(tan_half_outer * widen.y)
    };
}

auto Light_snapshot::projection_transforms(const Light_projection_parameters& parameters, const Light_shadow_use shadow_use) const -> Light_projection_transforms
{
    ERHE_PROFILE_FUNCTION();
    switch (get_light_type()) {
        case Light_type::directional: {
            return directional_light_projection_transforms(parameters, shadow_use);
        }

        case Light_type::point: {
            return point_light_projection_transforms(parameters);
        }

        case Light_type::spot: {
            return spot_light_projection_transforms(parameters);
        }

        default: {
            return {};
        };
    }
}

auto Light_snapshot::directional_light_projection_transforms(const Light_projection_parameters& parameters, const Light_shadow_use shadow_use) const -> Light_projection_transforms
{
    ERHE_PROFILE_FUNCTION();
    // The tight fit is for the shadow map only (Light_shadow_use): a light
    // without one takes the stable projection, whose transforms shading
    // never reads for a directional light beyond the light frame direction.
    const bool use_tight_fit =
        (shadow_use == Light_shadow_use::shadow_mapped) &&
        (parameters.fit_settings != nullptr) &&
        parameters.fit_settings->any_tightening_enabled();
    return use_tight_fit
        ? tight_directional_light_projection_transforms (parameters)
        : stable_directional_light_projection_transforms(parameters);
}

auto Light_snapshot::stable_directional_light_projection_transforms(
    const Light_projection_parameters& parameters
) const -> Light_projection_transforms
{
    ERHE_PROFILE_FUNCTION();
    // Overview of the stable directional light projection transforms algorithm:
    //
    // - Define bounding sphere around view camare, based on view camera
    //   position (as sphere center) and far plane distance (as sphere radius)
    // - Construct cubic orthographic projection for light, using view camera far
    //   plane distance as left / rignt / top / bottom
    // - Snap view camera position to light space texels
    //
    // This algorithm produces stable projection, however:
    // - No consideration is given o content (shadow casters, shadow receivers)
    // - Texel size is quite large / A lot of shadow map texture space can be
    //   wasted
    ERHE_VERIFY(parameters.view_camera != nullptr);

    using vec2 = glm::vec2;
    using vec3 = glm::vec3;
    using vec4 = glm::vec4;
    using mat3 = glm::mat3;
    using mat4 = glm::mat4;

    const Camera_snapshot& view_camera = *parameters.view_camera;

    //// // View distance is used as radius of the view camera bounding volume
    //// const float r = parameters.view_camera->projection().get_z_far();
    const float r = view_camera.get_shadow_range();

    // Directional light uses a cube surrounding the view camera bounding box as projection frustum
    const Projection light_projection = projection(parameters);

    // Place light projection camera on the view camera bounding volume using light
    // direction. The light frame is orthonormal (Light_frame), so light-space
    // extents and the texel size below stay in world units for a scaled light node.
    const Light_frame light_frame       = get_light_frame();
    const vec3        light_direction   = light_frame.direction;
    const vec3        light_up_vector   = light_frame.up;
    const vec3 view_camera_position     = vec3{view_camera.position_in_world()};

    // Rotation only transform
    const mat3 world_from_light{light_frame.world_from_light};
    const mat3 light_from_world{light_frame.light_from_world};

    // Snap camera position to shadow map texture texels
    const bool texel_snap = (parameters.fit_settings == nullptr) || parameters.fit_settings->texel_snap;
    const vec3 view_camera_position_in_light = light_from_world * view_camera_position;
    const vec2 texel_size{
        light_projection.ortho_width  / static_cast<float>(parameters.shadow_map_viewport.width),
        light_projection.ortho_height / static_cast<float>(parameters.shadow_map_viewport.height)
    };
    const vec2 snap_adjustment = texel_snap
        ? vec2{
            std::fmod(view_camera_position_in_light.x, texel_size.x),
            std::fmod(view_camera_position_in_light.y, texel_size.y)
        }
        : vec2{0.0f, 0.0f};
    // vec3, not vec4: world_from_light is the rotation-only mat3 above, so a w
    // component was silently truncated here anyway.
    const vec3 snapped_view_camera_position_in_light{
        view_camera_position_in_light.x - snap_adjustment.x,
        view_camera_position_in_light.y - snap_adjustment.y,
        view_camera_position_in_light.z
    };

    const vec3 snapped_view_camera_position  = world_from_light * snapped_view_camera_position_in_light;
    const vec3 snapped_light_camera_position = snapped_view_camera_position + r * light_direction;

    // Snapped transfroms
    const mat4 snapped_world_from_light = erhe::math::create_look_at(
        snapped_light_camera_position, // eye
        snapped_view_camera_position,  // look at
        light_up_vector                // up
    );
    const mat4 snapped_light_from_world = glm::inverse(snapped_world_from_light);

    SPDLOG_LOGGER_TRACE(log, "view camera position in world {}", view_camera_position);
    SPDLOG_LOGGER_TRACE(log, "view camera position in light {}", view_camera_position_in_light);
    SPDLOG_LOGGER_TRACE(log, "texel size {}", texel_size);
    SPDLOG_LOGGER_TRACE(log, "snap adjustment {}", snap_adjustment);
    SPDLOG_LOGGER_TRACE(log, "snapped view camera position in light {}", snapped_view_camera_position_in_light);
    SPDLOG_LOGGER_TRACE(log, "snapped view camera position in world {}", snapped_view_camera_position);

    return assemble_directional_light_projection_transforms(parameters, light_projection, snapped_world_from_light, snapped_light_from_world);
}

auto Light_snapshot::assemble_directional_light_projection_transforms(
    const Light_projection_parameters& parameters,
    const Projection&                  light_projection,
    const glm::mat4&                   world_from_light_camera,
    const glm::mat4&                   light_camera_from_world
) const -> Light_projection_transforms
{
    ERHE_PROFILE_FUNCTION();
    // Calculate and return projection matrices for light projection camera:
    //  - clip from node   (for light as node)
    //  - clip from world
    const Transform clip_from_light = light_projection.clip_from_node_transform(parameters.shadow_map_viewport, parameters.reverse_depth, parameters.depth_range);

    // TODO Could we use Trs_transform more directly without going through mat4?
    const Trs_transform world_from_light_camera_transform{
        world_from_light_camera,
        light_camera_from_world
    };
    const Transform clip_from_world{
        clip_from_light.get_matrix() * light_camera_from_world,
        world_from_light_camera * clip_from_light.get_inverse_matrix()
    };
    const glm::mat4 tex_from_clip = Light::get_texture_from_clip(parameters.depth_range, parameters.conventions);
    const glm::mat4 clip_from_tex = Light::get_clip_from_texture(parameters.depth_range, parameters.conventions);
    const Transform texture_from_world{
        tex_from_clip * clip_from_world.get_matrix(),
        clip_from_world.get_inverse_matrix() * clip_from_tex
    };

    return Light_projection_transforms{
        .light                   = this,
        .projection              = light_projection,
        .world_from_light_camera = world_from_light_camera_transform,
        .clip_from_light_camera  = clip_from_light,
        .clip_from_world         = clip_from_world,
        .texture_from_world      = texture_from_world
    };
}

auto Light_snapshot::spot_light_projection_transforms(const Light_projection_parameters& parameters) const -> Light_projection_transforms
{
    ERHE_PROFILE_FUNCTION();
    const Projection light_projection = projection(parameters);
    const auto clip_from_light_camera = light_projection.clip_from_node_transform(parameters.shadow_map_viewport, parameters.reverse_depth, parameters.depth_range);

    // The spot cone and the shadow camera come from the orthonormal light frame,
    // not from the raw node transform: a scaled light node must not scale the
    // spot projection or the shadow camera (see Light_frame).
    const Light_frame   light_frame = get_light_frame();
    const Trs_transform world_from_light_camera{light_frame.world_from_light, light_frame.light_from_world};

    const Transform clip_from_world{
        clip_from_light_camera.get_matrix() * light_frame.light_from_world,
        light_frame.world_from_light * clip_from_light_camera.get_inverse_matrix()
    };
    const glm::mat4 tex_from_clip = Light::get_texture_from_clip(parameters.depth_range, parameters.conventions);
    const glm::mat4 clip_from_tex = Light::get_clip_from_texture(parameters.depth_range, parameters.conventions);
    const Transform texture_from_world{
        tex_from_clip * clip_from_world.get_matrix(),
        clip_from_world.get_inverse_matrix() * clip_from_tex
    };

    return Light_projection_transforms{
        .light                   = this,
        .projection              = light_projection,
        .world_from_light_camera = world_from_light_camera,
        .clip_from_light_camera  = clip_from_light_camera,
        .clip_from_world         = clip_from_world,
        .texture_from_world      = texture_from_world
    };
}

auto Light_snapshot::point_light_projection_transforms(const Light_projection_parameters& parameters) const -> Light_projection_transforms
{
    ERHE_PROFILE_FUNCTION();
    static_cast<void>(parameters);
    const Light_frame light_frame = get_light_frame();

    // The omnidirectional cube shadow is rasterized per face in Shadow_renderer
    // from six 90-degree perspectives centred on the light position. Only the
    // light pose (for the light position written by light_buffer.cpp) and the
    // far plane (= range) matter here; the receiver samples the cube by
    // direction, so clip_from_world / texture_from_world are unused and kept
    // identity to avoid implying a single-projection shadow lookup.
    const Projection light_projection{
        .projection_type    = Projection::Type::perspective,
        .perspective_z_near = 0.05f,
        .perspective_z_far  = get_range(),
        .fov_x              = glm::half_pi<float>(),
        .fov_y              = glm::half_pi<float>()
    };

    return Light_projection_transforms{
        .light                   = this,
        .projection              = light_projection,
        .world_from_light_camera = Trs_transform{light_frame.world_from_light, light_frame.light_from_world}
    };
}

auto get_light(const std::shared_ptr<erhe::Item_base>& item) -> std::shared_ptr<Light>
{
    std::shared_ptr<Light> light = std::dynamic_pointer_cast<Light>(item);
    if (light) {
        return light;
    }
    const erhe::Hierarchy* hierarchy = dynamic_cast<const erhe::Hierarchy*>(item.get());
    return get_light(hierarchy);
}

auto get_light(const erhe::Hierarchy* item) -> std::shared_ptr<Light>
{
    if (item == nullptr) {
        return {};
    }
    const Light* light = dynamic_cast<const Light*>(item);
    if (light != nullptr) {
        return std::static_pointer_cast<Light>(const_cast<Light*>(light)->shared_from_this());
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : item->get_children()) {
        std::shared_ptr<Light> child_light = std::dynamic_pointer_cast<Light>(child);
        if (child_light) {
            return child_light;
        }
    }
    return {};
}

} // namespace erhe::scene
