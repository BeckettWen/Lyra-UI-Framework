#include "lyra/renderers/VulkanRenderer.hpp"
#include "lyra/core/Texture.hpp"
#include "lyra/components/Rectangle.hpp"
#include "lyra/components/TextBox.hpp"
#include "lyra/components/Menu.hpp"
#include "lyra/core/Version.hpp"

#include <cstring>
#include <iostream>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <limits>

#ifndef FONT_PATH
#define FONT_PATH "/System/Library/Fonts/SFNS.ttf"
#endif

VulkanRenderer::VulkanRenderer() {
    m_textureManager = new TextureManager();
}

VulkanRenderer::~VulkanRenderer() {
    destroy();
    delete m_textureManager;
    m_textureManager = nullptr;
}

// ---------------------------------------------------------------------------
// File / shader helpers
// ---------------------------------------------------------------------------
std::vector<char> VulkanRenderer::readFile(const std::string& path) {
    std::vector<char> buffer;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return buffer;
    std::fseek(f, 0, SEEK_END);
    long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 0) { std::fclose(f); return buffer; }
    buffer.resize(static_cast<size_t>(size));
    if (std::fread(buffer.data(), 1, buffer.size(), f) != buffer.size()) {
        buffer.clear();
    }
    std::fclose(f);
    return buffer;
}

VkShaderModule VulkanRenderer::createShaderModule(VkDevice device,
                                                  const std::vector<char>& code) {
    if (code.empty() || (code.size() % sizeof(uint32_t)) != 0)
        return VK_NULL_HANDLE;
    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = code.size();
    createInfo.pCode = reinterpret_cast<const uint32_t*>(code.data());
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device, &createInfo, nullptr, &module) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return module;
}

bool VulkanRenderer::checkValidationResult(VkResult res, const char* step) {
    if (res == VK_SUCCESS) return true;
    std::cerr << "Renderer: " << step << " failed with VkResult " << res << "\n";
    return false;
}

// ---------------------------------------------------------------------------
// init / destroy
// ---------------------------------------------------------------------------
bool VulkanRenderer::init(GLFWwindow* window, int fbWidth, int fbHeight,
                          int winWidth, int winHeight,
                          const char* shaderDir) {
    m_fbWidth = fbWidth;
    m_fbHeight = fbHeight;
    m_winWidth = winWidth;
    m_winHeight = winHeight;
    m_shaderDir = shaderDir ? shaderDir : "Shaders";

    if (!createInstance()) {
        std::cerr << "Renderer: createInstance failed\n";
        return false;
    }

    VkResult res = glfwCreateWindowSurface(m_instance, window, nullptr,
                                           &m_surface);
    if (!checkValidationResult(res, "glfwCreateWindowSurface")) return false;

    if (!pickPhysicalDevice()) {
        std::cerr << "Renderer: pickPhysicalDevice failed\n";
        return false;
    }
    if (!createLogicalDevice()) {
        std::cerr << "Renderer: createLogicalDevice failed\n";
        return false;
    }
    if (!createSwapchain()) {
        std::cerr << "Renderer: createSwapchain failed\n";
        return false;
    }
    if (!createImageViews()) {
        std::cerr << "Renderer: createImageViews failed\n";
        return false;
    }
#if defined(LYRA_ENABLE_OFFSCREEN_RENDERING)
    if (!createOffscreenImages()) {
        std::cerr << "Renderer: createOffscreenImages failed\n";
        return false;
    }
#endif
    if (!createCommandPool()) {
        std::cerr << "Renderer: createCommandPool failed\n";
        return false;
    }
    if (!createBuffers()) {
        std::cerr << "Renderer: createBuffers failed\n";
        return false;
    }
    if (!createSyncObjects()) {
        std::cerr << "Renderer: createSyncObjects failed\n";
        return false;
    }
    // Descriptor resources must exist before the pipeline (pipeline layout
    // references the descriptor set layout).
    if (!createDescriptorResources()) {
        std::cerr << "Renderer: createDescriptorResources failed\n";
        return false;
    }
    if (!uploadTextures()) {
        std::cerr << "Renderer: initial texture upload failed\n";
        return false;
    }
#if defined(LYRA_ENABLE_OFFSCREEN_RENDERING)
    if (!createBackdropBlurResources()) {
        std::cerr << "Renderer: createBackdropBlurResources failed\n";
        return false;
    }
#endif
    if (!createGraphicsPipeline(m_shaderDir)) {
        std::cerr << "Renderer: createGraphicsPipeline failed\n";
        return false;
    }
    if (!createTextResources()) {
        std::cerr << "Renderer: createTextResources failed\n";
        return false;
    }

    m_lastFrameTime = std::chrono::steady_clock::now();
    m_batchesDirty = true;
    m_needsRedraw = true;
    m_cursorInside = false;
    m_cursorModified = false;
    m_valid = true;
    std::cout << "Renderer: Vulkan initialized ("
              << m_fbWidth << "x" << m_fbHeight << " framebuffer)\n";
    return true;
}

void VulkanRenderer::destroy() {
    cleanup();
    if (m_instance != VK_NULL_HANDLE) {
        if (m_surface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
            m_surface = VK_NULL_HANDLE;
        }
        vkDestroyInstance(m_instance, nullptr);
        m_instance = VK_NULL_HANDLE;
    }
}

void VulkanRenderer::cleanup() {
    if (m_device != VK_NULL_HANDLE) vkDeviceWaitIdle(m_device);

#if defined(LYRA_ENABLE_OFFSCREEN_RENDERING)
    destroyBackdropBlurResources();
#endif
    cleanupSwapchain();

    destroyTextResources();

    if (m_descriptorSetLayout != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(m_device, m_descriptorSetLayout, nullptr);
        m_descriptorSetLayout = VK_NULL_HANDLE;
    }
    if (m_descriptorPool != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(m_device, m_descriptorPool, nullptr);
        m_descriptorPool = VK_NULL_HANDLE;
    }
    m_descriptorSet = VK_NULL_HANDLE;

    if (m_textureManager != VK_NULL_HANDLE) {
        m_textureManager->destroy(m_device);
    }

    for (FrameResources& frame : m_frames) {
        if (frame.vertexMapped && frame.vertexBufferMemory != VK_NULL_HANDLE)
            vkUnmapMemory(m_device, frame.vertexBufferMemory);
        frame.vertexMapped = nullptr;
        if (frame.vertexBuffer != VK_NULL_HANDLE)
            vkDestroyBuffer(m_device, frame.vertexBuffer, nullptr);
        frame.vertexBuffer = VK_NULL_HANDLE;
        if (frame.vertexBufferMemory != VK_NULL_HANDLE)
            vkFreeMemory(m_device, frame.vertexBufferMemory, nullptr);
        frame.vertexBufferMemory = VK_NULL_HANDLE;

        if (frame.indexMapped && frame.indexBufferMemory != VK_NULL_HANDLE)
            vkUnmapMemory(m_device, frame.indexBufferMemory);
        frame.indexMapped = nullptr;
        if (frame.indexBuffer != VK_NULL_HANDLE)
            vkDestroyBuffer(m_device, frame.indexBuffer, nullptr);
        frame.indexBuffer = VK_NULL_HANDLE;
        if (frame.indexBufferMemory != VK_NULL_HANDLE)
            vkFreeMemory(m_device, frame.indexBufferMemory, nullptr);
        frame.indexBufferMemory = VK_NULL_HANDLE;

        if (frame.imageAvailableSemaphore != VK_NULL_HANDLE)
            vkDestroySemaphore(m_device, frame.imageAvailableSemaphore, nullptr);
        frame.imageAvailableSemaphore = VK_NULL_HANDLE;
        if (frame.inFlightFence != VK_NULL_HANDLE)
            vkDestroyFence(m_device, frame.inFlightFence, nullptr);
        frame.inFlightFence = VK_NULL_HANDLE;
        frame.commandBuffer = VK_NULL_HANDLE;
    }
    m_vertexData.clear();
    m_indexData.clear();
    m_currentFrame = 0;

    if (m_commandPool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(m_device, m_commandPool, nullptr);
        m_commandPool = VK_NULL_HANDLE;
    }
    if (m_pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(m_device, m_pipeline, nullptr);
        m_pipeline = VK_NULL_HANDLE;
    }
    if (m_pipelineLayout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(m_device, m_pipelineLayout, nullptr);
        m_pipelineLayout = VK_NULL_HANDLE;
    }

    if (m_device != VK_NULL_HANDLE) {
        vkDestroyDevice(m_device, nullptr);
        m_device = VK_NULL_HANDLE;
    }
    m_physicalDevice = VK_NULL_HANDLE;
    m_graphicsQueue = VK_NULL_HANDLE;
    m_valid = false;
}

void VulkanRenderer::cleanupSwapchain() {
    for (VkSemaphore semaphore : m_renderFinishedSemaphores) {
        if (semaphore != VK_NULL_HANDLE)
            vkDestroySemaphore(m_device, semaphore, nullptr);
    }
    m_renderFinishedSemaphores.clear();
    m_imagesInFlight.clear();
#if defined(LYRA_ENABLE_OFFSCREEN_RENDERING)
    auto destroyOffscreenImage = [this](VkImage& image, VkImageView& view,
                                        VkDeviceMemory& memory) {
        if (view != VK_NULL_HANDLE) vkDestroyImageView(m_device, view, nullptr);
        view = VK_NULL_HANDLE;
        if (image != VK_NULL_HANDLE) vkDestroyImage(m_device, image, nullptr);
        image = VK_NULL_HANDLE;
        if (memory != VK_NULL_HANDLE) vkFreeMemory(m_device, memory, nullptr);
        memory = VK_NULL_HANDLE;
    };
    for (FrameResources& frame : m_frames) {
        destroyOffscreenImage(frame.sceneImage, frame.sceneImageView,
                              frame.sceneImageMemory);
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
        destroyOffscreenImage(frame.blurScratchImage, frame.blurScratchView,
                              frame.blurScratchMemory);
        destroyOffscreenImage(frame.blurredImage, frame.blurredImageView,
                              frame.blurredImageMemory);
#endif
        frame.sceneImageInitialized = false;
        frame.blurImagesInitialized = false;
    }
    m_blurExtent = {};
    m_swapchainImageInitialized.clear();
#endif
    for (auto iv : m_swapchainImageViews)
        if (iv != VK_NULL_HANDLE) vkDestroyImageView(m_device, iv, nullptr);
    m_swapchainImageViews.clear();

    if (m_swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(m_device, m_swapchain, nullptr);
        m_swapchain = VK_NULL_HANDLE;
    }
}

