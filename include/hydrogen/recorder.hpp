#pragma once
#include "hydrogen/arena.hpp"
#include "hydrogen/context.hpp"

#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace hg {

// Records secondary command buffers in parallel.
// Each worker owns one Arena and one VkCommandPool per frame slot.
class Recorder {
public:
    using Job = std::function<void(VkCommandBuffer, unsigned worker, Arena&)>;

    Recorder(const Context& context, unsigned workers, unsigned frameSlots);
    ~Recorder(); // the GPU must be idle
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    // The caller must already have waited for this frame slot's fence.
    const std::vector<VkCommandBuffer>& record(unsigned slot,
                                               const VkCommandBufferInheritanceInfo& inheritance,
                                               const Job& job);
    [[nodiscard]] unsigned workers() const { return static_cast<unsigned>(threads_.size()); }

private:
    struct PerSlot { VkCommandPool pool = VK_NULL_HANDLE; VkCommandBuffer cmd = VK_NULL_HANDLE; };

    void work(unsigned index);
    void shutdown();

    VkDevice device_;
    std::vector<std::vector<PerSlot>> resources_; // [worker][slot]
    std::vector<VkCommandBuffer> output_;
    std::vector<std::thread> threads_;

    std::mutex mutex_;
    std::condition_variable start_, done_;
    std::uint64_t generation_ = 0;
    unsigned remaining_ = 0;
    bool stop_ = false;
    unsigned slot_ = 0;
    const VkCommandBufferInheritanceInfo* inheritance_ = nullptr;
    const Job* job_ = nullptr;
    std::exception_ptr error_;
};

} // namespace hg
