#include "erhe_profile/profile.hpp"

#if defined(ERHE_MALLOC_LIBRARY_MIMALLOC)
#   include <mimalloc-new-delete.h>
#elif defined(ERHE_MALLOC_LIBRARY_JEMALLOC)
#   include "erhe_profile/jemalloc_new_delete.hpp"
#endif
