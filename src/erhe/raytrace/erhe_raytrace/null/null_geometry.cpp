#include "erhe_raytrace/null/null_geometry.hpp"
#include "erhe_buffer/ibuffer.hpp"

namespace erhe::raytrace {

auto IGeometry::create(const std::string_view debug_label, const Geometry_type geometry_type) -> IGeometry*
{
    return new Null_geometry(debug_label, geometry_type);
}

auto IGeometry::create_shared(const std::string_view debug_label, const Geometry_type geometry_type) -> std::shared_ptr<IGeometry>
{
    return std::make_shared<Null_geometry>(debug_label, geometry_type);
}

auto IGeometry::create_unique(const std::string_view debug_label, const Geometry_type geometry_type) -> std::unique_ptr<IGeometry>
{
    return std::make_unique<Null_geometry>(debug_label, geometry_type);
}

Null_geometry::Null_geometry(const std::string_view debug_label, const Geometry_type geometry_type)
    : m_debug_label{debug_label}
{
    static_cast<void>(geometry_type);
}

Null_geometry::~Null_geometry() noexcept
{
}

void Null_geometry::set_buffer(
    Buffer_type               /*type*/,
    unsigned int              /*slot*/,
    erhe::dataformat::Format  /*format*/,
    erhe::buffer::Cpu_buffer* /*buffer*/,
    std::size_t               /*byte_offset*/,
    std::size_t               /*byte_stride*/,
    std::size_t               /*item_count*/
)
{
}

void Null_geometry::set_user_data(const void* /*ptr*/)
{
}


} // namespace erhe::raytrace
