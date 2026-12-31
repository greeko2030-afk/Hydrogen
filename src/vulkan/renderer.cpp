#include "hydrogen/renderer.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace hg {
namespace {
constexpr VkFormat Format = VK_FORMAT_R8G8B8A8_UNORM;
constexpr std::uint32_t DrawCount = 2;
constexpr VkDeviceSize RingBytesPerFrame = 4096;
}

Renderer::Renderer(const std::filesystem::path& cacheDirectory, const ShaderPair& fallback) {
    try {
        createRenderPass();
        for (Frame& f : frames_) createFrame(f);

        ring_ = std::make_unique<RingBuffer>(context_, RingBytesPerFrame, Slots,
                                             VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                                                 VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                                 VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);

        cache_ = std::make_unique<PipelineCache>(context_, cacheDirectory);
        pipelines_ = std::make_unique<PipelineManager>(context_, *cache_, renderPass_, fallback);
        const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
        recorder_ = std::make_unique<Recorder>(context_, cores, Slots);
        baked_ = std::make_unique<BakedCommands>(context_, Slots);
        baking_ = !std::getenv("HG_DISABLE_BAKING");
    } catch (...) {
        destroy();
        throw;
    }
}

Renderer::~Renderer() { destroy(); }

void Renderer::destroy() {
    const VkDevice device = context_.device;
    vkDeviceWaitIdle(device);
    baked_.reset();
    recorder_.reset();
    pipelines_.reset();
    cache_.reset();
    ring_.reset();
    for (Frame& f : frames_) {
        vkDestroyFence(device, f.fence, nullptr);
        vkDestroyCommandPool(device, f.pool, nullptr);
        vkDestroyFramebuffer(device, f.framebuffer, nullptr);
        vkDestroyImageView(device, f.view, nullptr);
        vkDestroyImage(device, f.image, nullptr);
        vkFreeMemory(device, f.memory, nullptr);
        f.readback.reset();
    }
    vkDestroyRenderPass(device, renderPass_, nullptr);
}

