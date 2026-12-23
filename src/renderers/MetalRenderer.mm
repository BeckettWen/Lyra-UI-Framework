#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include "lyra/renderers/MetalRenderer.hpp"
#include "lyra/components/Menu.hpp"
#include "lyra/components/Rectangle.hpp"
#include "lyra/components/TextBox.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <utility>

#ifndef FONT_PATH
#define FONT_PATH "/System/Library/Fonts/SFNS.ttf"
#endif
#ifndef LYRA_METALLIB_PATH
#define LYRA_METALLIB_PATH "LyraShaders.metallib"
#endif

extern "C" void* lyraMetalCreateForGLFW(GLFWwindow*, int32_t, int32_t,
                                         int32_t, int32_t,
                                         const char*);
extern "C" void lyraMetalDestroy(void*);
extern "C" void lyraMetalResize(void*, int32_t, int32_t);
extern "C" int32_t lyraMetalUploadTextures(void*, const uint8_t*, int32_t,
                                            int32_t, int32_t);
extern "C" int32_t lyraMetalUploadGlyphAtlas(void*, const uint8_t*, int32_t,
                                             int32_t, int32_t);
extern "C" int32_t lyraMetalRender(void*, const float*, const float*, int32_t,
                                    uint64_t,
                                    const float*, int32_t, const uint32_t*,
                                    int32_t, const void*, int32_t,
                                    uint64_t,
                                    int32_t, int32_t, int32_t, int32_t);
extern "C" void* lyraSwiftMetalCreate(void*, int32_t, int32_t, int32_t,
                                      int32_t, const char*);

extern "C" void* lyraMetalCreateForGLFW(GLFWwindow* window,
                                         int32_t width, int32_t height,
                                         int32_t windowBlurEnabled,
                                         int32_t inAppBlurEnabled,
                                         const char* metallibPath) {
    if (!window) return nullptr;
    return lyraSwiftMetalCreate((__bridge void*)glfwGetCocoaWindow(window),
                                width, height, windowBlurEnabled,
                                inAppBlurEnabled, metallibPath);
}

MetalRenderer::~MetalRenderer() { destroy(); }

bool MetalRenderer::init(GLFWwindow* window, int fbWidth, int fbHeight,
                         int winWidth, int winHeight,
                         const char* unusedShaderDir) {
    (void)unusedShaderDir;
    destroy();
    if (!window) return false;

    m_fbWidth = fbWidth;
    m_fbHeight = fbHeight;
    m_winWidth = winWidth;
    m_winHeight = winHeight;
    m_needsRedraw = true;
    m_cursorInside = false;
    m_cursorModified = false;

    m_context = lyraMetalCreateForGLFW(
        window, fbWidth, fbHeight,
#if defined(LYRA_ENABLE_MACOS_WINDOW_BLUR)
        1,
#else
        0,
#endif
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
        1,
#else
        0,
#endif
        LYRA_METALLIB_PATH);
    if (!m_context) {
        std::cerr << "Metal renderer: failed to create the Swift/Metal backend\n";
        return false;
    }

    if (!m_fontAtlas.load(FONT_PATH, 48) ||
        lyraMetalUploadGlyphAtlas(m_context, m_fontAtlas.pixels().data(),
                                  m_fontAtlas.width(), m_fontAtlas.height(),
                                  static_cast<int32_t>(m_fontAtlas.layerCount())) == 0) {
        std::cerr << "Metal renderer: failed to upload the FreeType glyph atlas\n";
        destroy();
        return false;
    }
    m_lastFrameTime = std::chrono::steady_clock::now();
    std::cout << "Metal renderer: initialized (" << m_fbWidth << "x"
              << m_fbHeight << " framebuffer)\n";
    return true;
}

void MetalRenderer::destroy() {
    if (m_context) lyraMetalDestroy(m_context);
    m_context = nullptr;
    m_textures.clear();
    m_texturesUploaded = false;
    m_lastFrameTime = {};
}

int MetalRenderer::addRectangle(Rectangle* rectangle) {
    if (!rectangle) return -1;
    m_rectangles.push_back(rectangle);
    m_rectangleBatchDirty = true;
    signal(RendererSignal::ContentChanged);
    return static_cast<int>(m_rectangles.size()) - 1;
}

