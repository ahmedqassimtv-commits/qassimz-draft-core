// Draft Core engine (EffectDraft Suite) - Vulkan compute backend.
// Works on every vendor with a Vulkan 1.1 driver (NVIDIA, AMD, Intel, Qualcomm, ARM),
// on macOS/iOS through MoltenVK, and on machines without a GPU through lavapipe/SwiftShader.
#ifdef _WIN32
#define VK_USE_PLATFORM_WIN32_KHR
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#endif
#include <vulkan/vulkan.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

#include "qd/perf/Stages.h"
#include "qd/core/Log.h"
#include "qd/gpu/Gpu.h"
#include "qd_shaders.h" // generated: SPIR-V blobs for engine/shaders/*.comp

namespace qd::gpu {

namespace {

const char* vendorName(uint32_t id) {
    switch (id) {
        case 0x10DE: return "NVIDIA";
        case 0x1002: case 0x1022: return "AMD";
        case 0x8086: return "Intel";
        case 0x106B: return "Apple";
        case 0x5143: return "Qualcomm";
        case 0x13B5: return "ARM";
        case 0x1010: return "Imagination";
        case 0x10005: return "Software";
        default: return "Unknown";
    }
}

struct Instance {
    VkInstance handle = VK_NULL_HANDLE;
    bool ok = false;
    Instance() {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "FilmDraft Pro 2027";
        app.pEngineName = "Draft Core";
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo = &app;
#ifdef __APPLE__
        // MoltenVK is a "portability" implementation.
        const char* exts[] = {"VK_KHR_portability_enumeration"};
        ci.enabledExtensionCount = 1;
        ci.ppEnabledExtensionNames = exts;
        ci.flags |= 0x00000001; // VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR
#endif
        ok = vkCreateInstance(&ci, nullptr, &handle) == VK_SUCCESS;
        if (!ok) QD_WARN("Vulkan not available - GPU rendering disabled (CPU fallback)");
    }
    ~Instance() { if (handle) vkDestroyInstance(handle, nullptr); }
};

// Intentionally never destroyed: devices may outlive static destruction order at exit.
Instance& instance() {
    static Instance* inst = new Instance();
    return *inst;
}

std::vector<VkPhysicalDevice> physicalDevices() {
    if (!instance().ok) return {};
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance().handle, &n, nullptr);
    std::vector<VkPhysicalDevice> devs(n);
    vkEnumeratePhysicalDevices(instance().handle, &n, devs.data());
    return devs;
}

AdapterInfo describe(VkPhysicalDevice pd, int index) {
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(pd, &p);
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    AdapterInfo a;
    a.index = index;
    a.name = p.deviceName;
    a.software = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
    a.discrete = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    a.vendor = a.software ? "Software" : vendorName(p.vendorID);
    a.api = "Vulkan " + std::to_string(VK_VERSION_MAJOR(p.apiVersion)) + "." + std::to_string(VK_VERSION_MINOR(p.apiVersion));
    a.driver = std::to_string(p.driverVersion);
    for (uint32_t i = 0; i < mp.memoryHeapCount; ++i)
        if (mp.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) a.memoryBytes = std::max<uint64_t>(a.memoryBytes, mp.memoryHeaps[i].size);
    return a;
}

constexpr int kBindings = 5; // 4 textures + table

// Memory: textures live in device-local VRAM (fast for the kernels, and the big heap: a discrete card's
// host-visible device memory is often only a 256 MB BAR window). Uploads and downloads go through
// host-visible staging buffers and copy commands. With ReBAR / unified memory (a host-visible device-local
// heap as big as VRAM) textures are mapped directly instead: zero copy.
struct Core {
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties mem{};
    uint32_t deviceTypes = 0;   // bit mask of device-local memory types, best first in `devicePref`
    uint32_t hostTypes = 0;
    std::vector<uint32_t> devicePref, hostPref;
    bool zeroCopy = false;      // textures are host-visible device memory
    ~Core() { if (dev) vkDestroyDevice(dev, nullptr); }
};

struct Buffer {
    std::shared_ptr<Core> core;
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    void* mapped = nullptr;     // null for device-local (non zero-copy) buffers
    VkDeviceSize size = 0;
    bool host = false;          // staging / table buffer (host-visible)
    ~Buffer() {
        if (mapped) vkUnmapMemory(core->dev, mem);
        if (buf) vkDestroyBuffer(core->dev, buf, nullptr);
        if (mem) vkFreeMemory(core->dev, mem, nullptr);
    }
};
using BufferPtr = std::shared_ptr<Buffer>;

// Recycles buffers: allocating GPU memory costs milliseconds and every frame needs the same sizes again.
// A buffer comes back here when its last reference drops - after the GPU finished with it, since the
// in-flight list holds a reference until the fence - so reuse never races the queue.
struct BufferPool {
    std::mutex mutex;
    std::multimap<VkDeviceSize, Buffer*> free[2];  // [0] device, [1] host
    VkDeviceSize bytes[2] = {0, 0}, cap[2] = {0, 0};
    ~BufferPool() {
        for (auto& f : free)
            for (auto& [sz, b] : f) delete b;
    }
    Buffer* take(VkDeviceSize size, bool host) {
        std::lock_guard lk(mutex);
        auto& f = free[host ? 1 : 0];
        auto it = f.lower_bound(size);
        if (it == f.end() || it->first > size + size / 4) return nullptr;  // close fit only
        Buffer* b = it->second;
        bytes[host ? 1 : 0] -= it->first;
        f.erase(it);
        return b;
    }
    bool give(Buffer* b) {
        std::lock_guard lk(mutex);
        const int k = b->host ? 1 : 0;
        if (bytes[k] + b->size > cap[k]) return false;
        free[k].emplace(b->size, b);
        bytes[k] += b->size;
        return true;
    }
};

class VkTexture final : public Texture {
public:
    VkTexture(int w, int h, BufferPtr b) : buffer(std::move(b)) { m_w = w; m_h = h; }
    BufferPtr buffer;
};

struct Pipeline {
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

#ifdef _WIN32
// The pictures a window draws from the card. The window's side of Windows draws with Direct3D and cannot open what Vulkan
// makes, while Vulkan can open what Direct3D makes: so each picture is a Direct3D 11 texture on the same card, and the
// finished frame is copied into it there. A frame used to go to memory and back up again, twice over.
struct Shared {
    std::shared_ptr<Core> core;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    HANDLE handle = nullptr;  // of the older kind: it belongs to the texture and is not closed
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    int w = 0, h = 0;
    std::uint64_t serial = 0;
    std::size_t bytes() const { return std::size_t(w) * std::size_t(h) * 4; }
    Shared() = default;
    Shared(const Shared&) = delete;
    Shared& operator=(const Shared&) = delete;
    ~Shared() {
        if (image) vkDestroyImage(core->dev, image, nullptr);
        if (memory) vkFreeMemory(core->dev, memory, nullptr);
    }
};

struct SharedPool {
    std::mutex mutex;
    std::vector<std::unique_ptr<Shared>> free;
    std::size_t bytes = 0, cap = 0;  // of all there are, in use or waiting
    std::uint64_t serial = 0;
    std::unique_ptr<Shared> take(int w, int h) {
        std::lock_guard lock(mutex);
        const auto it = std::ranges::find_if(free, [&](const auto& s) { return s->w == w && s->h == h; });
        if (it == free.end()) return nullptr;
        auto out = std::move(*it);
        free.erase(it);
        return out;
    }
    void give(std::unique_ptr<Shared> s) {
        std::lock_guard lock(mutex);
        free.push_back(std::move(s));
    }
    void trimLocked() {
        for (const auto& s : free) bytes -= s->bytes();
        free.clear();
    }
};
#endif

class VulkanDevice final : public Device, public std::enable_shared_from_this<VulkanDevice> {
public:
    bool init(VkPhysicalDevice pd, int index) {
        m_info = describe(pd, index);
        m_core = std::make_shared<Core>();
        m_core->phys = pd;
        VkPhysicalDeviceMaintenance3Properties most{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES};
        VkPhysicalDeviceProperties2 all{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &most};
        vkGetPhysicalDeviceProperties2(pd, &all);
        m_largest = std::min<VkDeviceSize>(all.properties.limits.maxStorageBufferRange, most.maxMemoryAllocationSize);

        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qf.data());
        m_family = UINT32_MAX;
        // One that only computes, where the card has it: the other is where Windows draws every window, this program's too, and
        // a frame waited there behind them.
        for (const bool alone : {true, false})
            for (uint32_t i = 0; i < qn && m_family == UINT32_MAX; ++i)
                if ((qf[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && !(alone && (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT))) m_family = i;
        if (m_family == UINT32_MAX) return false;

        float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qci.queueFamilyIndex = m_family;
        qci.queueCount = 1;
        qci.pQueuePriorities = &prio;
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
#ifdef __APPLE__
        const char* dexts[] = {"VK_KHR_portability_subset"};
        dci.enabledExtensionCount = 1;
        dci.ppEnabledExtensionNames = dexts;
#endif
#ifdef _WIN32
        const char* shareWith[] = {VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME};
        const bool canShare = hasExtension(pd, shareWith[0]);
        if (canShare) dci.enabledExtensionCount = 1, dci.ppEnabledExtensionNames = shareWith;
#endif
        if (vkCreateDevice(pd, &dci, nullptr, &m_core->dev) != VK_SUCCESS) return false;
        vkGetDeviceQueue(m_core->dev, m_family, 0, &m_queue);

        if (!chooseMemory()) return false;

        VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpi.queueFamilyIndex = m_family;
        if (vkCreateCommandPool(m_core->dev, &cpi, nullptr, &m_cmdPool) != VK_SUCCESS) return false;
        VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cai.commandPool = m_cmdPool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(m_core->dev, &cai, &m_cmd) != VK_SUCCESS) return false;
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateFence(m_core->dev, &fci, nullptr, &m_fence) != VK_SUCCESS) return false;

