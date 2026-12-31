#include "hydrogen/baked_commands.hpp"

namespace hg {

BakedCommands::BakedCommands(const Context& context, unsigned slots)
    : device_(context.device), entries_(slots) {
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = context.queueFamily;
    check(vkCreateCommandPool(device_, &pci, nullptr, &pool_), "vkCreateCommandPool");
    for (Entry& e : entries_) {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = pool_;
        ai.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
        ai.commandBufferCount = 1;
        const VkResult result = vkAllocateCommandBuffers(device_, &ai, &e.cmd);
        if (result != VK_SUCCESS) {
            vkDestroyCommandPool(device_, pool_, nullptr);
            check(result, "vkAllocateCommandBuffers");
        }
    }
}

BakedCommands::~BakedCommands() { vkDestroyCommandPool(device_, pool_, nullptr); }

VkCommandBuffer BakedCommands::get(unsigned slot, std::uint64_t key,
                                   const VkCommandBufferInheritanceInfo& inheritance,
                                   const std::function<void(VkCommandBuffer)>& record) {
    Entry& e = entries_.at(slot);
    if (e.valid && e.key == key) return e.cmd;
    e.valid = false;
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
    begin.pInheritanceInfo = &inheritance;
    check(vkBeginCommandBuffer(e.cmd, &begin), "vkBeginCommandBuffer");  // also resets
    record(e.cmd);
    check(vkEndCommandBuffer(e.cmd), "vkEndCommandBuffer");
    e.key = key;
    e.valid = true;
    ++bakes_;
    return e.cmd;
}

} // namespace hg
