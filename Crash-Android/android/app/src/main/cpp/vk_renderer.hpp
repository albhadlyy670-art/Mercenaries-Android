#pragma once
// Vulkan 1.1 renderer for the Android build. It replaces the OpenGL code of the desktop build:
//   - HiResRenderer (src/glrender.cpp): replays the GPU command list at N x resolution into an offscreen image,
//   - the display pass of src/play.cpp: shows the picture with the nearest / bilinear / sharp filter,
//   - the menu canvas (src/ui.cpp): cb2ui::Canvas draws its triangles through the CanvasSink interface below.
// Everything runs on ONE thread (the game thread). Only Vulkan 1.1 core + VK_KHR_swapchain + VK_KHR_android_surface are used.
#ifndef VK_USE_PLATFORM_ANDROID_KHR
#define VK_USE_PLATFORM_ANDROID_KHR 1
#endif
#include <vulkan/vulkan.h>

#include <android/asset_manager.h>
#include <android/native_window.h>

#include <cstdint>
#include <string>
#include <vector>

#include "gpu.hpp"
#include "ui.hpp"

namespace cb2vk {

struct DisplayParams {
    bool hires = false;       // true: the picture comes from the high-resolution image, false: from the software picture
    int displayX = 0, displayY = 0, hres = 320, vres = 240;   // the displayed area of VRAM
    int filter = 2;           // 0 nearest, 1 bilinear, 2 sharp bilinear
    float aspect = 4.0f / 3.0f;
    int fill = 0;             // 0 fit (black bars), 1 stretch to the whole screen, 2 zoom (fills the screen, crops the overflow)
};

class Renderer : public cb2ui::CanvasSink {
public:
    Renderer();
    ~Renderer();

    // Creates the Vulkan instance. The device and the resources are made with the first window (setWindow), because the
    // queue has to be able to present to it. `scale` = internal resolution multiplier (1 = software picture only).
    // Returns false with a sentence in error().
    bool init(AAssetManager* assets, int scale, bool vsync);
    void shutdown();
    const std::string& error() const { return err; }
    int scale() const { return hiScale; }
    bool hiresAvailable() const { return hiScale > 1 && hires.image != VK_NULL_HANDLE; }
    const char* deviceName() const { return deviceNameText; }

    // The window (Surface) of the activity. nullptr releases it (the activity went to the background).
    bool setWindow(ANativeWindow* window);
    bool hasWindow() const { return window != nullptr; }
    void setVsync(bool on) { vsync = on; }
    int surfaceWidth() const { return int(swapExtent.width); }
    int surfaceHeight() const { return int(swapExtent.height); }

    // ---- one frame ----
    bool beginFrame();   // false: nothing to draw into right now (no window, minimised, the swap chain is being remade)
    void renderHires(psx::Gpu& gpu, int textureFilter, bool perspective, float widescreenFactor);   // consumes gpu.cmds
    void uploadSoftware(const uint32_t* rgba1024x512);
    void beginPresent();                      // starts the pass on the screen (cleared to black)
    void drawDisplay(const DisplayParams& d);
    // Where the menu canvas draws: a rectangle of the screen (pixels) and the size of the virtual screen laid out inside it.
    void setOverlay(float x, float y, float w, float h, float virtualW, float virtualH);
    void setOverlayMenu();                    // the 4:3 rectangle in the middle, 640 x 480 (what cb2ui lays out for)
    void setOverlayFullscreen();              // the whole screen in pixels (touch controls)
    void endFrame();

    // cb2ui::CanvasSink
    bool createFont(const unsigned char* coverage, int width, int height) override;
    void draw(const float* vertices, size_t floatCount) override;

private:
    struct Buf { VkBuffer buffer = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; void* map = nullptr; VkDeviceSize size = 0; };
    struct Img { VkImage image = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; uint32_t w = 0, h = 0, mips = 1; VkFormat format = VK_FORMAT_UNDEFINED; };
    struct Frame {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore acquire = VK_NULL_HANDLE;
        Buf data;                       // host-visible: [0, kStaging) copy source for uploads, [kStaging, ...) vertices
        VkDeviceSize stagingUsed = 0, vertexUsed = 0;
    };
    // the vertex of the polygon pass (same layout as HiResRenderer::Vertex)
    struct Vertex { float x, y, u, v, r, g, b; int32_t a[4]; int32_t b2[4]; float bounds[4]; float w; };
    struct State { int blend = -1; int16_t area[4] = {0, 0, 1023, 511}; bool operator!=(const State& o) const; };