        VkDescriptorSetLayoutBinding b[kBindings];
        for (int i = 0; i < kBindings; ++i)
            b[i] = {static_cast<uint32_t>(i), VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dl.bindingCount = kBindings;
        dl.pBindings = b;
        if (vkCreateDescriptorSetLayout(m_core->dev, &dl, nullptr, &m_setLayout) != VK_SUCCESS) return false;
        VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, 128};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &m_setLayout;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &pcr;
        if (vkCreatePipelineLayout(m_core->dev, &pl, nullptr, &m_pipeLayout) != VK_SUCCESS) return false;
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kMaxSets * kBindings};
        VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpi.maxSets = kMaxSets;
        dpi.poolSizeCount = 1;
        dpi.pPoolSizes = &ps;
        if (vkCreateDescriptorPool(m_core->dev, &dpi, nullptr, &m_descPool) != VK_SUCCESS) return false;

        m_pool = std::make_shared<BufferPool>();
        // Free textures kept for reuse: up to a quarter of a card's own memory (at most 1.5 GB), and 256 MB of staging.
        // A graphics unit inside the processor has none of its own: what it keeps is taken from every other program.
        m_pool->cap[0] = m_info.discrete ? std::min<VkDeviceSize>(std::max<uint64_t>(m_info.memoryBytes / 4, 256ull << 20), 1536ull << 20)
                                         : std::min<VkDeviceSize>(std::max<uint64_t>(m_info.memoryBytes / 8, 128ull << 20), 512ull << 20);
        m_pool->cap[1] = 256ull << 20;
        m_dummy = makeBuffer(64, true);
#ifdef _WIN32
        if (canShare && !m_info.software) openWindowsSide();
#endif
        QD_INFO("GPU: {} ({}, {}, {} MB, {})", m_info.name, m_info.vendor, m_info.api, m_info.memoryBytes >> 20,
                m_core->zeroCopy ? "zero-copy memory" : "VRAM + staging");
        return true;
    }

