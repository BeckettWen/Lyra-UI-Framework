#pragma once

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>
#include <vulkan/vulkan.h>

#include <vector>
#include <string>
#include <array>
#include <chrono>
#include <limits>
#include <cstdint>
#include <utility>

class Rectangle;
class TextBox;
class Menu;
class TextureManager;
#include "lyra/core/Texture.hpp"
#include "lyra/core/RendererSignal.hpp"
#include "lyra/components/Text.hpp"

// Vulkan-backed renderer for X-19 (Lyra / Cloudsdale), Phase 2.
//
// Design:
//   - One general renderer handles all rendering.
//   - Pipeline accepts arrays of vertices/indices, reducing draw calls:
//     rectangles are grouped by texture layer and submitted as one indexed
//     batch draw per compatible group.
//   - Dynamic rendering (no VkRenderPass) + dynamic viewport/scissor.
//   - Push constants (viewport, hi-DPI scale, texture layer) instead of
//     per-draw uniform buffers.
//   - Two frames in flight, with independent command, sync, and persistently
//     mapped batch resources per frame slot.
//
// Phase 2 texture path:
//   - Textures are registered via TextureManager, assigned stable layer
//     indices, and uploaded into a VK_IMAGE_VIEW_TYPE_2D_ARRAY image.
//   - A descriptor set (combined image sampler) binds the array to the
//     fragment shader.
//   - Rectangles carry per-vertex UVs and a textureLayer (>=0 = sample that
//     layer; -1 = solid color, using vertex color only).
//   - Text has independent CPU/GPU vertex and index arrays and its own glyph
//     image array, descriptors, shader pipeline, and draw submission.
//
// Coordinate convention: top-left origin, screen/logical pixels — same as
// GLFW cursor hit-testing, so rendering and input agree.
//
// Overlap rule: latest-added rectangle is topmost (drawn last, checked first
// for clicks).
class VulkanRenderer {
public:
    VulkanRenderer();
    ~VulkanRenderer();
    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    // Initialize Vulkan (instance, surface, device, swapchain, pipeline, ...).
    // shaderDir is the directory containing .vert.spv / .frag.spv files.
    bool init(GLFWwindow* window, int fbWidth, int fbHeight,
              int winWidth, int winHeight, const char* shaderDir = "Shaders");
    void destroy();

    // Add / remove a rectangle (non-owning pointer). Order = draw order;
    // last added is topmost.
    int addRectangle(Rectangle* rect);
    void removeRectangle(Rectangle* rect);

    // Register a decoded texture, assigning a stable layer index.
    // Returns layer index or -1 on error.
    int addTexture(TextureRecord tex);

    // Upload all registered textures to Vulkan (must be called after init
    // and before drawing). Returns false on failure.
    bool uploadTextures();

    // Add / remove a text label (non-owning pointer). Labels use a top-left
    // logical-pixel baseline and are rendered after rectangles.
    int addText(TextLabel* text);
    void removeText(TextLabel* text);

    // Text boxes add their four outline rectangles and text label to the
    // existing rectangle/text batches.
    int addTextBox(TextBox* textBox);
    void removeTextBox(TextBox* textBox);
    int addMenu(Menu* menu);
    void removeMenu(Menu* menu);
    void dispatchChar(unsigned int codepoint);
    void dispatchKey(int key, int scancode, int action, int mods);

    // Dispatch a GLFW mouse event to the topmost enabled rectangle under the
    // cursor. Only a left-button press invokes onClick.
    void dispatchMouseButton(int button, int action, int mods,
                             double cursorX, double cursorY);
    void dispatchMouseMove(double cursorX, double cursorY);
    void dispatchMouseLeave();
    // Signal pointer changes or invalidate the current frame after direct UI
    // changes. The app can sleep while needsRedraw() and animations are false.
    void signal(RendererSignal signal, double x = 0.0, double y = 0.0);

    // Draw one frame using the next available frame slot: update, record,
    // submit, and present without overwriting resources still used by the GPU.
    // Returns false on unrecoverable error.
    bool drawFrame();

    // Called by the window resize callback; marks swapchain outdated.
    void framebufferResized(int fbWidth, int fbHeight,
                            int winWidth, int winHeight);

    bool isValid() const { return m_valid; }
    bool needsRedraw() const { return m_needsRedraw || m_cursorModified; }
    bool hasActiveAnimations() const;
    VkDevice device() const { return m_device; }
    VkPhysicalDevice physicalDevice() const { return m_physicalDevice; }
    VkQueue graphicsQueue() const { return m_graphicsQueue; }
    VkCommandPool commandPool() const { return m_commandPool; }