void Renderer::createRenderPass() {
    VkAttachmentDescription color{};
    color.format = Format;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    const VkAttachmentReference reference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &reference;

    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    deps[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = 1;
    ci.pAttachments = &color;
    ci.subpassCount = 1;
    ci.pSubpasses = &subpass;
    ci.dependencyCount = 2;
    ci.pDependencies = deps;
    check(vkCreateRenderPass(context_.device, &ci, nullptr, &renderPass_), "vkCreateRenderPass");
}

void Renderer::createFrame(Frame& f) {
    const VkDevice device = context_.device;
    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = Format;
    ici.extent = {Size, Size, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    check(vkCreateImage(device, &ici, nullptr, &f.image), "vkCreateImage");
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(device, f.image, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = context_.memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(vkAllocateMemory(device, &mai, nullptr, &f.memory), "vkAllocateMemory");
    check(vkBindImageMemory(device, f.image, f.memory, 0), "vkBindImageMemory");

    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = f.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = Format;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    check(vkCreateImageView(device, &vci, nullptr, &f.view), "vkCreateImageView");

    VkFramebufferCreateInfo fci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fci.renderPass = renderPass_;
    fci.attachmentCount = 1;
    fci.pAttachments = &f.view;
    fci.width = Size;
    fci.height = Size;
    fci.layers = 1;
    check(vkCreateFramebuffer(device, &fci, nullptr, &f.framebuffer), "vkCreateFramebuffer");

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.queueFamilyIndex = context_.queueFamily;
    check(vkCreateCommandPool(device, &pci, nullptr, &f.pool), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = f.pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(device, &cai, &f.cmd), "vkAllocateCommandBuffers");

    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    check(vkCreateFence(device, &fence, nullptr, &f.fence), "vkCreateFence");
    f.readback = std::make_unique<Buffer>(context_, Size * Size * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
}

void Renderer::drawFrame() {
    const std::uint64_t number = frameNumber_ + 1;
    const unsigned slot = static_cast<unsigned>(number % Slots);
    Frame& f = frames_[slot];
    check(vkWaitForFences(context_.device, 1, &f.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    pipelines_->collect(f.number);
    const Pipeline* pipeline = pipelines_->acquire(number);

    VkCommandBufferInheritanceInfo inheritance{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
    inheritance.renderPass = renderPass_;
    inheritance.framebuffer = f.framebuffer;

    // Geometry and draw commands go straight into mapped memory.
    ring_->begin(slot);
    const Vertex geometry[6]{{{0.0f, -0.6f}, {1.0f, 0.0f, 0.0f}},
                             {{0.6f, 0.6f}, {0.0f, 1.0f, 0.0f}},
                             {{-0.6f, 0.6f}, {0.0f, 0.0f, 1.0f}},
                             {{0.8f, -0.9f}, {1.0f, 0.0f, 0.0f}},
                             {{0.95f, -0.65f}, {0.0f, 1.0f, 0.0f}},
                             {{0.65f, -0.65f}, {0.0f, 0.0f, 1.0f}}};
    const std::uint16_t indices[6]{0, 1, 2, 0, 1, 2};
    const auto vertexSlice = ring_->allocate(sizeof geometry);
    const auto indexSlice = ring_->allocate(sizeof indices);
    const auto commandSlice = ring_->allocate(DrawCount * sizeof(VkDrawIndexedIndirectCommand));
    std::memcpy(vertexSlice.data, geometry, sizeof geometry);
    std::memcpy(indexSlice.data, indices, sizeof indices);
    auto* commands = static_cast<VkDrawIndexedIndirectCommand*>(commandSlice.data);

    const auto recordDraws = [&](VkCommandBuffer cmd) {
        const VkViewport viewport{0, 0, float(Size), float(Size), 0, 1};
        const VkRect2D scissor{{0, 0}, {Size, Size}};
        const VkBuffer buffer = ring_->handle();
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->handle);
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindVertexBuffers(cmd, 0, 1, &buffer, &vertexSlice.offset);
        vkCmdBindIndexBuffer(cmd, buffer, indexSlice.offset, VK_INDEX_TYPE_UINT16);
        constexpr std::uint32_t stride = sizeof(VkDrawIndexedIndirectCommand);
        if (context_.multiDrawIndirect && DrawCount <= context_.properties.limits.maxDrawIndirectCount) {
            vkCmdDrawIndexedIndirect(cmd, buffer, commandSlice.offset, DrawCount, stride);
        } else {
            for (std::uint32_t i = 0; i < DrawCount; ++i)
                vkCmdDrawIndexedIndirect(cmd, buffer, commandSlice.offset + i * stride, 1, stride);
        }
    };

    std::vector<VkCommandBuffer> secondaries;
    if (baking_) {
        // Offsets are the same every time for a slot, so only a pipeline swap invalidates.
        for (std::uint32_t i = 0; i < DrawCount; ++i)
            commands[i] = {3, 1, i * 3, static_cast<std::int32_t>(i * 3), 0};
        secondaries.push_back(baked_->get(slot, pipelines_->generation(), inheritance, recordDraws));
    } else {
        const unsigned workers = recorder_->workers();
        secondaries = recorder_->record(slot, inheritance,
            [&](VkCommandBuffer cmd, unsigned worker, Arena&) {
                for (std::uint32_t i = worker; i < DrawCount; i += workers)
                    commands[i] = {3, 1, i * 3, static_cast<std::int32_t>(i * 3), 0};
                if (worker == 0) recordDraws(cmd);
            });
    }

    check(vkResetCommandPool(context_.device, f.pool, 0), "vkResetCommandPool");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(f.cmd, &begin), "vkBeginCommandBuffer");

    VkClearValue clear{};
    clear.color.float32[2] = 0.2f;
    clear.color.float32[3] = 1.0f;
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = renderPass_;
    pass.framebuffer = f.framebuffer;
    pass.renderArea = {{0, 0}, {Size, Size}};
    pass.clearValueCount = 1;
    pass.pClearValues = &clear;
    vkCmdBeginRenderPass(f.cmd, &pass, VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
    vkCmdExecuteCommands(f.cmd, static_cast<std::uint32_t>(secondaries.size()), secondaries.data());
    vkCmdEndRenderPass(f.cmd);

    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {Size, Size, 1};
    vkCmdCopyImageToBuffer(f.cmd, f.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           f.readback->handle, 1, &copy);
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(f.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                         1, &barrier, 0, nullptr, 0, nullptr);
    check(vkEndCommandBuffer(f.cmd), "vkEndCommandBuffer");

    check(vkResetFences(context_.device, 1, &f.fence), "vkResetFences");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &f.cmd;
    check(vkQueueSubmit(context_.queue, 1, &submit, f.fence), "vkQueueSubmit");
    f.number = number;
    frameNumber_ = number;
}

const std::uint8_t* Renderer::pixels() {
    Frame& f = frames_[frameNumber_ % Slots];
    check(vkWaitForFences(context_.device, 1, &f.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    return static_cast<const std::uint8_t*>(f.readback->mapped);
}

} // namespace hg
