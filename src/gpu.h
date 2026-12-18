#pragma once
// The graphics card: device, window pictures, memory. Knows nothing about planets.
#include <functional>
#include <volk.h>
#include <vk_mem_alloc.h>
#include <span>
#include <string>
#include <vector>

struct SDL_Window;

void vk_check(VkResult r, const char* what);
#define VK(call) vk_check(call, #call)

struct Image {
    VkDeviceSize sampled = 0;
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
};
struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
    void* mapped = nullptr;
    VkDeviceAddress address = 0;
};

class Gpu {
public:
    static constexpr int FRAMES = 2;   // how many frames the processor may be ahead

    Gpu(SDL_Window* window, VkExtent2D size, bool vsync, bool validate);   // no window: pictures only go to files
    ~Gpu();

    VkCommandBuffer begin();           // none when there is nothing to draw to, such as a hidden window
    void end();                        // the target must be back in the layout final_layout()
    void read_back(std::vector<uint8_t>& rgba);   // the last picture, without a window only

    Image make_image(VkFormat format, VkExtent2D size, VkImageUsageFlags usage, VkSampleCountFlagBits samples, VkImageAspectFlags aspect);
    Image make_table(VkFormat format, VkExtent3D size, uint32_t layers, VkImageUsageFlags usage, VkImageViewType view);   // for shaders to read and write
    // A picture whose levels lie one after another in `data`, squeezed in blocks of 16 bytes for 4x4 points.
    Image make_picture(VkFormat format, uint32_t size, uint32_t levels, std::span<const unsigned char> data);
    // The same, empty and without waiting: for levels copied in later with a frame's own commands. Also a copy source.
    Image make_levels(VkFormat format, uint32_t size, uint32_t levels);
    void drop(Image& i);
    Buffer make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, bool from_cpu);
    void drop(Buffer& b);
    VkShaderModule shader(std::span<const uint32_t> code);
    void barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src, VkAccessFlags2 src_access,
                 VkPipelineStageFlags2 dst, VkAccessFlags2 dst_access, VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT);
    // A square picture of nothing but depth, cleared first and read by fragment shaders afterwards.
    void shadow_map(VkCommandBuffer cmd, const Image& map, uint32_t size, const std::function<void()>& draw);

    VkImage target() const { return window_ ? images_[image_] : offscreen_.image; }
    VkImageView target_view() const { return window_ ? views_[image_] : offscreen_.view; }
    VkImageLayout final_layout() const { return window_ ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; }

    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkDeviceSize sampledBytes = 0;
    VmaAllocator memory = nullptr;
    VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
    VkExtent2D size{};
    uint32_t image_count = FRAMES;
    int frame = 0;                     // 0..FRAMES-1
    uint32_t generation = 0;           // grows whenever the size or the pictures change
    double gpu_ms = 0;                 // time the card spent on a recent frame
    // Times of parts of a frame: a pass is marked when it starts and when it is done. 0 ground, 1 making plants, 2 plants,
    // 3 water, 4 assets (src/assets.h), 5 terrain copy including barriers.
    static constexpr int PASSES = 6;
    double pass_ms[PASSES] = {};
    void mark(VkCommandBuffer cmd, int pass, bool done);
    std::pair<VkDeviceSize, VkDeviceSize> budget() const;   // device memory in use, and what the driver offers; 0 unknown
    std::string name;
    static int complaints;             // from the validation layer

private:
    void make_swapchain();
    void drop_swapchain();

    SDL_Window* window_;
    bool vsync_, stale_ = false;
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    std::vector<VkSemaphore> drawn_;   // one for each window picture
    uint32_t image_ = 0;
    Image offscreen_;
    float tick_ns_ = 1;
    bool has_budget_ = false;
    struct Frame {
        VkCommandPool pool;
        VkCommandBuffer cmd;
        VkFence done;
        VkSemaphore acquired;
        VkQueryPool times;
        bool timed = false;
        uint32_t marked = 0;           // which pass times were written
    } frames_[FRAMES];
};