    int framebufferWidth() const  { return m_fbWidth;  }
    int framebufferHeight() const { return m_fbHeight; }

private:
    void syncMenus();
    void processMouseMove();
    // ---- creation ----
    bool createInstance();
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    bool createSwapchain();
    bool createImageViews();
    bool createOffscreenImages();
    bool createGraphicsPipeline(const std::string& shaderDir);
    bool createBackdropBlurResources();
    bool createBackdropBlurPipeline();
    bool updateBackdropDescriptorSets();
    bool createCommandPool();
    bool createBuffers();
    bool createSyncObjects();
    bool createDescriptorResources();
    bool createTextResources();
    bool createTextDescriptorResources();
    bool createTextPipeline();
    bool createGlyphTextureArray();
    bool createTextBuffers();
    bool updateTextDescriptorSet();
    void destroyTextResources();
    void destroyBackdropBlurResources();

    // ---- cleanup ----
    void cleanupSwapchain();
    void cleanup();
    bool recreateSwapchain();

    // ---- frame ----
    void buildBatches();          // group rectangles by texture layer
    void buildTextBatch();
    bool detectBatchArrayModification();
    bool updateAnimations(float deltaSeconds);
    bool frameUsesOffscreen() const;
    void drawBatches(uint32_t imageIndex, uint32_t frameIndex, bool useOffscreen);
    void uploadFrameBuffers(uint32_t frameIndex);
    bool blurSceneBackdrop(VkCommandBuffer commandBuffer, uint32_t frameIndex,
                           float x, float y, float width, float height,
                           float radius);
    void beginSceneRendering(VkCommandBuffer commandBuffer, uint32_t frameIndex,
                             VkAttachmentLoadOp loadOp);
    void transitionImage(VkCommandBuffer commandBuffer, VkImage image,
                         VkImageLayout oldLayout, VkImageLayout newLayout,
                         VkPipelineStageFlags sourceStage,
                         VkAccessFlags sourceAccess,
                         VkPipelineStageFlags destinationStage,
                         VkAccessFlags destinationAccess);

    // ---- helpers ----
    static std::vector<char> readFile(const std::string& path);
    static VkShaderModule createShaderModule(VkDevice device,
                                             const std::vector<char>& code);
    static bool checkValidationResult(VkResult res, const char* step);

    // ---- Vulkan handles ----
    VkInstance m_instance = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_graphicsQueue = VK_NULL_HANDLE;
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    uint32_t m_graphicsQueueFamily = VK_QUEUE_FAMILY_IGNORED;

    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    std::vector<VkImage> m_swapchainImages;
    std::vector<VkImageView> m_swapchainImageViews;
    VkFormat m_swapchainFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D m_swapchainExtent = {};

    // Rendering goes through per-frame offscreen images when either backdrop
    // feature is built. This lets in-app blur sample prior UI and lets macOS
    // present a transparent frame over NSVisualEffectView without stalling
    // pipelined frames in flight.
    VkExtent2D m_blurExtent = {};
    std::vector<bool> m_swapchainImageInitialized;
    bool m_swapchainUsesPremultipliedAlpha = true;

    VkSampler m_backdropSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_backdropDescriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_backdropDescriptorPool = VK_NULL_HANDLE;
    VkPipelineLayout m_backdropPipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_backdropPipeline = VK_NULL_HANDLE;

    VkPipeline m_pipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet m_descriptorSet = VK_NULL_HANDLE;

    // Dedicated text resources. These intentionally do not share the UI
    // texture array, descriptor set, or vertex/index buffers.
    VkImage m_glyphArrayImage = VK_NULL_HANDLE;
    VkDeviceMemory m_glyphArrayMemory = VK_NULL_HANDLE;
    VkImageView m_glyphArrayImageView = VK_NULL_HANDLE;
    VkSampler m_glyphSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_textDescriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_textDescriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet m_textDescriptorSet = VK_NULL_HANDLE;
    VkPipelineLayout m_textPipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_textPipeline = VK_NULL_HANDLE;

    std::vector<float> m_textVertexData;
    std::vector<uint32_t> m_textIndexData;
    uint64_t m_textRevision = 1;
    uint32_t m_textIndexCount = 0;
    static constexpr uint32_t MAX_TEXT_GLYPHS = 4096;
    static constexpr unsigned int FONT_RASTER_SIZE = 48;
    FontAtlas m_fontAtlas;
    std::vector<TextLabel*> m_textLabels;
    struct TextDraw {
        uint32_t firstIndex = 0;
        uint32_t indexCount = 0;
        bool backdropBlurEnabled = false;
        float backdropBlurRadius = 0.0f;
        float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
    };
    std::vector<TextDraw> m_textDraws;
    struct TextBatchSnapshot {
        const TextLabel* label = nullptr;
        std::string text;
        float scale = 0.0f;
        float x = 0.0f;
        float baselineY = 0.0f;
        std::array<float, 4> color{};
        bool visible = false;
        bool backdropBlurEnabled = false;
        float backdropBlurRadius = 0.0f;
        uint32_t vertexOffset = 0;
        uint32_t glyphCount = 0;
        TextDraw draw;
    };
    std::vector<TextBatchSnapshot> m_cachedTextBatch;
    bool m_textBatchDirty = true;

