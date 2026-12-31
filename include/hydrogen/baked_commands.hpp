#pragma once
#include "hydrogen/context.hpp"

#include <functional>
#include <vector>

namespace hg {

// Records a secondary command buffer once per frame slot and replays it until
// the key changes. The key must change whenever anything recorded changes
// (pipeline, buffer offsets, draw count). Buffer contents may change freely.
class BakedCommands {
public:
    BakedCommands(const Context& context, unsigned slots);
    ~BakedCommands(); // the GPU must be idle
    BakedCommands(const BakedCommands&) = delete;
    BakedCommands& operator=(const BakedCommands&) = delete;

    // The caller must already have waited for this slot's fence.
    VkCommandBuffer get(unsigned slot, std::uint64_t key,
                        const VkCommandBufferInheritanceInfo& inheritance,
                        const std::function<void(VkCommandBuffer)>& record);
    [[nodiscard]] std::uint64_t bakeCount() const { return bakes_; }

private:
    struct Entry { VkCommandBuffer cmd = VK_NULL_HANDLE; std::uint64_t key = 0; bool valid = false; };

    VkDevice device_;
    VkCommandPool pool_ = VK_NULL_HANDLE;
    std::vector<Entry> entries_;
    std::uint64_t bakes_ = 0;
};

} // namespace hg
