#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace hg {

struct NoDeviceError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void check(VkResult result, const char* what);

// Instance, device and one graphics queue. Submit from one thread only.
class Context {
public:
    Context();
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t queueFamily = 0;
    VkPhysicalDeviceProperties properties{};
    bool multiDrawIndirect = false;
    bool descriptorIndexing = false;  // HG_DISABLE_BINDLESS=1 forces false

    [[nodiscard]] std::uint32_t memoryType(std::uint32_t bits, VkMemoryPropertyFlags flags) const;
};

// Buffer with its own host-visible, coherent, persistently mapped memory.
class Buffer {
public:
    Buffer(const Context& context, VkDeviceSize size, VkBufferUsageFlags usage);
    ~Buffer();
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    VkBuffer handle = VK_NULL_HANDLE;
    void* mapped = nullptr;

private:
    void destroy();
    VkDevice device_;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
};

} // namespace hg
