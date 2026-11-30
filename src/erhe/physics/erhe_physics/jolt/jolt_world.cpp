#include "erhe_physics/jolt/jolt_world.hpp"
#include "erhe_log/log_glm.hpp"
#include "erhe_physics/character_bodies.hpp"
#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/icharacter.hpp"
#include "erhe_physics/jolt/jolt_character.hpp"
#include "erhe_physics/jolt/jolt_collision_shape.hpp"
#include "erhe_physics/jolt/jolt_constraint.hpp"
#include "erhe_physics/jolt/jolt_rigid_body.hpp"
#include "erhe_physics/jolt/glm_conversions.hpp"
#include "erhe_physics/idebug_draw.hpp"
#include "erhe_physics/jolt/jolt_debug_renderer.hpp"
#include "erhe_physics/physics_log.hpp"
#include "erhe_verify/verify.hpp"

#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/MotionProperties.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

#include <algorithm>
#include <cstdarg>

namespace erhe::physics {

// Callback for traces, connect this to your own trace function if you have one
static void TraceImpl(const char* inFMT, ...)
{
    va_list list;
    va_start(list, inFMT);
    std::array<char, 1024> buffer{};
    vsnprintf(buffer.data(), buffer.size(), inFMT, list);

    log_physics->info("{}", buffer.data());
}

#ifdef JPH_ENABLE_ASSERTS

// Callback for asserts, connect this to your own assert handler if you have one
static auto AssertFailedImpl(const char* inExpression, const char* inMessage, const char* inFile, unsigned int inLine) -> bool
{
    log_physics->error("{}:{} ({}) {}", inFile, inLine, inExpression, (inMessage != nullptr) ? inMessage : "");
    // Breakpoint
    return true;
};

#endif // JPH_ENABLE_ASSERTS

namespace Layers {

[[nodiscard]] auto get_layer(const Motion_mode motion_mode) -> uint8_t
{
    switch (motion_mode) {
        case Motion_mode::e_static:                 return Layers::NON_MOVING;
        case Motion_mode::e_kinematic_non_physical: return Layers::MOVING;
        case Motion_mode::e_kinematic_physical:     return Layers::MOVING;
        case Motion_mode::e_dynamic:                return Layers::MOVING;
        default:                                    return Layers::MOVING;
    }
}

} // namespace Layers

// Each broadphase layer results in a separate bounding volume tree in the broad phase. You at least want to have
// a layer for non-moving and moving objects to avoid having to update a tree full of static objects every frame.
// You can have a 1-on-1 mapping between object layers and broadphase layers (like in this case) but if you have
// many object layers you'll be creating many broad phase trees, which is not efficient. If you want to fine tune
// your broadphase layers define JPH_TRACK_BROADPHASE_STATS and look at the stats reported on the TTY.
namespace BroadPhaseLayers
{
    static constexpr JPH::BroadPhaseLayer NON_MOVING   {0};
    static constexpr JPH::BroadPhaseLayer MOVING       {1};
    static constexpr JPH::BroadPhaseLayer NON_COLLIDING{2};
    static constexpr JPH::BroadPhaseLayer CHARACTER    {3};
    static constexpr unsigned int         NUM_LAYERS   {4};
};

// BroadPhaseLayerInterface implementation
// This defines a mapping between object and broadphase layers.
class Broad_phase_layer_interface_impl final : public JPH::BroadPhaseLayerInterface
{
public:
    Broad_phase_layer_interface_impl()
    {
        // Create a mapping table from object to broad phase layer
        m_object_to_broad_phase[Layers::NON_MOVING     ] = BroadPhaseLayers::NON_MOVING;
        m_object_to_broad_phase[Layers::MOVING         ] = BroadPhaseLayers::MOVING;
        m_object_to_broad_phase[Layers::NON_COLLIDING  ] = BroadPhaseLayers::NON_COLLIDING;
        m_object_to_broad_phase[Layers::CHARACTER      ] = BroadPhaseLayers::CHARACTER;
        m_object_to_broad_phase[Layers::CHARACTER_MOVER] = BroadPhaseLayers::MOVING; // holds no body
    }

    auto GetNumBroadPhaseLayers() const -> unsigned int override
    {
        return BroadPhaseLayers::NUM_LAYERS;
    }

