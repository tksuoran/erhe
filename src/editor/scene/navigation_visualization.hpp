#pragma once

#include <cstdint>
#include <memory>
#include <span>

namespace erhe::primitive { class Triangle_soup; }
namespace erhe::scene {
    class Mesh;
    class Xformable;
    using Node = Xformable;
}

namespace editor {

class App_context;
class Navigation_mesh;
class Navigation_span_tops;

// The session-only "Navigation Mesh" node of a navigation mesh with `reachable` as its flags, one per polygon
// (doc/editor/navigation.md "Visualization"). Main thread, while the upload command buffer records; null for an empty mesh.
[[nodiscard]] auto make_navigation_visualization(
    App_context&             context,
    const Navigation_mesh&   mesh,
    std::span<const uint8_t> reachable
) -> std::shared_ptr<erhe::scene::Node>;

// The span tops as merged rectangles, one quad each, coloured by area (doc/editor/navigation.md "Span tops"); any thread.
// Null without a span.
[[nodiscard]] auto make_navigation_span_tops_soup(const Navigation_span_tops& span_tops) -> std::shared_ptr<erhe::primitive::Triangle_soup>;

// The session-only "Navigation Span Tops" mesh of the soup; main thread, while the upload command buffer records.
[[nodiscard]] auto make_navigation_span_tops_mesh(
    App_context&                                           context,
    const std::shared_ptr<erhe::primitive::Triangle_soup>& soup
) -> std::shared_ptr<erhe::scene::Mesh>;

}