void MetalRenderer::removeRectangle(Rectangle* rectangle) {
    m_rectangles.erase(std::remove(m_rectangles.begin(), m_rectangles.end(), rectangle),
                       m_rectangles.end());
    m_rectangleBatchDirty = true;
    signal(RendererSignal::ContentChanged);
}

int MetalRenderer::addTexture(TextureRecord texture) {
    if (!texture.valid()) {
        std::cerr << "Metal renderer: cannot register an invalid texture\n";
        return -1;
    }
    if (texture.channels != 3 && texture.channels != 4) {
        std::cerr << "Metal renderer: textures must use RGB or RGBA pixels\n";
        return -1;
    }
    if (texture.width <= 0 || texture.height <= 0) {
        std::cerr << "Metal renderer: texture pixel buffer has invalid dimensions\n";
        return -1;
    }
    const size_t width = static_cast<size_t>(texture.width);
    const size_t height = static_cast<size_t>(texture.height);
    const size_t channels = static_cast<size_t>(texture.channels);
    if (width > std::numeric_limits<size_t>::max() / height ||
        width * height > std::numeric_limits<size_t>::max() / channels ||
        texture.pixels.size() < width * height * channels) {
        std::cerr << "Metal renderer: texture pixel buffer has invalid dimensions\n";
        return -1;
    }
    if (!m_textures.empty() &&
        (texture.width != m_textures.front().width ||
         texture.height != m_textures.front().height)) {
        std::cerr << "Metal renderer: texture-array images must have equal dimensions\n";
        return -1;
    }
    m_textures.push_back(std::move(texture));
    m_texturesUploaded = false;
    signal(RendererSignal::ContentChanged);
    return static_cast<int>(m_textures.size()) - 1;
}

bool MetalRenderer::uploadTextures() {
    if (!m_context) return false;
    if (m_textures.empty()) {
        m_texturesUploaded = true;
        signal(RendererSignal::ContentChanged);
        return true;
    }

    const int width = m_textures.front().width;
    const int height = m_textures.front().height;
    if (height <= 0 || width <= 0) {
        std::cerr << "Metal renderer: texture array size overflow\n";
        return false;
    }
    const size_t pixelsPerLayer = static_cast<size_t>(width) *
                                  static_cast<size_t>(height);
    if (pixelsPerLayer > std::numeric_limits<size_t>::max() / 4) {
        std::cerr << "Metal renderer: texture array size overflow\n";
        return false;
    }
    const size_t layerBytes = pixelsPerLayer * 4;
    if (m_textures.size() > std::numeric_limits<size_t>::max() / layerBytes) {
        std::cerr << "Metal renderer: texture array size overflow\n";
        return false;
    }
    std::vector<uint8_t> rgba(layerBytes * m_textures.size());
    for (size_t layer = 0; layer < m_textures.size(); ++layer) {
        const TextureRecord& texture = m_textures[layer];
        uint8_t* destination = rgba.data() + layer * layerBytes;
        for (size_t pixel = 0; pixel < static_cast<size_t>(width) * height; ++pixel) {
            const size_t source = pixel * static_cast<size_t>(texture.channels);
            const size_t target = pixel * 4;
            destination[target + 0] = texture.pixels[source + 0];
            destination[target + 1] = texture.pixels[source + 1];
            destination[target + 2] = texture.pixels[source + 2];
            destination[target + 3] = texture.channels == 4
                ? texture.pixels[source + 3] : 255;
        }
    }
    const bool uploaded = lyraMetalUploadTextures(
        m_context, rgba.data(), width, height,
        static_cast<int32_t>(m_textures.size())) != 0;
    m_texturesUploaded = uploaded;
    if (!uploaded) std::cerr << "Metal renderer: texture upload failed\n";
    if (uploaded) signal(RendererSignal::ContentChanged);
    return uploaded;
}

int MetalRenderer::addText(TextLabel* text) {
    if (!text) return -1;
    m_textLabels.push_back(text);
    m_textBatchDirty = true;
    signal(RendererSignal::ContentChanged);
    return static_cast<int>(m_textLabels.size()) - 1;
}

