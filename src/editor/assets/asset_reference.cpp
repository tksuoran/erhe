#include "assets/asset_reference.hpp"

#include "assets/asset_manager.hpp"
#include "editor_log.hpp"

#include "erhe_item/item.hpp"

#include <utility>

namespace editor {

auto c_str(const Asset_resolve_state state) -> const char*
{
    switch (state) {
        case Asset_resolve_state::resolved: return "resolved";
        case Asset_resolve_state::failed:   return "failed";
        case Asset_resolve_state::pending:  return "pending";
        case Asset_resolve_state::unresolved:
        default:                            return "unresolved";
    }
}

Asset_reference::Asset_reference() = default;

Asset_reference::Asset_reference(const Asset_hold hold)
    : m_hold{hold}
{
}

Asset_reference::Asset_reference(const Asset_key& key, const std::string_view user_label)
    : m_key       {key}
    , m_user_label{user_label}
{
}

Asset_reference::Asset_reference(const Asset_reference& other)
    : m_key       {other.m_key}
    , m_hold      {other.m_hold}
    , m_resolved  {other.m_resolved}
    , m_observed  {other.m_observed}
    , m_item      {other.m_item}
    , m_manager   {other.m_manager}
    , m_state     {other.get_state()}
    , m_user_label{other.m_user_label}
{
    if ((m_state == Asset_resolve_state::resolved) && (m_manager != nullptr)) {
        m_manager->register_user(this);
    }
}

Asset_reference& Asset_reference::operator=(const Asset_reference& other)
{
    if (this == &other) {
        return *this;
    }
    release_usership();
    m_key        = other.m_key;
    m_hold       = other.m_hold;
    m_resolved   = other.m_resolved;
    m_observed   = other.m_observed;
    m_item       = other.m_item;
    m_manager    = other.m_manager;
    m_state      = other.get_state();
    m_user_label = other.m_user_label;
    if ((m_state == Asset_resolve_state::resolved) && (m_manager != nullptr)) {
        m_manager->register_user(this);
    }
    return *this;
}

Asset_reference::Asset_reference(Asset_reference&& other) noexcept
    : m_key       {std::move(other.m_key)}
    , m_hold      {other.m_hold}
    , m_resolved  {std::move(other.m_resolved)}
    , m_observed  {std::move(other.m_observed)}
    , m_item      {std::exchange(other.m_item, nullptr)}
    , m_manager   {other.m_manager}
    , m_state     {other.m_state}
    , m_user_label{std::move(other.m_user_label)}
{
    if ((m_state == Asset_resolve_state::resolved) && (m_manager != nullptr)) {
        m_manager->replace_user(&other, this);
    }
    other.m_manager = nullptr;
    other.m_state   = Asset_resolve_state::unresolved;
}

Asset_reference& Asset_reference::operator=(Asset_reference&& other) noexcept
{
    if (this == &other) {
        return *this;
    }
    release_usership();
    m_key        = std::move(other.m_key);
    m_hold       = other.m_hold;
    m_resolved   = std::move(other.m_resolved);
    m_observed   = std::move(other.m_observed);
    m_item       = std::exchange(other.m_item, nullptr);
    m_manager    = other.m_manager;
    m_state      = other.m_state;
    m_user_label = std::move(other.m_user_label);
    if ((m_state == Asset_resolve_state::resolved) && (m_manager != nullptr)) {
        m_manager->replace_user(&other, this);
    }
    other.m_manager = nullptr;
    other.m_state   = Asset_resolve_state::unresolved;
    return *this;
}

Asset_reference::~Asset_reference() noexcept
{
    release_usership();
}

void Asset_reference::hold_item(const std::shared_ptr<erhe::Item_base>& item)
{
    if (m_hold == Asset_hold::owning) {
        m_resolved = item;
    } else {
        m_observed = item;
    }
    m_item = item.get();
}

void Asset_reference::release_usership()
{
    if ((m_state == Asset_resolve_state::resolved) && (m_manager != nullptr)) {
        m_manager->unregister_user(this);
    }
    m_resolved.reset();
    m_observed.reset();
    m_item    = nullptr;
    m_manager = nullptr;
    m_state   = Asset_resolve_state::unresolved;
}

void Asset_reference::on_manager_teardown()
{
    m_manager = nullptr;
}

auto Asset_reference::get_key() const -> const Asset_key&
{
    return m_key;
}

void Asset_reference::set_key(const Asset_key& key)
{
    release_usership();
    m_key = key;
}

auto Asset_reference::resolve(Asset_manager& manager, const Scene_root* const own_scene) -> std::shared_ptr<erhe::Item_base>
{
    if (m_state == Asset_resolve_state::resolved) {
        const std::shared_ptr<erhe::Item_base> held = get();
        if (held) {
            return held;
        }
        release_usership(); // the observed asset is gone
    }
    if (m_state == Asset_resolve_state::failed) {
        return {}; // latched; reset_resolution() allows retry
    }
    const Asset_acquire_result acquired = manager.acquire_or_pending(m_key, own_scene);
    if (!acquired.item) {
        if (acquired.state == Asset_acquire_state::pending) {
            // The container is loading. Never latch: resolve() is retried on
            // a later frame (see needs_resolve()).
            m_state = Asset_resolve_state::pending;
            return {};
        }
        if (m_key.scope == Asset_scope::file) {
            m_state = Asset_resolve_state::failed;
            log_asset->warn("Asset_reference '{}': resolve failed for {}: {}", m_user_label, m_key.describe(), acquired.error);
        } else {
            // scene_local / builtin misses do not latch, and a pending state
            // would be wrong here: nothing is loading, the asset just is not
            // there yet.
            m_state = Asset_resolve_state::unresolved;
        }
        return {};
    }
    const std::shared_ptr<erhe::Item_base>& item = acquired.item;
    hold_item(item);
    m_manager  = &manager;
    m_state    = Asset_resolve_state::resolved;
    manager.register_user(this);
    // Self-heal upward: a key resolved via name learns the asset's uid, so
    // content migrates to uid addressing organically on each save.
    if (m_key.uid.empty() && (m_key.scope != Asset_scope::builtin) && !item->get_gltf_uid().empty()) {
        m_key.uid = item->get_gltf_uid();
    }
    return item;
}

auto Asset_reference::needs_resolve() const -> bool
{
    const Asset_resolve_state state = get_state();
    return (state == Asset_resolve_state::unresolved) || (state == Asset_resolve_state::pending);
}

void Asset_reference::adopt(Asset_manager& manager, const std::shared_ptr<erhe::Item_base>& item)
{
    release_usership();
    if (!item) {
        m_key = Asset_key{};
        return;
    }
    m_key      = manager.make_key(*item);
    hold_item(item);
    m_manager  = &manager;
    m_state    = Asset_resolve_state::resolved;
    manager.register_user(this);
}

auto Asset_reference::get() const -> std::shared_ptr<erhe::Item_base>
{
    return (m_hold == Asset_hold::owning) ? m_resolved : m_observed.lock();
}

auto Asset_reference::get_state() const -> Asset_resolve_state
{
    const bool is_gone = (m_state == Asset_resolve_state::resolved) && !get();
    return is_gone ? Asset_resolve_state::unresolved : m_state;
}

void Asset_reference::reset_resolution()
{
    release_usership();
}

auto Asset_reference::get_user_label() const -> const std::string&
{
    return m_user_label;
}

void Asset_reference::set_user_label(const std::string_view user_label)
{
    m_user_label = user_label;
}

}