    auto GetBroadPhaseLayer(const JPH::ObjectLayer inLayer) const -> JPH::BroadPhaseLayer override
    {
        ERHE_VERIFY(inLayer < Layers::NUM_LAYERS);
        return m_object_to_broad_phase[inLayer];
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    auto GetBroadPhaseLayerName(const JPH::BroadPhaseLayer inLayer) const -> const char* override
    {
        switch ((JPH::BroadPhaseLayer::Type)inLayer) {
            case (JPH::BroadPhaseLayer::Type)BroadPhaseLayers::NON_MOVING:    return "NON_MOVING";
            case (JPH::BroadPhaseLayer::Type)BroadPhaseLayers::MOVING:        return "MOVING";
            case (JPH::BroadPhaseLayer::Type)BroadPhaseLayers::NON_COLLIDING: return "NON_COLLIDING";
            case (JPH::BroadPhaseLayer::Type)BroadPhaseLayers::CHARACTER:     return "CHARACTER";
            default:                                                          return "?";
        }
    }
#endif // JPH_EXTERNAL_PROFILE || JPH_PROFILE_ENABLED

private:
    JPH::BroadPhaseLayer m_object_to_broad_phase[Layers::NUM_LAYERS];
};

auto Jolt_collision_filter::ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const -> bool
{
    switch (inLayer1) {
        case Layers::NON_MOVING:      return (inLayer2 == BroadPhaseLayers::MOVING) || (inLayer2 == BroadPhaseLayers::CHARACTER);
        case Layers::MOVING:          return inLayer2 != BroadPhaseLayers::NON_COLLIDING;
        case Layers::NON_COLLIDING:   return false;
        case Layers::CHARACTER:       return inLayer2 != BroadPhaseLayers::NON_COLLIDING;
        case Layers::CHARACTER_MOVER: return (inLayer2 == BroadPhaseLayers::NON_MOVING) || (inLayer2 == BroadPhaseLayers::MOVING);
        default: {
            return false;
        }
    }
}

auto Jolt_collision_filter::ShouldCollide(JPH::ObjectLayer inLayer1, JPH::ObjectLayer inLayer2) const -> bool
{
    // CHARACTER pairs with every layer that holds sensors (static, moving) and with itself (touch sensors);
    // OnContactValidate() rejects the pairs do_character_bodies_interact() does not keep.
    switch (inLayer1) {
        case Layers::NON_MOVING:      return (inLayer2 == Layers::MOVING) || (inLayer2 == Layers::CHARACTER_MOVER) || (inLayer2 == Layers::CHARACTER);
        case Layers::MOVING:          return inLayer2 != Layers::NON_COLLIDING;
        case Layers::NON_COLLIDING:   return false; // Does not collide with anything
        case Layers::CHARACTER:       return (inLayer2 == Layers::NON_MOVING) || (inLayer2 == Layers::MOVING) || (inLayer2 == Layers::CHARACTER);
        case Layers::CHARACTER_MOVER: return (inLayer2 == Layers::NON_MOVING) || (inLayer2 == Layers::MOVING);
        default:                      ERHE_VERIFY(false); return false;
    }
}

namespace {

// Packs an ordered SubGroupID pair into a single 64-bit pair-exclusion key.
[[nodiscard]] auto pack_subgroup_pair(const JPH::CollisionGroup::SubGroupID a, const JPH::CollisionGroup::SubGroupID b) -> uint64_t
{
    const uint64_t lo = static_cast<uint64_t>(std::min(a, b));
    const uint64_t hi = static_cast<uint64_t>(std::max(a, b));
    return (hi << 32) | lo;
}

// Packs a (body1, body2) BodyID pair into a sensor-contact map key. Jolt
// orders body 1 ID < body 2 ID in both OnContactAdded and OnContactRemoved,
// but the ids are min/max-ordered here anyway for robustness.
[[nodiscard]] auto pack_body_pair(const JPH::BodyID body_id_1, const JPH::BodyID body_id_2) -> uint64_t
{
    const uint32_t raw1 = body_id_1.GetIndexAndSequenceNumber();
    const uint32_t raw2 = body_id_2.GetIndexAndSequenceNumber();
    const uint64_t lo   = static_cast<uint64_t>(std::min(raw1, raw2));
    const uint64_t hi   = static_cast<uint64_t>(std::max(raw1, raw2));
    return (hi << 32) | lo;
}

} // anonymous namespace

auto Jolt_group_filter::CanCollide(const JPH::CollisionGroup& group1, const JPH::CollisionGroup& group2) const -> bool
{
    // Read-only during PhysicsSystem::Update(); mutations happen only outside
    // update_fixed_step() - see class comment.

    // 1. Pair exclusion (IWorld::set_collision_enabled(), joint enableCollision = false)
    if (!m_excluded_pairs.empty()) {
        const uint64_t key = pack_subgroup_pair(group1.GetSubGroupID(), group2.GetSubGroupID());
        if (m_excluded_pairs.find(key) != m_excluded_pairs.end()) {
            return false;
        }
    }

    // 2. Bidirectional KHR_physics_rigid_bodies collision-system test
    return
        does_collide(group1.GetGroupID(), group2.GetGroupID()) &&
        does_collide(group2.GetGroupID(), group1.GetGroupID());
}

auto Jolt_group_filter::does_collide(const JPH::CollisionGroup::GroupID a, const JPH::CollisionGroup::GroupID b) const -> bool
{
    if (a == JPH::CollisionGroup::cInvalidGroup) {
        return true; // no filter - collides with everything
    }
    const Compiled_collision_filter& filter = m_compiled_filters[a];
    const uint64_t other_membership = (b == JPH::CollisionGroup::cInvalidGroup)
        ? uint64_t{0}
        : m_compiled_filters[b].membership;
    return filter.is_allow_list
        ? ((filter.mask & other_membership) != 0)
        : ((filter.mask & other_membership) == 0);
}

auto Jolt_group_filter::intern_system(const std::string& name) -> int
{
    for (std::size_t i = 0, end = m_system_names.size(); i < end; ++i) {
        if (m_system_names[i] == name) {
            return static_cast<int>(i);
        }
    }
    if (m_system_names.size() >= 64) {
        log_physics->error("collision system limit (64) exceeded; system '{}' ignored", name);
        return -1;
    }
    m_system_names.push_back(name);
    return static_cast<int>(m_system_names.size() - 1);
}

auto Jolt_group_filter::make_bitset(const std::vector<std::string>& names) -> uint64_t
{
    uint64_t bits = 0;
    for (const std::string& name : names) {
        const int index = intern_system(name);
        if (index >= 0) {
            bits = bits | (uint64_t{1} << static_cast<unsigned int>(index));
        }
    }
    return bits;
}

auto Jolt_group_filter::compile(const Collision_filter& filter) -> Compiled_collision_filter
{
    Compiled_collision_filter compiled{};
    compiled.membership    = make_bitset(filter.get_collision_systems());
    compiled.is_allow_list = !filter.get_collide_with_systems().empty();
    compiled.mask          = compiled.is_allow_list
        ? make_bitset(filter.get_collide_with_systems())
        : make_bitset(filter.get_not_collide_with_systems());
    return compiled;
}

auto Jolt_group_filter::get_or_compile(const std::shared_ptr<Collision_filter>& filter) -> JPH::CollisionGroup::GroupID
{
    const auto existing = m_filter_to_compiled.find(filter.get());
    if (existing != m_filter_to_compiled.end()) {
        // An expired entry belonged to a destroyed filter whose address the given one now has.
        if (!existing->second.filter.expired()) {
            return existing->second.group_id;
        }
        m_compiled_filters[existing->second.group_id] = compile(*filter);
        existing->second.filter = filter;
        return existing->second.group_id;
    }
    const JPH::CollisionGroup::GroupID group_id = static_cast<JPH::CollisionGroup::GroupID>(m_compiled_filters.size());
    m_compiled_filters.push_back(compile(*filter));
    m_filter_to_compiled.emplace(filter.get(), Filter_cache_entry{.group_id = group_id, .filter = filter});
    return group_id;
}

auto Jolt_group_filter::recompile(const std::shared_ptr<Collision_filter>& filter) -> JPH::CollisionGroup::GroupID
{
    const auto existing = m_filter_to_compiled.find(filter.get());
    if (existing == m_filter_to_compiled.end()) {
        return get_or_compile(filter);
    }
    m_compiled_filters[existing->second.group_id] = compile(*filter);
    existing->second.filter = filter;
    return existing->second.group_id;
}

void Jolt_group_filter::set_pair_collision_enabled(
    const JPH::CollisionGroup::SubGroupID a,
    const JPH::CollisionGroup::SubGroupID b,
    const bool                            enabled
)
{
    const uint64_t key = pack_subgroup_pair(a, b);
    if (enabled) {
        m_excluded_pairs.erase(key);
    } else {
        m_excluded_pairs.insert(key);
    }
}

IWorld::~IWorld() noexcept
{
}

IWorld::State::~State() noexcept
{
}

namespace {

// Jolt-backed IWorld::State: holds the serialized PhysicsSystem state.
class Jolt_world_state final : public IWorld::State
{
public:
    JPH::StateRecorderImpl recorder;
};

// Center-of-mass world transform for a body whose node-space (origin) transform
// is `node_transform` - the form CollideShape / sCollideShapeVsShape expect. The
// shape's center-of-mass offset is applied the same way SetPositionAndRotation
// does internally, so the result matches the body's own GetCenterOfMassTransform()
// when placed at node_transform.
[[nodiscard]] auto com_transform_of(const JPH::Body& body, const Transform& node_transform) -> JPH::Mat44
{
    glm::mat4 node_world{node_transform.basis};
    node_world[3] = glm::vec4{node_transform.origin, 1.0f};
    const glm::vec3 com_offset = from_jolt(body.GetShape()->GetCenterOfMass());
    glm::mat4 com_world = node_world;
    com_world[3] = node_world * glm::vec4{com_offset, 1.0f};
    return to_jolt(com_world);
}

// Greatest penetration depth across `collector`, or 0 when there is no hit.
[[nodiscard]] auto deepest_penetration(const JPH::ClosestHitCollisionCollector<JPH::CollideShapeCollector>& collector) -> float
{
    return collector.HadHit() ? collector.mHit.mPenetrationDepth : 0.0f;
}

} // anonymous namespace

auto Jolt_world::save_state() -> std::unique_ptr<IWorld::State>
{
    auto state = std::make_unique<Jolt_world_state>();
    m_physics_system.SaveState(state->recorder);
    return state;
}

void Jolt_world::restore_state(IWorld::State& state)
{
    Jolt_world_state& jolt_state = static_cast<Jolt_world_state&>(state);
    jolt_state.recorder.Rewind();
    m_physics_system.RestoreState(jolt_state.recorder);
}

auto Jolt_world::would_bodies_intersect(
    const IRigid_body& body_a, const Transform& transform_a,
    const IRigid_body& body_b, const Transform& transform_b,
    const float        penetration_tolerance
) const -> bool
{
    const JPH::Body* const jolt_a = static_cast<const Jolt_rigid_body&>(body_a).get_jolt_body();
    const JPH::Body* const jolt_b = static_cast<const Jolt_rigid_body&>(body_b).get_jolt_body();
    if ((jolt_a == nullptr) || (jolt_b == nullptr)) {
        return false;
    }

    JPH::CollideShapeSettings settings{};
    settings.mMaxSeparationDistance = 0.0f; // report only actual overlaps (depth >= 0)

    // ClosestHit for CollideShape returns the contact with the greatest
    // penetration depth (GetEarlyOutFraction() == -penetration).
    JPH::ClosestHitCollisionCollector<JPH::CollideShapeCollector> collector;
    JPH::CollisionDispatch::sCollideShapeVsShape(
        jolt_a->GetShape(),
        jolt_b->GetShape(),
        JPH::Vec3::sReplicate(1.0f),
        JPH::Vec3::sReplicate(1.0f),
        com_transform_of(*jolt_a, transform_a),
        com_transform_of(*jolt_b, transform_b),
        JPH::SubShapeIDCreator{},
        JPH::SubShapeIDCreator{},
        settings,
        collector
    );
    return deepest_penetration(collector) > penetration_tolerance;
}

auto Jolt_world::would_body_intersect_world(
    const IRigid_body& body, const Transform& transform, const float penetration_tolerance
) const -> bool
{
    const JPH::Body* const jolt_body = static_cast<const Jolt_rigid_body&>(body).get_jolt_body();
    if (jolt_body == nullptr) {
        return false;
    }

    const JPH::Mat44 com_transform = com_transform_of(*jolt_body, transform);

    JPH::CollideShapeSettings settings{};
    settings.mMaxSeparationDistance = 0.0f;

    // Tests the shape (at the trial transform) against every other body in the
    // broad phase at its current position; the body itself is excluded so it does
    // not self-collide with its (un-moved) world entry, and sensors and the
    // characters' bodies, which nothing collides with, are no obstacles.
    JPH::ClosestHitCollisionCollector<JPH::CollideShapeCollector> collector;
    const Jolt_obstacle_body_filter body_filter{jolt_body->GetID()};
    m_physics_system.GetNarrowPhaseQuery().CollideShape(
        jolt_body->GetShape(),
        JPH::Vec3::sReplicate(1.0f),
        com_transform,
        settings,
        com_transform.GetTranslation(), // base offset for query precision
        collector,
        {},
        {},
        body_filter
    );
    return deepest_penetration(collector) > penetration_tolerance;
}

Jolt_obstacle_body_filter::Jolt_obstacle_body_filter(const JPH::BodyID ignored_body_id)
    : m_ignored_body_id{ignored_body_id}
{
}

auto Jolt_obstacle_body_filter::ShouldCollide(const JPH::BodyID& body_id) const -> bool
{
    return body_id != m_ignored_body_id;
}

auto Jolt_obstacle_body_filter::ShouldCollideLocked(const JPH::Body& body) const -> bool
{
    return !body.IsSensor() && (body.GetObjectLayer() != Layers::CHARACTER);
}

Jolt_query_body_filter::Jolt_query_body_filter(const JPH::BodyID ignored_body_id, const JPH::CollisionGroup& collision_group)
    : m_ignored_body_id{ignored_body_id}
    , m_collision_group{collision_group}
{
}

auto Jolt_query_body_filter::ShouldCollide(const JPH::BodyID& body_id) const -> bool
{
    return body_id != m_ignored_body_id;
}

auto Jolt_query_body_filter::ShouldCollideLocked(const JPH::Body& body) const -> bool
{
    if (body.IsSensor()) {
        return false;
    }
    return body.GetCollisionGroup().CanCollide(m_collision_group);
}

auto Jolt_world::get_temp_allocator() -> JPH::TempAllocator&
{
    return m_temp_allocator;
}

auto Jolt_world::make_query_collision_group(const std::shared_ptr<Collision_filter>& filter) -> JPH::CollisionGroup
{
    if (filter) {
        const JPH::CollisionGroup::GroupID group_id = m_group_filter->recompile(filter);
        return JPH::CollisionGroup{m_group_filter.GetPtr(), group_id, JPH::CollisionGroup::cInvalidSubGroup};
    }
    return JPH::CollisionGroup{nullptr, JPH::CollisionGroup::cInvalidGroup, JPH::CollisionGroup::cInvalidSubGroup};
}

namespace {

[[nodiscard]] auto get_ignored_body_id(const Scene_query_filter& filter) -> JPH::BodyID
{
    if (filter.ignored_body == nullptr) {
        return JPH::BodyID{};
    }
    const JPH::Body* const jolt_body = static_cast<const Jolt_rigid_body*>(filter.ignored_body)->get_jolt_body();
    if ((jolt_body == nullptr) || (jolt_body == &JPH::Body::sFixedToWorld)) {
        return JPH::BodyID{};
    }
    return jolt_body->GetID();
}

// MOVING sees the characters' bodies, CHARACTER_MOVER does not.
[[nodiscard]] auto get_query_layer(const Scene_query_filter& filter) -> JPH::ObjectLayer
{
    return (filter.characters == Query_characters::ignore) ? Layers::CHARACTER_MOVER : Layers::MOVING;
}

void set_miss(const glm::vec3& translation, Scene_query_hit& hit)
{
    hit.has_hit    = false;
    hit.fraction   = 1.0f;
    hit.distance   = glm::length(translation);
    hit.position   = glm::vec3{0.0f};
    hit.normal     = glm::vec3{0.0f};
    hit.rigid_body = nullptr;
}

} // anonymous namespace

auto Jolt_world::cast_ray(
    const glm::vec3&          origin,
    const glm::vec3&          translation,
    const Scene_query_filter& filter,
    Scene_query_hit&          hit
) -> bool
{
    set_miss(translation, hit);

    const JPH::CollisionGroup                collision_group     = make_query_collision_group(filter.collision_filter);
    const JPH::ObjectLayer                   query_layer         = get_query_layer(filter);
    const JPH::DefaultBroadPhaseLayerFilter broad_phase_filter  = m_physics_system.GetDefaultBroadPhaseLayerFilter(query_layer);
    const JPH::DefaultObjectLayerFilter     object_layer_filter = m_physics_system.GetDefaultLayerFilter(query_layer);
    const Jolt_query_body_filter            body_filter{get_ignored_body_id(filter), collision_group};
    const JPH::ShapeFilter                  shape_filter{};

    const JPH::RRayCast ray{to_jolt(origin), to_jolt(translation)};
    JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> collector;
    m_physics_system.GetNarrowPhaseQuery().CastRay(
        ray, JPH::RayCastSettings{}, collector, broad_phase_filter, object_layer_filter, body_filter, shape_filter
    );
    if (!collector.HadHit()) {
        return false;
    }

    const JPH::BodyLockRead lock{m_physics_system.GetBodyLockInterface(), collector.mHit.mBodyID};
    if (!lock.Succeeded()) {
        return false;
    }
    const JPH::Body&  body     = lock.GetBody();
    const JPH::RVec3  position = ray.GetPointOnRay(collector.mHit.mFraction);
    hit.has_hit    = true;
    hit.fraction   = collector.mHit.mFraction;
    hit.distance   = collector.mHit.mFraction * glm::length(translation);
    hit.position   = from_jolt(position);
    hit.normal     = from_jolt(body.GetWorldSpaceSurfaceNormal(collector.mHit.mSubShapeID2, position));
    hit.rigid_body = reinterpret_cast<Jolt_rigid_body*>(body.GetUserData());
    return true;
}

auto Jolt_world::cast_shape(
    const ICollision_shape&   shape,
    const Transform&          start,
    const glm::vec3&          translation,
    const Scene_query_filter& filter,
    Scene_query_hit&          hit
) -> bool
{
    set_miss(translation, hit);

    const JPH::ShapeRefC jolt_shape = static_cast<const Jolt_collision_shape&>(shape).get_jolt_shape();
    if (jolt_shape == nullptr) {
        return false;
    }

    const JPH::CollisionGroup                collision_group     = make_query_collision_group(filter.collision_filter);
    const JPH::ObjectLayer                   query_layer         = get_query_layer(filter);
    const JPH::DefaultBroadPhaseLayerFilter broad_phase_filter  = m_physics_system.GetDefaultBroadPhaseLayerFilter(query_layer);
    const JPH::DefaultObjectLayerFilter     object_layer_filter = m_physics_system.GetDefaultLayerFilter(query_layer);
    const Jolt_query_body_filter            body_filter{get_ignored_body_id(filter), collision_group};
    const JPH::ShapeFilter                  shape_filter{};

    glm::mat4 start_world{start.basis};
    start_world[3] = glm::vec4{start.origin, 1.0f};
    const JPH::RShapeCast shape_cast = JPH::RShapeCast::sFromWorldTransform(
        jolt_shape.GetPtr(), JPH::Vec3::sReplicate(1.0f), to_jolt(start_world), to_jolt(translation)
    );
    const JPH::RVec3 base_offset = to_jolt(start.origin);
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
    m_physics_system.GetNarrowPhaseQuery().CastShape(
        shape_cast, JPH::ShapeCastSettings{}, base_offset, collector, broad_phase_filter, object_layer_filter, body_filter, shape_filter
    );
    if (!collector.HadHit()) {
        return false;
    }

    const JPH::BodyLockRead lock{m_physics_system.GetBodyLockInterface(), collector.mHit.mBodyID2};
    if (!lock.Succeeded()) {
        return false;
    }
    const JPH::Vec3 penetration_axis = collector.mHit.mPenetrationAxis;
    const float     fraction         = collector.mHit.mFraction;
    hit.has_hit    = true;
    hit.fraction   = fraction;
    hit.distance   = fraction * glm::length(translation);
    hit.position   = from_jolt(base_offset + collector.mHit.mContactPointOn2);
    hit.normal     = penetration_axis.IsNearZero() ? glm::vec3{0.0f} : from_jolt(-penetration_axis.Normalized());
    hit.rigid_body = reinterpret_cast<Jolt_rigid_body*>(lock.GetBody().GetUserData());
    return true;
}

auto Jolt_world::create_character(const Character_create_info& create_info) -> std::unique_ptr<ICharacter>
{
    return std::make_unique<Jolt_character>(*this, create_info);
}

auto IWorld::create() -> IWorld*
{
    return new Jolt_world();
}

auto IWorld::create_shared() -> std::shared_ptr<IWorld>
{
    return std::make_shared<Jolt_world>();
}

auto IWorld::create_unique() -> std::unique_ptr<IWorld>
{
    return std::make_unique<Jolt_world>();
}

void initialize_physics_system()
{
    // Register allocation hook
    JPH::RegisterDefaultAllocator();

    // Install callbacks
    JPH::Trace = TraceImpl;
    JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = AssertFailedImpl;)

