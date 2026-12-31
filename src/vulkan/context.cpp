#include "hydrogen/context.hpp"

#include <cstdlib>
#include <cstring>
#include <vector>

namespace hg {
namespace {

bool contains(const std::vector<VkExtensionProperties>& list, const char* name) {
    for (const auto& e : list)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

} // namespace

void check(VkResult result, const char* what) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(what) + " failed, VkResult " + std::to_string(result));
}

Context::Context() {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Hydrogen";
    app.apiVersion = VK_API_VERSION_1_0;

    // Set HG_VALIDATION=1 to enable the Khronos validation layer if installed.
    std::vector<const char*> layers;
    if (std::getenv("HG_VALIDATION")) {
        std::uint32_t n = 0;
        vkEnumerateInstanceLayerProperties(&n, nullptr);
        std::vector<VkLayerProperties> available(n);
        vkEnumerateInstanceLayerProperties(&n, available.data());
        for (const auto& l : available)
            if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0)
                layers.push_back("VK_LAYER_KHRONOS_validation");
    }

    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    ici.ppEnabledLayerNames = layers.data();
    std::uint32_t extensionCount = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, nullptr);
    std::vector<VkExtensionProperties> instanceExtensions(extensionCount);
    vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, instanceExtensions.data());
    const bool properties2 = contains(instanceExtensions, "VK_KHR_get_physical_device_properties2");
    const char* properties2Name = "VK_KHR_get_physical_device_properties2";
    if (properties2) {
        ici.enabledExtensionCount = 1;
        ici.ppEnabledExtensionNames = &properties2Name;
    }
    const VkResult created = vkCreateInstance(&ici, nullptr, &instance);
    if (created == VK_ERROR_INCOMPATIBLE_DRIVER) throw NoDeviceError("no Vulkan driver found");
    check(created, "vkCreateInstance");

    std::uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance, &count, devices.data());

    int best = -1;
    for (VkPhysicalDevice candidate : devices) {
        std::uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &n, nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &n, families.data());
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(candidate, &p);
        const int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2
                        : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : 0;
        for (std::uint32_t i = 0; i < n; ++i) {
            if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && score > best) {
                best = score;
                physical = candidate;
                queueFamily = i;
                properties = p;
            }
        }
    }
    if (!physical) {
        vkDestroyInstance(instance, nullptr);
        throw NoDeviceError("no Vulkan device with a graphics queue");
    }

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    VkPhysicalDeviceFeatures supported{}, enabled{};
    vkGetPhysicalDeviceFeatures(physical, &supported);
    enabled.multiDrawIndirect = supported.multiDrawIndirect;
    enabled.drawIndirectFirstInstance = supported.drawIndirectFirstInstance;
    multiDrawIndirect = supported.multiDrawIndirect == VK_TRUE;
    dci.pEnabledFeatures = &enabled;

    std::uint32_t deviceExtensionCount = 0;
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &deviceExtensionCount, nullptr);
    std::vector<VkExtensionProperties> deviceExtensions(deviceExtensionCount);
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &deviceExtensionCount, deviceExtensions.data());

    const char* indexingNames[2]{"VK_KHR_maintenance3", "VK_EXT_descriptor_indexing"};
    VkPhysicalDeviceDescriptorIndexingFeaturesEXT indexing{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT};
    const auto getFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2KHR>(
        vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceFeatures2KHR"));
    if (!std::getenv("HG_DISABLE_BINDLESS") && properties2 && getFeatures2 &&
        contains(deviceExtensions, indexingNames[0]) && contains(deviceExtensions, indexingNames[1])) {
        VkPhysicalDeviceDescriptorIndexingFeaturesEXT available{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT};
        VkPhysicalDeviceFeatures2KHR features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2_KHR};
        features.pNext = &available;
        getFeatures2(physical, &features);
        if (available.descriptorBindingPartiallyBound &&
            available.descriptorBindingStorageBufferUpdateAfterBind) {
            indexing.descriptorBindingPartiallyBound = VK_TRUE;
            indexing.descriptorBindingStorageBufferUpdateAfterBind = VK_TRUE;
            indexing.shaderStorageBufferArrayNonUniformIndexing =
                available.shaderStorageBufferArrayNonUniformIndexing;
            dci.pNext = &indexing;
            dci.enabledExtensionCount = 2;
            dci.ppEnabledExtensionNames = indexingNames;
            descriptorIndexing = true;
        }
    }
    const VkResult result = vkCreateDevice(physical, &dci, nullptr, &device);
    if (result != VK_SUCCESS) {
        vkDestroyInstance(instance, nullptr);
        check(result, "vkCreateDevice");
    }
    vkGetDeviceQueue(device, queueFamily, 0, &queue);
}

Context::~Context() {
    vkDeviceWaitIdle(device);
    vkDestroyDevice(device, nullptr);
    vkDestroyInstance(instance, nullptr);
}

std::uint32_t Context::memoryType(std::uint32_t bits, VkMemoryPropertyFlags flags) const {
    VkPhysicalDeviceMemoryProperties m{};
    vkGetPhysicalDeviceMemoryProperties(physical, &m);
    for (std::uint32_t i = 0; i < m.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (m.memoryTypes[i].propertyFlags & flags) == flags) return i;
    throw std::runtime_error("no suitable memory type");
}

Buffer::Buffer(const Context& context, VkDeviceSize size, VkBufferUsageFlags usage)
    : device_(context.device) {
    try {
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size = size;
        ci.usage = usage;
        check(vkCreateBuffer(device_, &ci, nullptr, &handle), "vkCreateBuffer");
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(device_, handle, &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = context.memoryType(
            req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkAllocateMemory(device_, &ai, nullptr, &memory_), "vkAllocateMemory");
        check(vkBindBufferMemory(device_, handle, memory_, 0), "vkBindBufferMemory");
        check(vkMapMemory(device_, memory_, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");
    } catch (...) {
        destroy();
        throw;
    }
}

Buffer::~Buffer() { destroy(); }

void Buffer::destroy() {
    vkDestroyBuffer(device_, handle, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
}

} // namespace hg
