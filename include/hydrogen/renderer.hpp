#pragma once
#include "hydrogen/baked_commands.hpp"
#include "hydrogen/pipeline.hpp"
#include "hydrogen/recorder.hpp"
#include "hydrogen/ring_buffer.hpp"

#include <array>
#include <memory>

namespace hg {

// Offscreen renderer: draws triangles into an image and reads it back.
// It has no window or swapchain.
class Renderer {
public:
    static constexpr unsigned Size = 256;
    static constexpr unsigned Slots = 2;

    Renderer(const std::filesystem::path& cacheDirectory, const ShaderPair& fallback);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void setShaders(ShaderPair shaders) { pipelines_->request(std::move(shaders)); }
    void waitForPipelines() { pipelines_->waitIdle(); }
    void drawFrame();
    // Waits for the last frame and returns Size*Size RGBA8 pixels.
    const std::uint8_t* pixels();
    [[nodiscard]] bool usingFallback() const { return pipelines_->usingFallback(); }
    // HG_DISABLE_BAKING=1 records every frame on the worker threads instead.
    [[nodiscard]] bool baking() const { return baking_; }
    [[nodiscard]] std::uint64_t bakeCount() const { return baked_->bakeCount(); }
    [[nodiscard]] bool cacheLoaded() const { return cache_->loadedFromDisk; }

private:
    struct Frame {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        std::unique_ptr<Buffer> readback;
        std::uint64_t number = 0;
    };

    void createRenderPass();
    void createFrame(Frame& frame);
    void destroy();

    Context context_;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    std::array<Frame, Slots> frames_;
    std::unique_ptr<RingBuffer> ring_;
    std::unique_ptr<PipelineCache> cache_;
    std::unique_ptr<PipelineManager> pipelines_;
    std::unique_ptr<Recorder> recorder_;
    std::unique_ptr<BakedCommands> baked_;
    bool baking_ = true;
    std::uint64_t frameNumber_ = 0;
};

} // namespace hg
