#pragma once

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include "lyra/components/Text.hpp"
#include "lyra/core/Texture.hpp"
#include "lyra/core/RendererSignal.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

class Rectangle;
class TextBox;
class Menu;

// macOS renderer API adapter. Its Objective-C++ implementation bridges the
// shared Lyra widget/input model to the Swift/Metal rendering core.
class MetalRenderer {
public:
    MetalRenderer() = default;
    ~MetalRenderer();
    MetalRenderer(const MetalRenderer&) = delete;
    MetalRenderer& operator=(const MetalRenderer&) = delete;

    bool init(GLFWwindow* window, int fbWidth, int fbHeight,
              int winWidth, int winHeight, const char* unusedShaderDir = nullptr);
    void destroy();

    int addRectangle(Rectangle* rectangle);
    void removeRectangle(Rectangle* rectangle);
    int addTexture(TextureRecord texture);
    bool uploadTextures();
    int addText(TextLabel* text);
    void removeText(TextLabel* text);
    int addTextBox(TextBox* textBox);
    void removeTextBox(TextBox* textBox);
    int addMenu(Menu* menu);
    void removeMenu(Menu* menu);
    void dispatchChar(unsigned int codepoint);
    void dispatchKey(int key, int scancode, int action, int mods);
    void dispatchMouseButton(int button, int action, int mods,
                             double cursorX, double cursorY);
    void dispatchMouseMove(double cursorX, double cursorY);
    void dispatchMouseLeave();
    // Signal pointer changes or invalidate the current frame after direct UI
    // changes. The app can sleep while needsRedraw() and animations are false.
    void signal(RendererSignal signal, double x = 0.0, double y = 0.0);
    bool drawFrame();
    void framebufferResized(int fbWidth, int fbHeight,
                            int winWidth, int winHeight);

    bool isValid() const { return m_context != nullptr; }
    bool needsRedraw() const { return m_needsRedraw || m_cursorModified; }
    bool hasActiveAnimations() const;
    int framebufferWidth() const { return m_fbWidth; }
    int framebufferHeight() const { return m_fbHeight; }

private:
    bool updateAnimations(float deltaSeconds);
    void buildTextBatch();
    void syncMenus();
    void syncRectangleBatch();
    void processMouseMove();

    struct TextDraw {
        uint32_t firstIndex = 0;
        uint32_t indexCount = 0;
        bool blurEnabled = false;
        float blurRadius = 0.0f;
        float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
    };

    void* m_context = nullptr;
    int m_fbWidth = 0, m_fbHeight = 0;
    int m_winWidth = 0, m_winHeight = 0;
    bool m_texturesUploaded = false;
    std::vector<TextureRecord> m_textures;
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
    std::vector<TextLabel*> m_textLabels;
    FontAtlas m_fontAtlas;
    struct TextDrawDescriptor {
        uint32_t firstIndex = 0;
        uint32_t indexCount = 0;
        float blurEnabled = 0.0f;
        float blurRadius = 0.0f;
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
    };
    static_assert(sizeof(TextDrawDescriptor) == 32,
                  "TextDrawDescriptor must match Swift LyraTextDrawDescriptor layout");
    std::vector<float> m_rectangleVertices;
    std::vector<float> m_rectangleEffects;
    std::vector<TextDrawDescriptor> m_textDrawMetadata;
    std::vector<float> m_textVertices;
    std::vector<uint32_t> m_textIndices;
    std::vector<TextDraw> m_textDraws;
    struct TextBatchSnapshot {
        const TextLabel* label = nullptr;
        std::string text;
        float scale = 0.0f;
        float x = 0.0f;
        float baselineY = 0.0f;
        std::array<float, 4> color{};
        bool visible = false;
        bool blurEnabled = false;
        float blurRadius = 0.0f;
        uint32_t vertexOffset = 0;
        uint32_t glyphCount = 0;
        TextDraw draw;
    };
    std::vector<TextBatchSnapshot> m_cachedTextBatch;
    bool m_textBatchDirty = true;
    struct RectangleBatchSnapshot {
        const Rectangle* rectangle = nullptr;
        std::array<float, 16> geometry{};
        int textureLayer = -1;
        bool visible = true;
        bool blurEnabled = false;
        float blurRadius = 0.0f;
        size_t vertexOffset = 0;
    };
    std::vector<RectangleBatchSnapshot> m_cachedRectangleBatch;
    bool m_rectangleBatchDirty = true;
    uint64_t m_rectangleRevision = 1;
    uint64_t m_textRevision = 1;
    std::chrono::steady_clock::time_point m_lastFrameTime{};
    static constexpr uint32_t MAX_TEXT_GLYPHS = 4096;
};
