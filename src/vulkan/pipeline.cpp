#include "hydrogen/pipeline.hpp"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

namespace hg {
namespace {

std::string cacheName(const VkPhysicalDeviceProperties& p) {
    char text[128];
    int n = std::snprintf(text, sizeof text, "pipeline-%08x-%08x-%08x-", p.vendorID, p.deviceID,
                          p.driverVersion);
    for (std::uint8_t byte : p.pipelineCacheUUID)
        n += std::snprintf(text + n, sizeof text - static_cast<std::size_t>(n), "%02x", byte);
    return std::string(text) + ".bin";
}

// Checks the standard 32-byte header before handing the blob to the driver.
bool headerMatches(const std::vector<char>& data, const VkPhysicalDeviceProperties& p) {
    if (data.size() < 16 + VK_UUID_SIZE) return false;
    std::uint32_t h[4];
    std::memcpy(h, data.data(), sizeof h);
    return h[0] >= 16 + VK_UUID_SIZE && h[1] == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
           h[2] == p.vendorID && h[3] == p.deviceID &&
           std::memcmp(data.data() + 16, p.pipelineCacheUUID, VK_UUID_SIZE) == 0;
}

VkShaderModule makeModule(VkDevice device, const std::vector<std::uint32_t>& code) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = code.size() * sizeof(std::uint32_t);
    ci.pCode = code.data();
    VkShaderModule module = VK_NULL_HANDLE;
    check(vkCreateShaderModule(device, &ci, nullptr, &module), "vkCreateShaderModule");
    return module;
}

} // namespace

PipelineCache::PipelineCache(const Context& context, const std::filesystem::path& directory)
    : device_(context.device), file_(directory / cacheName(context.properties)) {
    std::vector<char> data;
    if (std::ifstream in{file_, std::ios::binary})
        data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());

    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    if (headerMatches(data, context.properties)) {
        ci.initialDataSize = data.size();
        ci.pInitialData = data.data();
        loadedFromDisk = true;
    }
    check(vkCreatePipelineCache(device_, &ci, nullptr, &handle), "vkCreatePipelineCache");
}

PipelineCache::~PipelineCache() {
    save();
    vkDestroyPipelineCache(device_, handle, nullptr);
}

bool PipelineCache::save() const noexcept {
    try {
        std::size_t size = 0;
        if (vkGetPipelineCacheData(device_, handle, &size, nullptr) != VK_SUCCESS) return false;
        std::vector<char> data(size);
        if (vkGetPipelineCacheData(device_, handle, &size, data.data()) != VK_SUCCESS) return false;
        std::filesystem::create_directories(file_.parent_path());
        auto temporary = file_;
        temporary += ".tmp";
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            out.write(data.data(), static_cast<std::streamsize>(size));
            out.close();
            if (!out) return false;
        }
        std::filesystem::rename(temporary, file_);
        return true;
    } catch (...) {
        return false;
    }
}

PipelineManager::PipelineManager(const Context& context, const PipelineCache& cache,
                                 VkRenderPass renderPass, const ShaderPair& fallback)
    : device_(context.device), cache_(cache.handle), renderPass_(renderPass) {
    VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    check(vkCreatePipelineLayout(device_, &lci, nullptr, &layout_), "vkCreatePipelineLayout");
    try {
        fallback_.handle = build(fallback);
        current_.store(&fallback_);
        worker_ = std::thread([this] { work(); });
    } catch (...) {
        vkDestroyPipeline(device_, fallback_.handle, nullptr);
        vkDestroyPipelineLayout(device_, layout_, nullptr);
        throw;
    }
}

PipelineManager::~PipelineManager() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    worker_.join();
    destroy(pending_.exchange(nullptr));
    destroy(current_.exchange(nullptr));
    for (const Retired& r : retired_) destroy(r.pipeline);
    vkDestroyPipeline(device_, fallback_.handle, nullptr);
    vkDestroyPipelineLayout(device_, layout_, nullptr);
}

void PipelineManager::destroy(Pipeline* pipeline) const {
    if (!pipeline || pipeline == &fallback_) return;
    vkDestroyPipeline(device_, pipeline->handle, nullptr);
    delete pipeline;
}

void PipelineManager::request(ShaderPair shaders) {
    {
        std::lock_guard lock(mutex_);
        queue_.push_back(std::move(shaders));
    }
    wake_.notify_one();
}

void PipelineManager::waitIdle() {
    std::unique_lock lock(mutex_);
    idle_.wait(lock, [this] { return queue_.empty() && !busy_; });
}

void PipelineManager::work() {
    for (;;) {
        ShaderPair shaders;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            shaders = std::move(queue_.front());
            queue_.pop_front();
            busy_ = true;
        }
        try {
            auto* next = new Pipeline;
            try {
                next->handle = build(shaders);
            } catch (...) {
                delete next;
                throw;
            }
            // A pending pipeline that was never acquired is safe to destroy now.
            destroy(pending_.exchange(next, std::memory_order_acq_rel));
        } catch (const std::exception& e) {
            std::fprintf(stderr, "Hydrogen: pipeline build failed: %s\n", e.what());
            ++failed_;
        }
        {
            std::lock_guard lock(mutex_);
            busy_ = false;
        }
        idle_.notify_all();
    }
}

const Pipeline* PipelineManager::acquire(std::uint64_t frame) {
    if (Pipeline* next = pending_.exchange(nullptr, std::memory_order_acq_rel)) {
        Pipeline* old = current_.exchange(next, std::memory_order_acq_rel);
        if (old != &fallback_) retired_.push_back({old, frame - 1});
        ++generation_;
    }
    return current_.load(std::memory_order_acquire);
}

void PipelineManager::collect(std::uint64_t completedFrame) {
    std::erase_if(retired_, [&](const Retired& r) {
        if (r.lastFrame > completedFrame) return false;
        destroy(r.pipeline);
        return true;
    });
}

VkPipeline PipelineManager::build(const ShaderPair& shaders) const {
    VkShaderModule vs = makeModule(device_, shaders.vertex);
    VkShaderModule fs = VK_NULL_HANDLE;
    try {
        fs = makeModule(device_, shaders.fragment);
    } catch (...) {
        vkDestroyShaderModule(device_, vs, nullptr);
        throw;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    for (auto& s : stages) {
        s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        s.pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;

    const VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription attributes[2]{
        {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, color)}};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = 1;
    input.pVertexBindingDescriptions = &binding;
    input.vertexAttributeDescriptionCount = 2;
    input.pVertexAttributeDescriptions = attributes;

    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &attachment;
    const VkDynamicState dynamics[2]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamics;

    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &input;
    ci.pInputAssemblyState = &assembly;
    ci.pViewportState = &viewport;
    ci.pRasterizationState = &raster;
    ci.pMultisampleState = &multisample;
    ci.pColorBlendState = &blend;
    ci.pDynamicState = &dynamic;
    ci.layout = layout_;
    ci.renderPass = renderPass_;

    VkPipeline pipeline = VK_NULL_HANDLE;
    const VkResult result = vkCreateGraphicsPipelines(device_, cache_, 1, &ci, nullptr, &pipeline);
    vkDestroyShaderModule(device_, fs, nullptr);
    vkDestroyShaderModule(device_, vs, nullptr);
    check(result, "vkCreateGraphicsPipelines");
    return pipeline;
}

} // namespace hg
