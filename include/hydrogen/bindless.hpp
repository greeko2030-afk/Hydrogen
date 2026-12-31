#pragma once
#include "hydrogen/context.hpp"

#include <vector>

namespace hg {

// One global descriptor set holding an array of storage buffers (set 0, binding 0).
// With VK_EXT_descriptor_indexing, unused slots stay empty and slots can be written
// after the set is bound. Without it (fallback), the array is smaller, every slot
// points at a dummy buffer until used, and add/remove need the GPU to be idle.
class BindlessTable {
public:
    explicit BindlessTable(const Context& context, std::uint32_t capacity = 1024);
    ~BindlessTable();
    BindlessTable(const BindlessTable&) = delete;
    BindlessTable& operator=(const BindlessTable&) = delete;

    std::uint32_t add(VkBuffer buffer);
    // Only after the GPU has finished with this index.
    void remove(std::uint32_t index);

    [[nodiscard]] std::uint32_t capacity() const { return capacity_; }
    [[nodiscard]] bool bindless() const { return bindless_; }
    [[nodiscard]] VkDescriptorSetLayout layout() const { return layout_; }
    [[nodiscard]] VkDescriptorSet set() const { return set_; }

private:
    void write(std::uint32_t index, VkBuffer buffer);
    void destroy();

    VkDevice device_;
    bool bindless_;
    std::uint32_t capacity_;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    Buffer dummy_;
    std::vector<std::uint32_t> free_;
    std::vector<bool> used_;
};

} // namespace hg
