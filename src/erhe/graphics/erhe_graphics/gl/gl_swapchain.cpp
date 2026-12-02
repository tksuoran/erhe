#include "erhe_graphics/gl/gl_swapchain.hpp"
#include "erhe_graphics/gl/gl_binding_state.hpp"
#include "erhe_graphics/gl/gl_context_index.hpp"
#include "erhe_graphics/gl/gl_device.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_gl/wrapper_functions.hpp"
#include "erhe_window/window.hpp"

#include <algorithm>
#include <cmath>

namespace erhe::graphics {

namespace {

[[nodiscard]] auto linear_to_srgb8(const float linear) -> std::byte
{
    const float c       = std::clamp(linear, 0.0f, 1.0f);
    const float encoded = (c <= 0.0031308f) ? (12.92f * c) : ((1.055f * std::pow(c, 1.0f / 2.4f)) - 0.055f);
    return static_cast<std::byte>(static_cast<uint8_t>(std::lround(encoded * 255.0f)));
}

} // anonymous namespace

Swapchain_impl::~Swapchain_impl() noexcept
{
}

Swapchain_impl::Swapchain_impl(
    Device_impl&                  device_impl,
    Surface_impl&                 surface_impl,
    erhe::window::Context_window* context_window
)
    : m_device_impl   {device_impl}
    , m_surface_impl  {surface_impl}
    , m_context_window{context_window}
{
    if (m_context_window == nullptr) {
        return;
    }
    // The driver picks the default framebuffer: read what it created, not the requested depth.
    // Runs with the drawing context current and the default framebuffer bound.
    GLint red_size       = 0;
    GLint component_type = 0;
    gl::get_framebuffer_attachment_parameter_iv(gl::Framebuffer_target::draw_framebuffer, gl::Framebuffer_attachment::back_left, gl::Framebuffer_attachment_parameter_name::framebuffer_attachment_red_size,       &red_size);
    gl::get_framebuffer_attachment_parameter_iv(gl::Framebuffer_target::draw_framebuffer, gl::Framebuffer_attachment::back_left, gl::Framebuffer_attachment_parameter_name::framebuffer_attachment_component_type, &component_type);
    if (component_type == GL_FLOAT) {
        m_color_format      = erhe::dataformat::Format::format_16_vec4_float;
        m_float_framebuffer = true;
    } else if (red_size > 8) {
        m_color_format = erhe::dataformat::Format::format_packed1010102_vec4_unorm;
    }
    log_context->info(
        "Default framebuffer: red {} bits, {}; swapchain format {}",
        red_size,
        (component_type == GL_FLOAT) ? "float" : "unsigned normalized",
        erhe::dataformat::c_str(m_color_format)
    );
}

auto Swapchain_impl::wait_frame(Frame_state& out_frame_state) -> bool
{
    out_frame_state.predicted_display_time   = 0;
    out_frame_state.predicted_display_period = 0;
    out_frame_state.should_render            = true;
    return true;
}

auto Swapchain_impl::begin_frame(const Frame_begin_info& frame_begin_info) -> bool
{
    static_cast<void>(frame_begin_info);
    return true;
}

auto Swapchain_impl::end_frame(const Frame_end_info& frame_end_info) -> bool
{
    static_cast<void>(frame_end_info);
    return present();
}

auto Swapchain_impl::present() -> bool
{
    if (m_context_window) {
        record_capture();
        m_context_window->swap_buffers();
    }
    return true;
}

void Swapchain_impl::request_capture()
{
    m_capture_requested = true;
}

void Swapchain_impl::record_capture()
{
    if (!m_capture_requested) {
        return;
    }
    m_capture_requested = false;
    ERHE_VERIFY_GL_THREAD_MAIN_CONTEXT();

    const int width  = m_context_window->get_width();
    const int height = m_context_window->get_height();
    if ((width <= 0) || (height <= 0)) {
        return;
    }
    const std::size_t row_size   = static_cast<std::size_t>(width) * 4u;
    const std::size_t byte_count = row_size * static_cast<std::size_t>(height);
    m_capture_pixels.resize(byte_count);
    const bool float_framebuffer = m_float_framebuffer;
    if (float_framebuffer) {
        m_capture_floats.resize(byte_count);
    }

    // Read into client memory: no pixel pack buffer, default pack layout.
    gl::bind_buffer (gl::Buffer_target::pixel_pack_buffer, 0);
    gl::pixel_store_i(gl::Pixel_store_parameter::pack_alignment,    1);
    gl::pixel_store_i(gl::Pixel_store_parameter::pack_row_length,   0);
    gl::pixel_store_i(gl::Pixel_store_parameter::pack_image_height, 0);
    {
        const Framebuffer_binding_guard read_framebuffer_guard =
            m_device_impl.get_binding_state().push_framebuffer(gl::Framebuffer_target::read_framebuffer, 0);
        gl::named_framebuffer_read_buffer(0, gl::Color_buffer::back);
        if (float_framebuffer) {
            gl::readn_pixels(
                0, 0, width, height,
                gl::Pixel_format::rgba, gl::Pixel_type::float_,
                static_cast<GLsizei>(byte_count * sizeof(float)), m_capture_floats.data()
            );
        } else {
            gl::readn_pixels(
                0, 0, width, height,
                gl::Pixel_format::rgba, gl::Pixel_type::unsigned_byte,
                static_cast<GLsizei>(byte_count), m_capture_pixels.data()
            );
        }
    }
    if (float_framebuffer) {
        // scRGB to sRGB 8-bit, SDR white to 1.0, as the Vulkan readback does.
        const float sdr_white = std::max(m_context_window->get_hdr_state().sdr_white_level, 1.0e-4f);
        for (std::size_t i = 0; i < byte_count; i += 4) {
            for (std::size_t c = 0; c < 3; ++c) {
                m_capture_pixels[i + c] = linear_to_srgb8(m_capture_floats[i + c] / sdr_white);
            }
        }
    }

    // GL rows run bottom-up; the capture contract is top-down and opaque.
    for (int y = 0; y < (height / 2); ++y) {
        std::byte* const top    = m_capture_pixels.data() + (static_cast<std::size_t>(y) * row_size);
        std::byte* const bottom = m_capture_pixels.data() + (static_cast<std::size_t>(height - 1 - y) * row_size);
        std::swap_ranges(top, top + row_size, bottom);
    }
    for (std::size_t i = 3; i < byte_count; i += 4) {
        m_capture_pixels[i] = std::byte{0xffu};
    }

    m_capture_width       = static_cast<uint32_t>(width);
    m_capture_height      = static_cast<uint32_t>(height);
    m_capture_frame_index = m_device_impl.get_frame_index();
    m_capture_ready       = true;
}

auto Swapchain_impl::read_back_capture(uint32_t& out_width, uint32_t& out_height, std::vector<std::byte>& out_rgba8) -> bool
{
    if (!m_capture_ready) {
        return false;
    }
    m_capture_ready = false;
    // Reject a stale capture whose collector went away: the caller re-arms
    // and gets a current frame instead. The normal arm -> present -> collect
    // cycle sees an age of 1.
    const uint64_t age = m_device_impl.get_frame_index() - m_capture_frame_index;
    if (age > 2) {
        return false;
    }
    out_rgba8  = m_capture_pixels;
    out_width  = m_capture_width;
    out_height = m_capture_height;
    return true;
}

auto Swapchain_impl::has_depth() const -> bool
{
    if (m_context_window) {
        return m_context_window->get_window_configuration().use_depth;
    }
    return false;
}

auto Swapchain_impl::has_stencil() const -> bool
{
    if (m_context_window) {
        return m_context_window->get_window_configuration().use_stencil;
    }
    return false;
}

auto Swapchain_impl::get_color_format() const -> erhe::dataformat::Format
{
    return m_color_format;
}

auto Swapchain_impl::get_color_space() const -> Surface_color_space
{
    // A float default framebuffer is scRGB: linear Rec.709, 1.0 is 80 nits.
    return m_float_framebuffer ? Surface_color_space::extended_srgb_linear : Surface_color_space::srgb_nonlinear;
}

auto Swapchain_impl::get_depth_format() const -> erhe::dataformat::Format
{
    return erhe::dataformat::Format::format_undefined; // GL default framebuffer depth is implicit
}

} // namespace erhe::graphics