    static constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;
    struct FrameResources {
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        VkSemaphore imageAvailableSemaphore = VK_NULL_HANDLE;
        VkFence inFlightFence = VK_NULL_HANDLE;

        VkBuffer vertexBuffer = VK_NULL_HANDLE;
        VkDeviceMemory vertexBufferMemory = VK_NULL_HANDLE;
        float* vertexMapped = nullptr;
        VkBuffer indexBuffer = VK_NULL_HANDLE;
        VkDeviceMemory indexBufferMemory = VK_NULL_HANDLE;
        uint32_t* indexMapped = nullptr;

        VkBuffer textVertexBuffer = VK_NULL_HANDLE;
        VkDeviceMemory textVertexBufferMemory = VK_NULL_HANDLE;
        float* textVertexMapped = nullptr;
        VkBuffer textIndexBuffer = VK_NULL_HANDLE;
        VkDeviceMemory textIndexBufferMemory = VK_NULL_HANDLE;
        uint32_t* textIndexMapped = nullptr;

        VkImage sceneImage = VK_NULL_HANDLE;
        VkDeviceMemory sceneImageMemory = VK_NULL_HANDLE;
        VkImageView sceneImageView = VK_NULL_HANDLE;
        bool sceneImageInitialized = false;

        VkImage blurScratchImage = VK_NULL_HANDLE;
        VkDeviceMemory blurScratchMemory = VK_NULL_HANDLE;
        VkImageView blurScratchView = VK_NULL_HANDLE;
        VkImage blurredImage = VK_NULL_HANDLE;
        VkDeviceMemory blurredImageMemory = VK_NULL_HANDLE;
        VkImageView blurredImageView = VK_NULL_HANDLE;
        bool blurImagesInitialized = false;

        VkDescriptorSet sceneDescriptorSet = VK_NULL_HANDLE;
        VkDescriptorSet scratchDescriptorSet = VK_NULL_HANDLE;
        VkDescriptorSet blurredDescriptorSet = VK_NULL_HANDLE;

        uint64_t rectangleRevision = 0;
        uint64_t textRevision = 0;
    };
    std::array<FrameResources, MAX_FRAMES_IN_FLIGHT> m_frames{};
    uint32_t m_currentFrame = 0;
    std::vector<VkFence> m_imagesInFlight;
    // Per-image semaphores are not reused until that swapchain image is
    // acquired again and the presentation engine has consumed its wait.
    std::vector<VkSemaphore> m_renderFinishedSemaphores;

    std::vector<float> m_vertexData;
    std::vector<uint32_t> m_indexData;
    uint64_t m_rectangleRevision = 1;
    size_t m_vertexBufferSize = 0;
    size_t m_indexBufferSize = 0;

    // batch state: grouped draw calls
    struct DrawGroup {
        int textureLayer = -1;          // -1 = solid color
        size_t vertexOffset = 0;        // vertex count offset
        size_t indexOffset = 0;         // index count offset
        size_t indexCount = 0;          // indices in this group
    };
    std::vector<DrawGroup> m_drawGroups;
    size_t m_totalVertexCount = 0;
    size_t m_totalIndexCount = 0;

    struct RectangleBatchSnapshot {
        const Rectangle* rectangle = nullptr;
        std::array<float, 16> geometry{}; // x/y/size, color, UVs
        int textureLayer = -1;
        bool visible = true;
        size_t vertexOffset = std::numeric_limits<size_t>::max();
        bool operator==(const RectangleBatchSnapshot&) const = default;
    };
    std::vector<RectangleBatchSnapshot> m_cachedBatchSnapshot;
    bool m_batchesDirty = true;
    std::chrono::steady_clock::time_point m_lastFrameTime{};

    // state
    int m_fbWidth = 0, m_fbHeight = 0;
    int m_winWidth = 0, m_winHeight = 0;
    bool m_swapchainOutdated = false;
    bool m_valid = false;

    std::string m_shaderDir;

    // rectangles: non-owning pointers; order = draw order (last = topmost)
    std::vector<Rectangle*> m_rectangles;
    std::vector<TextBox*> m_textBoxes;
    std::vector<Menu*> m_menus;
    Menu* m_focusedMenu = nullptr;
    double m_cursorX = 0.0, m_cursorY = 0.0;
    bool m_cursorInside = false;
    bool m_cursorModified = false;
    bool m_needsRedraw = true;
    struct MenuSnapshot {
        Menu* menu = nullptr;
        std::uint64_t revision = 0;
        std::vector<Rectangle*> rectangles;
        std::vector<TextLabel*> labels;
    };
    std::vector<MenuSnapshot> m_menuSnapshots;
    static constexpr size_t MAX_RECTANGLES = 4096;

    // texture manager (renderer-owned)
    TextureManager* m_textureManager = nullptr;
};