    ~VulkanDevice() override {
        if (!m_core || !m_core->dev) return;
        vkDeviceWaitIdle(m_core->dev);
        m_inFlight.clear();
        m_dummy.reset();
#ifdef _WIN32
        if (m_sharedPool) {
            std::lock_guard lock(m_sharedPool->mutex);
            m_sharedPool->trimLocked();
        }
#endif
        m_pool.reset();  // frees the recycled buffers (textures still alive delete themselves)
        for (auto& [name, p] : m_pipelines) {
            vkDestroyPipeline(m_core->dev, p.pipeline, nullptr);
            vkDestroyShaderModule(m_core->dev, p.module, nullptr);
        }
        vkDestroyDescriptorPool(m_core->dev, m_descPool, nullptr);
        vkDestroyPipelineLayout(m_core->dev, m_pipeLayout, nullptr);
        vkDestroyDescriptorSetLayout(m_core->dev, m_setLayout, nullptr);
        vkDestroyFence(m_core->dev, m_fence, nullptr);
        vkDestroyCommandPool(m_core->dev, m_cmdPool, nullptr);
    }

    const AdapterInfo& info() const override { return m_info; }

    TexturePtr create(int w, int h) override {
        const VkDeviceSize size = static_cast<VkDeviceSize>(w) * h * 16;
        auto b = makeBuffer(size, false);
        if (b->mapped) {
            std::memset(b->mapped, 0, size);
        } else {
            std::lock_guard lock(m_mutex);
            beginLocked();
            vkCmdFillBuffer(m_cmd, b->buf, 0, VK_WHOLE_SIZE, 0);
            barrierLocked();
            m_inFlight.push_back(b);
        }
        return std::make_shared<VkTexture>(w, h, std::move(b));
    }

    TexturePtr upload(const Image& img) override {
        perf::ScopedStage stage(perf::Stage::Upload);
        const VkDeviceSize size = static_cast<VkDeviceSize>(img.pixelCount()) * 16;
        auto b = makeBuffer(size, false);
        if (b->mapped) {
            std::memcpy(b->mapped, img.data(), size);
        } else {
            auto staging = makeBuffer(size, true);
            std::memcpy(staging->mapped, img.data(), size);
            std::lock_guard lock(m_mutex);
            beginLocked();
            VkBufferCopy region{0, 0, size};
            vkCmdCopyBuffer(m_cmd, staging->buf, b->buf, 1, &region);
            barrierLocked();
            m_inFlight.push_back(std::move(staging));
            m_inFlight.push_back(b);
        }
        return std::make_shared<VkTexture>(img.width(), img.height(), std::move(b));
    }

    TexturePtr createBytes(size_t bytes) override {
        auto b = makeBuffer(VkDeviceSize((bytes + 15) / 16 * 16), false);
        return std::make_shared<VkTexture>(int((bytes + 15) / 16), 1, std::move(b));
    }

    TexturePtr uploadBytes(const void* data, size_t bytes) override {
        return uploadFilled(bytes, [&](uint8_t* to) { std::memcpy(to, data, bytes); });
    }

