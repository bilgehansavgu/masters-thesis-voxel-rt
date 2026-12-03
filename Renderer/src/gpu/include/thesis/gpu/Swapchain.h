#pragma once

// Side: GPU

#include <VkBootstrap.h>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

namespace thesis::gpu {

class Context;

// The window's chain of presentable images. Images are written by blits and ImGui only.
class Swapchain {
public:
    // `vsync`: presentation waits for the display (FIFO), so frames come at its refresh rate. Off:
    // frames come as fast as the GPU makes them (MAILBOX, else IMMEDIATE, else FIFO if the driver
    // offers neither; presentMode() says which).
    Swapchain(const Context& context, VkExtent2D desiredExtent, bool vsync = true);
    ~Swapchain();
    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    // Call after the device is idle, e.g. when the window was resized or vsync changes.
    void recreate(VkExtent2D desiredExtent, bool vsync);

    [[nodiscard]] VkPresentModeKHR presentMode() const { return swapchain_.present_mode; }
    // True if presentation waits for the display (FIFO), whatever was asked for.
    [[nodiscard]] bool waitsForVsync() const { return presentMode() == VK_PRESENT_MODE_FIFO_KHR; }

    [[nodiscard]] VkSwapchainKHR handle() const { return swapchain_.swapchain; }
    [[nodiscard]] VkFormat format() const { return swapchain_.image_format; }
    [[nodiscard]] VkExtent2D extent() const { return swapchain_.extent; }
    [[nodiscard]] std::uint32_t imageCount() const { return static_cast<std::uint32_t>(images_.size()); }
    [[nodiscard]] VkImage image(std::uint32_t index) const { return images_.at(index); }
    [[nodiscard]] VkImageView view(std::uint32_t index) const { return views_.at(index); }

private:
    void build(VkExtent2D desiredExtent, bool vsync);

    const Context& context_;
    vkb::Swapchain swapchain_{};
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
};

} // namespace thesis::gpu