void MetalRenderer::removeText(TextLabel* text) {
    m_textLabels.erase(std::remove(m_textLabels.begin(), m_textLabels.end(), text),
                       m_textLabels.end());
    m_textBatchDirty = true;
    signal(RendererSignal::ContentChanged);
}

int MetalRenderer::addTextBox(TextBox* textBox) {
    if (!textBox) return -1;
    textBox->refresh();
    m_textBoxes.push_back(textBox);
    for (Rectangle& part : textBox->outline)
        addRectangle(&part);
    addText(&textBox->label);
    signal(RendererSignal::ContentChanged);
    return static_cast<int>(m_textBoxes.size()) - 1;
}

void MetalRenderer::removeTextBox(TextBox* textBox) {
    if (!textBox) return;
    for (Rectangle& part : textBox->outline)
        removeRectangle(&part);
    removeText(&textBox->label);
    m_textBoxes.erase(
        std::remove(m_textBoxes.begin(), m_textBoxes.end(), textBox),
        m_textBoxes.end());
    signal(RendererSignal::ContentChanged);
}

int MetalRenderer::addMenu(Menu* menu) {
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

void MetalRenderer::removeMenu(Menu* menu) {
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

void MetalRenderer::syncMenus() {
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
        m_rectangleBatchDirty = true;
        m_textBatchDirty = true;
    }
}

void MetalRenderer::dispatchChar(unsigned int codepoint) {
    for (TextBox* textBox : m_textBoxes) {
        if (textBox && textBox->focused()) {
            textBox->appendCodepoint(codepoint);
            signal(RendererSignal::ContentChanged);
            return;
        }
    }
}

void MetalRenderer::dispatchKey(int key, int scancode, int action, int mods) {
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

void MetalRenderer::dispatchMouseMove(double cursorX, double cursorY) {
    signal(RendererSignal::CursorMoved, cursorX, cursorY);
    processMouseMove();
}

void MetalRenderer::signal(RendererSignal signalType, double x, double y) {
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

void MetalRenderer::processMouseMove() {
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

void MetalRenderer::dispatchMouseLeave() {
    signal(RendererSignal::CursorLeft);
}

void MetalRenderer::dispatchMouseButton(int button, int action, int mods,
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
        if (rectangle && rectangle->enabled && rectangle->visible &&
            rectangle->contains(cursorX, cursorY)) {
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

bool MetalRenderer::updateAnimations(float deltaSeconds) {
    bool changed = false;
    for (Rectangle* rectangle : m_rectangles)
        if (rectangle) changed = rectangle->advanceAnimation(deltaSeconds) || changed;
    for (Menu* menu : m_menus)
        if (menu) changed = menu->advanceAnimation(deltaSeconds) || changed;
    return changed;
}

void MetalRenderer::buildTextBatch() {
    if (!m_fontAtlas.valid()) return;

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
        draw.blurEnabled = label.backdropBlurEnabled;
        draw.blurRadius = label.backdropBlurRadius;
        snapshot.x = label.x;
        snapshot.baselineY = label.baselineY;
        snapshot.color = label.color;
        snapshot.blurEnabled = label.backdropBlurEnabled;
        snapshot.blurRadius = label.backdropBlurRadius;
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
                        std::cerr << "Metal renderer: text batch limit reached; "
                                     "remaining glyphs were truncated\n";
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
                const float uvBottom = static_cast<float>(glyph->height) / atlasHeight;
                const float vertices[4][9] = {
                    {left, top, label.color[0], label.color[1], label.color[2], label.color[3], 0, 0, static_cast<float>(glyph->layer)},
                    {right, top, label.color[0], label.color[1], label.color[2], label.color[3], uvRight, 0, static_cast<float>(glyph->layer)},
                    {right, bottom, label.color[0], label.color[1], label.color[2], label.color[3], uvRight, uvBottom, static_cast<float>(glyph->layer)},
                    {left, bottom, label.color[0], label.color[1], label.color[2], label.color[3], 0, uvBottom, static_cast<float>(glyph->layer)},
                };
                const uint32_t baseVertex = snapshot.vertexOffset + glyphCount * 4;
                if (writeIndices) {
                    for (size_t corner = 0; corner < 4; ++corner)
                        m_textVertices.insert(m_textVertices.end(),
                                              vertices[corner], vertices[corner] + 9);
                    const uint32_t indices[6] = {baseVertex, baseVertex + 1,
                        baseVertex + 2, baseVertex, baseVertex + 2, baseVertex + 3};
                    m_textIndices.insert(m_textIndices.end(), indices, indices + 6);
                } else {
                    for (size_t corner = 0; corner < 4; ++corner)
                        std::copy_n(vertices[corner], 9,
                                    m_textVertices.data() +
                                        static_cast<size_t>(baseVertex + corner) * 9);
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
        uint32_t glyphOffset = 0;
        bool capacityWarningPrinted = false;
        m_textVertices.clear();
        m_textIndices.clear();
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
                snapshot.blurEnabled != label.backdropBlurEnabled ||
                snapshot.blurRadius != label.backdropBlurRadius) {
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

void MetalRenderer::syncRectangleBatch() {
    bool topologyChanged = m_rectangleBatchDirty ||
        m_cachedRectangleBatch.size() != m_rectangles.size();
    if (!topologyChanged) {
        for (size_t index = 0; index < m_rectangles.size(); ++index) {
            const Rectangle* rectangle = m_rectangles[index];
            const RectangleBatchSnapshot& cached = m_cachedRectangleBatch[index];
            if (!rectangle || cached.rectangle != rectangle ||
                cached.visible != rectangle->visible ||
                cached.textureLayer != rectangle->textureLayer) {
                topologyChanged = true;
                break;
            }
        }
    }

    if (topologyChanged) {
        m_cachedRectangleBatch.clear();
        m_cachedRectangleBatch.reserve(m_rectangles.size());
        m_rectangleVertices.clear();
        m_rectangleEffects.clear();
        m_rectangleVertices.reserve(m_rectangles.size() * 36);
        m_rectangleEffects.reserve(m_rectangles.size() * 6);
        for (const Rectangle* rectangle : m_rectangles) {
            if (!rectangle) continue;
            RectangleBatchSnapshot snapshot;
            snapshot.rectangle = rectangle;
            snapshot.geometry = {
                rectangle->x, rectangle->y, rectangle->width, rectangle->height,
                rectangle->color[0], rectangle->color[1],
                rectangle->color[2], rectangle->color[3],
                rectangle->uv[0], rectangle->uv[1],
                rectangle->uv[2], rectangle->uv[3],
                rectangle->uv[4], rectangle->uv[5],
                rectangle->uv[6], rectangle->uv[7],
            };
            snapshot.textureLayer = rectangle->textureLayer;
            snapshot.visible = rectangle->visible;
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
            snapshot.blurEnabled = rectangle->backdropBlurEnabled;
#else
            snapshot.blurEnabled = false;
#endif
            snapshot.blurRadius = rectangle->backdropBlurRadius;
            snapshot.vertexOffset = m_rectangleVertices.size() / 36;
            m_cachedRectangleBatch.push_back(snapshot);
            if (!rectangle->visible) continue;

            float vertices[36];
            rectangle->writeVertices(vertices);
            m_rectangleVertices.insert(
                m_rectangleVertices.end(), std::begin(vertices),
                std::end(vertices));
            m_rectangleEffects.insert(m_rectangleEffects.end(), {
                snapshot.blurEnabled ? 1.0f : 0.0f,
                snapshot.blurRadius, rectangle->x, rectangle->y,
                rectangle->width, rectangle->height});
        }
        m_rectangleBatchDirty = false;
        ++m_rectangleRevision;
        return;
    }

    bool geometryChanged = false;
    for (size_t index = 0; index < m_rectangles.size(); ++index) {
        const Rectangle* rectangle = m_rectangles[index];
        RectangleBatchSnapshot& cached = m_cachedRectangleBatch[index];
        const std::array<float, 16> geometry = {
            rectangle->x, rectangle->y, rectangle->width, rectangle->height,
            rectangle->color[0], rectangle->color[1],
            rectangle->color[2], rectangle->color[3],
            rectangle->uv[0], rectangle->uv[1],
            rectangle->uv[2], rectangle->uv[3],
            rectangle->uv[4], rectangle->uv[5],
            rectangle->uv[6], rectangle->uv[7],
        };
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
        const bool blurEnabled = rectangle->backdropBlurEnabled;
#else
        const bool blurEnabled = false;
#endif
        if (cached.geometry == geometry &&
            cached.blurEnabled == blurEnabled &&
            cached.blurRadius == rectangle->backdropBlurRadius)
            continue;

        cached.geometry = geometry;
        cached.blurEnabled = blurEnabled;
        cached.blurRadius = rectangle->backdropBlurRadius;
        if (!rectangle->visible) continue;

        rectangle->writeVertices(
            m_rectangleVertices.data() + cached.vertexOffset * 36);
        const size_t effectOffset = cached.vertexOffset * 6;
        m_rectangleEffects[effectOffset + 0] = blurEnabled ? 1.0f : 0.0f;
        m_rectangleEffects[effectOffset + 1] = cached.blurRadius;
        m_rectangleEffects[effectOffset + 2] = rectangle->x;
        m_rectangleEffects[effectOffset + 3] = rectangle->y;
        m_rectangleEffects[effectOffset + 4] = rectangle->width;
        m_rectangleEffects[effectOffset + 5] = rectangle->height;
        geometryChanged = true;
    }
    if (geometryChanged) ++m_rectangleRevision;
}

bool MetalRenderer::drawFrame() {
    if (!m_context) return false;
    syncMenus();
    processMouseMove();
    syncMenus();
    if (!m_needsRedraw && !hasActiveAnimations()) return true;
    if (!m_texturesUploaded) {
        std::cerr << "Metal renderer: call uploadTextures() after registering textures\n";
        return false;
    }
    if (m_fbWidth <= 0 || m_fbHeight <= 0) {
        m_needsRedraw = false;
        return true;
    }
    const auto now = std::chrono::steady_clock::now();
    float deltaSeconds = 0.0f;
    if (m_lastFrameTime.time_since_epoch().count() != 0)
        deltaSeconds = std::chrono::duration<float>(now - m_lastFrameTime).count();
    m_lastFrameTime = now;
    if (updateAnimations(std::clamp(deltaSeconds, 0.0f, 0.1f))) {
        m_needsRedraw = true;
        if (m_cursorInside) m_cursorModified = true;
    }
    processMouseMove();
    syncMenus();
    syncRectangleBatch();
    buildTextBatch();

    m_textDrawMetadata.clear();
    if (m_textDrawMetadata.capacity() < m_textDraws.size())
        m_textDrawMetadata.reserve(m_textDraws.size());
    for (const TextDraw& draw : m_textDraws) {
        m_textDrawMetadata.push_back(TextDrawDescriptor{
            draw.firstIndex,
            draw.indexCount,
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
            draw.blurEnabled ? 1.0f : 0.0f,
#else
            0.0f,
#endif
            draw.blurRadius, draw.x, draw.y, draw.width, draw.height});
    }

    const bool rendered = lyraMetalRender(
        m_context, m_rectangleVertices.empty() ? nullptr : m_rectangleVertices.data(),
        m_rectangleEffects.empty() ? nullptr : m_rectangleEffects.data(),
        static_cast<int32_t>(m_rectangleEffects.size() / 6),
        m_rectangleRevision,
        m_textVertices.empty() ? nullptr : m_textVertices.data(),
        static_cast<int32_t>(m_textVertices.size() / 9),
        m_textIndices.empty() ? nullptr : m_textIndices.data(),
        static_cast<int32_t>(m_textIndices.size()),
        m_textDrawMetadata.empty() ? nullptr : m_textDrawMetadata.data(),
        static_cast<int32_t>(m_textDraws.size()),
        m_textRevision,
        m_fbWidth, m_fbHeight, m_winWidth, m_winHeight) != 0;
    if (rendered) m_needsRedraw = false;
    return rendered;
}

void MetalRenderer::framebufferResized(int fbWidth, int fbHeight,
                                       int winWidth, int winHeight) {
    m_fbWidth = fbWidth;
    m_fbHeight = fbHeight;
    m_winWidth = winWidth;
    m_winHeight = winHeight;
    if (m_context) lyraMetalResize(m_context, fbWidth, fbHeight);
    signal(RendererSignal::ContentChanged);
}

bool MetalRenderer::hasActiveAnimations() const {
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
