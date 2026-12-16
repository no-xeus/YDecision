#include "gpu.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>

int Gpu::complaints = 0;

void vk_check(VkResult r, const char* what) {
    if (r < 0) throw std::runtime_error(std::string(what) + " failed with " + std::to_string(r));
}

static VKAPI_ATTR VkBool32 VKAPI_CALL complain(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
                                               const VkDebugUtilsMessengerCallbackDataEXT* d, void*) {
    ++Gpu::complaints;
    fprintf(stderr, "vulkan: %s\n", d->pMessage);
    return VK_FALSE;
}

Gpu::Gpu(SDL_Window* window, VkExtent2D want, bool vsync, bool validate) : size(want), window_(window), vsync_(vsync) {
    if (volkInitialize() != VK_SUCCESS) throw std::runtime_error("no Vulkan on this machine");

    std::vector<const char*> layers, extensions;
    if (window) {
        Uint32 n = 0;
        const char* const* e = SDL_Vulkan_GetInstanceExtensions(&n);
        extensions.assign(e, e + n);
    }
    if (validate) {
        uint32_t n = 0;
        vkEnumerateInstanceLayerProperties(&n, nullptr);
        std::vector<VkLayerProperties> have(n);
        vkEnumerateInstanceLayerProperties(&n, have.data());
        const char* layer = "VK_LAYER_KHRONOS_validation";
        if (std::none_of(have.begin(), have.end(), [&](auto& l) { return !strcmp(l.layerName, layer); }))
            throw std::runtime_error("--validate needs the package Vulkan-ValidationLayers");
        layers.push_back(layer);
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "YD";
    app.apiVersion = VK_API_VERSION_1_3;
    VkDebugUtilsMessengerCreateInfoEXT dbg{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    dbg.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbg.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbg.pfnUserCallback = complain;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledLayerCount = uint32_t(layers.size());
    ici.ppEnabledLayerNames = layers.data();
    ici.enabledExtensionCount = uint32_t(extensions.size());
    ici.ppEnabledExtensionNames = extensions.data();
    VK(vkCreateInstance(&ici, nullptr, &instance));
    volkLoadInstance(instance);
    if (validate) VK(vkCreateDebugUtilsMessengerEXT(instance, &dbg, nullptr, &messenger_));
    if (window && !SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface_)) throw std::runtime_error(SDL_GetError());

    // The first card that can do it all, a separate one before a built-in one.
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance, &n, nullptr);
    std::vector<VkPhysicalDevice> cards(n);
    vkEnumeratePhysicalDevices(instance, &n, cards.data());
    int best = -1;
    for (VkPhysicalDevice c : cards) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(c, &p);
        if (p.apiVersion < VK_API_VERSION_1_3 || p.limits.maxPushConstantsSize < 256) continue;
        const int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : 0;
        uint32_t q = 0;
        VkPhysicalDeviceFeatures supported{};
        vkGetPhysicalDeviceFeatures(c, &supported);
        if (!supported.drawIndirectFirstInstance) continue;
        vkGetPhysicalDeviceQueueFamilyProperties(c, &q, nullptr);
        std::vector<VkQueueFamilyProperties> families(q);
        vkGetPhysicalDeviceQueueFamilyProperties(c, &q, families.data());
        for (uint32_t i = 0; i < q; ++i) {
            VkBool32 shows = VK_TRUE;
            if (surface_) vkGetPhysicalDeviceSurfaceSupportKHR(c, i, surface_, &shows);
            if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && shows && score > best) {
                best = score, physical = c, family = i, name = p.deviceName, tick_ns_ = p.limits.timestampPeriod;
                break;
            }
        }
    }
    if (!physical) throw std::runtime_error("no graphics card with Vulkan 1.3");

    const float one = 1;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &one;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.dynamicRendering = f13.synchronization2 = f13.shaderDemoteToHelperInvocation = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &f13};
    f12.bufferDeviceAddress = f12.scalarBlockLayout = f12.descriptorBindingPartiallyBound = VK_TRUE;
    f12.runtimeDescriptorArray = f12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;   // asset textures, src/assets.h
    VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f12};
    f.features.multiDrawIndirect = f.features.drawIndirectFirstInstance = VK_TRUE;          // instanced asset draws
    f.features.fillModeNonSolid = f.features.textureCompressionBC = f.features.samplerAnisotropy = VK_TRUE;
    f.features.shaderInt64 = f.features.shaderStorageImageExtendedFormats = VK_TRUE;
    f.features.drawIndirectFirstInstance = VK_TRUE;  // Flora partitions the indirect instance buffer
    std::vector<const char*> wanted;
    if (window) wanted.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    {
        // How much memory the card would rather we used, when the driver says (VK_EXT_memory_budget).
        uint32_t count = 0;
        vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> all(count);
        vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, all.data());
        for (const auto& e : all)
            if (std::string(e.extensionName) == VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) has_budget_ = true;
        if (has_budget_) wanted.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    }
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = uint32_t(wanted.size());
    dci.ppEnabledExtensionNames = wanted.data();
    VK(vkCreateDevice(physical, &dci, nullptr, &device));
    volkLoadDevice(device);
    vkGetDeviceQueue(device, family, 0, &queue);

    VmaAllocatorCreateInfo aci{};
    aci.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    aci.physicalDevice = physical;
    aci.device = device;
    aci.instance = instance;
    aci.vulkanApiVersion = VK_API_VERSION_1_3;
    VmaVulkanFunctions fn{};
    fn.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    fn.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    aci.pVulkanFunctions = &fn;
    VK(vmaCreateAllocator(&aci, &memory));

    for (Frame& fr : frames_) {
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, family};
        VK(vkCreateCommandPool(device, &pci, nullptr, &fr.pool));
        VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, fr.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        VK(vkAllocateCommandBuffers(device, &cai, &fr.cmd));
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
        VK(vkCreateFence(device, &fci, nullptr, &fr.done));
        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK(vkCreateSemaphore(device, &sci, nullptr, &fr.acquired));
        VkQueryPoolCreateInfo tci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        tci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        tci.queryCount = 2 + 2 * PASSES;
        VK(vkCreateQueryPool(device, &tci, nullptr, &fr.times));
    }
    if (window)
        make_swapchain();
    else
        offscreen_ = make_image(format, size, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_SAMPLE_COUNT_1_BIT,
                                VK_IMAGE_ASPECT_COLOR_BIT);
}

