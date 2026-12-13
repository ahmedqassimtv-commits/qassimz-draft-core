// Draft Core engine (Qassimz Draft) - Vulkan compute backend.
// Works on every vendor with a Vulkan 1.1 driver (NVIDIA, AMD, Intel, Qualcomm, ARM),
// on macOS/iOS through MoltenVK, and on machines without a GPU through lavapipe/SwiftShader.
#include <vulkan/vulkan.h>

#include <cstring>
#include <map>
#include <mutex>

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
        app.pApplicationName = "Qassimz Draft";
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

struct Core {
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    uint32_t memType = 0;
    ~Core() { if (dev) vkDestroyDevice(dev, nullptr); }
};

struct Buffer {
    std::shared_ptr<Core> core;
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    void* mapped = nullptr;
    VkDeviceSize size = 0;
    ~Buffer() {
        if (mapped) vkUnmapMemory(core->dev, mem);
        if (buf) vkDestroyBuffer(core->dev, buf, nullptr);
        if (mem) vkFreeMemory(core->dev, mem, nullptr);
    }
};
using BufferPtr = std::shared_ptr<Buffer>;

class VkTexture final : public Texture {
public:
    VkTexture(int w, int h, BufferPtr b) : buffer(std::move(b)) { m_w = w; m_h = h; }
    BufferPtr buffer;
};

struct Pipeline {
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

class VulkanDevice final : public Device {
public:
    bool init(VkPhysicalDevice pd, int index) {
        m_info = describe(pd, index);
        m_core = std::make_shared<Core>();
        m_core->phys = pd;

        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qf.data());
        m_family = UINT32_MAX;
        for (uint32_t i = 0; i < qn; ++i)
            if (qf[i].queueFlags & VK_QUEUE_COMPUTE_BIT) { m_family = i; break; }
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
        if (vkCreateDevice(pd, &dci, nullptr, &m_core->dev) != VK_SUCCESS) return false;
        vkGetDeviceQueue(m_core->dev, m_family, 0, &m_queue);

        // Memory: host-visible + coherent; prefer device-local too (ReBAR / unified memory = zero-copy).
        VkPhysicalDeviceMemoryProperties mp;
        vkGetPhysicalDeviceMemoryProperties(pd, &mp);
        int best = -1, bestScore = -1;
        for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
            auto f = mp.memoryTypes[i].propertyFlags;
            if (!(f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) || !(f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) continue;
            int score = (f & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ? 2 : 1;
            if (score > bestScore) { best = static_cast<int>(i); bestScore = score; }
        }
        if (best < 0) return false;
        m_core->memType = static_cast<uint32_t>(best);

        VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpi.queueFamilyIndex = m_family;
        vkCreateCommandPool(m_core->dev, &cpi, nullptr, &m_cmdPool);
        VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cai.commandPool = m_cmdPool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        vkAllocateCommandBuffers(m_core->dev, &cai, &m_cmd);
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        vkCreateFence(m_core->dev, &fci, nullptr, &m_fence);

        VkDescriptorSetLayoutBinding b[kBindings];
        for (int i = 0; i < kBindings; ++i)
            b[i] = {static_cast<uint32_t>(i), VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dl.bindingCount = kBindings;
        dl.pBindings = b;
        vkCreateDescriptorSetLayout(m_core->dev, &dl, nullptr, &m_setLayout);
        VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, 128};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &m_setLayout;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &pcr;
        vkCreatePipelineLayout(m_core->dev, &pl, nullptr, &m_pipeLayout);
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kMaxSets * kBindings};
        VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpi.maxSets = kMaxSets;
        dpi.poolSizeCount = 1;
        dpi.pPoolSizes = &ps;
        vkCreateDescriptorPool(m_core->dev, &dpi, nullptr, &m_descPool);

        m_dummy = makeBuffer(64);
        QD_INFO("GPU: {} ({}, {}, {} MB)", m_info.name, m_info.vendor, m_info.api, m_info.memoryBytes >> 20);
        return true;
    }

    ~VulkanDevice() override {
        if (!m_core || !m_core->dev) return;
        vkDeviceWaitIdle(m_core->dev);
        m_inFlight.clear();
        m_dummy.reset();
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
        auto b = makeBuffer(static_cast<VkDeviceSize>(w) * h * 16);
        std::memset(b->mapped, 0, b->size);
        return std::make_shared<VkTexture>(w, h, std::move(b));
    }