// ---------------------------------------------------------------------------
// instance / physical device / logical device
// ---------------------------------------------------------------------------
bool VulkanRenderer::createInstance() {
    uint32_t glfwExtCount = 0;
    const char** glfwExts = glfwGetRequiredInstanceExtensions(&glfwExtCount);
    if (!glfwExts || glfwExtCount == 0) {
        std::cerr << "Renderer: GLFW returned no required Vulkan instance extensions\n";
        return false;
    }

    std::vector<const char*> extensions(glfwExts, glfwExts + glfwExtCount);

    uint32_t availableExtCount = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &availableExtCount, nullptr);
    std::vector<VkExtensionProperties> availableExts(availableExtCount);
    if (availableExtCount > 0) {
        vkEnumerateInstanceExtensionProperties(nullptr, &availableExtCount,
                                               availableExts.data());
    }

    auto hasInstanceExt = [&](const char* name) {
        return std::any_of(availableExts.begin(), availableExts.end(),
                           [&](const VkExtensionProperties& ext) {
                               return std::strcmp(ext.extensionName, name) == 0;
                           });
    };
    auto hasEnabledExt = [&](const char* name) {
        return std::any_of(extensions.begin(), extensions.end(),
                           [&](const char* ext) {
                               return std::strcmp(ext, name) == 0;
                           });
    };

    const bool portabilityEnumerationSupported =
        hasInstanceExt(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    if (portabilityEnumerationSupported &&
        !hasEnabledExt(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    }

    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = lyra::version::projectName;
    appInfo.applicationVersion = VK_MAKE_VERSION(
        lyra::version::major, lyra::version::minor, lyra::version::patch);
    appInfo.pEngineName = "Lyra / Cloudsdale";
    appInfo.engineVersion = appInfo.applicationVersion;
    appInfo.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;
    createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();
    if (portabilityEnumerationSupported) {
        createInfo.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }

    VkResult res = vkCreateInstance(&createInfo, nullptr, &m_instance);
    return checkValidationResult(res, "vkCreateInstance");
}

bool VulkanRenderer::pickPhysicalDevice() {
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(m_instance, &count, nullptr);
    if (count == 0) {
        std::cerr << "Renderer: no Vulkan physical devices found\n";
        return false;
    }
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(m_instance, &count, devices.data());

    for (const auto& d : devices) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(d, &props);
        std::cout << "Renderer: physical device: " << props.deviceName << "\n";

        if (props.apiVersion < VK_API_VERSION_1_3) {
            continue;
        }

        uint32_t extCount = 0;
        vkEnumerateDeviceExtensionProperties(d, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> availableDeviceExts(extCount);
        if (extCount > 0) {
            vkEnumerateDeviceExtensionProperties(d, nullptr, &extCount,
                                                 availableDeviceExts.data());
        }
        const bool hasSwapchain = std::any_of(
            availableDeviceExts.begin(), availableDeviceExts.end(),
            [](const VkExtensionProperties& ext) {
                return std::strcmp(ext.extensionName,
                                   VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
            });
        if (!hasSwapchain) {
            continue;
        }

        VkPhysicalDeviceDynamicRenderingFeatures dynamicRenderingFeatures{};
        dynamicRenderingFeatures.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
        VkPhysicalDeviceFeatures2 features2{};
        features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        features2.pNext = &dynamicRenderingFeatures;
        vkGetPhysicalDeviceFeatures2(d, &features2);
        if (!dynamicRenderingFeatures.dynamicRendering) {
            continue;
        }

        uint32_t qfCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(d, &qfCount, nullptr);
        std::vector<VkQueueFamilyProperties> qfs(qfCount);
        vkGetPhysicalDeviceQueueFamilyProperties(d, &qfCount, qfs.data());

        for (uint32_t i = 0; i < qfCount; ++i) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(d, i, m_surface, &present);
            if ((qfs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
                m_physicalDevice = d;
                m_graphicsQueueFamily = i;
                break;
            }
        }
        if (m_physicalDevice != VK_NULL_HANDLE) break;
    }

    if (m_physicalDevice == VK_NULL_HANDLE) {
        std::cerr << "Renderer: no suitable physical device "
                     "(Vulkan 1.3, swapchain, dynamicRendering, graphics+present)\n";
        return false;
    }
    return true;
}

bool VulkanRenderer::createLogicalDevice() {
    std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };

    uint32_t extCount = 0;
    vkEnumerateDeviceExtensionProperties(m_physicalDevice, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> availableDeviceExts(extCount);
    if (extCount > 0) {
        vkEnumerateDeviceExtensionProperties(m_physicalDevice, nullptr, &extCount,
                                             availableDeviceExts.data());
    }
    const bool hasPortabilitySubset = std::any_of(
        availableDeviceExts.begin(), availableDeviceExts.end(),
        [](const VkExtensionProperties& ext) {
            return std::strcmp(ext.extensionName, "VK_KHR_portability_subset") == 0;
        });
    if (hasPortabilitySubset) {
        deviceExtensions.push_back("VK_KHR_portability_subset");
    }

    float queuePriority = 1.0f;
    VkDeviceQueueCreateInfo queueCreate{};
    queueCreate.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueCreate.queueFamilyIndex = m_graphicsQueueFamily;
    queueCreate.queueCount = 1;
    queueCreate.pQueuePriorities = &queuePriority;

    VkPhysicalDeviceFeatures deviceFeatures{};
    VkPhysicalDeviceDynamicRenderingFeatures dynamicRenderingFeatures{};
    dynamicRenderingFeatures.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dynamicRenderingFeatures.dynamicRendering = VK_TRUE;

    VkDeviceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.pNext = &dynamicRenderingFeatures;
    createInfo.pQueueCreateInfos = &queueCreate;
    createInfo.queueCreateInfoCount = 1;
    createInfo.pEnabledFeatures = &deviceFeatures;
    createInfo.enabledExtensionCount =
        static_cast<uint32_t>(deviceExtensions.size());
    createInfo.ppEnabledExtensionNames = deviceExtensions.data();

    VkResult res = vkCreateDevice(m_physicalDevice, &createInfo, nullptr,
                                  &m_device);
    if (!checkValidationResult(res, "vkCreateDevice")) return false;

    vkGetDeviceQueue(m_device, m_graphicsQueueFamily, 0, &m_graphicsQueue);
    return true;
}

// ---------------------------------------------------------------------------
// swapchain / image views
// ---------------------------------------------------------------------------
bool VulkanRenderer::createSwapchain() {
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_physicalDevice, m_surface,
                                                  &caps) != VK_SUCCESS) {
        std::cerr << "Renderer: get surface capabilities failed\n";
        return false;
    }

    VkExtent2D extent;
    if (caps.currentExtent.width != UINT32_MAX) {
        extent = caps.currentExtent;
    } else {
        extent.width = std::clamp(static_cast<uint32_t>(m_fbWidth),
                                  caps.minImageExtent.width,
                                  caps.maxImageExtent.width);
        extent.height = std::clamp(static_cast<uint32_t>(m_fbHeight),
                                   caps.minImageExtent.height,
                                   caps.maxImageExtent.height);
    }

    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount)
        imageCount = caps.maxImageCount;

    uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_physicalDevice, m_surface, &fmtCount,
                                         nullptr);
    if (fmtCount == 0) {
        std::cerr << "Renderer: no Vulkan surface formats available\n";
        return false;
    }
    std::vector<VkSurfaceFormatKHR> formats(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_physicalDevice, m_surface,
                                         &fmtCount, formats.data());
    VkSurfaceFormatKHR surfaceFormat = formats[0];
    for (const auto& f : formats) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            surfaceFormat = f;
            break;
        }
    }

    uint32_t pmCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_physicalDevice, m_surface,
                                              &pmCount, nullptr);
    std::vector<VkPresentModeKHR> presentModes(pmCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_physicalDevice, m_surface,
                                              &pmCount, presentModes.data());
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    for (const auto& m : presentModes) {
        if (m == VK_PRESENT_MODE_MAILBOX_KHR) { presentMode = m; break; }
    }

    VkCompositeAlphaFlagBitsKHR compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
#if defined(LYRA_ENABLE_MACOS_WINDOW_BLUR)
    if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) {
        compositeAlpha = VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
        m_swapchainUsesPremultipliedAlpha = true;
        std::cout << "Renderer: transparent surface composition is available "
                     "(pre-multiplied alpha)\n";
    } else if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR) {
        compositeAlpha = VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR;
        m_swapchainUsesPremultipliedAlpha = false;
        std::cout << "Renderer: transparent surface composition is available "
                     "(post-multiplied alpha)\n";
    } else {
        std::cerr << "Renderer: surface does not support transparent composition; "
                     "macOS window backdrop is unavailable\n";
        if (!(caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR))
            compositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    }
#else
    if (!(caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR))
        compositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
#endif

    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = m_surface;
    ci.minImageCount = imageCount;
    ci.imageFormat = surfaceFormat.format;
    ci.imageColorSpace = surfaceFormat.colorSpace;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = compositeAlpha;
    ci.presentMode = presentMode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = VK_NULL_HANDLE;

    VkResult res = vkCreateSwapchainKHR(m_device, &ci, nullptr, &m_swapchain);
    if (!checkValidationResult(res, "vkCreateSwapchainKHR")) return false;

    uint32_t imageCount2 = 0;
    vkGetSwapchainImagesKHR(m_device, m_swapchain, &imageCount2, nullptr);
    m_swapchainImages.resize(imageCount2);
    vkGetSwapchainImagesKHR(m_device, m_swapchain, &imageCount2,
                            m_swapchainImages.data());

    m_swapchainFormat = surfaceFormat.format;
    m_swapchainExtent = extent;
    m_imagesInFlight.assign(imageCount2, VK_NULL_HANDLE);
    m_swapchainImageInitialized.assign(imageCount2, false);
    m_renderFinishedSemaphores.assign(imageCount2, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo presentSemaphoreInfo{};
    presentSemaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (VkSemaphore& semaphore : m_renderFinishedSemaphores) {
        if (vkCreateSemaphore(m_device, &presentSemaphoreInfo, nullptr,
                              &semaphore) != VK_SUCCESS) {
            std::cerr << "Renderer: presentation semaphore creation failed\n";
            return false;
        }
    }

    std::cout << "Renderer: swapchain " << extent.width << "x" << extent.height
              << " images=" << imageCount2 << "\n";
    return true;
}

bool VulkanRenderer::createImageViews() {
    m_swapchainImageViews.clear();
    m_swapchainImageViews.reserve(m_swapchainImages.size());
    for (auto img : m_swapchainImages) {
        VkImageViewCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ci.image = img;
        ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ci.format = m_swapchainFormat;
        ci.components = {VK_COMPONENT_SWIZZLE_IDENTITY,
                         VK_COMPONENT_SWIZZLE_IDENTITY,
                         VK_COMPONENT_SWIZZLE_IDENTITY,
                         VK_COMPONENT_SWIZZLE_IDENTITY};
        ci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ci.subresourceRange.baseMipLevel = 0;
        ci.subresourceRange.levelCount = 1;
        ci.subresourceRange.baseArrayLayer = 0;
        ci.subresourceRange.layerCount = 1;
        VkImageView iv = VK_NULL_HANDLE;
        VkResult res = vkCreateImageView(m_device, &ci, nullptr, &iv);
        if (!checkValidationResult(res, "vkCreateImageView")) return false;
        m_swapchainImageViews.push_back(iv);
    }
    return true;
}

// ---------------------------------------------------------------------------
// descriptor resources (texture array bindings)
// ---------------------------------------------------------------------------
bool VulkanRenderer::createDescriptorResources() {
    // Descriptor set layout: one combined image sampler binding.
    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    binding.pImmutableSamplers = nullptr;

    VkDescriptorSetLayoutCreateInfo layoutCi{};
    layoutCi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutCi.bindingCount = 1;
    layoutCi.pBindings = &binding;

    if (vkCreateDescriptorSetLayout(m_device, &layoutCi, nullptr,
                                    &m_descriptorSetLayout) != VK_SUCCESS) {
        std::cerr << "Renderer: vkCreateDescriptorSetLayout failed\n";
        return false;
    }

    // Descriptor pool: one set, one combined image sampler.
    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSize.descriptorCount = 1;

    VkDescriptorPoolCreateInfo poolCi{};
    poolCi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolCi.maxSets = 1;
    poolCi.poolSizeCount = 1;
    poolCi.pPoolSizes = &poolSize;

    if (vkCreateDescriptorPool(m_device, &poolCi, nullptr,
                               &m_descriptorPool) != VK_SUCCESS) {
        std::cerr << "Renderer: vkCreateDescriptorPool failed\n";
        return false;
    }

    // Allocate one descriptor set.
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = m_descriptorPool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &m_descriptorSetLayout;
    if (vkAllocateDescriptorSets(m_device, &ai, &m_descriptorSet) != VK_SUCCESS) {
        std::cerr << "Renderer: vkAllocateDescriptorSets failed\n";
        return false;
    }

    // Descriptor will be updated once textures are uploaded (imageView +
    // sampler from TextureManager).
    return true;
}

// ---------------------------------------------------------------------------
// graphics pipeline (with descriptor set layout + 9-float vertex)
// ---------------------------------------------------------------------------
bool VulkanRenderer::createGraphicsPipeline(const std::string& shaderDir) {
    auto vertCode = readFile(shaderDir + "/textured.vert.spv");
    auto fragCode = readFile(shaderDir + "/textured.frag.spv");
    if (vertCode.empty() || fragCode.empty()) {
        std::cerr << "Renderer: failed to read SPIR-V shaders from "
                  << shaderDir << "\n";
        return false;
    }

    VkShaderModule vertMod = createShaderModule(m_device, vertCode);
    VkShaderModule fragMod = createShaderModule(m_device, fragCode);
    if (vertMod == VK_NULL_HANDLE || fragMod == VK_NULL_HANDLE) {
        std::cerr << "Renderer: failed to create shader modules\n";
        if (vertMod != VK_NULL_HANDLE) vkDestroyShaderModule(m_device, vertMod, nullptr);
        if (fragMod != VK_NULL_HANDLE) vkDestroyShaderModule(m_device, fragMod, nullptr);
        return false;
    }

    VkPipelineShaderStageCreateInfo vertStage{};
    vertStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertStage.module = vertMod;
    vertStage.pName = "main";
    VkPipelineShaderStageCreateInfo fragStage{};
    fragStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragStage.module = fragMod;
    fragStage.pName = "main";
    VkPipelineShaderStageCreateInfo stages[2] = {vertStage, fragStage};

    // Vertex input: binding 0, stride 9 floats = 36 bytes.
    //   loc 0: pos   vec2  (offset 0)
    //   loc 1: color vec4  (offset 8)
    //   loc 2: uv    vec2  (offset 24)
    //   loc 3: layer float (offset 32)
    VkVertexInputBindingDescription bindingDesc{};
    bindingDesc.binding = 0;
    bindingDesc.stride = 9 * sizeof(float);
    bindingDesc.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrDesc[4] = {};
    attrDesc[0].binding = 0; attrDesc[0].location = 0;
    attrDesc[0].format = VK_FORMAT_R32G32_SFLOAT;
    attrDesc[0].offset = 0;
    attrDesc[1].binding = 0; attrDesc[1].location = 1;
    attrDesc[1].format = VK_FORMAT_R32G32B32A32_SFLOAT;
    attrDesc[1].offset = 2 * sizeof(float);
    attrDesc[2].binding = 0; attrDesc[2].location = 2;
    attrDesc[2].format = VK_FORMAT_R32G32_SFLOAT;
    attrDesc[2].offset = 6 * sizeof(float);
    attrDesc[3].binding = 0; attrDesc[3].location = 3;
    attrDesc[3].format = VK_FORMAT_R32_SFLOAT;
    attrDesc[3].offset = 8 * sizeof(float);

    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &bindingDesc;
    vi.vertexAttributeDescriptionCount = 4;
    vi.pVertexAttributeDescriptions = attrDesc;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    ia.primitiveRestartEnable = VK_FALSE;

    VkPipelineViewportStateCreateInfo vp{};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &blend;

    VkPipelineDepthStencilStateCreateInfo ds{};

    VkDynamicState dynamicStates[2] = {VK_DYNAMIC_STATE_VIEWPORT,
                                       VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{};
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynamicStates;

    // Push constants: viewport(2) + scale(2) + textureLayer(1 int) = 20 bytes.
    VkPushConstantRange pushConst{};
    pushConst.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushConst.offset = 0;
    pushConst.size = 20;

    VkDescriptorSetLayout layouts[1] = {m_descriptorSetLayout};
    VkPipelineLayoutCreateInfo layoutCi{};
    layoutCi.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutCi.setLayoutCount = 1;
    layoutCi.pSetLayouts = layouts;
    layoutCi.pushConstantRangeCount = 1;
    layoutCi.pPushConstantRanges = &pushConst;

    if (vkCreatePipelineLayout(m_device, &layoutCi, nullptr,
                               &m_pipelineLayout) != VK_SUCCESS) {
        std::cerr << "Renderer: vkCreatePipelineLayout failed\n";
        vkDestroyShaderModule(m_device, vertMod, nullptr);
        vkDestroyShaderModule(m_device, fragMod, nullptr);
        return false;
    }

    VkPipelineRenderingCreateInfo renderingCi{};
    renderingCi.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingCi.colorAttachmentCount = 1;
    renderingCi.pColorAttachmentFormats = &m_swapchainFormat;

    VkGraphicsPipelineCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.pNext = &renderingCi;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dyn;
    ci.layout = m_pipelineLayout;
    ci.renderPass = VK_NULL_HANDLE;
    ci.subpass = 0;

    VkResult res = vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1,
                                             &ci, nullptr, &m_pipeline);
    vkDestroyShaderModule(m_device, vertMod, nullptr);
    vkDestroyShaderModule(m_device, fragMod, nullptr);
    return checkValidationResult(res, "vkCreateGraphicsPipelines");
}

