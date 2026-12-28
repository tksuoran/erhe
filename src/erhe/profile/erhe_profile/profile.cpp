#include "erhe_profile/profile.hpp"

#if defined(ERHE_MALLOC_LIBRARY_MIMALLOC)
#   include <mimalloc-new-delete.h>
#   if defined(ERHE_PROFILE_LIBRARY_TRACY)
// mimalloc built with MI_TRACK=CUSTOM calls these from every allocating thread.
extern "C" void mi_track_malloc_hook(const void* p, std::size_t, std::size_t size, bool) noexcept
{
    TracyAllocS(p, size, 32);
}

extern "C" void mi_track_free_hook(const void* p, std::size_t) noexcept
{
    TracyFreeS(p, 32);
}
#   endif
#elif defined(ERHE_MALLOC_LIBRARY_JEMALLOC)
#   include "erhe_profile/jemalloc_new_delete.hpp"
#endif
