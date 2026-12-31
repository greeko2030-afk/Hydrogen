#pragma once
#include "hydrogen/context.hpp"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

namespace hg {

struct Vertex {
    float position[2]; // location 0
    float color[3];    // location 1
};

// VkPipelineCache stored on disk, one file per device and driver.
class PipelineCache {
public:
    PipelineCache(const Context& context, const std::filesystem::path& directory);
    ~PipelineCache(); // saves to disk
    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;

    bool save() const noexcept;
    VkPipelineCache handle = VK_NULL_HANDLE;
    bool loadedFromDisk = false;

private:
    VkDevice device_;
    std::filesystem::path file_;
};

struct ShaderPair {
    std::vector<std::uint32_t> vertex;
    std::vector<std::uint32_t> fragment;
};

struct Pipeline {
    VkPipeline handle = VK_NULL_HANDLE;
};

// The fallback pipeline is built immediately; others build on a worker thread.
// request() and waitIdle() may be called from any thread.
// acquire() and collect() belong to the render thread.
class PipelineManager {
public:
    PipelineManager(const Context& context, const PipelineCache& cache, VkRenderPass renderPass,
                    const ShaderPair& fallback);
    ~PipelineManager(); // the GPU must be idle
    PipelineManager(const PipelineManager&) = delete;
    PipelineManager& operator=(const PipelineManager&) = delete;

    void request(ShaderPair shaders);
    void waitIdle();

    // Call once at the start of frame `frame` (1, 2, 3, ...).
    const Pipeline* acquire(std::uint64_t frame);
    // Destroys replaced pipelines that no unfinished frame can use.
    void collect(std::uint64_t completedFrame);

    [[nodiscard]] VkPipelineLayout layout() const { return layout_; }
    // Changes on every swap. Render thread only.
    [[nodiscard]] std::uint64_t generation() const { return generation_; }
    [[nodiscard]] bool usingFallback() const { return current_.load() == &fallback_; }
    [[nodiscard]] std::size_t retiredCount() const { return retired_.size(); }
    [[nodiscard]] std::size_t failedCount() const { return failed_.load(); }

private:
    struct Retired { Pipeline* pipeline; std::uint64_t lastFrame; };

    VkPipeline build(const ShaderPair& shaders) const;
    void destroy(Pipeline* pipeline) const;
    void work();

    VkDevice device_;
    VkPipelineCache cache_;
    VkRenderPass renderPass_;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    Pipeline fallback_;
    std::atomic<Pipeline*> current_{nullptr};
    std::atomic<Pipeline*> pending_{nullptr};
    std::atomic<std::size_t> failed_{0};
    std::vector<Retired> retired_;
    std::uint64_t generation_ = 1;

    std::mutex mutex_;
    std::condition_variable wake_, idle_;
    std::deque<ShaderPair> queue_;
    bool busy_ = false;
    bool stop_ = false;
    std::thread worker_;
};

} // namespace hg
