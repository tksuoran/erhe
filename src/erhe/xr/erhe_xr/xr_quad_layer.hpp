#pragma once

#include "erhe_xr/xr_swapchain_image.hpp"

#include <openxr/openxr.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>

namespace erhe::graphics { class Texture; }

namespace erhe::xr {

class Xr_session;

// A single OpenXR quad composition layer (XrCompositionLayerQuad) backed by its
// own color swapchain. The editor renders 2D UI content (e.g. Hud / Hotbar)
// directly into the acquired swapchain image each frame and the runtime then
// composites the quad at native resolution.
//
// Created via Xr_session::create_quad_layer(); the instance registers itself
// with the owning session so Xr_session::end_frame() can enumerate and submit
// every visible, rendered quad layer after the projection layer.
//
// Per-frame usage (caller side):
//   erhe::graphics::Texture* texture = quad_layer->acquire(); // xrAcquireSwapchainImage only
//   ... record rendering into texture ...
//   quad_layer->release();                                    // mark rendered
// build_layer() then succeeds for this frame.
//
// Waiting and releasing the swapchain image are driven by the owning
// Xr_session, not by the caller: xrWaitSwapchainImage is deferred to the
// last possible moment -- render_frame() / render_frame_multiview() call
// wait_image() on every registered layer immediately before each command
// buffer submit, so the CPU-blocking wait overlaps with recording -- and
// xrReleaseSwapchainImage runs in end_frame(), after every submit that
// writes the image has landed (XR_KHR_vulkan_enable2 requires submit
// before release). Recording only references the texture; the GPU writes
// it only once the command buffer is submitted, which is after the wait.
class Quad_layer
{
public:
    Quad_layer(
        Xr_session&  session,
        Swapchain&&  swapchain,
        uint32_t     width,
        uint32_t     height
    );
    ~Quad_layer() noexcept;
    Quad_layer    (const Quad_layer&) = delete;
    void operator=(const Quad_layer&) = delete;
    Quad_layer    (Quad_layer&&)      = delete;
    void operator=(Quad_layer&&)      = delete;

    [[nodiscard]] auto is_valid () const -> bool;
    [[nodiscard]] auto get_width () const -> uint32_t;
    [[nodiscard]] auto get_height() const -> uint32_t;

    // Acquire the next swapchain image (no wait) and return the erhe texture
    // to record rendering into (nullptr if not visible / invalid / acquire
    // failed). The image is held until Xr_session releases it in end_frame().
    [[nodiscard]] auto acquire() -> erhe::graphics::Texture*;
    // Mark the layer rendered for this frame: the caller has finished
    // recording into the acquired texture. Does not wait or release.
    void release();

    // Called by Xr_session immediately before each command buffer submit:
    // xrWaitSwapchainImage on the acquired image, once per acquire. Returns
    // false when the wait fails; true when it succeeds or there is nothing
    // to wait for.
    [[nodiscard]] auto wait_image() -> bool;
    // Called by Xr_session in end_frame() (after every submit): waits if the
    // image has not been waited yet (the spec requires wait before release),
    // then xrReleaseSwapchainImage. No-op when no image is acquired.
    void release_image();

    void set_visible       (bool visible);
    void set_pose          (const XrPosef& pose_in_stage);
    void set_pose_in_view  (const XrPosef& pose_in_view);
    void set_size          (const XrExtent2Df& size_meters);
    void set_eye_visibility(XrEyeVisibility eye_visibility);
    // When double-sided, Xr_session::end_frame() submits a second, back-facing
    // quad (see build_back_layer()) so the layer is visible from behind too.
    void set_double_sided  (bool double_sided);
    // When depth-tested, Xr_session::end_frame() chains an
    // XrCompositionLayerDepthTestFB so the projection layer's depth can occlude
    // this quad. Requires runtime support and a submitted projection depth.
    void set_depth_tested  (bool depth_tested);
    // Quad layers are submitted in ascending order, so a higher value composites later (on top).
    // Depth-tested layers of the same order are submitted far to near.
    void set_composition_order(int order);

    [[nodiscard]] auto is_visible        () const -> bool;
    [[nodiscard]] auto is_double_sided   () const -> bool;
    [[nodiscard]] auto is_depth_tested   () const -> bool;
    [[nodiscard]] auto is_head_locked    () const -> bool;
    [[nodiscard]] auto get_composition_order() const -> int;

    // The pose in the stage, for a head-locked layer from the head's pose there.
    [[nodiscard]] auto get_pose_in_stage(const XrPosef& head_in_stage) const -> XrPosef;
    [[nodiscard]] auto get_size         () const -> const XrExtent2Df&;

    // Fill a caller-owned XrCompositionLayerQuad for submission in
    // Xr_session::end_frame(). Returns false (leaving out untouched) when the
    // layer is not submittable this frame (invalid, hidden, or not rendered).
    [[nodiscard]] auto build_layer(XrSpace space, XrCompositionLayerQuad& out) const -> bool;

    // Like build_layer(), but for the back face of a double-sided quad: the pose
    // is rotated 180 degrees about the quad's local up (Y) axis so the quad
    // faces the opposite direction, reusing the same swapchain image. Because a
    // rigid pose cannot reflect, this rotation also swaps left/right in world
    // space: the back face stays readable, but its pixels are not at the same
    // world positions as the front, so this is not a true two-sided surface. A
    // true two-sided surface -- same pixels at the same world position, mirrored
    // when viewed from behind -- would need a horizontally-flipped image copy,
    // which is not done here. Returns false when not submittable this frame.
    [[nodiscard]] auto build_back_layer(XrSpace space, XrCompositionLayerQuad& out) const -> bool;

    // Clear the per-frame "rendered" flag. Xr_session::end_frame() calls this
    // for every registered layer once per frame (regardless of whether the
    // frame was rendered), so a deferred/non-rendered frame cannot submit a
    // stale image on a later frame.
    void reset_frame_state();

private:
    Xr_session&                    m_session;
    Swapchain                      m_swapchain;
    std::optional<Swapchain_image> m_acquired_image;
    // True once wait_image() has waited on m_acquired_image.
    bool                           m_image_waited        {false};
    uint32_t                       m_width               {0};
    uint32_t                       m_height              {0};
    bool                           m_visible             {false};
    bool                           m_rendered_this_frame {false};
    XrEyeVisibility                m_eye_visibility      {XR_EYE_VISIBILITY_BOTH};
    XrPosef                        m_pose                {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, -1.0f}};
    bool                           m_head_locked         {false};
    XrExtent2Df                    m_size                {1.0f, 1.0f};
    bool                           m_double_sided        {false};
    bool                           m_depth_tested        {false};
    int                            m_composition_order   {0};
};

// Whether quad a covers quad b for an eye. Quads that cross have one order as a whole.
[[nodiscard]] auto is_quad_in_front(
    const glm::vec3&   eye,
    const XrPosef&     a_pose,
    const XrExtent2Df& a_size,
    const XrPosef&     b_pose,
    const XrExtent2Df& b_size
) -> bool;

} // namespace erhe::xr