    // Create a factory
    JPH::Factory::sInstance = new JPH::Factory();

    JPH::RegisterTypes();
}

Jolt_world::Jolt_world()
    : m_temp_allocator{10 * 1024 * 1024}
    , m_job_system    {JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, 10}
    , m_group_filter  {new Jolt_group_filter()}
{
    //m_debug_renderer              = std::make_unique<Jolt_debug_renderer             >();
    m_broad_phase_layer_interface = std::make_unique<Broad_phase_layer_interface_impl>();
    m_physics_system.Init(
        cMaxBodies,
        cNumBodyMutexes,
        cMaxBodyPairs,
        cMaxContactConstraints,
        *m_broad_phase_layer_interface.get(),
        m_collision_filter,
        m_collision_filter
    );
    // The system's own default is the one gravity: get_gravity() reports what the steps use.
    m_gravity = from_jolt(m_physics_system.GetGravity());

    m_physics_system.SetBodyActivationListener(this);
    m_physics_system.SetContactListener(this);
}

Jolt_world::~Jolt_world() noexcept = default;

void Jolt_world::update_fixed_step(const double dt)
{
    // log_physics_frame->trace("update_fixed_step()");
    // If you take larger steps than 1 / 60th of a second you need to do
    // multiple collision steps in order to keep the simulation stable.
    // Do 1 collision step per 1 / 60th of a second (round up).
    const int cCollisionSteps = 1;

    // If you want more accurate step results you can do multiple sub steps
    // within a collision step. Usually you would set this to 1.
    //const int cIntegrationSubSteps = 1;

    // A six-DOF constraint with a velocity drive re-derives its motor force
    // limit from the current velocity error (Jolt_constraint::prepare_step).
    for (Jolt_constraint* const constraint : m_constraints) {
        constraint->prepare_step(static_cast<float>(dt));
    }

    //float inDeltaTime,
    // int inCollisionSteps,
    // TempAllocator *inTempAllocator,
    // JobSystem *inJobSystem
    m_physics_system.Update(
        static_cast<float>(dt),
        cCollisionSteps,
        //cIntegrationSubSteps,
        &m_temp_allocator,
        &m_job_system
    );

    dispatch_activation_events();
    dispatch_trigger_events();
}

void Jolt_world::dispatch_activation_events()
{
    // Move pending events (queued by the activation listener on Jolt worker
    // threads) to the dispatch buffer and invoke the callbacks on this
    // (caller) thread. Both vectors keep their high-water capacity.
    {
        const std::lock_guard<std::mutex> lock{m_activation_mutex};
        std::swap(m_pending_activation_events, m_dispatch_activation_events);
    }
    for (const Pending_activation_event& pending : m_dispatch_activation_events) {
        if (pending.activated) {
            if (m_on_body_activated_callback) {
                m_on_body_activated_callback(pending.body);
            }
        } else {
            if (m_on_body_deactivated_callback) {
                m_on_body_deactivated_callback(pending.body);
            }
        }
    }
    m_dispatch_activation_events.clear();
}

void Jolt_world::dispatch_trigger_events()
{
    // Move pending events (queued by contact callbacks on Jolt worker
    // threads) to the dispatch buffer and invoke the callbacks on this
    // (caller) thread. Both vectors keep their high-water capacity: swap
    // exchanges buffers and clear() does not deallocate.
    {
        const std::lock_guard<std::mutex> lock{m_trigger_mutex};
        std::swap(m_pending_trigger_events, m_dispatch_trigger_events);
    }
    for (const Pending_trigger_event& pending : m_dispatch_trigger_events) {
        if (pending.is_enter) {
            if (m_on_trigger_enter_callback) {
                m_on_trigger_enter_callback(pending.event);
            }
        } else {
            if (m_on_trigger_exit_callback) {
                m_on_trigger_exit_callback(pending.event);
            }
        }
    }
    m_dispatch_trigger_events.clear();
}

auto Jolt_world::describe() const -> std::vector<std::string>
{
    std::vector<std::string> out;
    const auto num_constraints         = m_physics_system.GetConstraints().size();
    const auto num_active_rigid_bodies = m_physics_system.GetNumActiveBodies(JPH::EBodyType::RigidBody);
    const auto num_bodies              = m_physics_system.GetNumBodies();
    const auto body_stats              = m_physics_system.GetBodyStats();
    out.push_back(fmt::format("num constraints = {}",      num_constraints));
    out.push_back(fmt::format("num active bodies = {}",    num_active_rigid_bodies));
    out.push_back(fmt::format("num bodies = {}",           num_bodies));
    out.push_back(fmt::format("num active dynamic = {}",   body_stats.mNumActiveBodiesDynamic));
    out.push_back(fmt::format("num dynamic = {}",          body_stats.mNumBodiesDynamic));
    out.push_back(fmt::format("num active kinematic = {}", body_stats.mNumActiveBodiesKinematic));
    out.push_back(fmt::format("num kinematic = {}",        body_stats.mNumBodiesKinematic));
    out.push_back(fmt::format("num static = {}",           body_stats.mNumBodiesStatic));
    out.push_back(fmt::format("num bodies = {}",           body_stats.mNumBodies));
    return out;
}

namespace {

// A non-static body with a non-zero linear or angular velocity is moving.
// Static bodies have no motion properties and are never activated.
[[nodiscard]] auto is_moving(const JPH::Body& body) -> bool
{
    if (body.IsStatic()) {
        return false;
    }
    const JPH::MotionProperties* const motion_properties = body.GetMotionPropertiesUnchecked();
    if (motion_properties == nullptr) {
        return false;
    }
    return
        !motion_properties->GetLinearVelocity ().IsNearZero() ||
        !motion_properties->GetAngularVelocity().IsNearZero();
}

} // anonymous namespace

void Jolt_world::add_rigid_body(IRigid_body* rigid_body)
{
    auto& body_interface  = m_physics_system.GetBodyInterface();
    auto* jolt_rigid_body = reinterpret_cast<Jolt_rigid_body*>(rigid_body);

    ERHE_VERIFY(jolt_rigid_body != nullptr);

    auto* jolt_body = jolt_rigid_body->get_jolt_body();
    ERHE_VERIFY(jolt_body != nullptr);
    if (jolt_body == &JPH::Body::sFixedToWorld) {
        return;
    }


#ifndef NDEBUG
    const auto i = std::find(m_rigid_bodies.begin(), m_rigid_bodies.end(), jolt_rigid_body);
    if (i != m_rigid_bodies.end()) {
        log_physics->error("rigid body {} already in world", rigid_body->get_debug_label());
    } else
#endif
    {
        // A body that already carries a velocity is moving, so it enters the
        // world active: Jolt forbids a sleeping non-static body from holding a
        // non-zero velocity (Body::ValidateMotion()), and a body added asleep
        // is never integrated, so an authored initial velocity would otherwise
        // be silently dropped. A body at rest still enters the world asleep,
        // which is what keeps scene loading quiet.
        const JPH::EActivation activation = is_moving(*jolt_body)
            ? JPH::EActivation::Activate
            : JPH::EActivation::DontActivate;
        body_interface.AddBody(jolt_body->GetID(), activation);
        m_rigid_bodies.push_back(jolt_rigid_body);
    }

    log_physics->trace(
        "added rigid body {} id = {} (total {})",
        rigid_body->get_debug_label(),
        jolt_body->GetID().GetIndex(),
        m_physics_system.GetNumBodies()
    );
}

void Jolt_world::remove_rigid_body(IRigid_body* rigid_body)
{
    auto& body_interface  = m_physics_system.GetBodyInterface();
    auto* jolt_rigid_body = reinterpret_cast<Jolt_rigid_body*>(rigid_body);

    ERHE_VERIFY(jolt_rigid_body != nullptr);

    auto* jolt_body = jolt_rigid_body->get_jolt_body();
    ERHE_VERIFY(jolt_body != nullptr);
    if (jolt_body == &JPH::Body::sFixedToWorld) {
        return;
    }

    log_physics->trace("remove rigid body {} id = {}", rigid_body->get_debug_label(), jolt_body->GetID().GetIndex());

    const auto i = std::remove(
        m_rigid_bodies.begin(),
        m_rigid_bodies.end(),
        jolt_rigid_body
    );
    if (i == m_rigid_bodies.end()) {
        log_physics->error("rigid body {} not in world", rigid_body->get_debug_label());
    } else {
        body_interface.RemoveBody(jolt_body->GetID());
        m_rigid_bodies.erase(i, m_rigid_bodies.end());
    }

    // RemoveBody() of an active body fires OnBodyDeactivated synchronously on
    // this thread, which queues a pending event pointing at the wrapper being
    // removed. Drain the queue now, while the wrapper is still alive, so no
    // dangling pointer survives in the pending buffer. (remove_rigid_body is
    // never called during update_fixed_step, so the buffers are free here.)
    dispatch_activation_events();

    // Synthesize trigger exit events for sensor pairs involving the removed
    // body. Jolt reports OnContactRemoved for these pairs only in the NEXT
    // update, when the removed body (and its Jolt_rigid_body wrapper) may
    // already be destroyed and its BodyID reused; the map entries are erased
    // here so that those late callbacks find nothing.
    {
        const std::lock_guard<std::mutex> lock{m_trigger_mutex};
        for (auto entry = m_sensor_contacts.begin(); entry != m_sensor_contacts.end();) {
            const Sensor_pair& pair = entry->second;
            if ((pair.sensor == jolt_rigid_body) || (pair.other == jolt_rigid_body)) {
                m_dispatch_trigger_events.push_back(
                    Pending_trigger_event{
                        .event    = make_trigger_event(pair),
                        .is_enter = false
                    }
                );
                entry = m_sensor_contacts.erase(entry);
            } else {
                ++entry;
            }
        }
    }
    // Dispatch outside the lock; remove_rigid_body is never called during
    // update_fixed_step, so the dispatch buffer is free here.
    for (const Pending_trigger_event& pending : m_dispatch_trigger_events) {
        if (m_on_trigger_exit_callback) {
            m_on_trigger_exit_callback(pending.event);
        }
    }
    m_dispatch_trigger_events.clear();
}

void Jolt_world::add_constraint(IConstraint* constraint)
{
    log_physics->trace("add constraint");
    auto* jolt_constraint = reinterpret_cast<Jolt_constraint*>(constraint);

#ifndef NDEBUG
    const auto i = std::find(m_constraints.begin(), m_constraints.end(), jolt_constraint);
    if (i != m_constraints.end()) {
        log_physics->error("constraint is already in world");
    } else
#endif
    {
        m_physics_system.AddConstraint(jolt_constraint->get_jolt_constraint());
        m_constraints.push_back(jolt_constraint);
    }
}

void Jolt_world::remove_constraint(IConstraint* constraint)
{
    log_physics->trace("remove constraint");
    auto* jolt_constraint = reinterpret_cast<Jolt_constraint*>(constraint);
    const auto i = std::remove(
        m_constraints.begin(),
        m_constraints.end(),
        jolt_constraint
    );
    if (i != m_constraints.end()) {
        m_physics_system.RemoveConstraint(jolt_constraint->get_jolt_constraint());
        m_constraints.erase(i, m_constraints.end());
    } else {
        log_physics->error("constraint is not in world");
    }
}

void Jolt_world::set_gravity(const glm::vec3& gravity)
{
    log_physics->trace("set gravity from {} to {}", m_gravity, gravity);
    m_gravity = gravity;
    m_physics_system.SetGravity(to_jolt(gravity));
}

auto Jolt_world::get_gravity() const -> glm::vec3
{
    return m_gravity;
}

auto Jolt_world::get_rigid_body_count() const -> std::size_t
{
    return m_physics_system.GetNumBodies();
}

auto Jolt_world::get_constraint_count() const -> std::size_t
{
    return m_physics_system.GetConstraints().size();
}

void Jolt_world::debug_draw(IDebug_draw& debug_draw, const glm::vec3 camera_position)
{
#ifdef JPH_DEBUG_RENDERER
    Jolt_debug_renderer& debug_renderer = get_jolt_debug_renderer();
    debug_renderer.begin(debug_draw, camera_position);
    m_physics_system.DrawBodies(JPH::BodyManager::DrawSettings{}, &debug_renderer);
    m_physics_system.DrawConstraintLimits(&debug_renderer);
    m_physics_system.DrawConstraintReferenceFrame(&debug_renderer);
    m_physics_system.DrawConstraints(&debug_renderer);
    debug_renderer.end();
#else
    static_cast<void>(debug_draw);
    static_cast<void>(camera_position);
#endif
}

auto Jolt_world::get_physics_system() -> JPH::PhysicsSystem&
{
    return m_physics_system;
}

void Jolt_world::set_on_body_activated(std::function<void(IRigid_body*)> callback)
{
    m_on_body_activated_callback = callback;
}

void Jolt_world::set_on_body_deactivated(std::function<void(IRigid_body*)> callback)
{
    m_on_body_deactivated_callback = callback;
}

void Jolt_world::activate_bodies_in_box(const erhe::math::Aabb& world_box)
{
    if (!world_box.is_valid_3d()) {
        return;
    }
    // Every broad phase and object layer: only dynamic bodies sleep, and the call wakes nothing else.
    m_physics_system.GetBodyInterface().ActivateBodiesInAABox(
        JPH::AABox{to_jolt(world_box.min), to_jolt(world_box.max)},
        JPH::BroadPhaseLayerFilter{},
        JPH::ObjectLayerFilter{}
    );
}

void Jolt_world::for_each_active_body(std::function<void(IRigid_body*)> callback)
{
    const JPH::BodyID*  active_rigid_bodies     = m_physics_system.GetActiveBodiesUnsafe(JPH::EBodyType::RigidBody);
    const JPH::uint32   active_rigid_body_count = m_physics_system.GetNumActiveBodies(JPH::EBodyType::RigidBody);
    JPH::BodyInterface& body_interface    = m_physics_system.GetBodyInterfaceNoLock();
    for (JPH::uint32 i = 0; i < active_rigid_body_count; ++i) {
        JPH::BodyID      body_id         = active_rigid_bodies[i];
        JPH::uint64      user_data       = body_interface.GetUserData(body_id);
        Jolt_rigid_body* jolt_rigid_body = reinterpret_cast<Jolt_rigid_body*>(user_data);
        if (jolt_rigid_body == nullptr) {
            continue;
        }
        callback(jolt_rigid_body);
    }
}

void Jolt_world::OnBodyActivated(const JPH::BodyID& inBodyID, JPH::uint64 inBodyUserData)
{
    if (!m_on_body_activated_callback) {
        return;
    }
    auto* body = reinterpret_cast<Jolt_rigid_body*>(inBodyUserData);
    ERHE_VERIFY(body != nullptr);
    {
        const std::lock_guard<std::mutex> lock{m_activation_mutex};
        m_pending_activation_events.push_back(Pending_activation_event{.body = body, .activated = true});
    }
    log_physics->trace(
        "Body activated ID = {}, name = {}",
        inBodyID.GetIndex(),
        body->get_debug_label()
    );
}

void Jolt_world::OnBodyDeactivated(const JPH::BodyID& inBodyID, JPH::uint64 inBodyUserData)
{
    if (!m_on_body_deactivated_callback) {
        return;
    }
    auto* body = reinterpret_cast<Jolt_rigid_body*>(inBodyUserData);
    ERHE_VERIFY(body != nullptr);
    {
        const std::lock_guard<std::mutex> lock{m_activation_mutex};
        m_pending_activation_events.push_back(Pending_activation_event{.body = body, .activated = false});
    }
    log_physics->trace(
        "Body deactivated ID = {}, name = {}",
        inBodyID.GetIndex(),
        body->get_debug_label()
    );
}

namespace {

// Computes per-contact combined friction / restitution from the bodies'
// Physics_material_snapshots per KHR_physics_rigid_bodies (combine mode
// precedence: average > minimum > maximum > multiply). Only overrides
// ioSettings when at least one body has a material; a material-less body
// contributes the body's own friction / restitution (the material defaults
// at creation, or a transient override such as the physics tool's) as
// both static and dynamic friction with e_average combine mode. Friction uses
// dynamic friction only for now (documented approximation; static friction
// selection by tangential velocity is a follow-up).
//
// Runs on Jolt worker threads with all bodies locked: allocation-free,
// lock-free, reads POD snapshots only.
void combine_contact_material(const JPH::Body& body1, const JPH::Body& body2, JPH::ContactSettings& settings)
{
    const Jolt_rigid_body* rigid_body1 = reinterpret_cast<const Jolt_rigid_body*>(body1.GetUserData());
    const Jolt_rigid_body* rigid_body2 = reinterpret_cast<const Jolt_rigid_body*>(body2.GetUserData());
    if ((rigid_body1 == nullptr) || (rigid_body2 == nullptr)) {
        return;
    }
    const Physics_material_snapshot& snapshot1 = rigid_body1->get_material_snapshot();
    const Physics_material_snapshot& snapshot2 = rigid_body2->get_material_snapshot();
    if (!snapshot1.has_material && !snapshot2.has_material) {
        return; // legacy scalar path: keep Jolt's default combine result
    }

    const float friction1    = snapshot1.has_material ? snapshot1.dynamic_friction : body1.GetFriction();
    const float friction2    = snapshot2.has_material ? snapshot2.dynamic_friction : body2.GetFriction();
    const float restitution1 = snapshot1.has_material ? snapshot1.restitution      : body1.GetRestitution();
    const float restitution2 = snapshot2.has_material ? snapshot2.restitution      : body2.GetRestitution();

    const Combine_mode friction_combine1    = snapshot1.has_material ? snapshot1.friction_combine    : Combine_mode::e_average;
    const Combine_mode friction_combine2    = snapshot2.has_material ? snapshot2.friction_combine    : Combine_mode::e_average;
    const Combine_mode restitution_combine1 = snapshot1.has_material ? snapshot1.restitution_combine : Combine_mode::e_average;
    const Combine_mode restitution_combine2 = snapshot2.has_material ? snapshot2.restitution_combine : Combine_mode::e_average;

    const Combine_mode friction_mode    = combine(friction_combine1,    friction_combine2);
    const Combine_mode restitution_mode = combine(restitution_combine1, restitution_combine2);

    settings.mCombinedFriction    = combine_values(friction_mode,    friction1,    friction2);
    settings.mCombinedRestitution = combine_values(restitution_mode, restitution1, restitution2);
}

} // anonymous namespace

auto Jolt_world::make_trigger_event(const Sensor_pair& pair) -> Trigger_event
{
    return Trigger_event{
        .sensor           = pair.sensor,
        .other            = pair.other,
        .sensor_character = pair.sensor_character,
        .other_character  = pair.other_character
    };
}

namespace {

[[nodiscard]] auto get_character_pair_side(const JPH::Body& body) -> Character_pair_side
{
    const Jolt_rigid_body* const rigid_body = reinterpret_cast<const Jolt_rigid_body*>(body.GetUserData());
    return Character_pair_side{
        .character = (rigid_body != nullptr) ? rigid_body->get_character()      : nullptr,
        .role      = (rigid_body != nullptr) ? rigid_body->get_character_role() : Character_body_role::none,
        .is_sensor = body.IsSensor()
    };
}

} // anonymous namespace

auto Jolt_world::OnContactValidate(
    const JPH::Body&                inBody1,
    const JPH::Body&                inBody2,
    const JPH::RVec3Arg             inBaseOffset,
    const JPH::CollideShapeResult&  inCollisionResult
) -> JPH::ValidateResult
{
    static_cast<void>(inBaseOffset);
    static_cast<void>(inCollisionResult);
    if ((inBody1.GetObjectLayer() != Layers::CHARACTER) && (inBody2.GetObjectLayer() != Layers::CHARACTER)) {
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }
    return do_character_bodies_interact(get_character_pair_side(inBody1), get_character_pair_side(inBody2))
        ? JPH::ValidateResult::AcceptAllContactsForThisBodyPair
        : JPH::ValidateResult::RejectAllContactsForThisBodyPair;
}

void Jolt_world::OnContactAdded(
    const JPH::Body&            inBody1,
    const JPH::Body&            inBody2,
    const JPH::ContactManifold& inManifold,
    JPH::ContactSettings&       ioSettings
)
{
    static_cast<void>(inManifold);

    combine_contact_material(inBody1, inBody2, ioSettings);

    const bool is_sensor1 = inBody1.IsSensor();
    const bool is_sensor2 = inBody2.IsSensor();
    if (is_sensor1 || is_sensor2) {
        // Cache the wrapper pointers now: bodies cannot be accessed during
        // OnContactRemoved. Trigger enter fires on the first sub-shape
        // contact of a body pair; further manifolds only bump the count.
        Jolt_rigid_body* rigid_body1 = reinterpret_cast<Jolt_rigid_body*>(inBody1.GetUserData());
        Jolt_rigid_body* rigid_body2 = reinterpret_cast<Jolt_rigid_body*>(inBody2.GetUserData());
        const uint64_t key = pack_body_pair(inBody1.GetID(), inBody2.GetID());
        const std::lock_guard<std::mutex> lock{m_trigger_mutex};
        Sensor_pair& pair = m_sensor_contacts[key];
        if (pair.contact_count == 0) {
            pair.sensor           = is_sensor1 ? rigid_body1 : rigid_body2;
            pair.other            = is_sensor1 ? rigid_body2 : rigid_body1;
            pair.sensor_character = (pair.sensor != nullptr) ? pair.sensor->get_character() : nullptr;
            pair.other_character  = (pair.other  != nullptr) ? pair.other ->get_character() : nullptr;
            m_pending_trigger_events.push_back(
                Pending_trigger_event{
                    .event    = make_trigger_event(pair),
                    .is_enter = true
                }
            );
        }
        ++pair.contact_count;
    }
}

void Jolt_world::OnContactPersisted(
    const JPH::Body&            inBody1,
    const JPH::Body&            inBody2,
    const JPH::ContactManifold& inManifold,
    JPH::ContactSettings&       ioSettings
)
{
    static_cast<void>(inManifold);

    combine_contact_material(inBody1, inBody2, ioSettings);
}

void Jolt_world::OnContactRemoved(const JPH::SubShapeIDPair& inSubShapePair)
{
    // Bodies must NOT be accessed here (they may already be destroyed);
    // everything needed was cached in OnContactAdded.
    const uint64_t key = pack_body_pair(inSubShapePair.GetBody1ID(), inSubShapePair.GetBody2ID());
    const std::lock_guard<std::mutex> lock{m_trigger_mutex};
    const auto entry = m_sensor_contacts.find(key);
    if (entry == m_sensor_contacts.end()) {
        return; // not a sensor pair (or purged by remove_rigid_body)
    }
    Sensor_pair& pair = entry->second;
    --pair.contact_count;
    if (pair.contact_count <= 0) {
        m_pending_trigger_events.push_back(
            Pending_trigger_event{
                .event    = make_trigger_event(pair),
                .is_enter = false
            }
        );
        m_sensor_contacts.erase(entry);
    }
}

void Jolt_world::sanity_check()
{
}

void Jolt_world::set_on_trigger_enter(std::function<void(const Trigger_event&)> callback)
{
    m_on_trigger_enter_callback = callback;
}

void Jolt_world::set_on_trigger_exit(std::function<void(const Trigger_event&)> callback)
{
    m_on_trigger_exit_callback = callback;
}

void Jolt_world::set_collision_enabled(IRigid_body* rigid_body_a, IRigid_body* rigid_body_b, const bool enabled)
{
    auto* jolt_rigid_body_a = reinterpret_cast<Jolt_rigid_body*>(rigid_body_a);
    auto* jolt_rigid_body_b = reinterpret_cast<Jolt_rigid_body*>(rigid_body_b);
    ERHE_VERIFY(jolt_rigid_body_a != nullptr);
    ERHE_VERIFY(jolt_rigid_body_b != nullptr);

    JPH::Body* jolt_body_a = jolt_rigid_body_a->get_jolt_body();
    JPH::Body* jolt_body_b = jolt_rigid_body_b->get_jolt_body();
    if ((jolt_body_a == &JPH::Body::sFixedToWorld) || (jolt_body_b == &JPH::Body::sFixedToWorld)) {
        return; // the fixed-to-world placeholder never goes through group filters
    }

    JPH::CollisionGroup& group_a = jolt_body_a->GetCollisionGroup();
    JPH::CollisionGroup& group_b = jolt_body_b->GetCollisionGroup();
    if (!enabled) {
        // Pair exclusion requires the group filter to be consulted for this
        // pair; assign it lazily to bodies that did not have a Collision_filter.
        if (group_a.GetGroupFilter() == nullptr) {
            group_a.SetGroupFilter(m_group_filter.GetPtr());
        }
        if (group_b.GetGroupFilter() == nullptr) {
            group_b.SetGroupFilter(m_group_filter.GetPtr());
        }
    }
    m_group_filter->set_pair_collision_enabled(group_a.GetSubGroupID(), group_b.GetSubGroupID(), enabled);
}

auto Jolt_world::make_collision_group(const std::shared_ptr<Collision_filter>& filter) -> JPH::CollisionGroup
{
    const JPH::CollisionGroup::SubGroupID serial = m_next_body_serial++;
    if (filter) {
        const JPH::CollisionGroup::GroupID group_id = m_group_filter->get_or_compile(filter);
        return JPH::CollisionGroup{m_group_filter.GetPtr(), group_id, serial};
    }
    return JPH::CollisionGroup{nullptr, JPH::CollisionGroup::cInvalidGroup, serial};
}

void Jolt_world::update_collision_group(JPH::Body& body, const std::shared_ptr<Collision_filter>& filter)
{
    JPH::CollisionGroup& group = body.GetCollisionGroup();
    if (filter) {
        // recompile() instead of get_or_compile(): the explicit setter path is
        // also the "re-assign after editing a live Collision_filter" path, so
        // refresh the compiled snapshot from the item's current contents.
        group.SetGroupID(m_group_filter->recompile(filter));
        group.SetGroupFilter(m_group_filter.GetPtr());
    } else {
        // Keep the group filter pointer: it may still be needed for pair
        // exclusion; with an invalid GroupID and no excluded pairs
        // CanCollide() returns true.
        group.SetGroupID(JPH::CollisionGroup::cInvalidGroup);
    }
}

auto Jolt_world::create_rigid_body(const IRigid_body_create_info& create_info) -> IRigid_body*
{
    return new Jolt_rigid_body(*this, create_info);
}

auto Jolt_world::create_rigid_body_shared(const IRigid_body_create_info& create_info) -> std::shared_ptr<IRigid_body>
{
    return std::make_shared<Jolt_rigid_body>(*this, create_info);
}

} // namespace erhe::physics
