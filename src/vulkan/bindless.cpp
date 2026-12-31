#include "hydrogen/bindless.hpp"

#include <algorithm>

namespace hg {

BindlessTable::BindlessTable(const Context& context, std::uint32_t capacity)
    : device_(context.device), bindless_(context.descriptorIndexing), capacity_(capacity),
      dummy_(context, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) {
    if (!bindless_) {
        const auto& limits = context.properties.limits;
        capacity_ = std::min({capacity_, limits.maxPerStageDescriptorStorageBuffers,
                              limits.maxDescriptorSetStorageBuffers, 64u});
    }
    if (capacity_ == 0) throw std::runtime_error("bindless table needs at least one slot");
    try {
        VkDescriptorSetLayoutBinding binding{};
        binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        binding.descriptorCount = capacity_;
        binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

        const VkDescriptorBindingFlagsEXT flags = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT_EXT |
                                                  VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT_EXT;
        VkDescriptorSetLayoutBindingFlagsCreateInfoEXT flagInfo{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO_EXT};
        flagInfo.bindingCount = 1;
        flagInfo.pBindingFlags = &flags;

        VkDescriptorSetLayoutCreateInfo lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        lci.bindingCount = 1;
        lci.pBindings = &binding;
        if (bindless_) {
            lci.pNext = &flagInfo;
            lci.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT_EXT;
        }
        check(vkCreateDescriptorSetLayout(device_, &lci, nullptr, &layout_), "vkCreateDescriptorSetLayout");

        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, capacity_};
        VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pci.maxSets = 1;
        pci.poolSizeCount = 1;
        pci.pPoolSizes = &size;
        if (bindless_) pci.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT_EXT;
        check(vkCreateDescriptorPool(device_, &pci, nullptr, &pool_), "vkCreateDescriptorPool");

        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = pool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &layout_;
        check(vkAllocateDescriptorSets(device_, &ai, &set_), "vkAllocateDescriptorSets");

        used_.assign(capacity_, false);
        for (std::uint32_t i = capacity_; i-- > 0;) {
            free_.push_back(i);
            if (!bindless_) write(i, dummy_.handle);
        }
    } catch (...) {
        destroy();
        throw;
    }
}

BindlessTable::~BindlessTable() { destroy(); }

void BindlessTable::destroy() {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
}

void BindlessTable::write(std::uint32_t index, VkBuffer buffer) {
    const VkDescriptorBufferInfo info{buffer, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set_;
    w.dstArrayElement = index;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.pBufferInfo = &info;
    vkUpdateDescriptorSets(device_, 1, &w, 0, nullptr);
}

std::uint32_t BindlessTable::add(VkBuffer buffer) {
    if (free_.empty()) throw std::runtime_error("bindless table is full");
    const std::uint32_t index = free_.back();
    write(index, buffer);
    free_.pop_back();
    used_[index] = true;
    return index;
}

void BindlessTable::remove(std::uint32_t index) {
    if (index >= capacity_ || !used_[index]) throw std::runtime_error("bindless index is not in use");
    if (!bindless_) write(index, dummy_.handle);
    used_[index] = false;
    free_.push_back(index);
}

} // namespace hg
