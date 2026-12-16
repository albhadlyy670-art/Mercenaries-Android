// Vulkan renderer, part 2: the replay of the GPU command list into the high-resolution image (port of HiResRenderer in src/glrender.cpp,
// without the experimental native-world and 60 fps in-between modes) and the menu canvas.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "font5x7.hpp"
#include "log.hpp"
#include "vk_renderer.hpp"

namespace cb2vk {

void Renderer::beginHiresPass() {
    if (inHiresPass || !hiresPass) return;
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = hiresPass;
    bi.framebuffer = hiresFramebuffer;
    bi.renderArea = {{0, 0}, {hires.w, hires.h}};
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{0.0f, 0.0f, float(hires.w), float(hires.h), 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    inHiresPass = true;
    mainBound = false;
    cur = State{};
    cur.blend = -2;   // the state of whatever drew before is unknown: the first command must set it
}

void Renderer::endHiresPass() {
    if (!inHiresPass) return;
    flushBatch();
    vkCmdEndRenderPass(cmd);
    inHiresPass = false;
}

void Renderer::renderHires(psx::Gpu& gpu, int filter, bool persp, float widescreenFactor) {
    if (!inFrame || inPresentPass || !hiresAvailable() || !hiresPass) {
        gpu.cmds.clear(); gpu.cmdPool.clear(); gpu.textPool.clear();
        return;
    }
    textureFilter = filter;
    perspective = persp;
    wide = widescreenFactor;
    uploadToImage(vramImg, gpu.vram.data(), 1024, 512, 2);
    if (gpu.propAtlasVersion != propVersion && gpu.propAtlas.size() == 1024u * 256u) {
        propVersion = gpu.propAtlasVersion;
        uploadToImage(propImg, gpu.propAtlas.data(), 1024, 256, 2);
    }
    textHres = gpu.hres;
    gpuAreaLeft = float(gpu.displayX);
    gpuAreaWidth = float(gpu.hres);
    beginHiresPass();
    replay(gpu.cmds, gpu.textPool, &gpu.cmdPool);
    endHiresPass();
    gpu.cmds.clear();
    gpu.cmdPool.clear();
    gpu.textPool.clear();
}

void Renderer::want(int blend, const int16_t* area) {
    State s;
    s.blend = blend;
    std::memcpy(s.area, area, sizeof s.area);
    if (s != cur) { flushBatch(); cur = s; }
}

void Renderer::applyState() {
    int index;
    switch (cur.blend) {
    case 0: index = 1; break;
    case 1: index = 2; break;
    case 2: index = 3; break;
    case 5: index = 4; break;
    default: index = cur.blend < 0 ? 0 : 5; break;   // -1 opaque, -4 opaque but not marking, 3 = B + F / 4
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mainPipelines[index]);
    if (!mainBound) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, plMain, 0, 1, &setMain, 0, nullptr);
        const int32_t f = textureFilter;
        vkCmdPushConstants(cmd, plMain, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof f, &f);
        mainBound = true;
    }
    const float k = cur.blend == 0 ? 0.5f : 0.25f;
    const float constants[4] = {k, k, k, k};
    vkCmdSetBlendConstants(cmd, constants);
    const int s = hiScale;
    const int x0 = std::max(0, int(cur.area[0])), y0 = std::max(0, int(cur.area[1]));
    const int w = std::max(1, int(cur.area[2]) - int(cur.area[0]) + 1), h = std::max(1, int(cur.area[3]) - int(cur.area[1]) + 1);
    VkRect2D sc{{x0 * s, y0 * s}, {uint32_t(w * s), uint32_t(h * s)}};
    vkCmdSetScissor(cmd, 0, 1, &sc);
}

void Renderer::flushBatch() {
    if (batch.empty()) return;
    VkDeviceSize off = 0;
    const VkDeviceSize bytes = VkDeviceSize(batch.size()) * sizeof(Vertex);
    if (!inHiresPass || !reserveVertices(bytes, off)) { batch.clear(); return; }
    std::memcpy(static_cast<uint8_t*>(frames[curFrame].data.map) + off, batch.data(), size_t(bytes));
    applyState();
    VkBuffer buffer = frames[curFrame].data.buffer;
    vkCmdBindVertexBuffers(cmd, 0, 1, &buffer, &off);
    vkCmdDraw(cmd, uint32_t(batch.size()), 1, 0, 0);
    batch.clear();
}

