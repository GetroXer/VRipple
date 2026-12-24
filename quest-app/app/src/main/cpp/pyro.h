// Video con PyroWave (https://github.com/Themaister/pyrowave, MIT): la GPU del Quest descomprime cada cuadro con Vulkan y
// lo deja en memoria compartida (AHardwareBuffer), que la sala muestra como cualquier otro video. Solo por el cable USB-C
// (ver «PyroWave» en mac/renderer/main.swift). Con ideas de Quest3-Pyrowave (https://github.com/JMS1717/Quest3-Pyrowave, MIT).
#pragma once
#include "pyro_cola.h"
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>
#include <android/hardware_buffer.h>
#include <condition_variable>
#include <pyrowave.h>

static const uint32_t PYRO_VERT[] = {
#include "pyro_vert.inc"
};
static const uint32_t PYRO_FRAG[] = {
#include "pyro_frag.inc"
};

/// El dispositivo de Vulkan: uno solo, hasta que se cierra la app
struct PyroGpu {
    VkApplicationInfo appInfo{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkInstanceCreateInfo instInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    VkDeviceCreateInfo devInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    VkDeviceQueueGlobalPriorityCreateInfoKHR low{VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_KHR};
    const char *exts[3] = {VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME, nullptr};
    float priority = 1;
    VkInstance inst = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    float nsPerTick = 1;
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID ahbProps = nullptr;
    pyrowave_device pyro = nullptr;
    std::mutex lock;   // PyroWave no se puede usar desde dos hilos a la vez

    /// Lo necesario para PyroWave (Vulkan 1.3); null si este visor no puede
    static PyroGpu *get() {
        static PyroGpu *g = [] { auto *p = new PyroGpu(); return p->init() ? p : nullptr; }();
        return g;
    }
    uint32_t memoryType(uint32_t bits, VkMemoryPropertyFlags want) const {
        VkPhysicalDeviceMemoryProperties m; vkGetPhysicalDeviceMemoryProperties(phys, &m);
        for (uint32_t i = 0; i < m.memoryTypeCount; i++) if ((bits >> i & 1) && (m.memoryTypes[i].propertyFlags & want) == want) return i;
        return UINT32_MAX;
    }
private:
    bool fail(const char *what) { sendLog("PyroWave: no disponible en este visor (%s)", what); return false; }
    bool init() {
        appInfo.pApplicationName = "VRipple"; appInfo.apiVersion = VK_API_VERSION_1_3;
        instInfo.pApplicationInfo = &appInfo;
        if (vkCreateInstance(&instInfo, nullptr, &inst) != VK_SUCCESS) return fail("Vulkan");
        uint32_t n = 1;
        vkEnumeratePhysicalDevices(inst, &n, &phys);
        if (!n || !phys) return fail("GPU");
        VkPhysicalDeviceProperties props; vkGetPhysicalDeviceProperties(phys, &props);
        if (props.apiVersion < VK_API_VERSION_1_3) return fail("Vulkan 1.3");
        nsPerTick = props.limits.timestampPeriod;
        // Se activa todo lo que la GPU sabe hacer: PyroWave elige según eso
        f2.pNext = &f11; f11.pNext = &f12; f12.pNext = &f13;
        vkGetPhysicalDeviceFeatures2(phys, &f2);
        f2.features.robustBufferAccess = VK_FALSE; f13.robustImageAccess = VK_FALSE;   // (más lento, y no hace falta)
        uint32_t qn = 0; vkGetPhysicalDeviceQueueFamilyProperties(phys, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> q(qn); vkGetPhysicalDeviceQueueFamilyProperties(phys, &qn, q.data());
        const VkQueueFlags need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        while (family < qn && (q[family].queueFlags & need) != need) family++;
        if (family == qn) return fail("cola");
        queueInfo.queueFamilyIndex = family; queueInfo.queueCount = 1; queueInfo.pQueuePriorities = &priority;
        devInfo.pNext = &f2; devInfo.queueCreateInfoCount = 1; devInfo.pQueueCreateInfos = &queueInfo;
        devInfo.enabledExtensionCount = 2; devInfo.ppEnabledExtensionNames = exts;
        // Decodificar con menos prioridad que dibujar: si coinciden, la GPU atiende primero la imagen que va al visor
        // (si no, ese cuadro llegaba tarde y se repetía el anterior: tironcitos)
        uint32_t en = 0; vkEnumerateDeviceExtensionProperties(phys, nullptr, &en, nullptr);
        std::vector<VkExtensionProperties> have(en); vkEnumerateDeviceExtensionProperties(phys, nullptr, &en, have.data());
        for (const char *name : {VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME, VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME})
            for (auto &x : have) if (!exts[2] && !strcmp(x.extensionName, name)) exts[2] = name;
        low.globalPriority = VK_QUEUE_GLOBAL_PRIORITY_LOW_KHR;
        if (exts[2]) { queueInfo.pNext = &low; devInfo.enabledExtensionCount = 3; }
        VkResult made = vkCreateDevice(phys, &devInfo, nullptr, &dev);
        if (made != VK_SUCCESS && exts[2]) {   // sin permiso para elegirla: como siempre
            queueInfo.pNext = nullptr; devInfo.enabledExtensionCount = 2;
            made = vkCreateDevice(phys, &devInfo, nullptr, &dev);
        }
        if (made != VK_SUCCESS) return fail("dispositivo");
        sendLog("PyroWave: prioridad de la GPU para decodificar: %s", queueInfo.pNext ? "baja" : "normal");
        vkGetDeviceQueue(dev, family, 0, &queue);
        ahbProps = (PFN_vkGetAndroidHardwareBufferPropertiesANDROID)vkGetDeviceProcAddr(dev, "vkGetAndroidHardwareBufferPropertiesANDROID");
        if (!ahbProps) return fail("memoria compartida");
        pyrowave_device_create_info pi{};
        pi.GetInstanceProcAddr = vkGetInstanceProcAddr;
        pi.instance = inst; pi.physical_device = phys; pi.device = dev;
        pi.instance_create_info = &instInfo; pi.device_create_info = &devInfo;
        if (pyrowave_create_device(&pi, &pyro) != PYROWAVE_SUCCESS) return fail("biblioteca");
        pyrowave_device_set_queue_type(pyro, VK_QUEUE_COMPUTE_BIT);
        LOGI("PyroWave: %s, Vulkan %u.%u", props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion));
        return true;
    }
};

/// Decodificador para un tamaño de video. La red le da cuadros (push), un hilo propio los descomprime y la sala toma el
/// que toca (latch, ver pyro_cola.h). Nadie espera a nadie: si llega otro antes de empezar con uno, ese se saltea.
class PyroVideo {
public:
    const int w, h;
    static std::shared_ptr<PyroVideo> create(int w, int h) {
        PyroGpu *g = PyroGpu::get();
        if (!g) return nullptr;
        std::shared_ptr<PyroVideo> v(new PyroVideo(g, w, h));
        if (!v->init()) { sendLog("PyroWave: no se pudo preparar el decodificador a %dx%d", w, h); return nullptr; }
        v->worker = std::thread([p = v.get()] { p->loop(); });
        return v;
    }
    ~PyroVideo() {
        { std::lock_guard<std::mutex> lk(m); quit = true; }
        cv.notify_all();
        if (worker.joinable()) worker.join();
        std::lock_guard<std::mutex> lk(g->lock);
        vkDeviceWaitIdle(g->dev);
        if (decoder) pyrowave_decoder_destroy(decoder);
        for (Slot &s : slots) {
            vkDestroyFramebuffer(g->dev, s.fb, nullptr); s.img.destroy(g->dev);
            if (s.ahb) AHardwareBuffer_release(s.ahb);
        }
        for (Image &p : planes) p.destroy(g->dev);
        vkDestroyPipeline(g->dev, pipeline, nullptr); vkDestroyPipelineLayout(g->dev, layout, nullptr);
        vkDestroyRenderPass(g->dev, pass, nullptr); vkDestroyDescriptorPool(g->dev, descPool, nullptr);
        vkDestroyDescriptorSetLayout(g->dev, setLayout, nullptr); vkDestroySampler(g->dev, sampler, nullptr);
        vkDestroyQueryPool(g->dev, times, nullptr); vkDestroyFence(g->dev, fence, nullptr); vkDestroyCommandPool(g->dev, cmdPool, nullptr);
    }

