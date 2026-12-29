#include "hydrogen/recorder.hpp"

namespace hg {

Recorder::Recorder(const Context& context, unsigned workers, unsigned frameSlots)
    : device_(context.device), resources_(workers, std::vector<PerSlot>(frameSlots)), output_(workers) {
    try {
        for (auto& worker : resources_) {
            for (PerSlot& r : worker) {
                VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
                pci.queueFamilyIndex = context.queueFamily;
                check(vkCreateCommandPool(device_, &pci, nullptr, &r.pool), "vkCreateCommandPool");
                VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
                ai.commandPool = r.pool;
                ai.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
                ai.commandBufferCount = 1;
                check(vkAllocateCommandBuffers(device_, &ai, &r.cmd), "vkAllocateCommandBuffers");
            }
        }
        for (unsigned i = 0; i < workers; ++i) threads_.emplace_back([this, i] { work(i); });
    } catch (...) {
        shutdown();
        throw;
    }
}

Recorder::~Recorder() { shutdown(); }

void Recorder::shutdown() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    start_.notify_all();
    for (auto& t : threads_) t.join();
    for (auto& worker : resources_)
        for (PerSlot& r : worker) vkDestroyCommandPool(device_, r.pool, nullptr);
}

const std::vector<VkCommandBuffer>& Recorder::record(unsigned slot,
                                                     const VkCommandBufferInheritanceInfo& inheritance,
                                                     const Job& job) {
    std::unique_lock lock(mutex_);
    slot_ = slot;
    inheritance_ = &inheritance;
    job_ = &job;
    error_ = nullptr;
    remaining_ = workers();
    ++generation_;
    start_.notify_all();
    done_.wait(lock, [this] { return remaining_ == 0; });
    if (error_) std::rethrow_exception(error_);
    return output_;
}

void Recorder::work(unsigned index) {
    Arena arena(64 * 1024);
    std::uint64_t seen = 0;
    for (;;) {
        unsigned slot = 0;
        {
            std::unique_lock lock(mutex_);
            start_.wait(lock, [&] { return stop_ || generation_ != seen; });
            if (stop_) return;
            seen = generation_;
            slot = slot_;
        }
        std::exception_ptr error;
        try {
            const PerSlot& r = resources_[index][slot];
            arena.reset();
            check(vkResetCommandPool(device_, r.pool, 0), "vkResetCommandPool");
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT |
                          VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
            begin.pInheritanceInfo = inheritance_;
            check(vkBeginCommandBuffer(r.cmd, &begin), "vkBeginCommandBuffer");
            (*job_)(r.cmd, index, arena);
            check(vkEndCommandBuffer(r.cmd), "vkEndCommandBuffer");
            output_[index] = r.cmd;
        } catch (...) {
            error = std::current_exception();
        }
        std::lock_guard lock(mutex_);
        if (error) error_ = error;
        if (--remaining_ == 0) done_.notify_one();
    }
}

} // namespace hg