    TexturePtr uploadFilled(size_t bytes, const std::function<void(uint8_t*)>& fill) override {
        perf::ScopedStage stage(perf::Stage::Upload);
        const VkDeviceSize size = VkDeviceSize((bytes + 15) / 16 * 16);
        auto b = makeBuffer(size, false);
        if (b->mapped) {
            fill(static_cast<uint8_t*>(b->mapped));
        } else {
            auto staging = makeBuffer(size, true);
            fill(static_cast<uint8_t*>(staging->mapped));
            std::lock_guard lock(m_mutex);
            beginLocked();
            VkBufferCopy region{0, 0, size};
            vkCmdCopyBuffer(m_cmd, staging->buf, b->buf, 1, &region);
            barrierLocked();
            m_inFlight.push_back(std::move(staging));
            m_inFlight.push_back(b);
        }
        return std::make_shared<VkTexture>(int(size / 16), 1, std::move(b));
    }

    void downloadBytes(Texture& tex, size_t bytes, const std::function<void(const uint8_t*)>& consume) override {
        auto& vt = static_cast<VkTexture&>(tex);
        if (vt.buffer->mapped) {
            finish();
            consume(static_cast<const uint8_t*>(vt.buffer->mapped));
            return;
        }
        const VkDeviceSize size = VkDeviceSize((bytes + 15) / 16 * 16);
        auto staging = makeBuffer(size, true);
        {
            std::lock_guard lock(m_mutex);
            beginLocked();
            VkBufferCopy region{0, 0, size};
            vkCmdCopyBuffer(m_cmd, vt.buffer->buf, staging->buf, 1, &region);
            barrierLocked();
            m_inFlight.push_back(vt.buffer);
            m_inFlight.push_back(staging);
            flushLocked();
        }
        consume(static_cast<const uint8_t*>(staging->mapped));
    }

    Image download(Texture& tex) override {
        perf::ScopedStage stage(perf::Stage::Download);
        auto& vt = static_cast<VkTexture&>(tex);
        Image out = Image::uninitialized(tex.width(), tex.height());  // every pixel is copied in
        const VkDeviceSize size = static_cast<VkDeviceSize>(out.pixelCount()) * 16;
        if (vt.buffer->mapped) {
            finish();
            std::memcpy(out.data(), vt.buffer->mapped, size);
            return out;
        }
        auto staging = makeBuffer(size, true);
        {
            std::lock_guard lock(m_mutex);
            beginLocked();
            VkBufferCopy region{0, 0, size};
            vkCmdCopyBuffer(m_cmd, vt.buffer->buf, staging->buf, 1, &region);
            barrierLocked();
            m_inFlight.push_back(vt.buffer);
            m_inFlight.push_back(staging);
            flushLocked();
        }
        std::memcpy(out.data(), staging->mapped, size);
        return out;
    }

    int kernelCount() const override { return static_cast<int>(std::size(kShaders)); }
    std::string kernelName(int index) const override { return index >= 0 && index < kernelCount() ? kShaders[index].name : ""; }
    void prepareKernel(int index) override {
        if (index < 0 || index >= kernelCount()) return;
        std::lock_guard lock(m_mutex);
        (void)pipeline(kShaders[index].name);
    }

    void dispatch(const Dispatch& d) override {
        std::lock_guard lock(m_mutex);
        Pipeline* p = pipeline(d.kernel);
        if (!p) return;
        if (m_setsUsed >= kMaxSets) flushLocked();
        beginLocked();
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = m_descPool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &m_setLayout;
        VkDescriptorSet set;
        check(vkAllocateDescriptorSets(m_core->dev, &ai, &set), "descriptor set");
        ++m_setsUsed;

        BufferPtr table = m_dummy;
        if (!d.table.empty()) {
            table = makeBuffer(d.table.size_bytes(), true);
            std::memcpy(table->mapped, d.table.data(), d.table.size_bytes());
        }
        VkDescriptorBufferInfo infos[kBindings];
        VkWriteDescriptorSet writes[kBindings];
        for (int i = 0; i < kBindings; ++i) {
            BufferPtr buf = m_dummy;
            if (i < 4 && i < static_cast<int>(d.textures.size()) && d.textures[i]) buf = static_cast<VkTexture*>(d.textures[i])->buffer;
            if (i == 4) buf = table;
            m_inFlight.push_back(buf); // keep alive until the GPU is done
            infos[i] = {buf->buf, 0, VK_WHOLE_SIZE};
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstSet = set;
            writes[i].dstBinding = static_cast<uint32_t>(i);
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[i].pBufferInfo = &infos[i];
        }
        vkUpdateDescriptorSets(m_core->dev, kBindings, writes, 0, nullptr);

        vkCmdBindPipeline(m_cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p->pipeline);
        vkCmdBindDescriptorSets(m_cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeLayout, 0, 1, &set, 0, nullptr);
        uint8_t pcData[128] = {0};
        std::memcpy(pcData, d.params, std::min<size_t>(d.paramsSize, 128));
        vkCmdPushConstants(m_cmd, m_pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 128, pcData);
        vkCmdDispatch(m_cmd, static_cast<uint32_t>(std::max(1, d.groupsX)), static_cast<uint32_t>(std::max(1, d.groupsY)), 1);
        barrierLocked();  // each kernel (and copy) sees the results of the previous one
    }

    void finish() override {
        std::lock_guard lock(m_mutex);
        flushLocked();
    }