Gpu::~Gpu() {
    vkDeviceWaitIdle(device);
    for (Frame& f : frames_) {
        vkDestroyCommandPool(device, f.pool, nullptr);
        vkDestroyFence(device, f.done, nullptr);
        vkDestroySemaphore(device, f.acquired, nullptr);
        vkDestroyQueryPool(device, f.times, nullptr);
    }
    drop(offscreen_);
    drop_swapchain();
    if (swapchain_) vkDestroySwapchainKHR(device, swapchain_, nullptr);
    vmaDestroyAllocator(memory);
    vkDestroyDevice(device, nullptr);
    if (surface_) SDL_Vulkan_DestroySurface(instance, surface_, nullptr);
    if (messenger_) vkDestroyDebugUtilsMessengerEXT(instance, messenger_, nullptr);
    vkDestroyInstance(instance, nullptr);
}

void Gpu::drop_swapchain() {
    for (auto v : views_) vkDestroyImageView(device, v, nullptr);
    for (auto s : drawn_) vkDestroySemaphore(device, s, nullptr);
    views_.clear();
    drawn_.clear();
    images_.clear();
}

void Gpu::make_swapchain() {
    vkDeviceWaitIdle(device);
    VkSurfaceCapabilitiesKHR caps;
    VK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface_, &caps));
    VkExtent2D e = caps.currentExtent;
    if (e.width == UINT32_MAX) {   // Wayland leaves the size to us
        int w, h;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        e.width = std::clamp(uint32_t(w), caps.minImageExtent.width, caps.maxImageExtent.width);
        e.height = std::clamp(uint32_t(h), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    stale_ = true;
    if (!e.width || !e.height) return;

    uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface_, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface_, &n, formats.data());
    VkSurfaceFormatKHR pick = formats.at(0);
    for (auto& f : formats)
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            pick = f;
            break;
        }
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface_, &n, nullptr);
    std::vector<VkPresentModeKHR> modes(n);
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface_, &n, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync_)
        for (auto m : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR})
            if (std::find(modes.begin(), modes.end(), m) != modes.end()) mode = m;

    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface_;
    ci.minImageCount = std::max(3u, caps.minImageCount);
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = pick.format;
    ci.imageColorSpace = pick.colorSpace;
    ci.imageExtent = e;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = swapchain_;
    VkSwapchainKHR fresh;
    VK(vkCreateSwapchainKHR(device, &ci, nullptr, &fresh));
    drop_swapchain();
    if (swapchain_) vkDestroySwapchainKHR(device, swapchain_, nullptr);
    swapchain_ = fresh;
    format = pick.format;
    size = e;
    vkGetSwapchainImagesKHR(device, swapchain_, &image_count, nullptr);
    images_.resize(image_count);
    vkGetSwapchainImagesKHR(device, swapchain_, &image_count, images_.data());
    for (VkImage i : images_) {
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, i, VK_IMAGE_VIEW_TYPE_2D, format, {}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        VK(vkCreateImageView(device, &vci, nullptr, &views_.emplace_back()));
        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK(vkCreateSemaphore(device, &sci, nullptr, &drawn_.emplace_back()));
    }
    stale_ = false;
    ++generation;
}

