// Reports what the GPU supports through Vulkan and which path Hydrogen can use.
#include "hydrogen/context.hpp"

#include <cstdio>
#include <cstring>
#include <vector>

int main() {
    try {
        hg::Context context;
        const auto& p = context.properties;
        std::uint32_t count = 0;
        hg::check(vkEnumerateDeviceExtensionProperties(context.physical, nullptr, &count, nullptr),
                  "vkEnumerateDeviceExtensionProperties");
        std::vector<VkExtensionProperties> extensions(count);
        hg::check(vkEnumerateDeviceExtensionProperties(context.physical, nullptr, &count, extensions.data()),
                  "vkEnumerateDeviceExtensionProperties");
        const auto has = [&](const char* name) {
            for (const auto& e : extensions)
                if (std::strcmp(e.extensionName, name) == 0) return "yes";
            return "no";
        };
        const bool software = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;

        std::printf("GPU: %s%s\n", p.deviceName, software ? " (CPU software renderer)" : "");
        std::printf("Vulkan: %u.%u\n", VK_VERSION_MAJOR(p.apiVersion), VK_VERSION_MINOR(p.apiVersion));
        std::printf("multiDrawIndirect: %s\n", context.multiDrawIndirect ? "yes" : "no");
        std::printf("descriptor indexing: %s\n", context.descriptorIndexing ? "yes" : "no");
        std::printf("mesh shader (VK_EXT_mesh_shader): %s\n", has("VK_EXT_mesh_shader"));
        std::printf("shader object: %s\n", has("VK_EXT_shader_object"));
        std::printf("descriptor buffer: %s\n", has("VK_EXT_descriptor_buffer"));
        std::printf("device generated commands: %s\n", has("VK_EXT_device_generated_commands"));
        std::printf("driver bypass: not supported by Hydrogen\n");
        std::printf("Hydrogen engine path: %s\n",
                    software ? "Vulkan on CPU (testing only)" : "Vulkan with baked command buffers");
        return 0;
    } catch (const hg::NoDeviceError& e) {
        std::printf("Vulkan: not available (%s)\nUse the OpenGL renderer.\n", e.what());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
