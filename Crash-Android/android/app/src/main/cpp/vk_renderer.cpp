// Vulkan 1.1 renderer: instance, device, swap chain, resources and the frame loop. The replay of the GPU command list and the
// menu canvas are in vk_replay.cpp.
#include "vk_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "log.hpp"

namespace cb2vk {

namespace {
constexpr VkDeviceSize kStaging = 10u << 20;    // per frame: copy source for the VRAM, uploads and the software picture
constexpr VkDeviceSize kVertices = 16u << 20;   // per frame: vertices of the polygon pass and of the menu
constexpr uint64_t kTimeoutNs = 1000000000ull;  // a window Android is taking away may never hand an image back: wait at most a second

#define VK_OK(call, what)                                                                    \
    do {                                                                                     \
        const VkResult vkr_ = (call);                                                        \
        if (vkr_ != VK_SUCCESS) {                                                            \
            char msg_[160];                                                                  \
            std::snprintf(msg_, sizeof msg_, "Vulkan: %s failed (%d)", what, int(vkr_));     \
            err = msg_;                                                                      \
            CB2_LOGE("%s", msg_);                                                            \
            return false;                                                                    \
        }                                                                                    \
    } while (0)
}  // namespace

bool Renderer::State::operator!=(const State& o) const { return blend != o.blend || std::memcmp(area, o.area, sizeof area) != 0; }

Renderer::Renderer() {}
Renderer::~Renderer() { shutdown(); }

// ------------------------------------------------------------------------------------------------------------------------
// setup

bool Renderer::init(AAssetManager* a, int scale, bool wantVsync) {
    assets = a;
    hiScale = std::max(1, std::min(scale, 8));
    vsync = swapVsync = wantVsync;
    return createInstance();
}

bool Renderer::createInstance() {
    VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    ai.pApplicationName = "Crash Bandicoot 2";
    ai.applicationVersion = 1;
    ai.pEngineName = "cb2-native-port";
    ai.apiVersion = VK_API_VERSION_1_1;
    const char* extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &ai;
    ci.enabledExtensionCount = 2;
    ci.ppEnabledExtensionNames = extensions;
    const VkResult r = vkCreateInstance(&ci, nullptr, &instance);
    if (r == VK_ERROR_INCOMPATIBLE_DRIVER) { err = "This phone does not support Vulkan 1.1."; CB2_LOGE("%s", err.c_str()); return false; }
    VK_OK(r, "vkCreateInstance");
    return true;
}

bool Renderer::pickDevice() {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance, &n, nullptr);
    std::vector<VkPhysicalDevice> list(n);
    vkEnumeratePhysicalDevices(instance, &n, list.data());
    int bestScore = -1;
    for (VkPhysicalDevice pd : list) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(pd, &props);
        CB2_LOGI("Vulkan device: %s, API %u.%u.%u, driver %08x", props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion),
                 VK_API_VERSION_PATCH(props.apiVersion), props.driverVersion);
        if (props.apiVersion < VK_API_VERSION_1_1) continue;
        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qf.data());
        for (uint32_t i = 0; i < qn; ++i) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, surface, &present);
            if ((qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
                const int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
                if (score > bestScore) { bestScore = score; phys = pd; family = i; }
                break;
            }
        }
    }
    if (phys == VK_NULL_HANDLE) { err = "No Vulkan 1.1 graphics device was found on this phone."; CB2_LOGE("%s", err.c_str()); return false; }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(phys, &props);
    limits = props.limits;
    std::snprintf(deviceNameText, sizeof deviceNameText, "%s (Vulkan %u.%u)", props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion));
    vkGetPhysicalDeviceMemoryProperties(phys, &memProps);
    return true;
}

bool Renderer::createDevice() {
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = family;
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    const char* extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    di.enabledExtensionCount = 1;
    di.ppEnabledExtensionNames = extensions;   // no optional features: everything used is Vulkan 1.0/1.1 core
    VK_OK(vkCreateDevice(phys, &di, nullptr, &dev), "vkCreateDevice");
    vkGetDeviceQueue(dev, family, 0, &queue);
    return true;
}

uint32_t Renderer::findMemory(uint32_t typeBits, VkMemoryPropertyFlags flags) const {
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & flags) == flags) return i;
    return UINT32_MAX;
}