VkCommandBuffer Gpu::begin() {
    if (window_) {
        int w, h;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        if (stale_ || uint32_t(w) != size.width || uint32_t(h) != size.height) make_swapchain();
        if (stale_) return VK_NULL_HANDLE;
    }
    Frame& f = frames_[frame];
    VK(vkWaitForFences(device, 1, &f.done, VK_TRUE, UINT64_MAX));
    if (window_) {
        const VkResult r = vkAcquireNextImageKHR(device, swapchain_, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &image_);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) {
            stale_ = true;
            return VK_NULL_HANDLE;
        }
        VK(r);
        if (r == VK_SUBOPTIMAL_KHR) stale_ = true;   // still good for this frame
    }
    VK(vkResetFences(device, 1, &f.done));
    if (f.timed) {
        uint64_t t[2 + 2 * PASSES];
        if (vkGetQueryPoolResults(device, f.times, 0, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
            gpu_ms = double(t[1] - t[0]) * tick_ns_ * 1e-6;
        for (int i = 0; i < PASSES; ++i) {
            pass_ms[i] = 0;
            if ((f.marked >> (2 * i) & 3) == 3 &&
                vkGetQueryPoolResults(device, f.times, uint32_t(2 + 2 * i), 2, 16, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
                pass_ms[i] = double(t[1] - t[0]) * tick_ns_ * 1e-6;
        }
    }
    f.marked = 0;
    VK(vkResetCommandPool(device, f.pool, 0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    VK(vkBeginCommandBuffer(f.cmd, &bi));
    vkCmdResetQueryPool(f.cmd, f.times, 0, 2 + 2 * PASSES);
    vkCmdWriteTimestamp2(f.cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, f.times, 0);
    return f.cmd;
}

void Gpu::mark(VkCommandBuffer cmd, int pass, bool done) {
    Frame& f = frames_[frame];
    const uint32_t q = uint32_t(2 + 2 * pass + (done ? 1 : 0));
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, f.times, q);
    f.marked |= 1u << (q - 2);
}

std::pair<VkDeviceSize, VkDeviceSize> Gpu::budget() const {
    if (!has_budget_) return {0, 0};
    VkPhysicalDeviceMemoryBudgetPropertiesEXT b{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &b};
    vkGetPhysicalDeviceMemoryProperties2(physical, &p);
    VkDeviceSize used = 0, most = 0;
    for (uint32_t h = 0; h < p.memoryProperties.memoryHeapCount; ++h)
        if (p.memoryProperties.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) used += b.heapUsage[h], most += b.heapBudget[h];
    return {used, most};
}

void Gpu::end() {
    Frame& f = frames_[frame];
    vkCmdWriteTimestamp2(f.cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, f.times, 1);
    f.timed = true;
    VK(vkEndCommandBuffer(f.cmd));
    VkCommandBufferSubmitInfo c{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, f.cmd, 0};
    VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, f.acquired, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0};
    VkSemaphoreSubmitInfo signal = wait;
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSubmitInfo2 s{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    s.commandBufferInfoCount = 1;
    s.pCommandBufferInfos = &c;
    if (window_) {
        signal.semaphore = drawn_[image_];
        s.waitSemaphoreInfoCount = s.signalSemaphoreInfoCount = 1;
        s.pWaitSemaphoreInfos = &wait;
        s.pSignalSemaphoreInfos = &signal;
    }
    VK(vkQueueSubmit2(queue, 1, &s, f.done));
    if (window_) {
        VkPresentInfoKHR p{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &drawn_[image_], 1, &swapchain_, &image_, nullptr};
        const VkResult r = vkQueuePresentKHR(queue, &p);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR)
            stale_ = true;
        else
            VK(r);
    }
    frame = (frame + 1) % FRAMES;
}

void Gpu::read_back(std::vector<uint8_t>& rgba) {
    vkDeviceWaitIdle(device);
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = VkDeviceSize(size.width) * size.height * 4;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer b;
    VmaAllocation m;
    VmaAllocationInfo info;
    VK(vmaCreateBuffer(memory, &bci, &aci, &b, &m, &info));
    Frame& f = frames_[frame];
    VK(vkResetFences(device, 1, &f.done));
    VK(vkResetCommandPool(device, f.pool, 0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    VK(vkBeginCommandBuffer(f.cmd, &bi));
    VkBufferImageCopy r{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {}, {size.width, size.height, 1}};
    vkCmdCopyImageToBuffer(f.cmd, offscreen_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b, 1, &r);
    VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.memoryBarrierCount = 1;
    d.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(f.cmd, &d);
    VK(vkEndCommandBuffer(f.cmd));
    VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.commandBufferCount = 1;
    s.pCommandBuffers = &f.cmd;
    VK(vkQueueSubmit(queue, 1, &s, f.done));
    vkDeviceWaitIdle(device);
    f.timed = false;
    VK(vmaInvalidateAllocation(memory, m, 0, VK_WHOLE_SIZE));
    rgba.resize(bci.size);
    memcpy(rgba.data(), info.pMappedData, rgba.size());
    vmaDestroyBuffer(memory, b, m);
}

Image Gpu::make_image(VkFormat fmt, VkExtent2D e, VkImageUsageFlags usage, VkSampleCountFlagBits samples, VkImageAspectFlags aspect) {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = {e.width, e.height, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = samples;
    ci.usage = usage;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    aci.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
    Image i;
    VK(vmaCreateImage(memory, &ci, &aci, &i.image, &i.memory, nullptr));
    if (usage & VK_IMAGE_USAGE_SAMPLED_BIT) {
        VmaAllocationInfo info{};
        vmaGetAllocationInfo(memory, i.memory, &info);
        i.sampled = info.size;
        sampledBytes += info.size;
    }
    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, i.image, VK_IMAGE_VIEW_TYPE_2D, fmt, {}, {aspect, 0, 1, 0, 1}};
    VK(vkCreateImageView(device, &vci, nullptr, &i.view));
    return i;
}

Image Gpu::make_table(VkFormat fmt, VkExtent3D e, uint32_t layers, VkImageUsageFlags usage, VkImageViewType view) {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = view == VK_IMAGE_VIEW_TYPE_3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = e;
    ci.mipLevels = 1;
    ci.arrayLayers = layers;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = usage;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    Image i;
    VK(vmaCreateImage(memory, &ci, &aci, &i.image, &i.memory, nullptr));
    if (usage & VK_IMAGE_USAGE_SAMPLED_BIT) {
        VmaAllocationInfo info{};
        vmaGetAllocationInfo(memory, i.memory, &info);
        i.sampled = info.size;
        sampledBytes += info.size;
    }
    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, i.image, view, fmt, {}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers}};
    VK(vkCreateImageView(device, &vci, nullptr, &i.view));
    return i;
}

Image Gpu::make_picture(VkFormat fmt, uint32_t side, uint32_t levels, std::span<const unsigned char> data) {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = {side, side, 1};
    ci.mipLevels = levels;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    Image i;
    VmaAllocationInfo info{};
    VK(vmaCreateImage(memory, &ci, &aci, &i.image, &i.memory, &info));
    i.sampled = info.size;
    sampledBytes += info.size;
    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, i.image, VK_IMAGE_VIEW_TYPE_2D, fmt, {}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}};
    VK(vkCreateImageView(device, &vci, nullptr, &i.view));

    Buffer from = make_buffer(data.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    memcpy(from.mapped, data.data(), data.size());
    std::vector<VkBufferImageCopy> copies;
    VkDeviceSize at = 0;
    for (uint32_t l = 0; l < levels; ++l) {
        const uint32_t s = std::max(side >> l, 1u), blocks = (s + 3) / 4;
        copies.push_back({at, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1}, {}, {s, s, 1}});
        at += VkDeviceSize(blocks) * blocks * 16;
    }
    if (at != data.size()) throw std::runtime_error("a picture has not the size of its levels");
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, family};
    VK(vkCreateCommandPool(device, &pci, nullptr, &pool));
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VK(vkAllocateCommandBuffers(device, &cai, &cmd));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    VK(vkBeginCommandBuffer(cmd, &bi));
    barrier(cmd, i.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdCopyBufferToImage(cmd, from.buffer, i.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(copies.size()), copies.data());
    barrier(cmd, i.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    VK(vkEndCommandBuffer(cmd));
    VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.commandBufferCount = 1;
    s.pCommandBuffers = &cmd;
    VK(vkQueueSubmit(queue, 1, &s, VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(queue));
    vkDestroyCommandPool(device, pool, nullptr);
    drop(from);
    return i;
}

Image Gpu::make_levels(VkFormat fmt, uint32_t side, uint32_t levels) {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = {side, side, 1};
    ci.mipLevels = levels;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    Image i;
    VmaAllocationInfo info{};
    VK(vmaCreateImage(memory, &ci, &aci, &i.image, &i.memory, &info));
    i.sampled = info.size;
    sampledBytes += info.size;
    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, i.image, VK_IMAGE_VIEW_TYPE_2D, fmt, {}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}};
    VK(vkCreateImageView(device, &vci, nullptr, &i.view));
    return i;
}

void Gpu::drop(Image& i) {
    sampledBytes -= i.sampled;
    if (i.view) vkDestroyImageView(device, i.view, nullptr);
    if (i.image) vmaDestroyImage(memory, i.image, i.memory);
    i = {};
}

Buffer Gpu::make_buffer(VkDeviceSize bytes, VkBufferUsageFlags usage, bool from_cpu) {
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = bytes;
    ci.usage = usage;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    if (from_cpu) aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    if (from_cpu) aci.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    Buffer b;
    VmaAllocationInfo info;
    VK(vmaCreateBuffer(memory, &ci, &aci, &b.buffer, &b.memory, &info));
    b.mapped = info.pMappedData;
    if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) {
        VkBufferDeviceAddressInfo ai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, b.buffer};
        b.address = vkGetBufferDeviceAddress(device, &ai);
    }
    return b;
}