void Renderer::widen(psx::GpuCmd& c) const {
    const float left = float(c.area[0]), width = float(c.area[2] - c.area[0] + 1);
    if (width < 250.0f) return;   // render-to-texture work, not a picture for the screen
    const float cx = left + width * 0.5f, f = wide;
    if (c.w[0] > 1.0f) {   // 3D: the GTE gave a depth for every corner
        for (int i = 0; i < 3; ++i) c.x[i] = cx + (c.x[i] - cx) * f;
        return;
    }
    const float lo = std::min({c.x[0], c.x[1], c.x[2]}), hi = std::max({c.x[0], c.x[1], c.x[2]});
    if (hi - lo > 0.6f * width) return;   // a backdrop or a fade: it fills the stretched picture as it is
    const float A = width * 0.25f, s = (width - 2.0f * A * f) / (width - 2.0f * A);
    for (int i = 0; i < 3; ++i) {
        const float x = c.x[i] - left;
        const float m = x <= A ? x * f : x >= width - A ? width - (width - x) * f : A * f + (x - A) * s;
        c.x[i] = left + m;
    }
}

void Renderer::pushTri(const psx::GpuCmd& c0, int passFlag) {
    psx::GpuCmd wc;
    if (wide < 0.999f) { wc = c0; widen(wc); }
    const psx::GpuCmd& c = wide < 0.999f ? wc : c0;
    for (int i = 0; i < 3; ++i) {
        Vertex v{};
        v.x = c.x[i]; v.y = c.y[i]; v.u = c.u[i]; v.v = c.v[i];
        v.r = c.col[i][0] / 255.0f; v.g = c.col[i][1] / 255.0f; v.b = c.col[i][2] / 255.0f;
        v.a[0] = c.tpx; v.a[1] = c.tpy; v.a[2] = c.depth;
        v.a[3] = (c.textured ? 1 : 0) | (c.raw ? 2 : 0) | (c.prop ? 32 : 0) | passFlag | (c.alpha < 255 ? int(c.alpha ? c.alpha : 1) << 16 : 0);
        v.b2[0] = c.clutX; v.b2[1] = c.clutY;
        v.b2[2] = c.twMX | (c.twMY << 8);
        v.b2[3] = c.twOX | (c.twOY << 8);
        v.bounds[0] = std::min({c.u[0], c.u[1], c.u[2]}); v.bounds[1] = std::min({c.v[0], c.v[1], c.v[2]});
        v.w = perspective ? c.w[i] : 1.0f;
        v.bounds[2] = std::max({c.u[0], c.u[1], c.u[2]}); v.bounds[3] = std::max({c.v[0], c.v[1], c.v[2]});
        batch.push_back(v);
    }
}

void Renderer::pushQuad(float x0, float y0, float x1, float y1, uint32_t rgb) {
    psx::GpuCmd c;
    const float xs[4] = {x0, x1, x0, x1}, ys[4] = {y0, y0, y1, y1};
    const int tri[2][3] = {{0, 1, 2}, {1, 2, 3}};
    for (const auto& t : tri) {
        for (int i = 0; i < 3; ++i) {
            c.x[i] = xs[t[i]]; c.y[i] = ys[t[i]];
            c.col[i][0] = uint8_t(rgb); c.col[i][1] = uint8_t(rgb >> 8); c.col[i][2] = uint8_t(rgb >> 16);
        }
        pushTri(c, 0);
    }
}

