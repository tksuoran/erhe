#include "erhe_graphics/metal4/metal4_swapchain.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/metal4/metal4_command_buffer.hpp"
#include "erhe_graphics/metal4/metal4_device.hpp"
#include "erhe_graphics/metal4/metal4_submission.hpp"
#include "erhe_graphics/metal4/metal4_surface.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/readback_conversion.hpp"
#include "erhe_graphics/scoped_transient_object_pool.hpp"
#include "erhe_verify/verify.hpp"

#include <Metal/Metal.hpp>
#include <QuartzCore/QuartzCore.hpp>

#include <cstring>
#include <memory>
#include <optional>

namespace erhe::graphics {

namespace {

// Emulated backbuffer ring length. Two would be enough for correctness
// (the readback never reads the texture the current frame draws into);
// three keeps a composited frame available even while the next one is
// already being recorded.
constexpr std::size_t c_emulated_texture_count = 3;

// Bytes per pixel of the formats convert_capture_buffer() converts; 0 for others.
[[nodiscard]] auto get_capture_pixel_size(const MTL::PixelFormat pixel_format) -> std::size_t
{
    switch (pixel_format) {
        case MTL::PixelFormatBGRA8Unorm:
        case MTL::PixelFormatBGRA8Unorm_sRGB:
        case MTL::PixelFormatRGBA8Unorm:
        case MTL::PixelFormatRGBA8Unorm_sRGB:
            return 4;
        case MTL::PixelFormatRGBA16Float: // EDR layer, extended linear sRGB
            return 8;
        default:
            return 0;
    }
}

[[nodiscard]] auto is_supported_capture_format(const MTL::PixelFormat pixel_format) -> bool
{
    return get_capture_pixel_size(pixel_format) != 0;
}

} // anonymous namespace

Swapchain_impl::Swapchain_impl(
    Device_impl&  device_impl,
    Surface_impl& surface_impl
)
    : m_device_impl {device_impl}
    , m_surface_impl{surface_impl}
{
    if (is_headless()) {
        create_emulated_textures();
    }
}

Swapchain_impl::~Swapchain_impl() noexcept
{
    clear_current_drawable();
    if (m_capture_buffer != nullptr) {
        m_device_impl.get_residency().remove(m_capture_buffer);
        m_capture_buffer->release();
        m_capture_buffer = nullptr;
    }
    release_emulated_textures();
}

auto Swapchain_impl::is_headless() const -> bool
{
    return m_surface_impl.is_headless();
}

void Swapchain_impl::create_emulated_textures()
{
    const int width  = m_surface_impl.get_backbuffer_width();
    const int height = m_surface_impl.get_backbuffer_height();
    if ((width <= 0) || (height <= 0)) {
        log_swapchain->error(
            "Metal emulated swapchain: the context window reports a {} x {} backbuffer",
            width, height
        );
        return;
    }
    m_emulated_width  = static_cast<uint32_t>(width);
    m_emulated_height = static_cast<uint32_t>(height);

    MTL::Device* const mtl_device = m_device_impl.get_mtl_device();
    if (mtl_device == nullptr) {
        return;
    }

    MTL::TextureDescriptor* descriptor = MTL::TextureDescriptor::alloc()->init();
    descriptor->setTextureType(MTL::TextureType2D);
    // The same format the windowed CAMetalLayer uses, so pipeline format
    // derivation from the swapchain is identical in both configurations.
    descriptor->setPixelFormat(MTL::PixelFormatBGRA8Unorm_sRGB);
    descriptor->setWidth (static_cast<NS::UInteger>(m_emulated_width));
    descriptor->setHeight(static_cast<NS::UInteger>(m_emulated_height));
    descriptor->setMipmapLevelCount(1);
    descriptor->setSampleCount(1);
    descriptor->setStorageMode(MTL::StorageModePrivate);
    descriptor->setUsage(MTL::TextureUsageRenderTarget | MTL::TextureUsageShaderRead);

    m_emulated_textures.reserve(c_emulated_texture_count);
    for (std::size_t i = 0; i < c_emulated_texture_count; ++i) {
        MTL::Texture* texture = mtl_device->newTexture(descriptor);
        if (texture == nullptr) {
            log_swapchain->error("Metal emulated swapchain: could not create backbuffer texture {}", i);
            break;
        }
        texture->setLabel(NS::String::string("emulated swapchain", NS::UTF8StringEncoding));
        m_device_impl.get_residency().add(texture);
        m_emulated_textures.push_back(texture);
    }
    descriptor->release();

    log_swapchain->info(
        "Metal emulated swapchain: {} offscreen {} x {} BGRA8Unorm_sRGB backbuffer textures",
        m_emulated_textures.size(), m_emulated_width, m_emulated_height
    );
}

void Swapchain_impl::release_emulated_textures()
{
    for (MTL::Texture* texture : m_emulated_textures) {
        if (texture != nullptr) {
            m_device_impl.get_residency().remove(texture);
            texture->release();
        }
    }
    m_emulated_textures.clear();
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

    if (is_headless()) {
        // No drawable to acquire: advance the ring. Reuse is made safe by
        // single-queue submission order and the render pass clear (discard)
        // load op; frame pacing is the device's own completion tracking.
        if (m_emulated_textures.empty()) {
            return false;
        }
        m_emulated_index = (m_emulated_index + 1) % m_emulated_textures.size();
        return true;
    }

    CA::MetalLayer* layer = m_surface_impl.get_metal_layer();
    if (layer == nullptr) {
        return false;
    }

    // The drawable is taken at its first use (acquire_drawable): the
    // queue's wait for it holds back every later commit, so the frame's
    // work before the drawable is committed first, and the CPU records that
    // work instead of blocking in nextDrawable.
    clear_current_drawable();
    m_drawable_pending = true;
    return true;
}

auto Swapchain_impl::is_drawable_pending() const -> bool
{
    return m_drawable_pending;
}

auto Swapchain_impl::acquire_drawable() -> bool
{
    ERHE_VERIFY(m_drawable_pending);
    m_drawable_pending = false;
    CA::MetalLayer* const layer = m_surface_impl.get_metal_layer();
    if (layer == nullptr) {
        return false;
    }
    // nextDrawable() is autoreleased. Take a reference: the drawable is
    // used later in the frame (render pass setup) and at submit time
    // (the present), and holding it explicitly keeps it alive
    // independently of which autorelease pool happens to be open.
    Scoped_transient_object_pool object_pool{};
    m_current_drawable = layer->nextDrawable();
    if (m_current_drawable != nullptr) {
        m_current_drawable->retain();
    }
    return m_current_drawable != nullptr;
}

void Swapchain_impl::clear_current_drawable()
{
    m_drawable_pending = false;
    if (m_current_drawable != nullptr) {
        m_current_drawable->release();
        m_current_drawable = nullptr;
    }
}

auto Swapchain_impl::end_frame(const Frame_end_info& frame_end_info) -> bool
{
    static_cast<void>(frame_end_info);
    clear_current_drawable();
    return true;
}

auto Swapchain_impl::has_depth() const -> bool { return false; }
auto Swapchain_impl::has_stencil() const -> bool { return false; }

auto Swapchain_impl::get_color_format() const -> erhe::dataformat::Format
{
    return m_surface_impl.is_extended_dynamic_range()
        ? erhe::dataformat::Format::format_16_vec4_float
        : erhe::dataformat::Format::format_8_vec4_bgra_srgb;
}

auto Swapchain_impl::get_depth_format() const -> erhe::dataformat::Format
{
    return erhe::dataformat::Format::format_undefined; // swapchain has no depth
}

auto Swapchain_impl::get_current_drawable() const -> CA::MetalDrawable*
{
    return m_current_drawable;
}

auto Swapchain_impl::get_current_color_texture() const -> MTL::Texture*
{
    if (is_headless()) {
        if (m_emulated_index >= m_emulated_textures.size()) {
            return nullptr;
        }
        return m_emulated_textures[m_emulated_index];
    }
    if (m_current_drawable == nullptr) {
        return nullptr;
    }
    return m_current_drawable->texture();
}

void Swapchain_impl::mark_render_pass_recorded(const uint64_t frame_id)
{
    if (!is_headless()) {
        return;
    }
    const std::lock_guard<std::mutex> lock{m_composited_mutex};
    if (m_composited[0].valid && (m_composited[0].frame_id == frame_id)) {
        m_composited[0].texture_index = m_emulated_index;
        return;
    }
    m_composited[1] = m_composited[0];
    m_composited[0] = Composited_frame{.frame_id = frame_id, .texture_index = m_emulated_index, .valid = true};
}

auto Swapchain_impl::is_capture_supported() const -> bool
{
    if (is_headless()) {
        return !m_emulated_textures.empty();
    }
    CA::MetalLayer* layer = m_surface_impl.get_metal_layer();
    return (layer != nullptr) && !layer->framebufferOnly();
}

void Swapchain_impl::request_capture()
{
    if (is_headless()) {
        // Nothing to arm: the ring textures stay readable, so
        // read_back_capture() collects the last composited frame directly.
        return;
    }
    const std::lock_guard<std::mutex> lock{m_capture_mutex};
    // A recorded capture not yet collected keeps its buffer: a new copy into
    // it could land while read_back_capture() reads it.
    if (m_capture_recorded) {
        return;
    }
    m_capture_requested = true;
}

auto Swapchain_impl::ensure_capture_buffer(const std::size_t byte_count) -> bool
{
    if ((m_capture_buffer != nullptr) && (m_capture_buffer->length() < byte_count)) {
        // No copy into it is in flight (one is collected before the next is
        // armed, and the headless readback waits for its own).
        m_device_impl.get_residency().remove(m_capture_buffer);
        m_capture_buffer->release();
        m_capture_buffer = nullptr;
    }
    if (m_capture_buffer != nullptr) {
        return true;
    }
    m_capture_buffer = m_device_impl.get_mtl_device()->newBuffer(byte_count, MTL::ResourceStorageModeShared);
    if (m_capture_buffer == nullptr) {
        log_swapchain->warn("Metal frame capture: could not allocate a {} byte readback buffer", byte_count);
        return false;
    }
    m_capture_buffer->setLabel(NS::String::string("swapchain capture", NS::UTF8StringEncoding));
    m_device_impl.get_residency().add(m_capture_buffer);
    return true;
}

void Swapchain_impl::record_capture(const uint64_t frame_id, Command_buffer_impl& command_buffer_impl)
{
    Scoped_transient_object_pool object_pool{}; // drains the encoder and other autoreleased objects created here
    const std::lock_guard<std::mutex> lock{m_capture_mutex};
    if (!m_capture_requested) {
        return;
    }
    m_capture_requested = false;
    MTL4::CommandBuffer* const command_buffer = command_buffer_impl.get_mtl4_command_buffer();
    if ((command_buffer == nullptr) || (m_current_drawable == nullptr) || !is_capture_supported()) {
        return;
    }
    MTL::Texture* texture = m_current_drawable->texture();
    if (texture == nullptr) {
        return;
    }
    const MTL::PixelFormat pixel_format = texture->pixelFormat();
    if (!is_supported_capture_format(pixel_format)) {
        log_swapchain->warn("Metal frame capture: unsupported drawable pixel format {}", static_cast<unsigned long>(pixel_format));
        return;
    }

    const uint32_t    width      = static_cast<uint32_t>(texture->width());
    const uint32_t    height     = static_cast<uint32_t>(texture->height());
    const std::size_t pixel_size = get_capture_pixel_size(pixel_format);
    const std::size_t byte_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * pixel_size;
    if (byte_count == 0) {
        return;
    }

    if (!ensure_capture_buffer(byte_count)) {
        return;
    }

    // The swapchain pass's attachment writes before the copy (its
    // usage_after, present, names no GPU consumer). The CPU reads the
    // capture buffer after the commit completed.
    MTL4::ComputeCommandEncoder* blit = command_buffer->computeCommandEncoder();
    if (blit == nullptr) {
        return;
    }
    command_buffer_impl.encode_start_barriers(blit, c_stage_fragment, c_stage_blit);
    blit->copyFromTexture(
        texture,
        0, // slice
        0, // level
        MTL::Origin{0, 0, 0},
        MTL::Size{width, height, 1},
        m_capture_buffer,
        0,                                    // destination offset
        static_cast<NS::UInteger>(width * pixel_size), // bytes per row
        byte_count                            // bytes per image
    );
    blit->endEncoding();

    m_capture_recorded = true;
    {
        const std::lock_guard<std::mutex> done_lock{m_capture_done_mutex};
        m_capture_done = false;
    }
    // Set once the GPU has completed the frame's command buffer (the device
    // waits for all commit feedback before this swapchain is destroyed).
    command_buffer_impl.add_completed_callback(
        [this]() {
            {
                const std::lock_guard<std::mutex> done_lock{m_capture_done_mutex};
                m_capture_done = true;
            }
            m_capture_done_cv.notify_all();
        }
    );
    m_capture_width        = width;
    m_capture_height       = height;
    m_capture_pixel_format = static_cast<unsigned long>(pixel_format);
    m_capture_frame_index  = frame_id;
}

void Swapchain_impl::convert_capture_buffer(std::vector<std::byte>& out_rgba8) const
{
    const std::size_t pixel_count = static_cast<std::size_t>(m_capture_width) * static_cast<std::size_t>(m_capture_height);
    const std::byte*  source      = static_cast<const std::byte*>(m_capture_buffer->contents());
    const bool        bgra        =
        (m_capture_pixel_format == static_cast<unsigned long>(MTL::PixelFormatBGRA8Unorm)) ||
        (m_capture_pixel_format == static_cast<unsigned long>(MTL::PixelFormatBGRA8Unorm_sRGB));
    out_rgba8.resize(pixel_count * 4);
    if (m_capture_pixel_format == static_cast<unsigned long>(MTL::PixelFormatRGBA16Float)) {
        // EDR: 1.0 is SDR white
        convert_extended_linear_rgba16f_to_srgb_rgba8(source, pixel_count, 1.0f, Readback_alpha::opaque, out_rgba8.data());
        return;
    }
    for (std::size_t i = 0; i < pixel_count; ++i) {
        const std::byte* in  = source + i * 4;
        std::byte*       out = out_rgba8.data() + i * 4;
        out[0] = bgra ? in[2] : in[0];
        out[1] = in[1];
        out[2] = bgra ? in[0] : in[2];
        out[3] = std::byte{0xff}; // opaque, like the Vulkan readback
    }
}

auto Swapchain_impl::read_back_emulated(uint32_t& out_width, uint32_t& out_height, std::vector<std::byte>& out_rgba8) -> bool
{
    Scoped_transient_object_pool object_pool{}; // drains the cb, encoder and other autoreleased objects created here

    // The newest composited frame that has ended: its command buffers are
    // committed, so the blit below, committed after them on the same queue,
    // reads the finished frame. A frame still recording (the render
    // thread's, with frame pipelining) composites into another ring texture.
    std::optional<std::size_t> texture_index{};
    {
        const std::lock_guard<std::mutex> lock{m_composited_mutex};
        for (const Composited_frame& composited : m_composited) {
            if (composited.valid && m_device_impl.is_frame_ended(composited.frame_id)) {
                texture_index = composited.texture_index;
                break;
            }
        }
    }
    if (!texture_index.has_value() || (texture_index.value() >= m_emulated_textures.size())) {
        return false;
    }
    MTL::Texture* const texture = m_emulated_textures[texture_index.value()];
    if (texture == nullptr) {
        return false;
    }
    const MTL::PixelFormat pixel_format = texture->pixelFormat();
    if (!is_supported_capture_format(pixel_format)) {
        log_swapchain->warn("Metal frame capture: unsupported backbuffer pixel format {}", static_cast<unsigned long>(pixel_format));
        return false;
    }

    const uint32_t    width      = m_emulated_width;
    const uint32_t    height     = m_emulated_height;
    const std::size_t pixel_size = get_capture_pixel_size(pixel_format);
    const std::size_t byte_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * pixel_size;
    if ((byte_count == 0) || !ensure_capture_buffer(byte_count)) {
        return false;
    }

    // A fresh command buffer on the one queue the device submits on: a
    // barrier on the queue's earlier fragment work (the render that
    // composited the frame, in an earlier commit) orders the copy after it.
    // Diagnostic path, so waiting for it here is fine.
    Recording* const recording = m_device_impl.begin_internal_recording();
    MTL4::ComputeCommandEncoder* blit = recording->command_buffer->computeCommandEncoder();
    ERHE_VERIFY(blit != nullptr);
    encode_consumer_barrier(blit, c_stage_fragment, c_stage_blit);
    blit->copyFromTexture(
        texture,
        0, // slice
        0, // level
        MTL::Origin{0, 0, 0},
        MTL::Size{width, height, 1},
        m_capture_buffer,
        0,                                    // destination offset
        static_cast<NS::UInteger>(width * pixel_size), // bytes per row
        byte_count                            // bytes per image
    );
    blit->endEncoding();
    recording->command_buffer->endCommandBuffer();
    // The feedback writes the error state here; the wait below outlasts it.
    bool     failed = false;
    uint64_t serial = 0;
    recording->user_result = &failed;
    recording->on_feedback = [](Recording& completed, MTL4::CommitFeedback* feedback) {
        *static_cast<bool*>(completed.user_result) = (feedback != nullptr) && (feedback->error() != nullptr);
    };
    {
        const std::unique_lock<std::mutex> submit_lock = m_device_impl.lock_submit();
        serial = m_device_impl.commit_locked(*recording);
    }
    m_device_impl.wait_for_commit(serial);
    if (failed) {
        log_swapchain->warn("Metal frame capture: readback command buffer failed");
        return false;
    }

    m_capture_width        = width;
    m_capture_height       = height;
    m_capture_pixel_format = static_cast<unsigned long>(pixel_format);
    convert_capture_buffer(out_rgba8);
    out_width  = width;
    out_height = height;
    return true;
}

auto Swapchain_impl::read_back_capture(uint32_t& out_width, uint32_t& out_height, std::vector<std::byte>& out_rgba8) -> bool
{
    if (is_headless()) {
        return read_back_emulated(out_width, out_height, out_rgba8);
    }

    const std::lock_guard<std::mutex> lock{m_capture_mutex};
    if (!m_capture_recorded || (m_capture_buffer == nullptr)) {
        return false;
    }
    // The frame that recorded the copy may still be recording (frame
    // pipelining: the render thread records it while the main thread
    // prepares the next frame); collect once it has been submitted.
    if (!m_device_impl.is_frame_ended(m_capture_frame_index)) {
        return false;
    }

    // Reject a stale capture whose collector went away: the caller re-arms
    // and gets a current frame instead. Reached from the main thread only
    // (Device::capture_last_frame, the MCP capture_screenshot in M2), so the
    // role-keyed device frame index is the frame the main thread prepares,
    // one past the frame that recorded the capture in the normal
    // arm -> render -> collect cycle.
    const uint64_t age = m_device_impl.get_frame_index() - m_capture_frame_index;
    // The capture rides on the frame's presenting command buffer, committed
    // since its frame has ended: wait until the GPU has completed it
    // (diagnostic path; one frame of latency at most when presentation is
    // progressing). A stale capture is waited for too, before a later
    // capture reuses the buffer.
    {
        std::unique_lock<std::mutex> done_lock{m_capture_done_mutex};
        m_capture_done_cv.wait(done_lock, [this]() { return m_capture_done; });
    }
    m_capture_recorded = false;
    if (age > 2) {
        return false;
    }

    convert_capture_buffer(out_rgba8);
    out_width  = m_capture_width;
    out_height = m_capture_height;
    return true;
}

} // namespace erhe::graphics
