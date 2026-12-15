#pragma once

#include "erhe_profile/profile_mutex.hpp"

#include <memory>
#include <mutex>
#include <string_view>

namespace erhe {

class Item_base;
class Typed;

class Item_host
{
public:
    virtual ~Item_host() noexcept;

    [[nodiscard]] virtual auto get_host_name() const -> const char* = 0;

    // The hosted item a path or a name addresses, for expression
    // references (doc/erhe/property_system.md D22) and object references (D28);
    // nullptr when the host has no such item or does no lookup. A text
    // holding '/' is a path (Hierarchy::get_path()) and a text without one
    // is a name, so both the current and the older stored form resolve.
    // Scene_host walks the scene's node tree, then its nodes by name;
    // the editor's Scene_root adds the content
    // library, whose folder paths use the same form.
    [[nodiscard]] virtual auto find_hosted_item(std::string_view name_or_path) -> Item_base* { static_cast<void>(name_or_path); return nullptr; }

    // Prim registration (doc/erhe/usd_compatibility_design.md C5): every `Typed`
    // prim that enters a tree this host holds reports itself here once, and
    // reports itself out again when it leaves. `Typed::handle_item_host_update`
    // is the single call site, so a prim added anywhere below a hosted prim -
    // a resource under a `Scope`, a `Scope` under the scene root - reaches
    // the host without its own integration. `erhe::scene::Xformable`
    // overrides that hook with the scene's own node / camera / mesh / light
    // registration and does not reach these.
    //
    // The editor's `Scene_root` implements them by keeping the scene's
    // content-library index up to date (doc/editor/content_library.md).
    virtual void register_prim  (const std::shared_ptr<Typed>& prim) { static_cast<void>(prim); }
    virtual void unregister_prim(const std::shared_ptr<Typed>& prim) { static_cast<void>(prim); }
    // A prim and what is below it got another parent in the same host, which registers nothing.
    virtual void on_prim_moved  (Typed& prim) { static_cast<void>(prim); }

    ERHE_PROFILE_MUTEX(std::mutex, item_host_mutex);
    static ERHE_PROFILE_MUTEX_DECLARATION(std::mutex, orphan_item_host_mutex);
};

auto resolve_item_host(const Item_base* a, const Item_base* b, const Item_base* c) -> Item_host*;

auto resolve_item_host_mutex(const Item_base* a, const Item_base* b, const Item_base* c) -> ERHE_PROFILE_LOCKABLE_BASE(std::mutex)&;

class Item_host_lock_guard
{
public:
    explicit Item_host_lock_guard(const Item_base* a, const Item_base* b = nullptr, const Item_base* c = nullptr);

private:
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> m_lock;
};

} // namespace erhe