// A rectangle of pixels the game uploaded (a video frame, a loading picture): copied into the picture at its place in the command order.
void Renderer::blitUpload(const psx::GpuCmd& c, const uint16_t* px) {
    const uint32_t w = uint32_t(std::max<int>(1, std::min<int>(c.rw, 1024))), h = uint32_t(std::max<int>(1, std::min<int>(c.rh, 512)));
    VkDeviceSize off = 0;
    if (!reserveStaging(VkDeviceSize(w) * h * 4, off)) return;
    uint32_t* out = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(frames[curFrame].data.map) + off);
    for (size_t i = 0; i < size_t(w) * h; ++i) {
        const uint16_t p = px[i];
        out[i] = 0xFF000000u | uint32_t(((p >> 10) & 31) * 255 / 31) << 16 | uint32_t(((p >> 5) & 31) * 255 / 31) << 8 | uint32_t((p & 31) * 255 / 31);
    }
    // copies are not allowed inside a pass: leave it, copy, and come back (the picture's contents are kept: the pass loads them)
    vkCmdEndRenderPass(cmd);
    inHiresPass = false;
    barrier(cmd, uploadImg, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy region{};
    region.bufferOffset = off;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd, frames[curFrame].data.buffer, uploadImg.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barrier(cmd, uploadImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    beginHiresPass();
    struct { float rect[4]; float region[4]; } pc = {{float(c.rx), float(c.ry), float(w), float(h)}, {0.0f, 0.0f, float(w) / 1024.0f, float(h) / 512.0f}};
    VkRect2D full{{0, 0}, {hires.w, hires.h}};
    vkCmdSetScissor(cmd, 0, 1, &full);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blitPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, plBlit, 0, 1, &setBlit, 0, nullptr);
    vkCmdPushConstants(cmd, plBlit, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    vkCmdDraw(cmd, 4, 1, 0, 0);
    mainBound = false;   // another pipeline layout was in use
}

void Renderer::replay(const std::vector<psx::GpuCmd>& cmds, const std::vector<std::string>& texts, const std::vector<uint16_t>* pool) {
    using psx::GpuCmd;
    cur = State{};
    cur.blend = -2;
    batch.clear();
    static const int16_t kFull[4] = {0, 0, 1023, 511};
    for (const GpuCmd& c : cmds) {
        switch (c.kind) {
        case GpuCmd::Kind::Fill:
            want(-1, kFull);
            pushQuad(float(c.rx), float(c.ry), float(c.rx + c.rw), float(c.ry + c.rh), c.color);
            break;
        case GpuCmd::Kind::Flip: break;
        case GpuCmd::Kind::Upload:
            if (!pool) break;
            flushBatch();
            blitUpload(c, pool->data() + c.poolOffset);
            cur = State{};
            cur.blend = -2;   // force the state to be applied again
            break;
        case GpuCmd::Kind::Text: {   // a name tag of another player: a small label drawn into the picture
            want(-1, kFull);
            if (c.poolOffset >= texts.size()) break;
            const std::string& s = texts[c.poolOffset];
            const float px = std::max(1.0f, float(textHres) / 320.0f), py = 1.0f;
            const float w = (float(s.size()) * 6.0f + 1.0f) * px, h = 9.0f * py;
            float tagX = c.x[0];
            if (wide < 0.999f && gpuAreaWidth > 250.0f) tagX = gpuAreaLeft + gpuAreaWidth * 0.5f + (tagX - (gpuAreaLeft + gpuAreaWidth * 0.5f)) * wide;
            const float x0 = tagX - w * 0.5f, y0 = c.y[0] - h;
            pushQuad(x0 - 1, y0 - 1, x0 + w + 1, y0 + h + 1, 0x000000);
            pushQuad(x0, y0, x0 + w, y0 + h, 0x20182C);
            for (size_t i = 0; i < s.size(); ++i) {
                const uint8_t* g = psx::glyph5x7(s[i]);
                for (int row = 0; row < 7; ++row)
                    for (int col = 0; col < 5; ++col)
                        if ((g[row] >> (4 - col)) & 1) {
                            const float gx = x0 + (1.0f + float(i) * 6.0f + float(col)) * px, gy = y0 + (1.0f + float(row)) * py;
                            pushQuad(gx, gy, gx + px, gy + py, c.color);
                        }
            }
            break;
        }
        case GpuCmd::Kind::Tri:
            if (c.semi && c.textured) {   // two passes: the opaque texels first, then the semi-transparent ones blended
                want(-1, c.area); pushTri(c, 4);
                want(c.semiMode, c.area); pushTri(c, 8);
            } else {
                want(c.semi ? c.semiMode : (c.alpha < 255 ? 5 : -1), c.area);
                pushTri(c, 0);
            }
            break;
        }
    }
    flushBatch();
}

// ------------------------------------------------------------------------------------------------------------------------
// the menu canvas

bool Renderer::createFont(const unsigned char* coverage, int width, int height) {
    if (!dev) return false;
    if (fontReady) return true;
    // the full mip chain, made here: the font is baked large and drawn small, so it needs the filtering
    std::vector<std::vector<uint8_t>> levels;
    levels.emplace_back(coverage, coverage + size_t(width) * size_t(height));
    std::vector<std::pair<int, int>> sizes{{width, height}};
    while (sizes.back().first > 1 || sizes.back().second > 1) {
        const int pw = sizes.back().first, ph = sizes.back().second, nw = std::max(1, pw / 2), nh = std::max(1, ph / 2);
        std::vector<uint8_t> next(size_t(nw) * size_t(nh));
        const std::vector<uint8_t>& prev = levels.back();
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x) {
                const int x1 = std::min(pw - 1, x * 2 + 1), y1 = std::min(ph - 1, y * 2 + 1);
                const int sum = prev[size_t(y * 2) * pw + size_t(x * 2)] + prev[size_t(y * 2) * pw + size_t(x1)] + prev[size_t(y1) * pw + size_t(x * 2)] + prev[size_t(y1) * pw + size_t(x1)];
                next[size_t(y) * nw + size_t(x)] = uint8_t((sum + 2) / 4);
            }
        levels.push_back(std::move(next));
        sizes.push_back({nw, nh});
    }
    const uint32_t mips = uint32_t(levels.size());
    VkDeviceSize total = 0;
    for (const auto& l : levels) total += l.size();
    Buf staging;
    if (!makeBuffer(staging, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) return false;
    std::vector<VkBufferImageCopy> regions;
    VkDeviceSize at = 0;
    for (size_t i = 0; i < levels.size(); ++i) {
        std::memcpy(static_cast<uint8_t*>(staging.map) + at, levels[i].data(), levels[i].size());
        VkBufferImageCopy r{};
        r.bufferOffset = at;
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, uint32_t(i), 0, 1};
        r.imageExtent = {uint32_t(sizes[i].first), uint32_t(sizes[i].second), 1};
        regions.push_back(r);
        at += levels[i].size();
    }
    if (!makeImage(fontImg, uint32_t(width), uint32_t(height), mips, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) { freeBuffer(staging); return false; }
    VkCommandBuffer c = beginOneShot();
    barrier(c, fontImg, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    vkCmdCopyBufferToImage(c, staging.buffer, fontImg.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(regions.size()), regions.data());
    barrier(c, fontImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    endOneShot(c);
    freeBuffer(staging);
    setImageDescriptor(setCanvas, 0, fontImg.view, samplerFont);
    fontReady = true;
    return true;
}

void Renderer::draw(const float* vertices, size_t floatCount) {
    if (!inPresentPass || !fontReady || floatCount < 24) return;
    VkDeviceSize off = 0;
    const VkDeviceSize bytes = VkDeviceSize(floatCount) * sizeof(float);
    if (!reserveVertices(bytes, off)) return;
    std::memcpy(static_cast<uint8_t*>(frames[curFrame].data.map) + off, vertices, size_t(bytes));
    VkViewport vp{ovX, ovY, ovW, ovH, 0.0f, 1.0f};
    VkRect2D sc{{0, 0}, swapExtent};   // like the desktop build: the viewport places the menu, nothing is cut at its edge
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, canvasPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, plCanvas, 0, 1, &setCanvas, 0, nullptr);
    const float screen[2] = {ovVW, ovVH};
    vkCmdPushConstants(cmd, plCanvas, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof screen, screen);
    VkBuffer buffer = frames[curFrame].data.buffer;
    vkCmdBindVertexBuffers(cmd, 0, 1, &buffer, &off);
    vkCmdDraw(cmd, uint32_t(floatCount / 8), 1, 0, 0);
}

}  // namespace cb2vk