    bool lost() const override { return m_lost.load(std::memory_order_relaxed); }
    void releaseIdleMemory() override {
        trimPool();
#ifdef _WIN32
        if (m_sharedPool) {
            std::lock_guard lock(m_sharedPool->mutex);
            m_sharedPool->trimLocked();
        }
#endif
    }

#ifdef _WIN32
    bool sharesWithWindows() const override { return m_sharedPool && !m_cannotShare.load(std::memory_order_relaxed); }

protected:
    std::shared_ptr<const Image::OnCard> share(Texture& packed, int w, int h) override {
        std::unique_ptr<Shared> s = m_sharedPool->take(w, h);
        if (!s) s = makeShared(w, h);
        if (!s) return nullptr;
        const BufferPtr from = static_cast<VkTexture&>(packed).buffer;
        {
            std::lock_guard lock(m_mutex);
            beginLocked();
            // What was in it is of no use, so its layout before is not either.
            turnLocked(s->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED);
            const VkBufferImageCopy all = wholeOf(w, h);
            vkCmdCopyBufferToImage(m_cmd, from->buf, s->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &all);
            turnLocked(s->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, m_family, VK_QUEUE_FAMILY_EXTERNAL);
            m_inFlight.push_back(from);
            flushLocked();  // whole before anybody is told of it
        }
        return std::make_shared<Kept>(weak_from_this(), m_sharedPool, std::move(s));
    }

private:
    // One picture in somebody's hands; its texture goes back to the pool with the last of them.
    class Kept final : public Image::OnCard {
    public:
        Kept(std::weak_ptr<VulkanDevice> device, std::shared_ptr<SharedPool> pool, std::unique_ptr<Shared> s)
            : m_device(std::move(device)), m_pool(std::move(pool)), m_shared(std::move(s)) {}
        ~Kept() override { m_pool->give(std::move(m_shared)); }
        Kept(const Kept&) = delete;
        Kept& operator=(const Kept&) = delete;
        void* handle() const override { return m_shared->handle; }
        std::uint64_t serial() const override { return m_shared->serial; }
        std::vector<std::uint8_t> pixels() const override {
            const auto device = m_device.lock();
            try {
                return device ? device->fetchShared(*m_shared) : std::vector<std::uint8_t>{};
            } catch (const std::exception& e) {
                QD_WARN("GPU: a picture could not be fetched: {}", e.what());
                return {};
            }
        }

    private:
        std::weak_ptr<VulkanDevice> m_device;
        std::shared_ptr<SharedPool> m_pool;
        std::unique_ptr<Shared> m_shared;
    };

    static VkBufferImageCopy wholeOf(int w, int h) {
        VkBufferImageCopy all{};
        all.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        all.imageExtent = {std::uint32_t(w), std::uint32_t(h), 1};
        return all;
    }
    void turnLocked(VkImage image, VkImageLayout from, VkImageLayout to, std::uint32_t giver, std::uint32_t taker) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcAccessMask = b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = giver;
        b.dstQueueFamilyIndex = taker;
        b.image = image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(m_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    }
    std::vector<std::uint8_t> fetchShared(const Shared& s) {
        auto staging = makeBuffer(VkDeviceSize(s.bytes()), true);
        {
            std::lock_guard lock(m_mutex);
            beginLocked();
            turnLocked(s.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_QUEUE_FAMILY_EXTERNAL, m_family);
            const VkBufferImageCopy all = wholeOf(s.w, s.h);
            vkCmdCopyImageToBuffer(m_cmd, s.image, VK_IMAGE_LAYOUT_GENERAL, staging->buf, 1, &all);
            turnLocked(s.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, m_family, VK_QUEUE_FAMILY_EXTERNAL);
            barrierLocked();
            m_inFlight.push_back(staging);
            flushLocked();
        }
        const auto* data = static_cast<const std::uint8_t*>(staging->mapped);
        return {data, data + s.bytes()};
    }