bool Renderer::makeBuffer(Buf& b, VkDeviceSize size, VkBufferUsageFlags usage) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_OK(vkCreateBuffer(dev, &bi, nullptr, &b.buffer), "vkCreateBuffer");
    VkMemoryRequirements mr;
    vkGetBufferMemoryRequirements(dev, b.buffer, &mr);
    const uint32_t type = findMemory(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (type == UINT32_MAX) { err = "Vulkan: no host-visible memory"; return false; }
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mi.allocationSize = mr.size;
    mi.memoryTypeIndex = type;
    VK_OK(vkAllocateMemory(dev, &mi, nullptr, &b.memory), "vkAllocateMemory (buffer)");
    VK_OK(vkBindBufferMemory(dev, b.buffer, b.memory, 0), "vkBindBufferMemory");
    VK_OK(vkMapMemory(dev, b.memory, 0, VK_WHOLE_SIZE, 0, &b.map), "vkMapMemory");
    b.size = size;
    return true;
}

void Renderer::freeBuffer(Buf& b) {
    if (b.map) vkUnmapMemory(dev, b.memory);
    if (b.buffer) vkDestroyBuffer(dev, b.buffer, nullptr);
    if (b.memory) vkFreeMemory(dev, b.memory, nullptr);
    b = Buf{};
}

bool Renderer::makeImage(Img& im, uint32_t w, uint32_t h, uint32_t mips, VkFormat format, VkImageUsageFlags usage) {
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = {w, h, 1};
    ii.mipLevels = mips;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_OK(vkCreateImage(dev, &ii, nullptr, &im.image), "vkCreateImage");
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(dev, im.image, &mr);
    uint32_t type = findMemory(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) type = findMemory(mr.memoryTypeBits, 0);
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mi.allocationSize = mr.size;
    mi.memoryTypeIndex = type;
    VK_OK(vkAllocateMemory(dev, &mi, nullptr, &im.memory), "vkAllocateMemory (image)");
    VK_OK(vkBindImageMemory(dev, im.image, im.memory, 0), "vkBindImageMemory");
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = im.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 1};
    VK_OK(vkCreateImageView(dev, &vi, nullptr, &im.view), "vkCreateImageView");
    im.w = w; im.h = h; im.mips = mips; im.format = format;
    return true;
}

void Renderer::freeImage(Img& im) {
    if (im.view) vkDestroyImageView(dev, im.view, nullptr);
    if (im.image) vkDestroyImage(dev, im.image, nullptr);
    if (im.memory) vkFreeMemory(dev, im.memory, nullptr);
    im = Img{};
}

VkSampler Renderer::makeSampler(VkFilter filter, VkSamplerMipmapMode mip, float maxLod) {
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = filter;
    si.mipmapMode = mip;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = maxLod;
    si.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    VkSampler s = VK_NULL_HANDLE;
    vkCreateSampler(dev, &si, nullptr, &s);
    return s;
}

