#pragma once
#include "hydrogen/context.hpp"

namespace hg {

// Persistently mapped, host-coherent buffer split into one region per frame slot.
// Call begin() only after that slot's fence has signalled.
class RingBuffer {
public:
    struct Slice { void* data; VkDeviceSize offset; };

    RingBuffer(const Context& context, VkDeviceSize bytesPerSlot, unsigned slots, VkBufferUsageFlags usage)
        : perSlot_(bytesPerSlot), slots_(slots), buffer_(context, bytesPerSlot * slots, usage) {}

    void begin(unsigned slot) {
        base_ = perSlot_ * (slot % slots_);
        used_ = 0;
    }

    // alignment must be a power of two. Not thread safe.
    Slice allocate(VkDeviceSize size, VkDeviceSize alignment = 16) {
        const VkDeviceSize start = (base_ + used_ + alignment - 1) & ~(alignment - 1);
        if (size > perSlot_ || start + size > base_ + perSlot_)
            throw std::runtime_error("ring buffer slot is full");
        used_ = start + size - base_;
        return {static_cast<char*>(buffer_.mapped) + start, start};
    }

    [[nodiscard]] VkBuffer handle() const { return buffer_.handle; }

private:
    VkDeviceSize perSlot_;
    unsigned slots_;
    Buffer buffer_;
    VkDeviceSize base_ = 0;
    VkDeviceSize used_ = 0;
};

} // namespace hg