    static bool hasExtension(VkPhysicalDevice pd, const char* name) {
        std::uint32_t n = 0;
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, nullptr);
        std::vector<VkExtensionProperties> all(n);
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, all.data());
        return std::ranges::any_of(all, [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
    }

    static constexpr auto kHandleKind = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_KMT_BIT;

    // A Direct3D device on the very card Vulkan is on: a texture cannot be opened on another.
    void openWindowsSide() {
        using Microsoft::WRL::ComPtr;
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
        vkGetPhysicalDeviceProperties2(m_core->phys, &props);
        VkPhysicalDeviceExternalImageFormatInfo kind{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO, nullptr, kHandleKind};
        VkPhysicalDeviceImageFormatInfo2 what{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2, &kind};
        what.format = VK_FORMAT_R8G8B8A8_UNORM;
        what.type = VK_IMAGE_TYPE_2D;
        what.tiling = VK_IMAGE_TILING_OPTIMAL;
        what.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VkExternalImageFormatProperties shared{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
        VkImageFormatProperties2 answer{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, &shared};
        if (!id.deviceLUIDValid || vkGetPhysicalDeviceImageFormatProperties2(m_core->phys, &what, &answer) != VK_SUCCESS ||
            !(shared.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT)) {
            QD_INFO("GPU: this driver does not share pictures with windows; they go through memory");
            return;
        }
        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT i = 0; factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf()) == S_OK; ++i) {
            DXGI_ADAPTER_DESC1 d{};
            if (FAILED(adapter->GetDesc1(&d)) || std::memcmp(&d.AdapterLuid, id.deviceLUID, sizeof d.AdapterLuid) != 0) continue;
            if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                         D3D11_SDK_VERSION, &m_d3d, nullptr, nullptr)))
                return;
            m_sharedPool = std::make_shared<SharedPool>();
            m_sharedPool->cap = std::size_t(std::min<std::uint64_t>(m_info.memoryBytes / 6, std::uint64_t(1) << 30));
            QD_INFO("GPU: finished pictures stay on the card for the window (up to {} MB)", m_sharedPool->cap >> 20);
            return;
        }
    }

    // Null when there is no room for one more, and then this picture goes through memory; or when the driver would not, and
    // then all of them do from here on.
    std::unique_ptr<Shared> makeShared(int w, int h) {
        const std::size_t size = std::size_t(w) * std::size_t(h) * 4;
        auto s = std::make_unique<Shared>();
        {
            std::lock_guard lock(m_sharedPool->mutex);
            if (m_sharedPool->bytes + size > m_sharedPool->cap) m_sharedPool->trimLocked();  // those of another size
            if (m_sharedPool->bytes + size > m_sharedPool->cap) return nullptr;
            m_sharedPool->bytes += size;
            s->serial = ++m_sharedPool->serial;
        }
        s->core = m_core;
        s->w = w;
        s->h = h;
        if (fillShared(*s)) return s;
        {
            std::lock_guard lock(m_sharedPool->mutex);
            m_sharedPool->bytes -= size;
        }
        if (!m_cannotShare.exchange(true)) QD_WARN("GPU: a picture could not be shared with the window; they go through memory from here on");
        return nullptr;
    }
    bool fillShared(Shared& s) {
        using Microsoft::WRL::ComPtr;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = UINT(s.w);
        d.Height = UINT(s.h);
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        d.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
        ComPtr<IDXGIResource> resource;
        if (FAILED(m_d3d->CreateTexture2D(&d, nullptr, &s.texture)) || FAILED(s.texture.As(&resource)) || FAILED(resource->GetSharedHandle(&s.handle)) || !s.handle)
            return false;
        VkExternalMemoryImageCreateInfo from{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr, kHandleKind};
        VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &from};
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = VK_FORMAT_R8G8B8A8_UNORM;
        ici.extent = {std::uint32_t(s.w), std::uint32_t(s.h), 1};
        ici.mipLevels = ici.arrayLayers = 1;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(m_core->dev, &ici, nullptr, &s.image) != VK_SUCCESS) return false;
        VkMemoryRequirements need{};
        vkGetImageMemoryRequirements(m_core->dev, s.image, &need);
        std::uint32_t types = need.memoryTypeBits;
        const auto ask = reinterpret_cast<PFN_vkGetMemoryWin32HandlePropertiesKHR>(vkGetDeviceProcAddr(m_core->dev, "vkGetMemoryWin32HandlePropertiesKHR"));
        VkMemoryWin32HandlePropertiesKHR of{VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
        if (ask && ask(m_core->dev, kHandleKind, s.handle, &of) == VK_SUCCESS && (types & of.memoryTypeBits)) types &= of.memoryTypeBits;
        for (std::uint32_t type = 0; type < m_core->mem.memoryTypeCount; ++type) {
            if (!(types & (1u << type))) continue;
            VkMemoryDedicatedAllocateInfo own{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, s.image, VK_NULL_HANDLE};
            VkImportMemoryWin32HandleInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR, &own, kHandleKind, s.handle, nullptr};
            VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &import, need.size, type};
            if (vkAllocateMemory(m_core->dev, &mai, nullptr, &s.memory) == VK_SUCCESS)
                return vkBindImageMemory(m_core->dev, s.image, s.memory, 0) == VK_SUCCESS;
        }
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D11Device> m_d3d;
    std::shared_ptr<SharedPool> m_sharedPool;
    std::atomic<bool> m_cannotShare{false};
#endif

