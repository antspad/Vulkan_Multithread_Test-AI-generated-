#pragma once

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_win32.h>
#include <vector>
#include <optional>

// Queue Family索引
struct QueueFamilyIndices {
    std::optional<uint32_t> graphicsFamily;
    std::optional<uint32_t> presentFamily;

    bool IsComplete() const {
        return graphicsFamily.has_value() && presentFamily.has_value();
    }
};

// Swapchain支持详情
struct SwapChainSupportDetails {
    VkSurfaceCapabilitiesKHR capabilities;
    std::vector<VkSurfaceFormatKHR> formats;
    std::vector<VkPresentModeKHR> presentModes;
};

class VulkanContext {
public:
    VulkanContext();
    ~VulkanContext();

    // 初始化Vulkan
    void Initialize(HWND hwnd, HINSTANCE hInstance);
    void Cleanup();

    // 获取Vulkan对象
    VkInstance GetInstance() const { return instance_; }
    VkPhysicalDevice GetPhysicalDevice() const { return physicalDevice_; }
    VkDevice GetDevice() const { return device_; }
    VkQueue GetGraphicsQueue() const { return graphicsQueue_; }
    VkQueue GetPresentQueue() const { return presentQueue_; }
    VkSurfaceKHR GetSurface() const { return surface_; }
    VkSwapchainKHR GetSwapchain() const { return swapchain_; }
    VkRenderPass GetRenderPass() const { return renderPass_; }
    VkExtent2D GetSwapchainExtent() const { return swapchainExtent_; }
    VkFormat GetSwapchainImageFormat() const { return swapchainImageFormat_; }

    const std::vector<VkImage>& GetSwapchainImages() const { return swapchainImages_; }
    const std::vector<VkImageView>& GetSwapchainImageViews() const { return swapchainImageViews_; }
    const std::vector<VkFramebuffer>& GetFramebuffers() const { return framebuffers_; }

    QueueFamilyIndices GetQueueFamilyIndices() const { return queueFamilyIndices_; }

private:
    // 创建Vulkan实例
    void CreateInstance();

    // 设置Debug Messenger
    void SetupDebugMessenger();

    // 创建Surface（Win32）
    void CreateSurface(HWND hwnd, HINSTANCE hInstance);

    // 选择物理设备
    void PickPhysicalDevice();
    bool IsDeviceSuitable(VkPhysicalDevice device);

    // 创建逻辑设备
    void CreateLogicalDevice();

    // 查找Queue Family
    QueueFamilyIndices FindQueueFamilies(VkPhysicalDevice device);

    // Swapchain相关
    void CreateSwapchain();
    void CreateImageViews();
    SwapChainSupportDetails QuerySwapChainSupport(VkPhysicalDevice device);
    VkSurfaceFormatKHR ChooseSwapSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& availableFormats);
    VkPresentModeKHR ChooseSwapPresentMode(const std::vector<VkPresentModeKHR>& availablePresentModes);
    VkExtent2D ChooseSwapExtent(const VkSurfaceCapabilitiesKHR& capabilities);

    // 创建RenderPass
    void CreateRenderPass();

    // 创建Framebuffer
    void CreateFramebuffers();

    // Vulkan对象
    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;

    // Swapchain
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    std::vector<VkImage> swapchainImages_;
    std::vector<VkImageView> swapchainImageViews_;
    VkFormat swapchainImageFormat_;
    VkExtent2D swapchainExtent_;

    // RenderPass和Framebuffer
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers_;

    // Queue Family
    QueueFamilyIndices queueFamilyIndices_;

    // Validation Layers
    const std::vector<const char*> validationLayers_ = {
        "VK_LAYER_KHRONOS_validation"
    };

    const std::vector<const char*> deviceExtensions_ = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME
    };

#ifdef NDEBUG
    const bool enableValidationLayers_ = false;
#else
    const bool enableValidationLayers_ = true;
#endif
};