void Gpu::drop(Buffer& b) {
    if (b.buffer) vmaDestroyBuffer(memory, b.buffer, b.memory);
    b = {};
}

VkShaderModule Gpu::shader(std::span<const uint32_t> code) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, code.size_bytes(), code.data()};
    VkShaderModule m;
    VK(vkCreateShaderModule(device, &ci, nullptr, &m));
    return m;
}

void Gpu::barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src, VkAccessFlags2 src_access,
                  VkPipelineStageFlags2 dst, VkAccessFlags2 dst_access, VkImageAspectFlags aspect) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = src;
    b.srcAccessMask = src_access;
    b.dstStageMask = dst;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1;
    d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &d);
}

void Gpu::shadow_map(VkCommandBuffer cmd, const Image& map, uint32_t size, const std::function<void()>& draw) {
    const VkPipelineStageFlags2 Z = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    barrier(cmd, map.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, Z,
                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    da.imageView = map.view;
    da.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
    da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;   // to 0, nothing in the way
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {size, size}};
    ri.layerCount = 1;
    ri.pDepthAttachment = &da;
    const VkViewport vp{0, 0, float(size), float(size), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
    vkCmdBeginRendering(cmd, &ri);
    draw();
    vkCmdEndRendering(cmd);
    barrier(cmd, map.image, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, Z, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
}