    // setup
    bool createInstance();
    bool pickDevice();
    bool createDevice();
    bool createSharedResources();
    bool createSwapchain();
    void destroySwapchain();
    bool createRenderPasses(VkFormat swapFormat);
    bool createPipelines();
    void destroyPipelines();
    VkShaderModule loadShader(const char* assetName);
    VkPipeline makePipeline(VkRenderPass pass, VkPipelineLayout layout, VkShaderModule vs, VkShaderModule fs, const VkPipelineVertexInputStateCreateInfo& vi,
                            VkPrimitiveTopology topology, const VkPipelineColorBlendAttachmentState& blend, bool blendConstants);
    // helpers
    uint32_t findMemory(uint32_t typeBits, VkMemoryPropertyFlags flags) const;
    bool makeBuffer(Buf& b, VkDeviceSize size, VkBufferUsageFlags usage);
    void freeBuffer(Buf& b);
    bool makeImage(Img& im, uint32_t w, uint32_t h, uint32_t mips, VkFormat format, VkImageUsageFlags usage);
    void freeImage(Img& im);
    VkSampler makeSampler(VkFilter filter, VkSamplerMipmapMode mip, float maxLod);
    void barrier(VkCommandBuffer cmd, const Img& im, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
                 VkPipelineStageFlags dstStage, VkAccessFlags dstAccess);
    VkCommandBuffer beginOneShot();
    void endOneShot(VkCommandBuffer cmd);
    void setImageDescriptor(VkDescriptorSet set, uint32_t binding, VkImageView view, VkSampler sampler);
    bool reserveStaging(VkDeviceSize bytes, VkDeviceSize& offset);
    bool reserveVertices(VkDeviceSize bytes, VkDeviceSize& offset);
    void uploadToImage(const Img& im, const void* data, uint32_t w, uint32_t h, uint32_t bytesPerPixel);
    // hires replay
    void replay(const std::vector<psx::GpuCmd>& cmds, const std::vector<std::string>& texts, const std::vector<uint16_t>* pool);
    void want(int blend, const int16_t* area);
    void flushBatch();
    void applyState();
    void pushTri(const psx::GpuCmd& c, int passFlag);
    void pushQuad(float x0, float y0, float x1, float y1, uint32_t rgb);
    void widen(psx::GpuCmd& c) const;
    void blitUpload(const psx::GpuCmd& c, const uint16_t* pixels);
    void beginHiresPass();
    void endHiresPass();
    void endPresentPass();

    std::string err;
    AAssetManager* assets = nullptr;
    ANativeWindow* window = nullptr;
    char deviceNameText[256] = {};

    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memProps{};
    VkPhysicalDeviceLimits limits{};
    VkDevice dev = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D swapExtent{};
    std::vector<VkImage> swapImages;
    std::vector<VkImageView> swapViews;
    std::vector<VkFramebuffer> swapFramebuffers;
    std::vector<VkSemaphore> renderDone;   // one per swap-chain image
    bool swapStale = false, vsync = true, swapVsync = true;
    uint32_t imageIndex = 0;

    static constexpr int kFrames = 2;
    Frame frames[kFrames];
    int curFrame = 0;
    VkCommandPool oneShotPool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;   // the command buffer of the frame being recorded
    bool inFrame = false, inHiresPass = false, inPresentPass = false, presented = false;

    VkRenderPass hiresPass = VK_NULL_HANDLE, presentPass = VK_NULL_HANDLE;
    VkFormat presentPassFormat = VK_FORMAT_UNDEFINED;
    VkFramebuffer hiresFramebuffer = VK_NULL_HANDLE;
    VkDescriptorPool descPool = VK_NULL_HANDLE;
    VkDescriptorSetLayout layoutMain = VK_NULL_HANDLE, layoutSingle = VK_NULL_HANDLE;
    VkPipelineLayout plMain = VK_NULL_HANDLE, plBlit = VK_NULL_HANDLE, plDisplay = VK_NULL_HANDLE, plCanvas = VK_NULL_HANDLE;
    VkDescriptorSet setMain = VK_NULL_HANDLE, setBlit = VK_NULL_HANDLE, setCanvas = VK_NULL_HANDLE, setDisplay[2][2] = {};   // [source: 0 software, 1 hires][filter: 0 nearest, 1 linear]
    VkSampler samplerNearest = VK_NULL_HANDLE, samplerLinear = VK_NULL_HANDLE, samplerFont = VK_NULL_HANDLE;
    static constexpr int kMainPipelines = 6;   // opaque, blend 0, 1, 2, 5, 3 (default)
    VkPipeline mainPipelines[kMainPipelines] = {};
    VkPipeline blitPipeline = VK_NULL_HANDLE, displayPipeline = VK_NULL_HANDLE, canvasPipeline = VK_NULL_HANDLE;
    VkShaderModule modules[8] = {};

    Img vramImg, propImg, uploadImg, softImg, hires, fontImg;
    int hiScale = 1;
    uint32_t propVersion = 0;
    bool fontReady = false;

    // replay state
    std::vector<Vertex> batch;
    State cur;
    bool mainBound = false;
    int textureFilter = 0;
    bool perspective = false;
    float wide = 1.0f;
    int textHres = 320;
    float gpuAreaLeft = 0, gpuAreaWidth = 320;
    uint32_t droppedStaging = 0, droppedVertices = 0;

    // overlay layout
    float ovX = 0, ovY = 0, ovW = 1, ovH = 1, ovVW = 640, ovVH = 480;
    float menuX = 0, menuY = 0, menuW = 1, menuH = 1;
};

}  // namespace cb2vk