bool VulkanRenderer::createCommandPool() {
    VkCommandPoolCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    ci.queueFamilyIndex = m_graphicsQueueFamily;
    if (vkCreateCommandPool(m_device, &ci, nullptr, &m_commandPool) != VK_SUCCESS) {
        std::cerr << "Renderer: vkCreateCommandPool failed\n";
        return false;
    }

    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = m_commandPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = MAX_FRAMES_IN_FLIGHT;
    std::array<VkCommandBuffer, MAX_FRAMES_IN_FLIGHT> commandBuffers{};
    if (vkAllocateCommandBuffers(m_device, &ai, commandBuffers.data()) != VK_SUCCESS) {
        std::cerr << "Renderer: vkAllocateCommandBuffers failed\n";
        return false;
    }
    for (uint32_t index = 0; index < MAX_FRAMES_IN_FLIGHT; ++index)
        m_frames[index].commandBuffer = commandBuffers[index];
    return true;
}

// ---------------------------------------------------------------------------
// buffers / sync
// ---------------------------------------------------------------------------
static uint32_t memoryTypeIndex(VkPhysicalDevice pd, uint32_t typeBits,
                                VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties memProps;
    vkGetPhysicalDeviceMemoryProperties(pd, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) &&
            (memProps.memoryTypes[i].propertyFlags & props) == props)
            return i;
    }
    return std::numeric_limits<uint32_t>::max();
}

#if defined(LYRA_ENABLE_OFFSCREEN_RENDERING)
bool VulkanRenderer::createOffscreenImages() {
    VkFormatProperties formatProperties{};
    vkGetPhysicalDeviceFormatProperties(m_physicalDevice, m_swapchainFormat,
                                        &formatProperties);
    const VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
                                       VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                       VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if ((formatProperties.optimalTilingFeatures & needed) != needed) {
        std::cerr << "Renderer: swapchain format cannot be used for sampled "
                     "offscreen rendering\n";
        return false;
    }

    auto createImage = [this](VkExtent2D extent, VkImage& image,
                              VkDeviceMemory& memory, VkImageView& view) -> bool {
        VkImageCreateInfo imageInfo{};
        imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = m_swapchainFormat;
        imageInfo.extent = {extent.width, extent.height, 1};
        imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = 1;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                          VK_IMAGE_USAGE_SAMPLED_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(m_device, &imageInfo, nullptr, &image) != VK_SUCCESS)
            return false;

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(m_device, image, &requirements);
        const uint32_t memoryType = memoryTypeIndex(
            m_physicalDevice, requirements.memoryTypeBits,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (memoryType == std::numeric_limits<uint32_t>::max()) return false;

        VkMemoryAllocateInfo allocation{};
        allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = memoryType;
        if (vkAllocateMemory(m_device, &allocation, nullptr, &memory) != VK_SUCCESS ||
            vkBindImageMemory(m_device, image, memory, 0) != VK_SUCCESS)
            return false;

        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = m_swapchainFormat;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.layerCount = 1;
        return vkCreateImageView(m_device, &viewInfo, nullptr, &view) == VK_SUCCESS;
    };

    m_blurExtent = {
        std::max(m_swapchainExtent.width / 2u, 1u),
        std::max(m_swapchainExtent.height / 2u, 1u),
    };
    for (FrameResources& frame : m_frames) {
        if (!createImage(m_swapchainExtent, frame.sceneImage,
                         frame.sceneImageMemory, frame.sceneImageView))
            return false;
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
        if (!createImage(m_blurExtent, frame.blurScratchImage,
                         frame.blurScratchMemory, frame.blurScratchView) ||
            !createImage(m_blurExtent, frame.blurredImage,
                         frame.blurredImageMemory, frame.blurredImageView))
            return false;
#endif
        frame.sceneImageInitialized = false;
        frame.blurImagesInitialized = false;
    }
    m_swapchainImageInitialized.assign(m_swapchainImages.size(), false);
    return updateBackdropDescriptorSets();
}

bool VulkanRenderer::createBackdropBlurResources() {
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.maxLod = 0.0f;
    if (vkCreateSampler(m_device, &samplerInfo, nullptr,
                        &m_backdropSampler) != VK_SUCCESS)
        return false;

    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &binding;
    if (vkCreateDescriptorSetLayout(m_device, &layoutInfo, nullptr,
                                    &m_backdropDescriptorSetLayout) != VK_SUCCESS)
        return false;

    constexpr uint32_t setsPerFrame = 3;
    constexpr uint32_t totalSets = setsPerFrame * MAX_FRAMES_IN_FLIGHT;
    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSize.descriptorCount = totalSets;
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = totalSets;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    if (vkCreateDescriptorPool(m_device, &poolInfo, nullptr,
                               &m_backdropDescriptorPool) != VK_SUCCESS)
        return false;

    std::array<VkDescriptorSetLayout, totalSets> layouts{};
    layouts.fill(m_backdropDescriptorSetLayout);
    std::array<VkDescriptorSet, totalSets> sets{};
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = m_backdropDescriptorPool;
    allocation.descriptorSetCount = totalSets;
    allocation.pSetLayouts = layouts.data();
    if (vkAllocateDescriptorSets(m_device, &allocation, sets.data()) != VK_SUCCESS)
        return false;
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        m_frames[i].sceneDescriptorSet = sets[i * setsPerFrame + 0];
        m_frames[i].scratchDescriptorSet = sets[i * setsPerFrame + 1];
        m_frames[i].blurredDescriptorSet = sets[i * setsPerFrame + 2];
    }

    if (!updateBackdropDescriptorSets()) return false;
    return createBackdropBlurPipeline();
}