void Renderer::barrier(VkCommandBuffer c, const Img& im, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
                       VkPipelineStageFlags dstStage, VkAccessFlags dstAccess) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, im.mips, 0, 1};
    vkCmdPipelineBarrier(c, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

VkCommandBuffer Renderer::beginOneShot() {
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = oneShotPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer c = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(dev, &ai, &c);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(c, &bi);
    return c;
}

void Renderer::endOneShot(VkCommandBuffer c) {
    vkEndCommandBuffer(c);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &c;
    vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(queue);
    vkFreeCommandBuffers(dev, oneShotPool, 1, &c);
}

void Renderer::setImageDescriptor(VkDescriptorSet set, uint32_t binding, VkImageView view, VkSampler sampler) {
    VkDescriptorImageInfo info{sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.dstBinding = binding;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &info;
    vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
}

VkShaderModule Renderer::loadShader(const char* name) {
    AAsset* asset = assets ? AAssetManager_open(assets, name, AASSET_MODE_BUFFER) : nullptr;
    if (!asset) { err = std::string("missing shader ") + name; CB2_LOGE("%s", err.c_str()); return VK_NULL_HANDLE; }
    const size_t size = size_t(AAsset_getLength(asset));
    std::vector<uint32_t> code((size + 3) / 4);
    std::memcpy(code.data(), AAsset_getBuffer(asset), size);
    AAsset_close(asset);
    VkShaderModuleCreateInfo si{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    si.codeSize = size;
    si.pCode = code.data();
    VkShaderModule m = VK_NULL_HANDLE;
    if (vkCreateShaderModule(dev, &si, nullptr, &m) != VK_SUCCESS) { err = std::string("cannot use shader ") + name; CB2_LOGE("%s", err.c_str()); return VK_NULL_HANDLE; }
    return m;
}

bool Renderer::createSharedResources() {
    // frames in flight
    for (Frame& f : frames) {
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pi.queueFamilyIndex = family;
        VK_OK(vkCreateCommandPool(dev, &pi, nullptr, &f.pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = f.pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VK_OK(vkAllocateCommandBuffers(dev, &ai, &f.cmd), "vkAllocateCommandBuffers");
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VK_OK(vkCreateFence(dev, &fi, nullptr, &f.fence), "vkCreateFence");
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_OK(vkCreateSemaphore(dev, &si, nullptr, &f.acquire), "vkCreateSemaphore");
        if (!makeBuffer(f.data, kStaging + kVertices, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)) return false;
    }
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = family;
    VK_OK(vkCreateCommandPool(dev, &pi, nullptr, &oneShotPool), "vkCreateCommandPool");

    // images
    const VkImageUsageFlags sampledCopy = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!makeImage(vramImg, 1024, 512, 1, VK_FORMAT_R16_UINT, sampledCopy)) return false;
    if (!makeImage(propImg, 1024, 256, 1, VK_FORMAT_R16_UINT, sampledCopy)) return false;
    if (!makeImage(uploadImg, 1024, 512, 1, VK_FORMAT_R8G8B8A8_UNORM, sampledCopy)) return false;
    if (!makeImage(softImg, 1024, 512, 1, VK_FORMAT_R8G8B8A8_UNORM, sampledCopy)) return false;
    if (hiScale > 1) {
        // the picture is 1024 x 512 times the scale: it has to fit the device's largest image
        while (hiScale > 1 && (1024u * uint32_t(hiScale) > limits.maxImageDimension2D || 1024u * 512u * uint32_t(hiScale) * uint32_t(hiScale) * 4u > (256u << 20))) --hiScale;
        if (hiScale > 1 && !makeImage(hires, 1024u * uint32_t(hiScale), 512u * uint32_t(hiScale), 1, VK_FORMAT_R8G8B8A8_UNORM,
                                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | sampledCopy)) {
            CB2_LOGW("the high-resolution image could not be created (%s): using the software picture", err.c_str());
            freeImage(hires);
            hiScale = 1;
            err.clear();
        }
    }

    // samplers
    samplerNearest = makeSampler(VK_FILTER_NEAREST, VK_SAMPLER_MIPMAP_MODE_NEAREST, 0.0f);
    samplerLinear = makeSampler(VK_FILTER_LINEAR, VK_SAMPLER_MIPMAP_MODE_NEAREST, 0.0f);
    samplerFont = makeSampler(VK_FILTER_LINEAR, VK_SAMPLER_MIPMAP_MODE_LINEAR, 16.0f);

    // descriptors
    VkDescriptorSetLayoutBinding two[2] = {};
    for (uint32_t i = 0; i < 2; ++i) {
        two[i].binding = i;
        two[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        two[i].descriptorCount = 1;
        two[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 2;
    li.pBindings = two;
    VK_OK(vkCreateDescriptorSetLayout(dev, &li, nullptr, &layoutMain), "vkCreateDescriptorSetLayout");
    li.bindingCount = 1;
    VK_OK(vkCreateDescriptorSetLayout(dev, &li, nullptr, &layoutSingle), "vkCreateDescriptorSetLayout");
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 8;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &ps;
    VK_OK(vkCreateDescriptorPool(dev, &dpi, nullptr, &descPool), "vkCreateDescriptorPool");
    auto allocSet = [&](VkDescriptorSetLayout layout, VkDescriptorSet& out) {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = descPool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &layout;
        return vkAllocateDescriptorSets(dev, &ai, &out) == VK_SUCCESS;
    };
    bool ok = allocSet(layoutMain, setMain) && allocSet(layoutSingle, setBlit) && allocSet(layoutSingle, setCanvas);
    for (int s = 0; s < 2; ++s) for (int f = 0; f < 2; ++f) ok = ok && allocSet(layoutSingle, setDisplay[s][f]);
    if (!ok) { err = "Vulkan: cannot allocate descriptor sets"; return false; }
    setImageDescriptor(setMain, 0, vramImg.view, samplerNearest);
    setImageDescriptor(setMain, 1, propImg.view, samplerNearest);
    setImageDescriptor(setBlit, 0, uploadImg.view, samplerNearest);
    for (int f = 0; f < 2; ++f) {
        VkSampler s = f ? samplerLinear : samplerNearest;
        setImageDescriptor(setDisplay[0][f], 0, softImg.view, s);
        setImageDescriptor(setDisplay[1][f], 0, hires.image ? hires.view : softImg.view, s);
    }
    // the canvas descriptor is written when the font exists (createFont)

    // pipeline layouts
    VkPushConstantRange pcMain{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
    VkPushConstantRange pcBlit{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32};
    VkPushConstantRange pcDisplay{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32};
    VkPushConstantRange pcCanvas{VK_SHADER_STAGE_VERTEX_BIT, 0, 8};
    auto makeLayout = [&](VkDescriptorSetLayout set, const VkPushConstantRange& range, VkPipelineLayout& out) {
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &set;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &range;
        return vkCreatePipelineLayout(dev, &pl, nullptr, &out) == VK_SUCCESS;
    };
    if (!(makeLayout(layoutMain, pcMain, plMain) && makeLayout(layoutSingle, pcBlit, plBlit) && makeLayout(layoutSingle, pcDisplay, plDisplay) &&
          makeLayout(layoutSingle, pcCanvas, plCanvas))) { err = "Vulkan: cannot create pipeline layouts"; return false; }

    // first layout transition + clear of every image (the VRAM and the pictures start black)
    VkCommandBuffer c = beginOneShot();
    for (Img* im : {&vramImg, &propImg, &uploadImg, &softImg, &hires}) {
        if (!im->image) continue;
        barrier(c, *im, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkClearColorValue black{};
        if (im->format == VK_FORMAT_R8G8B8A8_UNORM) { black.float32[3] = 1.0f; }
        VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(c, im->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
        barrier(c, *im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    endOneShot(c);

    // shader modules
    static const char* names[8] = {"shaders/hires.vert.spv", "shaders/hires.frag.spv", "shaders/blit.vert.spv", "shaders/blit.frag.spv",
                                   "shaders/display.vert.spv", "shaders/display.frag.spv", "shaders/canvas.vert.spv", "shaders/canvas.frag.spv"};
    for (int i = 0; i < 8; ++i) { modules[i] = loadShader(names[i]); if (!modules[i]) return false; }
    return createPipelines();
}

VkPipeline Renderer::makePipeline(VkRenderPass pass, VkPipelineLayout layout, VkShaderModule vs, VkShaderModule fs, const VkPipelineVertexInputStateCreateInfo& vi,
                                  VkPrimitiveTopology topology, const VkPipelineColorBlendAttachmentState& blend, bool blendConstants) {
    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vs; stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = fs; stages[1].pName = "main";
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = topology;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &blend;
    VkDynamicState dynamic[3] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = blendConstants ? 3 : 2;
    ds.pDynamicStates = dynamic;
    VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gi.stageCount = 2;
    gi.pStages = stages;
    gi.pVertexInputState = &vi;
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pColorBlendState = &cb;
    gi.pDynamicState = &ds;
    gi.layout = layout;
    gi.renderPass = pass;
    gi.subpass = 0;
    VkPipeline p = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gi, nullptr, &p) != VK_SUCCESS) CB2_LOGE("vkCreateGraphicsPipelines failed");
    return p;
}

bool Renderer::createRenderPasses(VkFormat format) {
    auto makePass = [&](VkFormat fmt, VkAttachmentLoadOp load, VkImageLayout initial, VkImageLayout final, bool toShader, VkRenderPass& out) {
        VkAttachmentDescription att{};
        att.format = fmt;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = load;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = initial;
        att.finalLayout = final;
        VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;
        VkSubpassDependency deps[2] = {};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
        // the picture that was sampled by the previous frame's display pass must be done with before it is drawn into again
        deps[0].srcStageMask = toShader ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].srcAccessMask = toShader ? VK_ACCESS_SHADER_READ_BIT : 0;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstStageMask = toShader ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        deps[1].dstAccessMask = toShader ? VK_ACCESS_SHADER_READ_BIT : 0;
        VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        ri.attachmentCount = 1;
        ri.pAttachments = &att;
        ri.subpassCount = 1;
        ri.pSubpasses = &sub;
        ri.dependencyCount = 2;
        ri.pDependencies = deps;
        return vkCreateRenderPass(dev, &ri, nullptr, &out) == VK_SUCCESS;
    };
    if (!hiresPass && hires.image) {
        if (!makePass(VK_FORMAT_R8G8B8A8_UNORM, VK_ATTACHMENT_LOAD_OP_LOAD, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, hiresPass)) {
            err = "Vulkan: cannot create the render pass of the picture"; return false;
        }
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = hiresPass;
        fi.attachmentCount = 1;
        fi.pAttachments = &hires.view;
        fi.width = hires.w;
        fi.height = hires.h;
        fi.layers = 1;
        VK_OK(vkCreateFramebuffer(dev, &fi, nullptr, &hiresFramebuffer), "vkCreateFramebuffer");
    }
    if (presentPass && presentPassFormat != format) {
        vkDeviceWaitIdle(dev);
        destroyPipelines();   // the screen pipelines belong to the old pass
        vkDestroyRenderPass(dev, presentPass, nullptr);
        presentPass = VK_NULL_HANDLE;
    }
    if (!presentPass) {
        // the swap-chain image: cleared, ends ready to present
        if (!makePass(format, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, false, presentPass)) {
            err = "Vulkan: cannot create the render pass of the screen"; return false;
        }
        presentPassFormat = format;
        return createPipelines();
    }
    return true;
}

void Renderer::destroyPipelines() {
    for (VkPipeline& p : mainPipelines) { if (p) vkDestroyPipeline(dev, p, nullptr); p = VK_NULL_HANDLE; }
    for (VkPipeline* p : {&blitPipeline, &displayPipeline, &canvasPipeline}) { if (*p) vkDestroyPipeline(dev, *p, nullptr); *p = VK_NULL_HANDLE; }
}

bool Renderer::createPipelines() {
    if (!modules[0]) return true;   // shader modules not loaded yet (called again once they are)
    auto blendState = [](bool enable, VkBlendFactor sc, VkBlendFactor dc, VkBlendOp op, VkBlendFactor sa, VkBlendFactor da) {
        VkPipelineColorBlendAttachmentState b{};
        b.blendEnable = enable ? VK_TRUE : VK_FALSE;
        b.srcColorBlendFactor = sc; b.dstColorBlendFactor = dc; b.colorBlendOp = op;
        b.srcAlphaBlendFactor = sa; b.dstAlphaBlendFactor = da; b.alphaBlendOp = op;
        b.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        return b;
    };
    const VkPipelineColorBlendAttachmentState opaque = blendState(false, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO);
    const VkPipelineColorBlendAttachmentState none{};
    (void)none;

    // the polygon pass (needs the picture's pass)
    if (hiresPass && !mainPipelines[0]) {
        VkVertexInputBindingDescription bind{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attrs[7] = {
            {0, 0, VK_FORMAT_R32G32_SFLOAT, uint32_t(offsetof(Vertex, x))},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, uint32_t(offsetof(Vertex, u))},
            {2, 0, VK_FORMAT_R32G32B32_SFLOAT, uint32_t(offsetof(Vertex, r))},
            {3, 0, VK_FORMAT_R32G32B32A32_SINT, uint32_t(offsetof(Vertex, a))},
            {4, 0, VK_FORMAT_R32G32B32A32_SINT, uint32_t(offsetof(Vertex, b2))},
            {5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, uint32_t(offsetof(Vertex, bounds))},
            {6, 0, VK_FORMAT_R32_SFLOAT, uint32_t(offsetof(Vertex, w))}};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &bind;
        vi.vertexAttributeDescriptionCount = 7;
        vi.pVertexAttributeDescriptions = attrs;
        const VkPipelineColorBlendAttachmentState states[kMainPipelines] = {
            opaque,                                                                                                                                              // -1, -4
            blendState(true, VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_CONSTANT_ALPHA, VK_BLEND_FACTOR_CONSTANT_ALPHA),   // 0: (B + F) / 2
            blendState(true, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE),                               // 1: B + F
            blendState(true, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_REVERSE_SUBTRACT, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE),                 // 2: B - F
            blendState(true, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE),         // 5: see-through
            blendState(true, VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_CONSTANT_ALPHA, VK_BLEND_FACTOR_ONE)};            // 3: B + F / 4
        for (int i = 0; i < kMainPipelines; ++i) {
            mainPipelines[i] = makePipeline(hiresPass, plMain, modules[0], modules[1], vi, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, states[i], true);
            if (!mainPipelines[i]) { err = "Vulkan: cannot create the polygon pipeline"; return false; }
        }
        VkPipelineVertexInputStateCreateInfo none2{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        blitPipeline = makePipeline(hiresPass, plBlit, modules[2], modules[3], none2, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, opaque, false);
        if (!blitPipeline) { err = "Vulkan: cannot create the upload pipeline"; return false; }
    }
    // the screen (needs the swap chain's pass)
    if (presentPass && !displayPipeline) {
        VkPipelineVertexInputStateCreateInfo none2{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        displayPipeline = makePipeline(presentPass, plDisplay, modules[4], modules[5], none2, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, opaque, false);
        VkVertexInputBindingDescription bind{0, 32, VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attrs[3] = {{0, 0, VK_FORMAT_R32G32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32_SFLOAT, 8}, {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16}};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &bind;
        vi.vertexAttributeDescriptionCount = 3;
        vi.pVertexAttributeDescriptions = attrs;
        const VkPipelineColorBlendAttachmentState alpha = blendState(true, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
        canvasPipeline = makePipeline(presentPass, plCanvas, modules[6], modules[7], vi, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, alpha, false);
        if (!displayPipeline || !canvasPipeline) { err = "Vulkan: cannot create the screen pipelines"; return false; }
    }
    return true;
}

// ------------------------------------------------------------------------------------------------------------------------
// window and swap chain

bool Renderer::setWindow(ANativeWindow* w) {
    if (!instance) return false;
    if (dev) vkDeviceWaitIdle(dev);
    destroySwapchain();
    if (surface) { vkDestroySurfaceKHR(instance, surface, nullptr); surface = VK_NULL_HANDLE; }
    window = w;
    if (!w) return true;
    VkAndroidSurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    si.window = w;
    VK_OK(vkCreateAndroidSurfaceKHR(instance, &si, nullptr, &surface), "vkCreateAndroidSurfaceKHR");
    if (!dev) {
        if (!pickDevice() || !createDevice() || !createSharedResources()) return false;
        CB2_LOGI("Vulkan ready on %s; picture %dx", deviceNameText, hiScale);
    }
    swapStale = true;   // the swap chain is made by the next beginFrame
    return true;
}

void Renderer::destroySwapchain() {
    if (!dev) return;
    vkDeviceWaitIdle(dev);
    for (VkFramebuffer f : swapFramebuffers) vkDestroyFramebuffer(dev, f, nullptr);
    for (VkImageView v : swapViews) vkDestroyImageView(dev, v, nullptr);
    for (VkSemaphore s : renderDone) vkDestroySemaphore(dev, s, nullptr);
    swapFramebuffers.clear(); swapViews.clear(); renderDone.clear(); swapImages.clear();
    if (swapchain) { vkDestroySwapchainKHR(dev, swapchain, nullptr); swapchain = VK_NULL_HANDLE; }
    swapExtent = {0, 0};
}

bool Renderer::createSwapchain() {
    if (!surface || !dev) return false;
    VkSurfaceCapabilitiesKHR caps;
    VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps);
    if (r != VK_SUCCESS) { CB2_LOGE("surface capabilities failed (%d)", int(r)); return false; }
    uint32_t fn = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fn, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(fn);
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fn, formats.data());
    if (formats.empty()) return false;
    VkSurfaceFormatKHR chosen = formats[0];
    for (const VkSurfaceFormatKHR& f : formats)   // plain UNORM: the shaders write the colours as they should appear
        if ((f.format == VK_FORMAT_R8G8B8A8_UNORM || f.format == VK_FORMAT_B8G8R8A8_UNORM) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { chosen = f; break; }
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == 0xFFFFFFFFu) {
        extent.width = uint32_t(std::max(1, ANativeWindow_getWidth(window)));
        extent.height = uint32_t(std::max(1, ANativeWindow_getHeight(window)));
    }
    if (extent.width == 0 || extent.height == 0) return false;   // minimised

    uint32_t pn = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &pn, nullptr);
    std::vector<VkPresentModeKHR> modes(pn);
    vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &pn, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync)
        for (VkPresentModeKHR m : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::find(modes.begin(), modes.end(), m) != modes.end()) { mode = m; break; }

    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface;
    ci.minImageCount = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = chosen.format;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    // the activity is locked to landscape; the compositor turns the picture when the phone is flipped (identity = no rotation work for us)
    ci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
    ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    destroySwapchain();   // waits for the GPU: a retired chain gives its images back to the window
    r = vkCreateSwapchainKHR(dev, &ci, nullptr, &swapchain);
    if (r != VK_SUCCESS) { CB2_LOGE("swap chain %ux%u failed (%d)", extent.width, extent.height, int(r)); swapchain = VK_NULL_HANDLE; return false; }
    swapFormat = chosen.format;
    swapExtent = extent;
    swapVsync = vsync;
    uint32_t count = 0;
    vkGetSwapchainImagesKHR(dev, swapchain, &count, nullptr);
    swapImages.resize(count);
    vkGetSwapchainImagesKHR(dev, swapchain, &count, swapImages.data());
    if (!createRenderPasses(swapFormat)) return false;
    VkSemaphoreCreateInfo semi{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (VkImage image : swapImages) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = swapFormat;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView view = VK_NULL_HANDLE;
        vkCreateImageView(dev, &vi, nullptr, &view);
        swapViews.push_back(view);
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = presentPass;
        fi.attachmentCount = 1;
        fi.pAttachments = &view;
        fi.width = extent.width;
        fi.height = extent.height;
        fi.layers = 1;
        VkFramebuffer fb = VK_NULL_HANDLE;
        vkCreateFramebuffer(dev, &fi, nullptr, &fb);
        swapFramebuffers.push_back(fb);
        VkSemaphore sem = VK_NULL_HANDLE;
        vkCreateSemaphore(dev, &semi, nullptr, &sem);
        renderDone.push_back(sem);
    }
    swapStale = false;
    CB2_LOGI("swap chain %ux%u, %u images, present mode %d", extent.width, extent.height, count, int(mode));
    return true;
}

// ------------------------------------------------------------------------------------------------------------------------
// frame

bool Renderer::reserveStaging(VkDeviceSize bytes, VkDeviceSize& offset) {
    Frame& f = frames[curFrame];
    const VkDeviceSize at = (f.stagingUsed + 15) & ~VkDeviceSize(15);
    if (at + bytes > kStaging) { ++droppedStaging; if (droppedStaging < 4) CB2_LOGW("staging memory of the frame is full"); return false; }
    offset = at;
    f.stagingUsed = at + bytes;
    return true;
}

bool Renderer::reserveVertices(VkDeviceSize bytes, VkDeviceSize& offset) {
    Frame& f = frames[curFrame];
    const VkDeviceSize at = (f.vertexUsed + 15) & ~VkDeviceSize(15);
    if (at + bytes > kVertices) { ++droppedVertices; if (droppedVertices < 4) CB2_LOGW("vertex memory of the frame is full"); return false; }
    offset = kStaging + at;
    f.vertexUsed = at + bytes;
    return true;
}

bool Renderer::beginFrame() {
    if (!dev || !window || !surface) return false;
    if (swapchain && swapVsync != vsync) swapStale = true;
    if (!swapchain || swapStale) {
        if (!createSwapchain()) return false;
    }
    Frame& f = frames[curFrame];
    if (vkWaitForFences(dev, 1, &f.fence, VK_TRUE, kTimeoutNs) != VK_SUCCESS) { CB2_LOGW("the GPU did not finish a frame in one second"); return false; }
    uint32_t index = 0;
    const VkResult r = vkAcquireNextImageKHR(dev, swapchain, kTimeoutNs / 2, f.acquire, VK_NULL_HANDLE, &index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) { swapStale = true; return false; }
    if (r == VK_ERROR_SURFACE_LOST_KHR) { destroySwapchain(); if (surface) { vkDestroySurfaceKHR(instance, surface, nullptr); surface = VK_NULL_HANDLE; } return false; }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return false;   // suboptimal is normal on Android with a turned screen: left alone
    imageIndex = index;
    vkResetFences(dev, 1, &f.fence);
    vkResetCommandBuffer(f.cmd, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.cmd, &bi);
    cmd = f.cmd;
    f.stagingUsed = f.vertexUsed = 0;
    inFrame = true;
    inHiresPass = inPresentPass = presented = false;
    setOverlayMenu();
    return true;
}

void Renderer::uploadToImage(const Img& im, const void* data, uint32_t w, uint32_t h, uint32_t bytesPerPixel) {
    VkDeviceSize off = 0;
    const VkDeviceSize bytes = VkDeviceSize(w) * h * bytesPerPixel;
    if (!reserveStaging(bytes, off)) return;
    std::memcpy(static_cast<uint8_t*>(frames[curFrame].data.map) + off, data, size_t(bytes));
    barrier(cmd, im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy region{};
    region.bufferOffset = off;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd, frames[curFrame].data.buffer, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barrier(cmd, im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
}

void Renderer::uploadSoftware(const uint32_t* rgba) {
    if (!inFrame || inHiresPass || inPresentPass) return;
    uploadToImage(softImg, rgba, 1024, 512, 4);
}

void Renderer::setOverlay(float x, float y, float w, float h, float vw, float vh) { ovX = x; ovY = y; ovW = w; ovH = h; ovVW = vw; ovVH = vh; }
void Renderer::setOverlayMenu() { setOverlay(menuX, menuY, menuW, menuH, cb2ui::kW, cb2ui::kH); }
void Renderer::setOverlayFullscreen() { setOverlay(0, 0, float(swapExtent.width), float(swapExtent.height), float(swapExtent.width), float(swapExtent.height)); }

void Renderer::beginPresent() {
    if (!inFrame || inPresentPass) return;
    endHiresPass();
    VkClearValue clear{};
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = presentPass;
    bi.framebuffer = swapFramebuffers[imageIndex];
    bi.renderArea = {{0, 0}, swapExtent};
    bi.clearValueCount = 1;
    bi.pClearValues = &clear;
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    inPresentPass = true;
    presented = true;
    // the menu rectangle: 4:3 in the middle of the screen
    const float fw = float(swapExtent.width), fh = float(swapExtent.height);
    float mw = fw, mh = fw * 3.0f / 4.0f;
    if (mh > fh) { mh = fh; mw = fh * 4.0f / 3.0f; }
    menuW = mw; menuH = mh; menuX = (fw - mw) * 0.5f; menuY = (fh - mh) * 0.5f;
    setOverlayMenu();
}

void Renderer::drawDisplay(const DisplayParams& d) {
    if (!inPresentPass) return;
    const float fw = float(swapExtent.width), fh = float(swapExtent.height);
    const float pa = d.aspect > 0.1f ? d.aspect : 4.0f / 3.0f;
    float vw = fw, vh = fw / pa;
    if (d.fill == 1) {            // stretch: the picture is the whole screen
        vw = fw; vh = fh;
    } else if (d.fill == 2) {     // zoom: as large as needed to cover the screen, the overflow is cropped (the scissor is the screen)
        if (vh < fh) { vh = fh; vw = fh * pa; }
    } else if (vh > fh) {         // fit: black bars
        vh = fh; vw = fh * pa;
    }
    const float vx = (fw - vw) * 0.5f, vy = (fh - vh) * 0.5f;
    VkViewport vp{vx, vy, vw, vh, 0.0f, 1.0f};
    VkRect2D sc{{0, 0}, swapExtent};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    const bool hi = d.hires && hires.image;
    const float srcScale = hi ? float(hiScale) : 1.0f;
    const bool linear = !(d.filter == 0 && !hi);   // the software picture is only filtered when asked to be
    struct { float rect[4]; float area[2]; int32_t mode; float prescale; } pc;
    pc.rect[0] = hi ? float(d.displayX) / 1024.0f : 0.0f;
    pc.rect[1] = hi ? float(d.displayY) / 512.0f : 0.0f;
    pc.rect[2] = float(d.hres) / 1024.0f;
    pc.rect[3] = float(d.vres) / 512.0f;
    pc.area[0] = float(d.hres) * srcScale;
    pc.area[1] = float(d.vres) * srcScale;
    pc.mode = d.filter;
    pc.prescale = std::max(1.0f, std::ceil(vh / (float(d.vres) * srcScale)));
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, displayPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, plDisplay, 0, 1, &setDisplay[hi ? 1 : 0][linear ? 1 : 0], 0, nullptr);
    vkCmdPushConstants(cmd, plDisplay, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    vkCmdDraw(cmd, 4, 1, 0, 0);
}

void Renderer::endPresentPass() {
    if (inPresentPass) { vkCmdEndRenderPass(cmd); inPresentPass = false; }
}

void Renderer::endFrame() {
    if (!inFrame) return;
    if (!presented) beginPresent();   // the swap-chain image must be written and handed over in any case
    endPresentPass();
    vkEndCommandBuffer(cmd);
    Frame& f = frames[curFrame];
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &f.acquire;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f.cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &renderDone[imageIndex];
    vkQueueSubmit(queue, 1, &si, f.fence);
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &renderDone[imageIndex];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain;
    pi.pImageIndices = &imageIndex;
    const VkResult r = vkQueuePresentKHR(queue, &pi);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) swapStale = true;
    else if (r == VK_ERROR_SURFACE_LOST_KHR) { destroySwapchain(); if (surface) { vkDestroySurfaceKHR(instance, surface, nullptr); surface = VK_NULL_HANDLE; } }
    curFrame = (curFrame + 1) % kFrames;
    inFrame = false;
    cmd = VK_NULL_HANDLE;
}

void Renderer::shutdown() {
    if (dev) {
        vkDeviceWaitIdle(dev);
        destroyPipelines();
        for (VkShaderModule& m : modules) { if (m) vkDestroyShaderModule(dev, m, nullptr); m = VK_NULL_HANDLE; }
        destroySwapchain();
        if (hiresFramebuffer) vkDestroyFramebuffer(dev, hiresFramebuffer, nullptr);
        if (hiresPass) vkDestroyRenderPass(dev, hiresPass, nullptr);
        if (presentPass) vkDestroyRenderPass(dev, presentPass, nullptr);
        for (VkPipelineLayout l : {plMain, plBlit, plDisplay, plCanvas}) if (l) vkDestroyPipelineLayout(dev, l, nullptr);
        if (descPool) vkDestroyDescriptorPool(dev, descPool, nullptr);
        for (VkDescriptorSetLayout l : {layoutMain, layoutSingle}) if (l) vkDestroyDescriptorSetLayout(dev, l, nullptr);
        for (VkSampler s : {samplerNearest, samplerLinear, samplerFont}) if (s) vkDestroySampler(dev, s, nullptr);
        for (Img* im : {&vramImg, &propImg, &uploadImg, &softImg, &hires, &fontImg}) freeImage(*im);
        for (Frame& f : frames) {
            freeBuffer(f.data);
            if (f.fence) vkDestroyFence(dev, f.fence, nullptr);
            if (f.acquire) vkDestroySemaphore(dev, f.acquire, nullptr);
            if (f.pool) vkDestroyCommandPool(dev, f.pool, nullptr);
            f = Frame{};
        }
        if (oneShotPool) vkDestroyCommandPool(dev, oneShotPool, nullptr);
        vkDestroyDevice(dev, nullptr);
        dev = VK_NULL_HANDLE;
    }
    if (instance) {
        if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
        vkDestroyInstance(instance, nullptr);
    }
    surface = VK_NULL_HANDLE;
    instance = VK_NULL_HANDLE;
    hiresPass = presentPass = VK_NULL_HANDLE;
    hiresFramebuffer = VK_NULL_HANDLE;
    oneShotPool = VK_NULL_HANDLE;
    window = nullptr;
}

}  // namespace cb2vk