    TexturePtr upload(const Image& img) override {
        auto b = makeBuffer(static_cast<VkDeviceSize>(img.pixelCount()) * 16);
        std::memcpy(b->mapped, img.data(), img.pixelCount() * 16);
        return std::make_shared<VkTexture>(img.width(), img.height(), std::move(b));
    }

    Image download(Texture& tex) override {
        finish();
        Image out(tex.width(), tex.height());
        std::memcpy(out.data(), static_cast<VkTexture&>(tex).buffer->mapped, out.pixelCount() * 16);
        return out;
    }

    void dispatch(const Dispatch& d) override {
        std::lock_guard lock(m_mutex);
        Pipeline* p = pipeline(d.kernel);
        if (!p) return;
        if (m_setsUsed >= kMaxSets) flushLocked();
        if (!m_recording) {
            VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            vkBeginCommandBuffer(m_cmd, &bi);
            m_recording = true;
        }
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = m_descPool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &m_setLayout;
        VkDescriptorSet set;
        vkAllocateDescriptorSets(m_core->dev, &ai, &set);
        ++m_setsUsed;

        BufferPtr table = m_dummy;
        if (!d.table.empty()) {
            table = makeBuffer(d.table.size_bytes());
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
        // Each kernel sees the results of the previous one.
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(m_cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    }

    void finish() override {
        std::lock_guard lock(m_mutex);
        flushLocked();
    }

private:
    static constexpr uint32_t kMaxSets = 1024;

    void flushLocked() {
        if (m_recording) {
            vkEndCommandBuffer(m_cmd);
            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            si.commandBufferCount = 1;
            si.pCommandBuffers = &m_cmd;
            vkQueueSubmit(m_queue, 1, &si, m_fence);
            vkWaitForFences(m_core->dev, 1, &m_fence, VK_TRUE, UINT64_MAX);
            vkResetFences(m_core->dev, 1, &m_fence);
            vkResetCommandBuffer(m_cmd, 0);
            m_recording = false;
        }
        vkResetDescriptorPool(m_core->dev, m_descPool, 0);
        m_setsUsed = 0;
        m_inFlight.clear();
    }

    BufferPtr makeBuffer(VkDeviceSize size) {
        auto b = std::make_shared<Buffer>();
        b->core = m_core;
        b->size = std::max<VkDeviceSize>(size, 16);
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = b->size;
        bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        vkCreateBuffer(m_core->dev, &bci, nullptr, &b->buf);
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(m_core->dev, b->buf, &req);
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = m_core->memType;
        if (vkAllocateMemory(m_core->dev, &mai, nullptr, &b->mem) != VK_SUCCESS) {
            QD_ERROR("GPU out of memory allocating {} MB", size >> 20);
            throw std::bad_alloc();
        }
        vkBindBufferMemory(m_core->dev, b->buf, b->mem, 0);
        vkMapMemory(m_core->dev, b->mem, 0, VK_WHOLE_SIZE, 0, &b->mapped);
        return b;
    }

    Pipeline* pipeline(const std::string& name) {
        if (auto it = m_pipelines.find(name); it != m_pipelines.end()) return &it->second;
        const ShaderBlob* blob = findShader(name);
        if (!blob) { QD_ERROR("GPU kernel '{}' not found", name); return nullptr; }
        Pipeline p;
        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sm.codeSize = blob->size * sizeof(uint32_t);
        sm.pCode = blob->code;
        vkCreateShaderModule(m_core->dev, &sm, nullptr, &p.module);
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
    BufferPtr m_dummy;
    uint32_t m_setsUsed = 0;
    bool m_recording = false;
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
    auto devs = physicalDevices();
    if (devs.empty()) return nullptr;
    if (index < 0) {
        int bestScore = -1;
        for (size_t i = 0; i < devs.size(); ++i) {
            AdapterInfo a = describe(devs[i], static_cast<int>(i));
            int score = a.discrete ? 3 : a.software ? 1 : 2;
            if (score > bestScore) { bestScore = score; index = static_cast<int>(i); }
        }
    }
    if (index >= static_cast<int>(devs.size())) return nullptr;
    auto d = std::make_shared<VulkanDevice>();
    if (!d->init(devs[static_cast<size_t>(index)], index)) return nullptr;
    return d;
}

} // namespace qd::gpu