    void push(const uint8_t *p, size_t n, uint32_t pid) {
        { std::lock_guard<std::mutex> lk(m); if (hasNext) skipped++; next.assign(p, p + n); nextPid = pid; hasNext = true; }
        cv.notify_one();
    }
    bool broken() const { return failed; }

    // --- Desde el hilo que dibuja ---
    /// El cuadro nuevo, si hay (su imagen de EGL se crea la primera vez y se reusa)
    EGLImageKHR latch(EGLDisplay d, PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC toClient, PFNEGLCREATEIMAGEKHRPROC make, uint32_t &pid) {
        std::lock_guard<std::mutex> lk(m);
        int drop;
        const int i = queue.pop(drop);
        if (drop >= 0) slots[drop].busy = false;
        if (i < 0) return EGL_NO_IMAGE_KHR;
        Slot &s = slots[i];
        if (s.egl == EGL_NO_IMAGE_KHR) {
            const EGLint attr[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
            s.egl = make(d, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, toClient(s.ahb), attr);
        }
        if (s.egl == EGL_NO_IMAGE_KHR) { s.busy = false; return EGL_NO_IMAGE_KHR; }
        shown.push_back(i);
        while (shown.size() > 3) { slots[shown.front()].busy = false; shown.pop_front(); }   // (la GPU ya terminó con las de hace varios cuadros)
        pid = s.pid;
        return s.egl;
    }
    void releaseEgl(EGLDisplay d, PFNEGLDESTROYIMAGEKHRPROC destroy) {
        std::lock_guard<std::mutex> lk(m);
        for (Slot &s : slots) if (s.egl != EGL_NO_IMAGE_KHR) { destroy(d, s.egl); s.egl = EGL_NO_IMAGE_KHR; }
    }

private:
    struct Image {
        VkImage img = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE;
        void destroy(VkDevice d) { vkDestroyImageView(d, view, nullptr); vkDestroyImage(d, img, nullptr); vkFreeMemory(d, mem, nullptr); }
    };
    struct Slot {
        AHardwareBuffer *ahb = nullptr; Image img; VkFramebuffer fb = VK_NULL_HANDLE;
        EGLImageKHR egl = EGL_NO_IMAGE_KHR; bool busy = false, used = false; uint32_t pid = 0;
    };
    PyroGpu *g;
    static const int SLOTS = 6;
    Slot slots[SLOTS];   // 3 que puede estar leyendo la sala, 2 esperando y 1 en la que se escribe
    Image planes[3];
    pyrowave_decoder decoder = nullptr;
    pyrowave_gpu_buffers buffers{};
    VkCommandPool cmdPool = VK_NULL_HANDLE; VkCommandBuffer cmd = VK_NULL_HANDLE; VkFence fence = VK_NULL_HANDLE; VkQueryPool times = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE; VkDescriptorSetLayout setLayout = VK_NULL_HANDLE; VkDescriptorPool descPool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE; VkRenderPass pass = VK_NULL_HANDLE; VkPipelineLayout layout = VK_NULL_HANDLE; VkPipeline pipeline = VK_NULL_HANDLE;
    std::thread worker;
    std::mutex m;
    std::condition_variable cv;
    std::vector<uint8_t> next;
    uint32_t nextPid = 0;
    bool hasNext = false, quit = false, planesUsed = false;
    std::atomic<bool> failed{false};
    PyroQueue queue;
    int skipped = 0;
    std::deque<int> shown;

    PyroVideo(PyroGpu *gpu, int width, int height) : w(width), h(height), g(gpu) {}

    bool bind(Image &im, VkFormat f, VkMemoryPropertyFlags want, const void *next, VkDeviceSize size, uint32_t bits) {
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, next, size, g->memoryType(bits, want)};
        if (ai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(g->dev, &ai, nullptr, &im.mem) != VK_SUCCESS || vkBindImageMemory(g->dev, im.img, im.mem, 0) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = im.img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = f; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        return vkCreateImageView(g->dev, &vi, nullptr, &im.view) == VK_SUCCESS;
    }
    bool image(Image &im, VkFormat f, int iw, int ih, VkImageUsageFlags usage, const void *next = nullptr) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, next};
        ci.imageType = VK_IMAGE_TYPE_2D; ci.format = f; ci.extent = {(uint32_t)iw, (uint32_t)ih, 1}; ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL; ci.usage = usage;
        return vkCreateImage(g->dev, &ci, nullptr, &im.img) == VK_SUCCESS;
    }
    bool initSlot(Slot &s) {
        AHardwareBuffer_Desc d{};
        d.width = w; d.height = h; d.layers = 1; d.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
        d.usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT;
        if (AHardwareBuffer_allocate(&d, &s.ahb) != 0) return false;
        VkAndroidHardwareBufferPropertiesANDROID ap{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};
        if (g->ahbProps(g->dev, s.ahb, &ap) != VK_SUCCESS) return false;
        VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr, VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID};
        if (!image(s.img, VK_FORMAT_R8G8B8A8_UNORM, w, h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, &ext)) return false;
        VkImportAndroidHardwareBufferInfoANDROID imp{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID, nullptr, s.ahb};
        VkMemoryDedicatedAllocateInfo ded{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, &imp, s.img.img, VK_NULL_HANDLE};
        if (!bind(s.img, VK_FORMAT_R8G8B8A8_UNORM, 0, &ded, ap.allocationSize, ap.memoryTypeBits)) return false;
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = pass; fi.attachmentCount = 1; fi.pAttachments = &s.img.view; fi.width = w; fi.height = h; fi.layers = 1;
        return vkCreateFramebuffer(g->dev, &fi, nullptr, &s.fb) == VK_SUCCESS;
    }
    bool init() {
        std::lock_guard<std::mutex> lk(g->lock);
        VkDevice d = g->dev;
        pyrowave_decoder_create_info di{};
        di.device = g->pyro; di.width = w; di.height = h; di.chroma = PYROWAVE_CHROMA_SUBSAMPLING_420;
        if (pyrowave_decoder_create(&di, &decoder) != PYROWAVE_SUCCESS) return false;
        for (int i = 0; i < 3; i++) {
            const int pw = i ? w / 2 : w, ph = i ? h / 2 : h;
            if (!image(planes[i], VK_FORMAT_R8_UNORM, pw, ph, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) return false;
            VkMemoryRequirements r; vkGetImageMemoryRequirements(d, planes[i].img, &r);
            if (!bind(planes[i], VK_FORMAT_R8_UNORM, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, nullptr, r.size, r.memoryTypeBits)) return false;
            pyrowave_image_view &v = buffers.planes[i];
            v.image = planes[i].img; v.width = pw; v.height = ph; v.image_format = v.view_format = VK_FORMAT_R8_UNORM;
            v.aspect = VK_IMAGE_ASPECT_COLOR_BIT; v.swizzle = VK_COMPONENT_SWIZZLE_IDENTITY; v.layout = VK_IMAGE_LAYOUT_GENERAL;
        }
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, g->family};
        if (vkCreateCommandPool(d, &cp, nullptr, &cmdPool) != VK_SUCCESS) return false;
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, cmdPool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; qi.queryType = VK_QUERY_TYPE_TIMESTAMP; qi.queryCount = 2;
        VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sc.magFilter = sc.minFilter = VK_FILTER_LINEAR;
        sc.addressModeU = sc.addressModeV = sc.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (vkAllocateCommandBuffers(d, &ca, &cmd) != VK_SUCCESS || vkCreateFence(d, &fc, nullptr, &fence) != VK_SUCCESS ||
            vkCreateQueryPool(d, &qi, nullptr, &times) != VK_SUCCESS || vkCreateSampler(d, &sc, nullptr, &sampler) != VK_SUCCESS) return false;
        return initConvert();
    }
    /// El paso final: de los 3 planos a RGB, dibujado en el cuadro que ve la sala
    bool initConvert() {
        VkDevice d = g->dev;
        VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; sl.bindingCount = 1; sl.pBindings = &b;
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dp.maxSets = 1; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
        if (vkCreateDescriptorSetLayout(d, &sl, nullptr, &setLayout) != VK_SUCCESS || vkCreateDescriptorPool(d, &dp, nullptr, &descPool) != VK_SUCCESS) return false;
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, descPool, 1, &setLayout};
        if (vkAllocateDescriptorSets(d, &da, &set) != VK_SUCCESS) return false;
        VkDescriptorImageInfo ii[3];
        for (int i = 0; i < 3; i++) ii[i] = {sampler, planes[i].view, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; wr.dstSet = set; wr.descriptorCount = 3;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; wr.pImageInfo = ii;
        vkUpdateDescriptorSets(d, 1, &wr, 0, nullptr);

        VkAttachmentDescription at{}; at.format = VK_FORMAT_R8G8B8A8_UNORM; at.samples = VK_SAMPLE_COUNT_1_BIT;
        at.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        at.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        at.initialLayout = at.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;   // (los cambios los hace decode)
        VkAttachmentReference ar{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sp{}; sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &ar;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; rp.attachmentCount = 1; rp.pAttachments = &at; rp.subpassCount = 1; rp.pSubpasses = &sp;
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pl.setLayoutCount = 1; pl.pSetLayouts = &setLayout;
        if (vkCreateRenderPass(d, &rp, nullptr, &pass) != VK_SUCCESS || vkCreatePipelineLayout(d, &pl, nullptr, &layout) != VK_SUCCESS) return false;

        VkShaderModule mod[2] = {};
        VkShaderModuleCreateInfo mi[2] = {{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof PYRO_VERT, PYRO_VERT},
                                          {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof PYRO_FRAG, PYRO_FRAG}};
        VkPipelineShaderStageCreateInfo st[2] = {};
        bool ok = true;
        for (int i = 0; i < 2; i++) {
            ok = ok && vkCreateShaderModule(d, &mi[i], nullptr, &mod[i]) == VK_SUCCESS;
            st[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            st[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT; st[i].module = mod[i]; st[i].pName = "main";
        }
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0, 0, (float)w, (float)h, 0, 1}; VkRect2D sr{{0, 0}, {(uint32_t)w, (uint32_t)h}};
        VkPipelineViewportStateCreateInfo vs{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vs.viewportCount = vs.scissorCount = 1; vs.pViewports = &vp; vs.pScissors = &sr;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState ba{}; ba.colorWriteMask = 0xf;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cb.attachmentCount = 1; cb.pAttachments = &ba;
        VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vi; pi.pInputAssemblyState = &ia; pi.pViewportState = &vs;
        pi.pRasterizationState = &rs; pi.pMultisampleState = &ms; pi.pColorBlendState = &cb; pi.layout = layout; pi.renderPass = pass;
        ok = ok && vkCreateGraphicsPipelines(d, VK_NULL_HANDLE, 1, &pi, nullptr, &pipeline) == VK_SUCCESS;
        for (VkShaderModule x : mod) vkDestroyShaderModule(d, x, nullptr);
        for (Slot &s : slots) ok = ok && initSlot(s);
        return ok;
    }

    void barrier(VkImage img, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags s0, VkAccessFlags a0, VkPipelineStageFlags s1, VkAccessFlags a1,
                 uint32_t q0 = VK_QUEUE_FAMILY_IGNORED, uint32_t q1 = VK_QUEUE_FAMILY_IGNORED) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, a0, a1, from, to, q0, q1, img, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vkCmdPipelineBarrier(cmd, s0, s1, 0, 0, nullptr, 0, nullptr, 1, &b);
    }
    enum Result { OK, SKIP, BROKEN };
    /// Descomprime un cuadro en s y espera a la GPU
    Result decode(const std::vector<uint8_t> &data, Slot &s, double &gpuMs) {
        std::lock_guard<std::mutex> lk(g->lock);
        pyrowave_decoder_clear(decoder);   // (el número de cuadro tiene 3 bits: después de saltear varios, uno nuevo parece viejo)
        if (pyrowave_decoder_push_packet(decoder, data.data(), data.size()) != PYROWAVE_SUCCESS || !pyrowave_decoder_decode_is_ready(decoder, false)) return SKIP;
        const VkImageLayout GEN = VK_IMAGE_LAYOUT_GENERAL, ATT = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        const VkPipelineStageFlagBits TOP = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, BOTTOM = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, COMP = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                   FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, OUT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        if (vkResetFences(g->dev, 1, &fence) != VK_SUCCESS || vkBeginCommandBuffer(cmd, &bi) != VK_SUCCESS) return BROKEN;
        vkCmdResetQueryPool(cmd, times, 0, 2);
        vkCmdWriteTimestamp(cmd, TOP, times, 0);
        for (Image &p : planes) barrier(p.img, planesUsed ? GEN : VK_IMAGE_LAYOUT_UNDEFINED, GEN, planesUsed ? FRAG : TOP, 0, COMP, VK_ACCESS_SHADER_WRITE_BIT);
        planesUsed = true;
        pyrowave_device_set_command_buffer(g->pyro, cmd);
        const pyrowave_result r = pyrowave_decoder_decode_gpu_buffer(decoder, nullptr, nullptr, &buffers);
        pyrowave_device_set_command_buffer(g->pyro, VK_NULL_HANDLE);
        if (r != PYROWAVE_SUCCESS) return BROKEN;
        for (Image &p : planes) barrier(p.img, GEN, GEN, COMP, VK_ACCESS_SHADER_WRITE_BIT, FRAG, VK_ACCESS_SHADER_READ_BIT);
        // El cuadro va y viene entre Vulkan y OpenGL (para Vulkan, una cola «ajena»)
        barrier(s.img.img, VK_IMAGE_LAYOUT_UNDEFINED, ATT, TOP, 0, OUT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                s.used ? VK_QUEUE_FAMILY_FOREIGN_EXT : VK_QUEUE_FAMILY_IGNORED, s.used ? g->family : VK_QUEUE_FAMILY_IGNORED);
        s.used = true;
        VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; rb.renderPass = pass; rb.framebuffer = s.fb; rb.renderArea = {{0, 0}, {(uint32_t)w, (uint32_t)h}};
        vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);
        barrier(s.img.img, ATT, GEN, OUT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, BOTTOM, 0, g->family, VK_QUEUE_FAMILY_FOREIGN_EXT);
        vkCmdWriteTimestamp(cmd, BOTTOM, times, 1);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
        if (vkEndCommandBuffer(cmd) != VK_SUCCESS || vkQueueSubmit(g->queue, 1, &si, fence) != VK_SUCCESS ||
            vkWaitForFences(g->dev, 1, &fence, VK_TRUE, 1000000000) != VK_SUCCESS) return BROKEN;
        uint64_t t[2] = {};
        if (vkGetQueryPoolResults(g->dev, times, 0, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) gpuMs = double(t[1] - t[0]) * g->nsPerTick / 1e6;
        return OK;
    }
    void loop() {
        std::vector<uint8_t> data;
        double statAt = nowMs(), sumGpu = 0, sumAll = 0;
        int n = 0, bad = 0;
        while (true) {
            int i = 0;
            uint32_t pid;
            {
                std::unique_lock<std::mutex> lk(m);
                cv.wait(lk, [&] { return quit || hasNext; });
                if (quit) return;
                while (i < SLOTS && slots[i].busy) i++;
                if (i == SLOTS) { hasNext = false; skipped++; continue; }
                slots[i].busy = true;
                data.swap(next); pid = nextPid; hasNext = false;
            }
            const double t0 = nowMs();
            double gpuMs = 0;
            const Result r = decode(data, slots[i], gpuMs);
            {
                std::lock_guard<std::mutex> lk(m);
                if (r == OK) {
                    slots[i].pid = pid;
                    const int old = queue.push(i);
                    if (old >= 0) slots[old].busy = false;   // (la sala no llegó a mostrarlo)
                } else slots[i].busy = false;
            }
            if (r == BROKEN) { sendLog("PyroWave: la GPU no pudo descomprimir un cuadro; vuelvo a HEVC"); failed = true; return; }
            if (r == OK) { g_framesDecoded++; n++; sumGpu += gpuMs; sumAll += nowMs() - t0; } else bad++;
            if (nowMs() - statAt > 5000) {
                int sk, rep, jump, wait;
                { std::lock_guard<std::mutex> lk(m); sk = skipped; rep = queue.repeated; jump = queue.jumped; wait = queue.waited; skipped = queue.repeated = queue.jumped = queue.waited = 0; }
                sendLog("PyroWave: %d cuadros en 5 s, %.1f ms cada uno (GPU %.1f ms), %d salteados, %d con error", n, sumAll / std::max(1, n), sumGpu / std::max(1, n), sk, bad);
                sendLog("PyroWave ritmo: %d repetidos, %d sin mostrar, %d con otro esperando", rep, jump, wait);
                statAt = nowMs(); n = bad = 0; sumGpu = sumAll = 0;
            }
        }
    }
};