private:
    static constexpr uint32_t kMaxSets = 1024;

    void beginLocked() {
        if (m_recording) return;
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(m_cmd, &bi), "start of a batch");
        m_recording = true;
    }

    // Kernels and copies run in order: everything written so far is visible to what comes next.
    void barrierLocked() {
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT |
                           VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT;
        const VkPipelineStageFlags src = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
        const VkPipelineStageFlags dst = src | VK_PIPELINE_STAGE_HOST_BIT;
        vkCmdPipelineBarrier(m_cmd, src, dst, 0, 1, &mb, 0, nullptr, 0, nullptr);
    }

    // Picks the texture memory (device-local, or host-visible device-local when that heap is as big as VRAM)
    // and the staging memory (host-visible + coherent, cached when possible: downloads read it).
    bool chooseMemory() {
        auto& mp = m_core->mem;
        vkGetPhysicalDeviceMemoryProperties(m_core->phys, &mp);
        VkDeviceSize biggestDeviceHeap = 0;
        for (uint32_t h = 0; h < mp.memoryHeapCount; ++h)
            if (mp.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                biggestDeviceHeap = std::max(biggestDeviceHeap, mp.memoryHeaps[h].size);
        struct Cand { uint32_t type; int score; };
        std::vector<Cand> dev, host;
        bool zeroCopy = false;
        for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
            const auto f = mp.memoryTypes[i].propertyFlags;
            const VkDeviceSize heap = mp.memoryHeaps[mp.memoryTypes[i].heapIndex].size;
            const bool local = f & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            const bool visible = (f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) && (f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            if (local) {
                // ReBAR / unified memory: the host sees (nearly) all of VRAM.
                const bool bigWindow = visible && heap >= biggestDeviceHeap * 3 / 4 && heap >= (1ull << 30);
                dev.push_back({i, bigWindow ? 3 : visible ? 1 : 2});
                zeroCopy = zeroCopy || bigWindow;
            }
            if (visible) host.push_back({i, (f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT ? 2 : 1) + (local ? 0 : 4)});
        }
        auto order = [](std::vector<Cand>& v, std::vector<uint32_t>& out, uint32_t& mask) {
            std::stable_sort(v.begin(), v.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });
            for (const auto& c : v) { out.push_back(c.type); mask |= 1u << c.type; }
        };
        order(dev, m_core->devicePref, m_core->deviceTypes);
        order(host, m_core->hostPref, m_core->hostTypes);
        if (m_core->hostPref.empty()) return false;  // staging is mandatory
        if (m_core->devicePref.empty()) {             // software rasterisers: one host heap for everything
            m_core->devicePref = m_core->hostPref;
            m_core->deviceTypes = m_core->hostTypes;
            zeroCopy = true;
        }
        // QD_GPU_STAGING=1 forces the VRAM + staging path (tests it on drivers that would map everything).
        if (const char* e = std::getenv("QD_GPU_STAGING"); e && e[0] == '1') zeroCopy = false;
        m_core->zeroCopy = zeroCopy;
        return true;
    }

    void flushLocked() {
        needDevice();
        // Also when the driver refuses: the batch is over then too, and what it held must not pile up.
        struct Over {
            VulkanDevice& d;
            ~Over() {
                vkResetDescriptorPool(d.m_core->dev, d.m_descPool, 0);
                d.m_setsUsed = 0;
                d.m_inFlight.clear();
            }
        } over{*this};
        if (m_recording) {
            m_recording = false;  // whatever happens to it, this batch is over
            check(vkEndCommandBuffer(m_cmd), "end of a batch");
            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            si.commandBufferCount = 1;
            si.pCommandBuffers = &m_cmd;
            check(vkQueueSubmit(m_queue, 1, &si, m_fence), "submit");
            check(vkWaitForFences(m_core->dev, 1, &m_fence, VK_TRUE, UINT64_MAX), "wait");
            check(vkResetFences(m_core->dev, 1, &m_fence), "fence");
            vkResetCommandBuffer(m_cmd, 0);
        }
    }

    // host = staging/table buffer (always mapped); otherwise a texture (mapped only with zero-copy memory).
    BufferPtr makeBuffer(VkDeviceSize size, bool host) {
        needDevice();
        size = std::max<VkDeviceSize>(size, 16);
        // A kernel sees the whole of a buffer. Some cards let it see 128 MB, which a DCI 4K frame is over.
        if (size > m_largest) throw DeviceError("the picture is larger than this graphics card can work on (" + std::to_string(size >> 20) + " MB)");
        std::weak_ptr<BufferPool> pool = m_pool;
        auto recycle = [pool](Buffer* b) {
            if (auto p = pool.lock(); p && p->give(b)) return;
            delete b;
        };
        if (m_pool) {
            if (Buffer* b = m_pool->take(size, host)) return BufferPtr(b, recycle);
        }
        const bool mapped = host || m_core->zeroCopy;
        auto b = std::unique_ptr<Buffer>(new Buffer);
        b->core = m_core;
        b->size = size;
        b->host = host;
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = size;
        bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        check(vkCreateBuffer(m_core->dev, &bci, nullptr, &b->buf), "buffer");
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(m_core->dev, b->buf, &req);
        const auto& pref = host ? m_core->hostPref : m_core->devicePref;
        const auto allocate = [&] {
            VkResult r = VK_ERROR_OUT_OF_DEVICE_MEMORY;
            for (uint32_t type : pref) {
                if (!(req.memoryTypeBits & (1u << type))) continue;
                const auto f = m_core->mem.memoryTypes[type].propertyFlags;
                if (mapped && !(f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) continue;
                VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                mai.allocationSize = req.size;
                mai.memoryTypeIndex = type;
                r = vkAllocateMemory(m_core->dev, &mai, nullptr, &b->mem);
                if (r == VK_SUCCESS || r == VK_ERROR_DEVICE_LOST) break;
                // That heap is full: drop the recycled buffers and try once more before the next type.
                if (m_pool) trimPool();
                r = vkAllocateMemory(m_core->dev, &mai, nullptr, &b->mem);
                if (r == VK_SUCCESS) break;
            }
            return r;
        };
        VkResult r = allocate();
        if (r != VK_SUCCESS && r != VK_ERROR_DEVICE_LOST && !host) {
            // What the running batch still holds is given back once it is done. (A staging or table buffer is asked for in
            // the middle of recording a kernel, where the batch cannot be ended.)
            finish();
            if (m_pool) trimPool();
            r = allocate();
        }
        if (r == VK_ERROR_DEVICE_LOST) check(r, "allocation");
        if (r != VK_SUCCESS) {
            QD_WARN("GPU out of memory allocating {} MB", size >> 20);
            throw std::bad_alloc();
        }
        check(vkBindBufferMemory(m_core->dev, b->buf, b->mem, 0), "bind");
        if (mapped) check(vkMapMemory(m_core->dev, b->mem, 0, VK_WHOLE_SIZE, 0, &b->mapped), "map");
        return BufferPtr(b.release(), recycle);
    }

    // Every answer of the driver is read. One that means the card is gone is remembered: nothing it holds is of use.
    void check(VkResult r, const char* what) {
        if (r == VK_SUCCESS) return;
        if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_OUT_OF_HOST_MEMORY) throw std::bad_alloc();
        if (r == VK_ERROR_DEVICE_LOST) m_lost.store(true, std::memory_order_relaxed);
        QD_ERROR("GPU: {} failed ({})", what, int(r));
        throw DeviceError(r == VK_ERROR_DEVICE_LOST ? "the graphics device was reset" : std::string("the graphics driver refused: ") + what);
    }
    void needDevice() const {
        if (m_lost.load(std::memory_order_relaxed)) throw DeviceError("the graphics device was reset");
    }

    void trimPool() {
        std::lock_guard lk(m_pool->mutex);
        for (int k = 0; k < 2; ++k) {
            for (auto& [sz, b] : m_pool->free[k]) delete b;
            m_pool->free[k].clear();
            m_pool->bytes[k] = 0;
        }
    }

    Pipeline* pipeline(const std::string& name) {
        if (auto it = m_pipelines.find(name); it != m_pipelines.end()) return &it->second;
        const ShaderBlob* blob = findShader(name);
        if (!blob) { QD_ERROR("GPU kernel '{}' not found", name); return nullptr; }
        Pipeline p;
        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sm.codeSize = blob->size * sizeof(uint32_t);
        sm.pCode = blob->code;
        check(vkCreateShaderModule(m_core->dev, &sm, nullptr, &p.module), "kernel");
        VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cp.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        cp.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cp.stage.module = p.module;
        cp.stage.pName = "main";
        cp.layout = m_pipeLayout;
        if (vkCreateComputePipelines(m_core->dev, VK_NULL_HANDLE, 1, &cp, nullptr, &p.pipeline) != VK_SUCCESS) {
            QD_ERROR("GPU kernel '{}' failed to compile on this driver", name);
            vkDestroyShaderModule(m_core->dev, p.module, nullptr);
            return nullptr;
        }
        return &(m_pipelines[name] = p);
    }

    AdapterInfo m_info;
    std::shared_ptr<Core> m_core;
    uint32_t m_family = 0;
    VkQueue m_queue = VK_NULL_HANDLE;
    VkCommandPool m_cmdPool = VK_NULL_HANDLE;
    VkCommandBuffer m_cmd = VK_NULL_HANDLE;
    VkFence m_fence = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_pipeLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descPool = VK_NULL_HANDLE;
    std::map<std::string, Pipeline> m_pipelines;
    std::vector<BufferPtr> m_inFlight;
    std::shared_ptr<BufferPool> m_pool;
    BufferPtr m_dummy;
    uint32_t m_setsUsed = 0;
    bool m_recording = false;
    std::atomic<bool> m_lost{false};
    VkDeviceSize m_largest = VkDeviceSize(128) << 20;  // the most a kernel can be given in one buffer
    std::recursive_mutex m_mutex;
};

} // namespace

std::vector<AdapterInfo> enumerateAdapters() {
    std::vector<AdapterInfo> out;
    auto devs = physicalDevices();
    for (size_t i = 0; i < devs.size(); ++i) out.push_back(describe(devs[i], static_cast<int>(i)));
    return out;
}

DevicePtr createDevice(int index) {
    const auto devs = physicalDevices();
    if (index >= static_cast<int>(devs.size())) return nullptr;
    std::vector<int> order{index};
    if (index < 0) order = adapterOrder(enumerateAdapters());
    for (const int i : order) {
        if (i >= static_cast<int>(devs.size())) continue;
        auto d = std::make_shared<VulkanDevice>();
        try {
            if (d->init(devs[static_cast<size_t>(i)], i)) return d;
            QD_WARN("GPU: {} cannot be used", describe(devs[static_cast<size_t>(i)], i).name);
        } catch (const std::exception& e) {  // a driver that answers and then has no memory to give, or goes away
            QD_WARN("GPU: {} cannot be used: {}", describe(devs[static_cast<size_t>(i)], i).name, e.what());
        }
    }
    return nullptr;
}

} // namespace qd::gpu