bool VulkanRenderer::updateBackdropDescriptorSets() {
    if (m_device == VK_NULL_HANDLE ||
        m_backdropDescriptorPool == VK_NULL_HANDLE)
        return true;

    for (FrameResources& frame : m_frames) {
        if (frame.sceneImageView == VK_NULL_HANDLE) continue;
        VkDescriptorImageInfo imageInfos[3]{};
        imageInfos[0] = {m_backdropSampler, frame.sceneImageView,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
        imageInfos[1] = {m_backdropSampler, frame.blurScratchView,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        imageInfos[2] = {m_backdropSampler, frame.blurredImageView,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
#else
        imageInfos[1] = imageInfos[0];
        imageInfos[2] = imageInfos[0];
#endif

        const VkDescriptorSet sets[3] = {
            frame.sceneDescriptorSet, frame.scratchDescriptorSet,
            frame.blurredDescriptorSet};
        VkWriteDescriptorSet writes[3]{};
        for (uint32_t i = 0; i < 3; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = sets[i];
            writes[i].dstBinding = 0;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &imageInfos[i];
        }
        vkUpdateDescriptorSets(m_device, 3, writes, 0, nullptr);
    }
    return true;
}

bool VulkanRenderer::createBackdropBlurPipeline() {
    const auto vertexCode = readFile(m_shaderDir + "/backdrop_blur.vert.spv");
    const auto fragmentCode = readFile(m_shaderDir + "/backdrop_blur.frag.spv");
    if (vertexCode.empty() || fragmentCode.empty()) {
        std::cerr << "Renderer: missing backdrop blur shaders in "
                  << m_shaderDir << '\n';
        return false;
    }
    VkShaderModule vertexModule = createShaderModule(m_device, vertexCode);
    VkShaderModule fragmentModule = createShaderModule(m_device, fragmentCode);
    if (vertexModule == VK_NULL_HANDLE || fragmentModule == VK_NULL_HANDLE) {
        if (vertexModule != VK_NULL_HANDLE)
            vkDestroyShaderModule(m_device, vertexModule, nullptr);
        if (fragmentModule != VK_NULL_HANDLE)
            vkDestroyShaderModule(m_device, fragmentModule, nullptr);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertexModule;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragmentModule;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo colorBlend{};
    colorBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlend.attachmentCount = 1;
    colorBlend.pAttachments = &blend;
    VkDynamicState dynamicStates[] = {
        VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkPushConstantRange pushConstants{};
    pushConstants.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pushConstants.size = 4 * sizeof(float);
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &m_backdropDescriptorSetLayout;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushConstants;
    if (vkCreatePipelineLayout(m_device, &layoutInfo, nullptr,
                               &m_backdropPipelineLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(m_device, vertexModule, nullptr);
        vkDestroyShaderModule(m_device, fragmentModule, nullptr);
        return false;
    }

    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &m_swapchainFormat;
    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.pNext = &rendering;
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = stages;
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &assembly;
    pipelineInfo.pViewportState = &viewport;
    pipelineInfo.pRasterizationState = &raster;
    pipelineInfo.pMultisampleState = &multisample;
    pipelineInfo.pColorBlendState = &colorBlend;
    pipelineInfo.pDynamicState = &dynamic;
    pipelineInfo.layout = m_backdropPipelineLayout;
    const VkResult result = vkCreateGraphicsPipelines(
        m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_backdropPipeline);
    vkDestroyShaderModule(m_device, vertexModule, nullptr);
    vkDestroyShaderModule(m_device, fragmentModule, nullptr);
    return checkValidationResult(result, "vkCreateGraphicsPipelines(backdrop)");
}

void VulkanRenderer::destroyBackdropBlurResources() {
    if (m_device == VK_NULL_HANDLE) return;
    if (m_backdropPipeline != VK_NULL_HANDLE)
        vkDestroyPipeline(m_device, m_backdropPipeline, nullptr);
    m_backdropPipeline = VK_NULL_HANDLE;
    if (m_backdropPipelineLayout != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(m_device, m_backdropPipelineLayout, nullptr);
    m_backdropPipelineLayout = VK_NULL_HANDLE;
    if (m_backdropDescriptorPool != VK_NULL_HANDLE)
        vkDestroyDescriptorPool(m_device, m_backdropDescriptorPool, nullptr);
    m_backdropDescriptorPool = VK_NULL_HANDLE;
    for (FrameResources& frame : m_frames) {
        frame.sceneDescriptorSet = VK_NULL_HANDLE;
        frame.scratchDescriptorSet = VK_NULL_HANDLE;
        frame.blurredDescriptorSet = VK_NULL_HANDLE;
    }
    if (m_backdropDescriptorSetLayout != VK_NULL_HANDLE)
        vkDestroyDescriptorSetLayout(m_device, m_backdropDescriptorSetLayout, nullptr);
    m_backdropDescriptorSetLayout = VK_NULL_HANDLE;
    if (m_backdropSampler != VK_NULL_HANDLE)
        vkDestroySampler(m_device, m_backdropSampler, nullptr);
    m_backdropSampler = VK_NULL_HANDLE;
}
#endif

bool VulkanRenderer::createBuffers() {
    m_vertexBufferSize = MAX_RECTANGLES * 4 * 9 * sizeof(float);
    m_indexBufferSize = MAX_RECTANGLES * 6 * sizeof(uint32_t);

    auto createBuffer = [this](VkDeviceSize size, VkBufferUsageFlags usage,
                               VkBuffer& buf, VkDeviceMemory& mem,
                               void*& mapped) -> bool {
        VkBufferCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        ci.size = size;
        ci.usage = usage;
        ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(m_device, &ci, nullptr, &buf) != VK_SUCCESS)
            return false;
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(m_device, buf, &req);
        uint32_t mt = memoryTypeIndex(m_physicalDevice, req.memoryTypeBits,
                                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                      VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (mt == std::numeric_limits<uint32_t>::max()) {
            vkDestroyBuffer(m_device, buf, nullptr);
            buf = VK_NULL_HANDLE;
            return false;
        }
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = mt;
        if (vkAllocateMemory(m_device, &ai, nullptr, &mem) != VK_SUCCESS ||
            vkBindBufferMemory(m_device, buf, mem, 0) != VK_SUCCESS) {
            if (mem != VK_NULL_HANDLE) {
                vkFreeMemory(m_device, mem, nullptr);
                mem = VK_NULL_HANDLE;
            }
            vkDestroyBuffer(m_device, buf, nullptr);
            buf = VK_NULL_HANDLE;
            return false;
        }
        void* data = nullptr;
        if (vkMapMemory(m_device, mem, 0, size, 0, &data) != VK_SUCCESS ||
            data == nullptr) {
            vkFreeMemory(m_device, mem, nullptr);
            mem = VK_NULL_HANDLE;
            vkDestroyBuffer(m_device, buf, nullptr);
            buf = VK_NULL_HANDLE;
            return false;
        }
        mapped = data;
        return true;
    };

    for (FrameResources& frame : m_frames) {
        void* vertexData = nullptr;
        if (!createBuffer(m_vertexBufferSize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                          frame.vertexBuffer, frame.vertexBufferMemory,
                          vertexData))
            return false;
        frame.vertexMapped = static_cast<float*>(vertexData);

        void* indexData = nullptr;
        if (!createBuffer(m_indexBufferSize, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                          frame.indexBuffer, frame.indexBufferMemory,
                          indexData))
            return false;
        frame.indexMapped = static_cast<uint32_t*>(indexData);
    }
    return true;
}

bool VulkanRenderer::createTextResources() {
    if (!m_fontAtlas.load(FONT_PATH, FONT_RASTER_SIZE)) return false;
    if (!createTextDescriptorResources()) return false;
    if (!createGlyphTextureArray()) return false;
    if (!updateTextDescriptorSet()) return false;
    if (!createTextBuffers()) return false;
    if (!createTextPipeline()) return false;
    return true;
}

bool VulkanRenderer::createTextDescriptorResources() {
    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &binding;
    if (vkCreateDescriptorSetLayout(m_device, &layoutInfo, nullptr,
                                    &m_textDescriptorSetLayout) != VK_SUCCESS) {
        std::cerr << "Text: failed to create glyph descriptor-set layout\n";
        return false;
    }

    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSize.descriptorCount = 1;
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    if (vkCreateDescriptorPool(m_device, &poolInfo, nullptr,
                               &m_textDescriptorPool) != VK_SUCCESS) {
        std::cerr << "Text: failed to create glyph descriptor pool\n";
        return false;
    }

    VkDescriptorSetAllocateInfo allocateInfo{};
    allocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocateInfo.descriptorPool = m_textDescriptorPool;
    allocateInfo.descriptorSetCount = 1;
    allocateInfo.pSetLayouts = &m_textDescriptorSetLayout;
    if (vkAllocateDescriptorSets(m_device, &allocateInfo,
                                 &m_textDescriptorSet) != VK_SUCCESS) {
        std::cerr << "Text: failed to allocate glyph descriptor set\n";
        return false;
    }
    return true;
}

bool VulkanRenderer::createGlyphTextureArray() {
    const uint32_t width = static_cast<uint32_t>(m_fontAtlas.width());
    const uint32_t height = static_cast<uint32_t>(m_fontAtlas.height());
    const uint32_t layers = m_fontAtlas.layerCount();
    const auto& pixels = m_fontAtlas.pixels();
    if (width == 0 || height == 0 || layers == 0 || pixels.empty()) {
        std::cerr << "Text: glyph atlas is empty\n";
        return false;
    }

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(m_physicalDevice, &properties);
    if (width > properties.limits.maxImageDimension2D ||
        height > properties.limits.maxImageDimension2D ||
        layers > properties.limits.maxImageArrayLayers) {
        std::cerr << "Text: glyph array exceeds device image limits\n";
        return false;
    }
    VkFormatProperties formatProperties{};
    vkGetPhysicalDeviceFormatProperties(m_physicalDevice, VK_FORMAT_R8_UNORM,
                                        &formatProperties);
    const VkFormatFeatureFlags requiredFeatures =
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    if ((formatProperties.optimalTilingFeatures & requiredFeatures) != requiredFeatures) {
        std::cerr << "Text: device cannot sample/upload VK_FORMAT_R8_UNORM glyphs\n";
        return false;
    }

    const VkDeviceSize layerBytes = static_cast<VkDeviceSize>(width) * height;
    const VkDeviceSize uploadBytes = layerBytes * layers;
    if (uploadBytes != pixels.size()) {
        std::cerr << "Text: glyph atlas byte count does not match its dimensions\n";
        return false;
    }

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
    auto destroyStaging = [&]() {
        if (stagingBuffer != VK_NULL_HANDLE)
            vkDestroyBuffer(m_device, stagingBuffer, nullptr);
        if (stagingMemory != VK_NULL_HANDLE)
            vkFreeMemory(m_device, stagingMemory, nullptr);
    };

    VkBufferCreateInfo stagingInfo{};
    stagingInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    stagingInfo.size = uploadBytes;
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    stagingInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(m_device, &stagingInfo, nullptr, &stagingBuffer) != VK_SUCCESS) {
        std::cerr << "Text: failed to create glyph staging buffer\n";
        return false;
    }

    VkMemoryRequirements stagingRequirements{};
    vkGetBufferMemoryRequirements(m_device, stagingBuffer, &stagingRequirements);
    const uint32_t hostMemoryType = memoryTypeIndex(
        m_physicalDevice, stagingRequirements.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (hostMemoryType == std::numeric_limits<uint32_t>::max()) {
        std::cerr << "Text: no host-visible coherent memory for glyph upload\n";
        destroyStaging();
        return false;
    }

    VkMemoryAllocateInfo stagingAllocation{};
    stagingAllocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    stagingAllocation.allocationSize = stagingRequirements.size;
    stagingAllocation.memoryTypeIndex = hostMemoryType;
    if (vkAllocateMemory(m_device, &stagingAllocation, nullptr,
                         &stagingMemory) != VK_SUCCESS ||
        vkBindBufferMemory(m_device, stagingBuffer, stagingMemory, 0) != VK_SUCCESS) {
        std::cerr << "Text: failed to allocate glyph staging memory\n";
        destroyStaging();
        return false;
    }
    void* mappedStaging = nullptr;
    if (vkMapMemory(m_device, stagingMemory, 0, uploadBytes, 0,
                    &mappedStaging) != VK_SUCCESS) {
        std::cerr << "Text: failed to map glyph staging memory\n";
        destroyStaging();
        return false;
    }
    std::memcpy(mappedStaging, pixels.data(), pixels.size());
    vkUnmapMemory(m_device, stagingMemory);

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R8_UNORM;
    imageInfo.extent = {width, height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = layers;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(m_device, &imageInfo, nullptr,
                      &m_glyphArrayImage) != VK_SUCCESS) {
        std::cerr << "Text: failed to create glyph texture array\n";
        destroyStaging();
        return false;
    }

    VkMemoryRequirements imageRequirements{};
    vkGetImageMemoryRequirements(m_device, m_glyphArrayImage, &imageRequirements);
    const uint32_t deviceMemoryType = memoryTypeIndex(
        m_physicalDevice, imageRequirements.memoryTypeBits,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (deviceMemoryType == std::numeric_limits<uint32_t>::max()) {
        std::cerr << "Text: no device-local memory for glyph texture array\n";
        destroyStaging();
        return false;
    }
    VkMemoryAllocateInfo imageAllocation{};
    imageAllocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    imageAllocation.allocationSize = imageRequirements.size;
    imageAllocation.memoryTypeIndex = deviceMemoryType;
    if (vkAllocateMemory(m_device, &imageAllocation, nullptr,
                         &m_glyphArrayMemory) != VK_SUCCESS ||
        vkBindImageMemory(m_device, m_glyphArrayImage, m_glyphArrayMemory, 0) != VK_SUCCESS) {
        std::cerr << "Text: failed to allocate glyph image memory\n";
        destroyStaging();
        return false;
    }

    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo commandAllocation{};
    commandAllocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    commandAllocation.commandPool = m_commandPool;
    commandAllocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commandAllocation.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(m_device, &commandAllocation,
                                 &commandBuffer) != VK_SUCCESS) {
        std::cerr << "Text: failed to allocate glyph upload command buffer\n";
        destroyStaging();
        return false;
    }

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkResult result = vkBeginCommandBuffer(commandBuffer, &beginInfo);
    if (result == VK_SUCCESS) {
        VkImageMemoryBarrier toTransfer{};
        toTransfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toTransfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.image = m_glyphArrayImage;
        toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
        vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                             0, nullptr, 1, &toTransfer);

        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers};
        copy.imageExtent = {width, height, 1};
        vkCmdCopyBufferToImage(commandBuffer, stagingBuffer, m_glyphArrayImage,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

        VkImageMemoryBarrier toShader{};
        toShader.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toShader.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toShader.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        toShader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toShader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toShader.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toShader.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toShader.image = m_glyphArrayImage;
        toShader.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
        vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                             0, nullptr, 0, nullptr, 1, &toShader);
        result = vkEndCommandBuffer(commandBuffer);
    }

    VkFence uploadFence = VK_NULL_HANDLE;
    if (result == VK_SUCCESS) {
        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        result = vkCreateFence(m_device, &fenceInfo, nullptr, &uploadFence);
    }
    if (result == VK_SUCCESS) {
        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commandBuffer;
        result = vkQueueSubmit(m_graphicsQueue, 1, &submit, uploadFence);
        if (result == VK_SUCCESS)
            result = vkWaitForFences(m_device, 1, &uploadFence, VK_TRUE, UINT64_MAX);
    }
    if (uploadFence != VK_NULL_HANDLE) vkDestroyFence(m_device, uploadFence, nullptr);
    vkFreeCommandBuffers(m_device, m_commandPool, 1, &commandBuffer);
    destroyStaging();
    if (result != VK_SUCCESS) {
        std::cerr << "Text: glyph upload command failed with VkResult " << result << '\n';
        return false;
    }

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = m_glyphArrayImage;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    viewInfo.format = VK_FORMAT_R8_UNORM;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
    if (vkCreateImageView(m_device, &viewInfo, nullptr,
                          &m_glyphArrayImageView) != VK_SUCCESS) {
        std::cerr << "Text: failed to create glyph array image view\n";
        return false;
    }

    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.maxAnisotropy = 1.0f;
    samplerInfo.maxLod = 0.0f;
    if (vkCreateSampler(m_device, &samplerInfo, nullptr,
                        &m_glyphSampler) != VK_SUCCESS) {
        std::cerr << "Text: failed to create glyph sampler\n";
        return false;
    }
    return true;
}

bool VulkanRenderer::updateTextDescriptorSet() {
    if (m_textDescriptorSet == VK_NULL_HANDLE ||
        m_glyphArrayImageView == VK_NULL_HANDLE ||
        m_glyphSampler == VK_NULL_HANDLE) return false;

    VkDescriptorImageInfo imageInfo{};
    imageInfo.sampler = m_glyphSampler;
    imageInfo.imageView = m_glyphArrayImageView;
    imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_textDescriptorSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &imageInfo;
    vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
    return true;
}

bool VulkanRenderer::createTextBuffers() {
    constexpr VkDeviceSize floatsPerVertex = 9;
    constexpr VkDeviceSize verticesPerGlyph = 4;
    constexpr VkDeviceSize indicesPerGlyph = 6;
    const VkDeviceSize vertexBytes = MAX_TEXT_GLYPHS * verticesPerGlyph *
                                     floatsPerVertex * sizeof(float);
    const VkDeviceSize indexBytes = MAX_TEXT_GLYPHS * indicesPerGlyph * sizeof(uint32_t);

    auto createMappedBuffer = [this](VkDeviceSize size, VkBufferUsageFlags usage,
                                     VkBuffer& buffer, VkDeviceMemory& memory,
                                     void** mapped) -> bool {
        VkBufferCreateInfo bufferInfo{};
        bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size = size;
        bufferInfo.usage = usage;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(m_device, &bufferInfo, nullptr, &buffer) != VK_SUCCESS)
            return false;
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(m_device, buffer, &requirements);
        const uint32_t type = memoryTypeIndex(
            m_physicalDevice, requirements.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (type == std::numeric_limits<uint32_t>::max()) return false;
        VkMemoryAllocateInfo allocation{};
        allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = type;
        if (vkAllocateMemory(m_device, &allocation, nullptr, &memory) != VK_SUCCESS ||
            vkBindBufferMemory(m_device, buffer, memory, 0) != VK_SUCCESS)
            return false;
        return vkMapMemory(m_device, memory, 0, size, 0, mapped) == VK_SUCCESS;
    };

    for (FrameResources& frame : m_frames) {
        void* vertexData = nullptr;
        if (!createMappedBuffer(vertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                frame.textVertexBuffer,
                                frame.textVertexBufferMemory, &vertexData)) {
            std::cerr << "Text: failed to allocate text vertex buffer\n";
            return false;
        }
        frame.textVertexMapped = static_cast<float*>(vertexData);

        void* indexData = nullptr;
        if (!createMappedBuffer(indexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                                frame.textIndexBuffer,
                                frame.textIndexBufferMemory, &indexData)) {
            std::cerr << "Text: failed to allocate text index buffer\n";
            return false;
        }
        frame.textIndexMapped = static_cast<uint32_t*>(indexData);
    }
    return true;
}

bool VulkanRenderer::createTextPipeline() {
    const auto vertexCode = readFile(m_shaderDir + "/text.vert.spv");
    const auto fragmentCode = readFile(m_shaderDir + "/text.frag.spv");
    if (vertexCode.empty() || fragmentCode.empty()) {
        std::cerr << "Text: missing text.vert.spv or text.frag.spv in "
                  << m_shaderDir << '\n';
        return false;
    }
    VkShaderModule vertexModule = createShaderModule(m_device, vertexCode);
    VkShaderModule fragmentModule = createShaderModule(m_device, fragmentCode);
    if (vertexModule == VK_NULL_HANDLE || fragmentModule == VK_NULL_HANDLE) {
        if (vertexModule != VK_NULL_HANDLE) vkDestroyShaderModule(m_device, vertexModule, nullptr);
        if (fragmentModule != VK_NULL_HANDLE) vkDestroyShaderModule(m_device, fragmentModule, nullptr);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertexModule;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragmentModule;
    stages[1].pName = "main";

    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = 9 * sizeof(float);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attributes[4]{};
    // VkVertexInputAttributeDescription field order is location, binding,
    // format, offset (not binding, location, format, offset).
    attributes[0] = {0, 0, VK_FORMAT_R32G32_SFLOAT, 0};
    attributes[1] = {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 2 * sizeof(float)};
    attributes[2] = {2, 0, VK_FORMAT_R32G32_SFLOAT, 6 * sizeof(float)};
    attributes[3] = {3, 0, VK_FORMAT_R32_SFLOAT, 8 * sizeof(float)};
    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &binding;
    vertexInput.vertexAttributeDescriptionCount = 4;
    vertexInput.pVertexAttributeDescriptions = attributes;

    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    raster.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo colorBlend{};
    colorBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlend.attachmentCount = 1;
    colorBlend.pAttachments = &blend;

    VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkPushConstantRange pushConstants{};
    pushConstants.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pushConstants.size = 4 * sizeof(float);
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &m_textDescriptorSetLayout;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushConstants;
    if (vkCreatePipelineLayout(m_device, &layoutInfo, nullptr,
                               &m_textPipelineLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(m_device, vertexModule, nullptr);
        vkDestroyShaderModule(m_device, fragmentModule, nullptr);
        std::cerr << "Text: failed to create text pipeline layout\n";
        return false;
    }

    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &m_swapchainFormat;
    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.pNext = &rendering;
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = stages;
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &assembly;
    pipelineInfo.pViewportState = &viewport;
    pipelineInfo.pRasterizationState = &raster;
    pipelineInfo.pMultisampleState = &multisample;
    pipelineInfo.pColorBlendState = &colorBlend;
    pipelineInfo.pDynamicState = &dynamic;
    pipelineInfo.layout = m_textPipelineLayout;
    pipelineInfo.renderPass = VK_NULL_HANDLE;

    const VkResult result = vkCreateGraphicsPipelines(
        m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_textPipeline);
    vkDestroyShaderModule(m_device, vertexModule, nullptr);
    vkDestroyShaderModule(m_device, fragmentModule, nullptr);
    if (result != VK_SUCCESS) {
        std::cerr << "Text: failed to create text graphics pipeline (VkResult "
                  << result << ")\n";
        return false;
    }
    return true;
}

void VulkanRenderer::destroyTextResources() {
    if (m_device == VK_NULL_HANDLE) return;

    if (m_textPipeline != VK_NULL_HANDLE) vkDestroyPipeline(m_device, m_textPipeline, nullptr);
    m_textPipeline = VK_NULL_HANDLE;
    if (m_textPipelineLayout != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(m_device, m_textPipelineLayout, nullptr);
    m_textPipelineLayout = VK_NULL_HANDLE;

    if (m_textDescriptorPool != VK_NULL_HANDLE)
        vkDestroyDescriptorPool(m_device, m_textDescriptorPool, nullptr);
    m_textDescriptorPool = VK_NULL_HANDLE;
    m_textDescriptorSet = VK_NULL_HANDLE;
    if (m_textDescriptorSetLayout != VK_NULL_HANDLE)
        vkDestroyDescriptorSetLayout(m_device, m_textDescriptorSetLayout, nullptr);
    m_textDescriptorSetLayout = VK_NULL_HANDLE;

    if (m_glyphSampler != VK_NULL_HANDLE) vkDestroySampler(m_device, m_glyphSampler, nullptr);
    m_glyphSampler = VK_NULL_HANDLE;
    if (m_glyphArrayImageView != VK_NULL_HANDLE)
        vkDestroyImageView(m_device, m_glyphArrayImageView, nullptr);
    m_glyphArrayImageView = VK_NULL_HANDLE;
    if (m_glyphArrayImage != VK_NULL_HANDLE) vkDestroyImage(m_device, m_glyphArrayImage, nullptr);
    m_glyphArrayImage = VK_NULL_HANDLE;
    if (m_glyphArrayMemory != VK_NULL_HANDLE) vkFreeMemory(m_device, m_glyphArrayMemory, nullptr);
    m_glyphArrayMemory = VK_NULL_HANDLE;

    for (FrameResources& frame : m_frames) {
        if (frame.textVertexMapped &&
            frame.textVertexBufferMemory != VK_NULL_HANDLE)
            vkUnmapMemory(m_device, frame.textVertexBufferMemory);
        frame.textVertexMapped = nullptr;
        if (frame.textVertexBuffer != VK_NULL_HANDLE)
            vkDestroyBuffer(m_device, frame.textVertexBuffer, nullptr);
        frame.textVertexBuffer = VK_NULL_HANDLE;
        if (frame.textVertexBufferMemory != VK_NULL_HANDLE)
            vkFreeMemory(m_device, frame.textVertexBufferMemory, nullptr);
        frame.textVertexBufferMemory = VK_NULL_HANDLE;

        if (frame.textIndexMapped &&
            frame.textIndexBufferMemory != VK_NULL_HANDLE)
            vkUnmapMemory(m_device, frame.textIndexBufferMemory);
        frame.textIndexMapped = nullptr;
        if (frame.textIndexBuffer != VK_NULL_HANDLE)
            vkDestroyBuffer(m_device, frame.textIndexBuffer, nullptr);
        frame.textIndexBuffer = VK_NULL_HANDLE;
        if (frame.textIndexBufferMemory != VK_NULL_HANDLE)
            vkFreeMemory(m_device, frame.textIndexBufferMemory, nullptr);
        frame.textIndexBufferMemory = VK_NULL_HANDLE;
        frame.textRevision = 0;
    }
    m_textVertexData.clear();
    m_textIndexData.clear();
    m_cachedTextBatch.clear();
    m_textDraws.clear();
    m_textBatchDirty = true;
    m_textRevision = 1;
    m_textIndexCount = 0;
}

bool VulkanRenderer::createSyncObjects() {
    VkSemaphoreCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (FrameResources& frame : m_frames) {
        if (vkCreateSemaphore(m_device, &sci, nullptr,
                              &frame.imageAvailableSemaphore) != VK_SUCCESS ||
            vkCreateFence(m_device, &fci, nullptr,
                          &frame.inFlightFence) != VK_SUCCESS) {
            std::cerr << "Renderer: frame synchronization creation failed\n";
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// texture management
// ---------------------------------------------------------------------------
int VulkanRenderer::addTexture(TextureRecord tex) {
    int layer = m_textureManager->addTexture(std::move(tex));
    if (layer >= 0) signal(RendererSignal::ContentChanged);
    return layer;
}

bool VulkanRenderer::uploadTextures() {
    if (m_descriptorSet == VK_NULL_HANDLE) return false;
    if (m_textureManager->image() != VK_NULL_HANDLE &&
        m_textureManager->uploadedLayerCount() == m_textureManager->layerCount()) {
        return true;
    }
    if (!m_textureManager->uploadToVulkan(m_device, m_physicalDevice,
                                         m_graphicsQueue, m_commandPool, m_descriptorSet)) {
        return false;
    }
    signal(RendererSignal::ContentChanged);
    return true;
}

// ---------------------------------------------------------------------------
// resize / recreate swapchain
// ---------------------------------------------------------------------------
void VulkanRenderer::framebufferResized(int fbWidth, int fbHeight,
                                        int winWidth, int winHeight) {
    m_fbWidth = fbWidth;
    m_fbHeight = fbHeight;
    m_winWidth = winWidth;
    m_winHeight = winHeight;
    m_swapchainOutdated = true;
    signal(RendererSignal::ContentChanged);
}

bool VulkanRenderer::recreateSwapchain() {
    vkDeviceWaitIdle(m_device);
    cleanupSwapchain();

    if (!createSwapchain()) return false;
    if (!createImageViews()) return false;
#if defined(LYRA_ENABLE_OFFSCREEN_RENDERING)
    if (!createOffscreenImages() || !updateBackdropDescriptorSets()) return false;
#endif

    m_swapchainOutdated = false;
    std::cout << "Renderer: swapchain recreated ("
              << m_swapchainExtent.width << "x" << m_swapchainExtent.height
              << ")\n";
    return true;
}

// ---------------------------------------------------------------------------
// batch build + draw
// ---------------------------------------------------------------------------
void VulkanRenderer::buildBatches() {
    m_drawGroups.clear();
    m_totalVertexCount = 0;
    m_totalIndexCount = 0;

    if (m_frames[0].vertexMapped == nullptr ||
        m_frames[0].indexMapped == nullptr)
        return;
    m_vertexData.resize(MAX_RECTANGLES * 4 * 9);
    m_indexData.resize(MAX_RECTANGLES * 6);

    // Keep painter's order: merge only adjacent rectangles using the same
    // texture layer. Each draw group's vertices and indices are contiguous.
    DrawGroup* currentGroup = nullptr;
    uint32_t baseVertex = 0;
    size_t rectangleCount = 0;
    bool capacityWarningPrinted = false;
    m_cachedBatchSnapshot.clear();
    m_cachedBatchSnapshot.reserve(m_rectangles.size());
    for (Rectangle* rectangle : m_rectangles) {
        if (!rectangle) continue;
        RectangleBatchSnapshot snapshot;
        snapshot.rectangle = rectangle;
        snapshot.geometry = {
            rectangle->x, rectangle->y, rectangle->width, rectangle->height,
            rectangle->color[0], rectangle->color[1], rectangle->color[2], rectangle->color[3],
            rectangle->uv[0], rectangle->uv[1], rectangle->uv[2], rectangle->uv[3],
            rectangle->uv[4], rectangle->uv[5], rectangle->uv[6], rectangle->uv[7],
        };
        snapshot.textureLayer = rectangle->textureLayer;
        snapshot.visible = rectangle->visible;
        m_cachedBatchSnapshot.push_back(snapshot);

        if (!rectangle->visible) continue;
        if (rectangleCount >= MAX_RECTANGLES) {
            if (!capacityWarningPrinted) {
                std::cerr << "Renderer: rectangle batch limit of " << MAX_RECTANGLES
                          << " reached; remaining rectangles are not drawn\n";
                capacityWarningPrinted = true;
            }
            continue;
        }
        m_cachedBatchSnapshot.back().vertexOffset = m_totalVertexCount;

        if (!currentGroup || currentGroup->textureLayer != rectangle->textureLayer) {
            m_drawGroups.push_back(DrawGroup{
                rectangle->textureLayer, m_totalVertexCount, m_totalIndexCount, 0});
            currentGroup = &m_drawGroups.back();
        }

        float* vertices = m_vertexData.data() + m_totalVertexCount * 9;
        uint32_t* indices = m_indexData.data() + m_totalIndexCount;
        rectangle->writeVertices(vertices);
        rectangle->writeIndices(indices, baseVertex);

        m_totalVertexCount += 4;
        m_totalIndexCount += 6;
        currentGroup->indexCount += 6;
        baseVertex += 4;
        ++rectangleCount;
    }
    ++m_rectangleRevision;
}

bool VulkanRenderer::detectBatchArrayModification() {
    if (m_batchesDirty ||
        m_cachedBatchSnapshot.size() != m_rectangles.size())
        return m_batchesDirty = true;

    bool geometryChanged = false;
    for (size_t index = 0; index < m_rectangles.size(); ++index) {
        const Rectangle* rectangle = m_rectangles[index];
        if (!rectangle) return m_batchesDirty = true;
        RectangleBatchSnapshot& cached = m_cachedBatchSnapshot[index];
        const std::array<float, 16> geometry = {
            rectangle->x, rectangle->y, rectangle->width, rectangle->height,
            rectangle->color[0], rectangle->color[1], rectangle->color[2], rectangle->color[3],
            rectangle->uv[0], rectangle->uv[1], rectangle->uv[2], rectangle->uv[3],
            rectangle->uv[4], rectangle->uv[5], rectangle->uv[6], rectangle->uv[7],
        };
        if (cached.rectangle != rectangle ||
            cached.textureLayer != rectangle->textureLayer ||
            cached.visible != rectangle->visible)
            return m_batchesDirty = true;
        if (cached.geometry != geometry) {
            if (rectangle->visible &&
                cached.vertexOffset != std::numeric_limits<size_t>::max()) {
                rectangle->writeVertices(
                    m_vertexData.data() + cached.vertexOffset * 9);
            }
            cached.geometry = geometry;
            geometryChanged = true;
        }
    }
    if (geometryChanged) ++m_rectangleRevision;
    return geometryChanged ? false : m_batchesDirty;
}

bool VulkanRenderer::updateAnimations(float deltaSeconds) {
    bool changed = false;
    for (Rectangle* rectangle : m_rectangles) {
        if (rectangle)
            changed = rectangle->advanceAnimation(deltaSeconds) || changed;
    }
    for (Menu* menu : m_menus) {
        if (menu) changed = menu->advanceAnimation(deltaSeconds) || changed;
    }
    return changed;
}

void VulkanRenderer::buildTextBatch() {
    if (m_frames[0].textVertexMapped == nullptr ||
        m_frames[0].textIndexMapped == nullptr ||
        !m_fontAtlas.valid())
        return;

    const float atlasWidth = static_cast<float>(m_fontAtlas.width());
    const float atlasHeight = static_cast<float>(m_fontAtlas.height());
    bool topologyChanged = m_textBatchDirty ||
        m_cachedTextBatch.size() != m_textLabels.size();
    if (!topologyChanged) {
        for (size_t index = 0; index < m_textLabels.size(); ++index) {
            const TextLabel* label = m_textLabels[index];
            const TextBatchSnapshot& cached = m_cachedTextBatch[index];
            if (!label || cached.label != label ||
                cached.text != label->text || cached.scale != label->scale ||
                cached.visible != label->visible)
                topologyChanged = true;
        }
    }

    auto updateLabel = [&](TextBatchSnapshot& snapshot, bool writeIndices,
                           bool* capacityWarningPrinted) {
        const TextLabel& label = *snapshot.label;
        TextDraw& draw = snapshot.draw;
        draw = {};
        draw.firstIndex = (snapshot.vertexOffset / 4) * 6;
        draw.backdropBlurEnabled = label.backdropBlurEnabled;
        draw.backdropBlurRadius = label.backdropBlurRadius;
        snapshot.x = label.x;
        snapshot.baselineY = label.baselineY;
        snapshot.color = label.color;
        snapshot.backdropBlurEnabled = label.backdropBlurEnabled;
        snapshot.backdropBlurRadius = label.backdropBlurRadius;
        snapshot.visible = label.visible;

        if (!label.visible || label.text.empty() ||
            !std::isfinite(label.scale) || label.scale <= 0.0f) {
            snapshot.glyphCount = 0;
            return;
        }

        uint32_t glyphCount = 0;
        float cursorX = label.x;
        float baselineY = label.baselineY;
        for (unsigned char character : label.text) {
            if (character == '\n') {
                cursorX = label.x;
                baselineY += static_cast<float>(m_fontAtlas.lineHeight()) * label.scale;
                continue;
            }
            if (character == '\r') continue;

            const FontGlyph* glyph = m_fontAtlas.glyph(character);
            if (!glyph) continue;
            if (character == '\t') {
                const FontGlyph* space = m_fontAtlas.glyph(' ');
                cursorX += (space ? space->advance : 12.0f) * 4.0f * label.scale;
                continue;
            }

            if (glyph->width > 0 && glyph->height > 0) {
                if (snapshot.vertexOffset / 4 + glyphCount >= MAX_TEXT_GLYPHS) {
                    if (!*capacityWarningPrinted) {
                        std::cerr << "Text: batch limit of " << MAX_TEXT_GLYPHS
                                  << " glyphs reached; remaining text was truncated\n";
                        *capacityWarningPrinted = true;
                    }
                    break;
                }
                const float left = cursorX + glyph->bearingX * label.scale;
                const float top = baselineY - glyph->bearingY * label.scale;
                const float width = glyph->width * label.scale;
                const float height = glyph->height * label.scale;
                const float right = left + width;
                const float bottom = top + height;
                const float uvRight = static_cast<float>(glyph->width) / atlasWidth;
                const float vBottom = static_cast<float>(glyph->height) / atlasHeight;
                const float corners[4][9] = {
                    {left, top, label.color[0], label.color[1], label.color[2], label.color[3], 0.0f, 0.0f, static_cast<float>(glyph->layer)},
                    {right, top, label.color[0], label.color[1], label.color[2], label.color[3], uvRight, 0.0f, static_cast<float>(glyph->layer)},
                    {right, bottom, label.color[0], label.color[1], label.color[2], label.color[3], uvRight, vBottom, static_cast<float>(glyph->layer)},
                    {left, bottom, label.color[0], label.color[1], label.color[2], label.color[3], 0.0f, vBottom, static_cast<float>(glyph->layer)},
                };
                const uint32_t baseVertex = snapshot.vertexOffset + glyphCount * 4;
                if (writeIndices) {
                    for (size_t corner = 0; corner < 4; ++corner)
                        m_textVertexData.insert(m_textVertexData.end(),
                                                corners[corner], corners[corner] + 9);
                    const uint32_t indices[6] = {
                        baseVertex, baseVertex + 1, baseVertex + 2,
                        baseVertex, baseVertex + 2, baseVertex + 3,
                    };
                    m_textIndexData.insert(m_textIndexData.end(), indices, indices + 6);
                } else {
                    float* vertices =
                        m_textVertexData.data() + static_cast<size_t>(baseVertex) * 9;
                    for (size_t corner = 0; corner < 4; ++corner)
                        std::copy_n(corners[corner], 9, vertices + corner * 9);
                }
                if (draw.indexCount == 0) {
                    draw.x = left;
                    draw.y = top;
                    draw.width = width;
                    draw.height = height;
                } else {
                    const float oldRight = draw.x + draw.width;
                    const float oldBottom = draw.y + draw.height;
                    draw.x = std::min(draw.x, left);
                    draw.y = std::min(draw.y, top);
                    draw.width = std::max(oldRight, right) - draw.x;
                    draw.height = std::max(oldBottom, bottom) - draw.y;
                }
                draw.indexCount += 6;
                ++glyphCount;
            }
            cursorX += glyph->advance * label.scale;
        }
        snapshot.glyphCount = glyphCount;
    };

    m_textDraws.clear();
    if (topologyChanged) {
        m_cachedTextBatch.clear();
        m_cachedTextBatch.reserve(m_textLabels.size());
        m_textVertexData.clear();
        m_textIndexData.clear();
        uint32_t glyphOffset = 0;
        bool capacityWarningPrinted = false;
        for (const TextLabel* label : m_textLabels) {
            TextBatchSnapshot snapshot;
            snapshot.label = label;
            snapshot.text = label ? label->text : "";
            snapshot.scale = label ? label->scale : 0.0f;
            snapshot.vertexOffset = glyphOffset * 4;
            if (label)
                updateLabel(snapshot, true, &capacityWarningPrinted);
            glyphOffset += snapshot.glyphCount;
            m_cachedTextBatch.push_back(std::move(snapshot));
        }
        m_textIndexCount = glyphOffset * 6;
        m_textBatchDirty = false;
        ++m_textRevision;
    } else {
        bool capacityWarningPrinted = false;
        bool geometryChanged = false;
        for (size_t index = 0; index < m_textLabels.size(); ++index) {
            TextBatchSnapshot& snapshot = m_cachedTextBatch[index];
            const TextLabel& label = *m_textLabels[index];
            if (snapshot.x != label.x ||
                snapshot.baselineY != label.baselineY ||
                snapshot.color != label.color ||
                snapshot.backdropBlurEnabled != label.backdropBlurEnabled ||
                snapshot.backdropBlurRadius != label.backdropBlurRadius) {
                updateLabel(snapshot, false, &capacityWarningPrinted);
                geometryChanged = true;
            }
        }
        if (geometryChanged) ++m_textRevision;
    }
    for (const TextBatchSnapshot& snapshot : m_cachedTextBatch) {
        if (snapshot.draw.indexCount > 0)
            m_textDraws.push_back(snapshot.draw);
    }
}

void VulkanRenderer::uploadFrameBuffers(uint32_t frameIndex) {
    FrameResources& frame = m_frames[frameIndex];
    if (frame.rectangleRevision != m_rectangleRevision) {
        const size_t vertexBytes =
            m_totalVertexCount * 9 * sizeof(float);
        const size_t indexBytes =
            m_totalIndexCount * sizeof(uint32_t);
        if (vertexBytes > 0)
            std::memcpy(frame.vertexMapped, m_vertexData.data(), vertexBytes);
        if (indexBytes > 0)
            std::memcpy(frame.indexMapped, m_indexData.data(), indexBytes);
        frame.rectangleRevision = m_rectangleRevision;
    }

    if (frame.textRevision != m_textRevision) {
        const size_t vertexBytes = m_textVertexData.size() * sizeof(float);
        const size_t indexBytes = m_textIndexData.size() * sizeof(uint32_t);
        if (vertexBytes > 0)
            std::memcpy(frame.textVertexMapped, m_textVertexData.data(), vertexBytes);
        if (indexBytes > 0)
            std::memcpy(frame.textIndexMapped, m_textIndexData.data(), indexBytes);
        frame.textRevision = m_textRevision;
    }
}

void VulkanRenderer::transitionImage(VkCommandBuffer commandBuffer, VkImage image,
                                     VkImageLayout oldLayout,
                                     VkImageLayout newLayout,
                                     VkPipelineStageFlags sourceStage,
                                     VkAccessFlags sourceAccess,
                                     VkPipelineStageFlags destinationStage,
                                     VkAccessFlags destinationAccess) {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcAccessMask = sourceAccess;
    barrier.dstAccessMask = destinationAccess;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(commandBuffer, sourceStage, destinationStage, 0,
                         0, nullptr, 0, nullptr, 1, &barrier);
}

#if defined(LYRA_ENABLE_OFFSCREEN_RENDERING)
void VulkanRenderer::beginSceneRendering(VkCommandBuffer commandBuffer,
                                         uint32_t frameIndex,
                                         VkAttachmentLoadOp loadOp) {
    VkRenderingAttachmentInfo colorAttachment{};
    colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    colorAttachment.imageView = m_frames[frameIndex].sceneImageView;
    colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colorAttachment.loadOp = loadOp;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
#if defined(LYRA_ENABLE_MACOS_WINDOW_BLUR)
    colorAttachment.clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
#else
    colorAttachment.clearValue.color = {{0.1f, 0.1f, 0.1f, 1.0f}};
#endif

    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, m_swapchainExtent};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &colorAttachment;
    vkCmdBeginRendering(commandBuffer, &rendering);

    VkViewport viewport{};
    viewport.width = static_cast<float>(m_swapchainExtent.width);
    viewport.height = static_cast<float>(m_swapchainExtent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    VkRect2D scissor{{0, 0}, m_swapchainExtent};
    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
    vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
}
#endif

#if defined(LYRA_ENABLE_BACKDROP_BLUR)
bool VulkanRenderer::blurSceneBackdrop(VkCommandBuffer commandBuffer,
                                       uint32_t frameIndex,
                                       float x, float y, float width,
                                       float height, float radius) {
    FrameResources& frame = m_frames[frameIndex];
    const float scaleX = m_winWidth > 0
        ? static_cast<float>(m_swapchainExtent.width) / m_winWidth : 1.0f;
    const float scaleY = m_winHeight > 0
        ? static_cast<float>(m_swapchainExtent.height) / m_winHeight : 1.0f;
    const int left = std::clamp(static_cast<int>(std::floor(x * scaleX)),
                                0, static_cast<int>(m_swapchainExtent.width));
    const int top = std::clamp(static_cast<int>(std::floor(y * scaleY)),
                               0, static_cast<int>(m_swapchainExtent.height));
    const int right = std::clamp(static_cast<int>(std::ceil((x + width) * scaleX)),
                                 0, static_cast<int>(m_swapchainExtent.width));
    const int bottom = std::clamp(static_cast<int>(std::ceil((y + height) * scaleY)),
                                  0, static_cast<int>(m_swapchainExtent.height));
    if (right <= left || bottom <= top || !std::isfinite(radius) || radius <= 0.0f)
        return true;

    const int blurW = static_cast<int>(m_blurExtent.width);
    const int blurH = static_cast<int>(m_blurExtent.height);
    const int blurLeft = left / 2;
    const int blurTop = top / 2;
    const int blurRight = std::min((right + 1) / 2, blurW);
    const int blurBottom = std::min((bottom + 1) / 2, blurH);
    if (blurRight <= blurLeft || blurBottom <= blurTop) return true;

    // The active render pass is ended so the scene can be sampled. The blur is
    // a half-resolution separable 9-tap Gaussian (horizontal then vertical),
    // then only the component's scissor/mask is replaced with its blurred backdrop.
    vkCmdEndRendering(commandBuffer);
    transitionImage(commandBuffer, frame.sceneImage,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_SHADER_READ_BIT);
    frame.sceneImageInitialized = true;

    const float sigmaX = std::clamp(radius * scaleX * 0.5f, 0.5f, 32.0f);
    const float sigmaY = std::clamp(radius * scaleY * 0.5f, 0.5f, 32.0f);
    const int verticalPadding = static_cast<int>(std::ceil(sigmaY * 2.0f));
    VkRect2D horizontalScissor{{blurLeft, std::max(0, blurTop - verticalPadding)},
        {static_cast<uint32_t>(blurRight - blurLeft),
         static_cast<uint32_t>(std::min(blurH, blurBottom + verticalPadding) -
                               std::max(0, blurTop - verticalPadding))}};
    VkRect2D blurVerticalScissor{{blurLeft, blurTop},
        {static_cast<uint32_t>(blurRight - blurLeft),
         static_cast<uint32_t>(blurBottom - blurTop)}};
    VkRect2D fullResScissor{{left, top},
        {static_cast<uint32_t>(right - left),
         static_cast<uint32_t>(bottom - top)}};

    auto beginBlurTarget = [&](VkImageView view, const VkRect2D& scissor) {
        VkRenderingAttachmentInfo attachment{};
        attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        attachment.imageView = view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        rendering.renderArea = {{0, 0}, m_blurExtent};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(commandBuffer, &rendering);
        VkViewport viewport{};
        viewport.width = static_cast<float>(m_blurExtent.width);
        viewport.height = static_cast<float>(m_blurExtent.height);
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
    };
    auto runBlurPass = [&](VkImage image, VkImageView view, bool wasInitialized,
                           VkDescriptorSet source, float sigma, float horizontal,
                           const VkRect2D& scissor) {
        transitionImage(commandBuffer, image,
                        wasInitialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                       : VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        wasInitialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                                       : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                        wasInitialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        beginBlurTarget(view, scissor);
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          m_backdropPipeline);
        vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                m_backdropPipelineLayout, 0, 1, &source, 0, nullptr);
        struct BlurPush { float texelX, texelY, sigma, horizontal; } push{
            1.0f / static_cast<float>(m_blurExtent.width),
            1.0f / static_cast<float>(m_blurExtent.height),
            sigma,
            horizontal,
        };
        vkCmdPushConstants(commandBuffer, m_backdropPipelineLayout,
                           VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        vkCmdEndRendering(commandBuffer);
        transitionImage(commandBuffer, image,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        VK_ACCESS_SHADER_READ_BIT);
    };

    runBlurPass(frame.blurScratchImage, frame.blurScratchView,
                frame.blurImagesInitialized, frame.sceneDescriptorSet,
                sigmaX, 1.0f, horizontalScissor);
    runBlurPass(frame.blurredImage, frame.blurredImageView,
                frame.blurImagesInitialized, frame.scratchDescriptorSet,
                sigmaY, 0.0f, blurVerticalScissor);
    frame.blurImagesInitialized = true;

    transitionImage(commandBuffer, frame.sceneImage,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    beginSceneRendering(commandBuffer, frameIndex, VK_ATTACHMENT_LOAD_OP_LOAD);

    vkCmdSetScissor(commandBuffer, 0, 1, &fullResScissor);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      m_backdropPipeline);
    vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            m_backdropPipelineLayout, 0, 1,
                            &frame.blurredDescriptorSet, 0, nullptr);
    struct BlurPush { float texelX, texelY, sigma, horizontal; } samplePush{
        1.0f / static_cast<float>(m_swapchainExtent.width),
        1.0f / static_cast<float>(m_swapchainExtent.height),
        0.0f, 0.0f,
    };
    vkCmdPushConstants(commandBuffer, m_backdropPipelineLayout,
                       VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(samplePush), &samplePush);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    VkRect2D fullScissor{{0, 0}, m_swapchainExtent};
    vkCmdSetScissor(commandBuffer, 0, 1, &fullScissor);
    return true;
}
#endif

bool VulkanRenderer::frameUsesOffscreen() const {
#if !defined(LYRA_ENABLE_OFFSCREEN_RENDERING)
    return false;
#elif defined(LYRA_ENABLE_MACOS_WINDOW_BLUR)
    return true;
#elif defined(LYRA_ENABLE_BACKDROP_BLUR)
    for (const Rectangle* rectangle : m_rectangles) {
        if (rectangle && rectangle->visible && rectangle->backdropBlurEnabled)
            return true;
    }
    for (const TextDraw& draw : m_textDraws) {
        if (draw.indexCount > 0 && draw.backdropBlurEnabled)
            return true;
    }
    return false;
#else
    return false;
#endif
}

void VulkanRenderer::drawBatches(uint32_t imageIndex, uint32_t frameIndex,
                                 bool useOffscreen) {
    FrameResources& frame = m_frames[frameIndex];
    VkCommandBuffer commandBuffer = frame.commandBuffer;
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(commandBuffer, &beginInfo) != VK_SUCCESS) {
        std::cerr << "Renderer: vkBeginCommandBuffer failed\n";
        return;
    }

#if defined(LYRA_ENABLE_OFFSCREEN_RENDERING)
    if (useOffscreen) {
        transitionImage(commandBuffer, frame.sceneImage,
                        frame.sceneImageInitialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                                    : VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        frame.sceneImageInitialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                                                    : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                        frame.sceneImageInitialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        beginSceneRendering(commandBuffer, frameIndex, VK_ATTACHMENT_LOAD_OP_CLEAR);
    } else
#else
    (void)useOffscreen;
#endif
    {
        transitionImage(commandBuffer, m_swapchainImages[imageIndex],
                        VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo directAttachment{};
        directAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        directAttachment.imageView = m_swapchainImageViews[imageIndex];
        directAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        directAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        directAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        directAttachment.clearValue.color = {{0.1f, 0.1f, 0.1f, 1.0f}};
        VkRenderingInfo directRendering{};
        directRendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        directRendering.renderArea = {{0, 0}, m_swapchainExtent};
        directRendering.layerCount = 1;
        directRendering.colorAttachmentCount = 1;
        directRendering.pColorAttachments = &directAttachment;
        vkCmdBeginRendering(commandBuffer, &directRendering);
        VkViewport viewport{};
        viewport.width = static_cast<float>(m_swapchainExtent.width);
        viewport.height = static_cast<float>(m_swapchainExtent.height);
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        VkRect2D fullScissor{{0, 0}, m_swapchainExtent};
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &fullScissor);
    }

    struct RectanglePushConstants {
        float viewport[2];
        float scale[2];
        int32_t layerCount;
    };
    static_assert(sizeof(RectanglePushConstants) == 20,
                  "Push constants must match textured.frag layout");
    const RectanglePushConstants rectanglePushConstants{
        {static_cast<float>(m_fbWidth), static_cast<float>(m_fbHeight)},
        {m_winWidth > 0 ? static_cast<float>(m_fbWidth) / m_winWidth : 1.0f,
         m_winHeight > 0 ? static_cast<float>(m_fbHeight) / m_winHeight : 1.0f},
        m_textureManager->uploadedLayerCount(),
    };
    bool rectanglePipelineBound = false;
    uint32_t visibleRectangleIndex = 0;
    for (size_t listIndex = 0; listIndex < m_rectangles.size();) {
        const Rectangle* rectangle = m_rectangles[listIndex];
        if (!rectangle || !rectangle->visible) {
            ++listIndex;
            continue;
        }
        if (visibleRectangleIndex >= MAX_RECTANGLES) break;
        bool blurThisRectangle = false;
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
        blurThisRectangle = rectangle->backdropBlurEnabled;
#endif
        size_t nextListIndex = listIndex + 1;
        uint32_t rectangleCount = 1;
        if (!blurThisRectangle) {
            while (nextListIndex < m_rectangles.size() &&
                   rectangleCount < MAX_RECTANGLES - visibleRectangleIndex) {
                const Rectangle* next = m_rectangles[nextListIndex];
                if (!next || !next->visible) {
                    ++nextListIndex;
                    continue;
                }
                bool nextHasBlur = false;
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
                nextHasBlur = next->backdropBlurEnabled;
#endif
                if (nextHasBlur) break;
                ++rectangleCount;
                ++nextListIndex;
            }
        }
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
        if (blurThisRectangle) {
            blurSceneBackdrop(commandBuffer, frameIndex, rectangle->x,
                              rectangle->y, rectangle->width, rectangle->height,
                              rectangle->backdropBlurRadius);
            rectanglePipelineBound = false;
        }
#endif
        if (!rectanglePipelineBound) {
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
            vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    m_pipelineLayout, 0, 1, &m_descriptorSet,
                                    0, nullptr);
            VkDeviceSize vertexOffset = 0;
            vkCmdBindVertexBuffers(commandBuffer, 0, 1, &frame.vertexBuffer,
                                   &vertexOffset);
            vkCmdBindIndexBuffer(commandBuffer, frame.indexBuffer, 0,
                                 VK_INDEX_TYPE_UINT32);
            vkCmdPushConstants(commandBuffer, m_pipelineLayout,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(rectanglePushConstants), &rectanglePushConstants);
            rectanglePipelineBound = true;
        }
        vkCmdDrawIndexed(commandBuffer, rectangleCount * 6, 1,
                         visibleRectangleIndex * 6, 0, 0);
        visibleRectangleIndex += rectangleCount;
        listIndex = nextListIndex;
    }

    const float textPushConstants[4] = {
        static_cast<float>(m_fbWidth), static_cast<float>(m_fbHeight),
        m_winWidth > 0 ? static_cast<float>(m_fbWidth) / m_winWidth : 1.0f,
        m_winHeight > 0 ? static_cast<float>(m_fbHeight) / m_winHeight : 1.0f,
    };
    bool textPipelineBound = false;
    for (size_t drawIndex = 0; drawIndex < m_textDraws.size();) {
        const TextDraw& textDraw = m_textDraws[drawIndex];
        if (textDraw.indexCount == 0) {
            ++drawIndex;
            continue;
        }
        bool blurThisText = false;
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
        blurThisText = useOffscreen && textDraw.backdropBlurEnabled;
        if (blurThisText) {
            blurSceneBackdrop(commandBuffer, frameIndex, textDraw.x, textDraw.y,
                              textDraw.width, textDraw.height,
                              textDraw.backdropBlurRadius);
            textPipelineBound = false;
        }
#endif
        const uint32_t firstIndex = textDraw.firstIndex;
        uint32_t indexCount = textDraw.indexCount;
        ++drawIndex;
        if (!blurThisText) {
            while (drawIndex < m_textDraws.size()) {
                const TextDraw& next = m_textDraws[drawIndex];
                if (next.indexCount == 0) {
                    ++drawIndex;
                    continue;
                }
                bool nextBlur = false;
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
                nextBlur = useOffscreen && next.backdropBlurEnabled;
#endif
                if (nextBlur || next.firstIndex != firstIndex + indexCount)
                    break;
                indexCount += next.indexCount;
                ++drawIndex;
            }
        }
        if (!textPipelineBound) {
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              m_textPipeline);
            vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    m_textPipelineLayout, 0, 1,
                                    &m_textDescriptorSet, 0, nullptr);
            VkDeviceSize textVertexOffset = 0;
            vkCmdBindVertexBuffers(commandBuffer, 0, 1, &frame.textVertexBuffer,
                                   &textVertexOffset);
            vkCmdBindIndexBuffer(commandBuffer, frame.textIndexBuffer, 0,
                                 VK_INDEX_TYPE_UINT32);
            vkCmdPushConstants(commandBuffer, m_textPipelineLayout,
                               VK_SHADER_STAGE_VERTEX_BIT, 0,
                               sizeof(textPushConstants), textPushConstants);
            textPipelineBound = true;
        }
        vkCmdDrawIndexed(commandBuffer, indexCount, 1, firstIndex, 0, 0);
    }

#if defined(LYRA_ENABLE_OFFSCREEN_RENDERING)
    if (useOffscreen) {
        vkCmdEndRendering(commandBuffer);
        transitionImage(commandBuffer, frame.sceneImage,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        VK_ACCESS_SHADER_READ_BIT);
        frame.sceneImageInitialized = true;

        transitionImage(commandBuffer, m_swapchainImages[imageIndex],
                        VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo presentAttachment{};
        presentAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        presentAttachment.imageView = m_swapchainImageViews[imageIndex];
        presentAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        presentAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        presentAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo presentRendering{};
        presentRendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        presentRendering.renderArea = {{0, 0}, m_swapchainExtent};
        presentRendering.layerCount = 1;
        presentRendering.colorAttachmentCount = 1;
        presentRendering.pColorAttachments = &presentAttachment;
        vkCmdBeginRendering(commandBuffer, &presentRendering);
        VkViewport presentViewport{};
        presentViewport.width = static_cast<float>(m_swapchainExtent.width);
        presentViewport.height = static_cast<float>(m_swapchainExtent.height);
        presentViewport.minDepth = 0.0f;
        presentViewport.maxDepth = 1.0f;
        VkRect2D presentScissor{{0, 0}, m_swapchainExtent};
        vkCmdSetViewport(commandBuffer, 0, 1, &presentViewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &presentScissor);
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          m_backdropPipeline);
        vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                m_backdropPipelineLayout, 0, 1,
                                &frame.sceneDescriptorSet, 0, nullptr);
        struct CompositePush { float texelX, texelY, sigma, horizontal; } compositePush{
            1.0f / static_cast<float>(m_swapchainExtent.width),
            1.0f / static_cast<float>(m_swapchainExtent.height), 0.0f,
            m_swapchainUsesPremultipliedAlpha ? 0.0f : -1.0f};
        vkCmdPushConstants(commandBuffer, m_backdropPipelineLayout,
                           VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(compositePush), &compositePush);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        vkCmdEndRendering(commandBuffer);
        transitionImage(commandBuffer, m_swapchainImages[imageIndex],
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
        m_swapchainImageInitialized[imageIndex] = true;
    } else
#endif
    {
        vkCmdEndRendering(commandBuffer);
        transitionImage(commandBuffer, m_swapchainImages[imageIndex],
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
        if (imageIndex < m_swapchainImageInitialized.size())
            m_swapchainImageInitialized[imageIndex] = true;
    }

    if (vkEndCommandBuffer(commandBuffer) != VK_SUCCESS)
        std::cerr << "Renderer: vkEndCommandBuffer failed\n";
}

// ---------------------------------------------------------------------------
// drawFrame
// ---------------------------------------------------------------------------
bool VulkanRenderer::drawFrame() {
    if (!m_valid) return false;
    syncMenus();
    processMouseMove();
    syncMenus();
    if (!m_needsRedraw && !hasActiveAnimations()) return true;
    if (m_fbWidth <= 0 || m_fbHeight <= 0) {
        m_needsRedraw = false;
        return true;
    }

    if (m_swapchainOutdated) {
        if (!recreateSwapchain()) return false;
    }

    const uint32_t frameIndex = m_currentFrame;
    FrameResources& frame = m_frames[frameIndex];
    VkResult res = vkWaitForFences(m_device, 1, &frame.inFlightFence, VK_TRUE,
                                   UINT64_MAX);
    if (!checkValidationResult(res, "vkWaitForFences")) return false;

    // Update animated positions and CPU-side batches first so we know whether
    // this frame actually needs the shared offscreen blur attachments.
    const auto frameTime = std::chrono::steady_clock::now();
    float deltaSeconds = std::chrono::duration<float>(
        frameTime - m_lastFrameTime).count();
    m_lastFrameTime = frameTime;
    deltaSeconds = std::clamp(deltaSeconds, 0.0f, 0.1f);
    if (updateAnimations(deltaSeconds)) {
        m_needsRedraw = true;
        if (m_cursorInside) m_cursorModified = true;
    }
    processMouseMove();
    syncMenus();
    if (detectBatchArrayModification()) {
        buildBatches();
        m_batchesDirty = false;
    }
    buildTextBatch();
    const bool useOffscreen = frameUsesOffscreen();

    uint32_t imageIndex = 0;
    res = vkAcquireNextImageKHR(m_device, m_swapchain, UINT64_MAX,
                                frame.imageAvailableSemaphore, VK_NULL_HANDLE,
                                &imageIndex);
    if (res == VK_ERROR_OUT_OF_DATE_KHR) {
        m_swapchainOutdated = true;
        m_needsRedraw = true;
        return true;
    }
    if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR) {
        return checkValidationResult(res, "vkAcquireNextImageKHR");
    }
    if (imageIndex >= m_imagesInFlight.size() ||
        imageIndex >= m_renderFinishedSemaphores.size()) {
        std::cerr << "Renderer: acquired swapchain image has no frame resources\n";
        return false;
    }

    if (m_imagesInFlight[imageIndex] != VK_NULL_HANDLE) {
        res = vkWaitForFences(m_device, 1, &m_imagesInFlight[imageIndex],
                              VK_TRUE, UINT64_MAX);
        if (!checkValidationResult(res, "vkWaitForFences(image)")) return false;
    }
    m_imagesInFlight[imageIndex] = frame.inFlightFence;

    // Reset only once an image was acquired and a submission is imminent. If
    // acquisition reports OUT_OF_DATE, the still-signaled fence remains safe
    // to wait on during swapchain recreation.
    res = vkResetFences(m_device, 1, &frame.inFlightFence);
    if (!checkValidationResult(res, "vkResetFences")) return false;

    uploadFrameBuffers(frameIndex);
    drawBatches(imageIndex, frameIndex, useOffscreen);

    VkPipelineStageFlags waitStage =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &frame.imageAvailableSemaphore;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &frame.commandBuffer;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &m_renderFinishedSemaphores[imageIndex];

    res = vkQueueSubmit(m_graphicsQueue, 1, &submit, frame.inFlightFence);
    if (!checkValidationResult(res, "vkQueueSubmit")) return false;
    m_currentFrame = (m_currentFrame + 1) % MAX_FRAMES_IN_FLIGHT;

    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &m_renderFinishedSemaphores[imageIndex];
    present.swapchainCount = 1;
    present.pSwapchains = &m_swapchain;
    present.pImageIndices = &imageIndex;

    res = vkQueuePresentKHR(m_graphicsQueue, &present);
    if (res == VK_ERROR_OUT_OF_DATE_KHR || res == VK_SUBOPTIMAL_KHR) {
        m_swapchainOutdated = true;
        m_needsRedraw = true;
    } else if (!checkValidationResult(res, "vkQueuePresentKHR")) {
        return false;
    } else {
        m_needsRedraw = false;
    }

    return true;
}

bool VulkanRenderer::hasActiveAnimations() const {
    if (m_fbWidth <= 0 || m_fbHeight <= 0) return false;
    auto isStaleMenuRectangle = [this](const Rectangle* rectangle) {
        for (const MenuSnapshot& snapshot : m_menuSnapshots) {
            if (!snapshot.menu || snapshot.revision == snapshot.menu->revision())
                continue;
            if (std::find(snapshot.rectangles.begin(), snapshot.rectangles.end(),
                          rectangle) != snapshot.rectangles.end())
                return true;
        }
        return false;
    };
    for (const Rectangle* rectangle : m_rectangles) {
        if (rectangle && !isStaleMenuRectangle(rectangle) &&
            rectangle->animationActive())
            return true;
    }
    for (const Menu* menu : m_menus)
        if (menu && menu->animationActive()) return true;
    return false;
}

// ---------------------------------------------------------------------------
// rectangle management (non-owning)
// ---------------------------------------------------------------------------
int VulkanRenderer::addRectangle(Rectangle* rect) {
    if (!rect) return -1;
    m_rectangles.push_back(rect);
    m_batchesDirty = true;
    signal(RendererSignal::ContentChanged);
    return static_cast<int>(m_rectangles.size()) - 1;
}

void VulkanRenderer::removeRectangle(Rectangle* rect) {
    m_rectangles.erase(
        std::remove(m_rectangles.begin(), m_rectangles.end(), rect),
        m_rectangles.end());
    m_batchesDirty = true;
    signal(RendererSignal::ContentChanged);
}

int VulkanRenderer::addText(TextLabel* text) {
    if (!text) return -1;
    m_textLabels.push_back(text);
    m_textBatchDirty = true;
    signal(RendererSignal::ContentChanged);
    return static_cast<int>(m_textLabels.size()) - 1;
}

void VulkanRenderer::removeText(TextLabel* text) {
    m_textLabels.erase(
        std::remove(m_textLabels.begin(), m_textLabels.end(), text),
        m_textLabels.end());
    m_textBatchDirty = true;
    signal(RendererSignal::ContentChanged);
}

int VulkanRenderer::addMenu(Menu* menu) {
    if (!menu) return -1;
    menu->refresh();
    m_menus.push_back(menu);
    MenuSnapshot snapshot;
    snapshot.menu = menu;
    snapshot.revision = menu->revision();
    menu->collectVisuals(snapshot.rectangles, snapshot.labels);
    for (Rectangle* rectangle : snapshot.rectangles) addRectangle(rectangle);
    for (TextLabel* label : snapshot.labels) addText(label);
    m_menuSnapshots.push_back(std::move(snapshot));
    signal(RendererSignal::ContentChanged);
    return static_cast<int>(m_menus.size()) - 1;
}

void VulkanRenderer::removeMenu(Menu* menu) {
    if (!menu) return;
    if (m_focusedMenu == menu) {
        menu->setFocused(false);
        m_focusedMenu = nullptr;
    }
    m_menus.erase(
        std::remove(m_menus.begin(), m_menus.end(), menu),
        m_menus.end());
    auto snapshot = std::find_if(m_menuSnapshots.begin(), m_menuSnapshots.end(),
        [menu](const MenuSnapshot& item) { return item.menu == menu; });
    if (snapshot != m_menuSnapshots.end()) {
        for (Rectangle* rectangle : snapshot->rectangles)
            removeRectangle(rectangle);
        for (TextLabel* label : snapshot->labels)
            removeText(label);
        m_menuSnapshots.erase(snapshot);
    }
    signal(RendererSignal::ContentChanged);
}

void VulkanRenderer::syncMenus() {
    for (MenuSnapshot& snapshot : m_menuSnapshots) {
        if (!snapshot.menu ||
            snapshot.revision == snapshot.menu->revision())
            continue;
        m_needsRedraw = true;
        std::vector<Rectangle*> rectangles;
        std::vector<TextLabel*> labels;
        snapshot.menu->collectVisuals(rectangles, labels);
        snapshot.revision = snapshot.menu->revision();
        if (rectangles == snapshot.rectangles && labels == snapshot.labels) continue;

        const auto replace = [](auto& batch, const auto& oldItems, const auto& newItems) {
            auto first = std::find_if(batch.begin(), batch.end(), [&](auto* item) {
                return std::find(oldItems.begin(), oldItems.end(), item) != oldItems.end();
            });
            const auto offset = static_cast<std::size_t>(first - batch.begin());
            batch.erase(std::remove_if(batch.begin(), batch.end(), [&](auto* item) {
                return std::find(oldItems.begin(), oldItems.end(), item) != oldItems.end();
            }), batch.end());
            batch.insert(batch.begin() + std::min(offset, batch.size()),
                         newItems.begin(), newItems.end());
        };
        replace(m_rectangles, snapshot.rectangles, rectangles);
        replace(m_textLabels, snapshot.labels, labels);
        snapshot.rectangles = std::move(rectangles);
        snapshot.labels = std::move(labels);
        m_batchesDirty = true;
        m_textBatchDirty = true;
    }
}

int VulkanRenderer::addTextBox(TextBox* textBox) {
    if (!textBox) return -1;
    textBox->refresh();
    m_textBoxes.push_back(textBox);
    for (Rectangle& part : textBox->outline)
        addRectangle(&part);
    addText(&textBox->label);
    return static_cast<int>(m_textBoxes.size()) - 1;
}

void VulkanRenderer::removeTextBox(TextBox* textBox) {
    if (!textBox) return;
    for (Rectangle& part : textBox->outline)
        removeRectangle(&part);
    removeText(&textBox->label);
    m_textBoxes.erase(
        std::remove(m_textBoxes.begin(), m_textBoxes.end(), textBox),
        m_textBoxes.end());
}

void VulkanRenderer::dispatchChar(unsigned int codepoint) {
    for (TextBox* textBox : m_textBoxes) {
        if (textBox && textBox->focused()) {
            textBox->appendCodepoint(codepoint);
            signal(RendererSignal::ContentChanged);
            return;
        }
    }
}

void VulkanRenderer::dispatchKey(int key, int scancode, int action, int mods) {
    (void)scancode;
    (void)mods;
    if (action != GLFW_PRESS && action != GLFW_REPEAT) return;
    for (TextBox* textBox : m_textBoxes) {
        if (textBox && textBox->focused()) {
            if (key == GLFW_KEY_BACKSPACE) textBox->backspace();
            signal(RendererSignal::ContentChanged);
            return;
        }
    }
    if (!m_focusedMenu) return;
    switch (key) {
    case GLFW_KEY_UP: m_focusedMenu->handleKey(Menu::Key::Up); break;
    case GLFW_KEY_DOWN: m_focusedMenu->handleKey(Menu::Key::Down); break;
    case GLFW_KEY_LEFT: m_focusedMenu->handleKey(Menu::Key::Left); break;
    case GLFW_KEY_RIGHT: m_focusedMenu->handleKey(Menu::Key::Right); break;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER: m_focusedMenu->handleKey(Menu::Key::Activate); break;
    }
    signal(RendererSignal::ContentChanged);
}

void VulkanRenderer::dispatchMouseMove(double cursorX, double cursorY) {
    signal(RendererSignal::CursorMoved, cursorX, cursorY);
    processMouseMove();
}

void VulkanRenderer::signal(RendererSignal signalType, double x, double y) {
    switch (signalType) {
    case RendererSignal::CursorMoved:
    case RendererSignal::CursorEntered:
        if (!m_cursorInside || x != m_cursorX || y != m_cursorY) {
            m_cursorInside = true;
            m_cursorX = x;
            m_cursorY = y;
            m_cursorModified = true;
        }
        break;
    case RendererSignal::CursorLeft:
        if (m_cursorInside) {
            m_cursorInside = false;
            m_cursorModified = false;
            bool hoverChanged = false;
            for (Menu* menu : m_menus) {
                if (!menu) continue;
                const auto before = menu->revision();
                menu->clearHover();
                if (menu->revision() != before) hoverChanged = true;
            }
            if (hoverChanged) m_needsRedraw = true;
        }
        break;
    case RendererSignal::ContentChanged:
        m_needsRedraw = true;
        if (m_cursorInside) m_cursorModified = true;
        break;
    case RendererSignal::WindowExposed:
        m_needsRedraw = true;
        break;
    }
}

void VulkanRenderer::processMouseMove() {
    if (!m_cursorModified) return;
    m_cursorModified = false;
    m_cursorInside = true;
    syncMenus();
    Rectangle* hit = nullptr;
    for (auto it = m_rectangles.rbegin(); it != m_rectangles.rend(); ++it) {
        const Rectangle* rectangle = *it;
        if (rectangle && rectangle->visible &&
            m_cursorX >= rectangle->x && m_cursorX <= rectangle->x + rectangle->width &&
            m_cursorY >= rectangle->y && m_cursorY <= rectangle->y + rectangle->height) {
            hit = *it;
            break;
        }
    }
    bool handled = false;
    for (auto it = m_menuSnapshots.rbegin(); it != m_menuSnapshots.rend(); ++it) {
        if (!handled && hit && std::find(it->rectangles.begin(),
                                         it->rectangles.end(), hit) != it->rectangles.end()) {
            handled = it->menu->handlePointerMove(m_cursorX, m_cursorY);
        } else {
            it->menu->clearHover();
        }
    }
}

void VulkanRenderer::dispatchMouseLeave() {
    signal(RendererSignal::CursorLeft);
}

void VulkanRenderer::dispatchMouseButton(int button, int action, int mods,
                                         double cursorX, double cursorY) {
    (void)mods;
    if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS) return;
    signal(RendererSignal::CursorMoved, cursorX, cursorY);
    processMouseMove();
    syncMenus();

    TextBox* hitTextBox = nullptr;
    for (auto it = m_textBoxes.rbegin(); it != m_textBoxes.rend(); ++it) {
        if (*it && (*it)->contains(cursorX, cursorY)) {
            hitTextBox = *it;
            break;
        }
    }
    for (TextBox* textBox : m_textBoxes)
        if (textBox) textBox->setFocused(textBox == hitTextBox);

    Rectangle* hit = nullptr;
    for (auto it = m_rectangles.rbegin(); it != m_rectangles.rend(); ++it) {
        Rectangle* rectangle = *it;
        if (rectangle && rectangle->contains(cursorX, cursorY)) {
            hit = rectangle;
            break;
        }
    }
    Menu* hitMenu = nullptr;
    for (auto it = m_menuSnapshots.rbegin(); it != m_menuSnapshots.rend(); ++it) {
        if (hit && std::find(it->rectangles.begin(), it->rectangles.end(), hit) !=
                       it->rectangles.end()) {
            hitMenu = it->menu;
            break;
        }
    }
    if (m_focusedMenu && m_focusedMenu != hitMenu) m_focusedMenu->setFocused(false);
    m_focusedMenu = hitMenu;
    if (hitMenu) {
        hitMenu->setFocused(true);
        hitMenu->handlePointerPress(cursorX, cursorY);
    } else if (hit) {
        auto callback = hit->onClick;
        if (callback) callback();
    }
    signal(RendererSignal::ContentChanged);
}
