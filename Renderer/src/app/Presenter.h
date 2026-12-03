#pragma once

// Side: GPU

#include "Letterbox.h"

#include "thesis/gpu/Swapchain.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace thesis::gpu {
class Context;
class StorageImage;
} // namespace thesis::gpu

namespace thesis::app {

class Window;

// Gets frames onto the window: the swapchain, the per-frame command buffer and the
// synchronisation objects, with one frame in flight. Per frame:
//
//   waitForPreviousFrame()  then the caller may read the previous frame's GPU timings
//   beginFrame()            acquires a window image, returns a command buffer to record into
//   present(image, overlay) copies `image` into the window, records the overlay, submits, presents
class Presenter {
public:
    using Overlay = std::function<void(VkCommandBuffer, VkImageView, VkExtent2D)>;

    // `vsync`: see gpu::Swapchain.
    Presenter(const gpu::Context& context, Window& window, bool vsync = true);
    ~Presenter();
    Presenter(const Presenter&) = delete;
    Presenter& operator=(const Presenter&) = delete;

    // Blocks until the GPU has finished the previous frame. Returns true if there was one.
    bool waitForPreviousFrame();

    // Acquires a window image and starts recording. Returns nothing if the window had to be
    // rebuilt first (resize) or has no area yet (minimised); the caller then skips this frame.
    [[nodiscard]] std::optional<VkCommandBuffer> beginFrame();

    // A second image of the same size, shown right of a vertical line (the A/B comparison).
    struct Split {
        gpu::StorageImage& right;
        float at = 0.5f; // where the line is: 0 left edge, 1 right edge of the picture
    };

    // Copies `image` into `area` of the window (keeping its aspect ratio; an empty area is the whole
    // window), lets `overlay` draw on top, then submits and presents. With `split`, the part right
    // of the line comes from split->right. Returns true if the window was rebuilt afterwards.
    bool present(gpu::StorageImage& image, PixelRect area, const Overlay& overlay,
                 const std::optional<Split>& split = std::nullopt);

    [[nodiscard]] VkFormat format() const { return swapchain_.format(); }
    [[nodiscard]] std::uint32_t imageCount() const { return swapchain_.imageCount(); }

    // Rebuilds the swapchain with vsync on or off. Call between frames; the caller then tells the
    // GUI that the swapchain was rebuilt.
    void setVsync(bool vsync);
    // True if presentation waits for the display: what the swapchain got, not what was asked for.
    [[nodiscard]] bool waitsForVsync() const { return swapchain_.waitsForVsync(); }
    [[nodiscard]] bool vsyncWanted() const { return vsync_; }

private:
    void rebuild();
    void createRenderFinishedSemaphores();
    void destroyRenderFinishedSemaphores();

    const gpu::Context& context_;
    Window& window_;
    bool vsync_ = true; // declared before swapchain_, which is built with it
    gpu::Swapchain swapchain_;

    VkCommandPool pool_ = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
    VkFence frameDone_ = VK_NULL_HANDLE;
    VkSemaphore imageAvailable_ = VK_NULL_HANDLE;
    // One per swapchain image: a semaphore may only be reused once the presentation that
    // waited on it is done, which is only known per image.
    std::vector<VkSemaphore> renderFinished_;

    std::uint32_t imageIndex_ = 0;
    bool frameInFlight_ = false;
    bool rebuildPending_ = false; // a rebuild put off while the window had no area
};

} // namespace thesis::app
