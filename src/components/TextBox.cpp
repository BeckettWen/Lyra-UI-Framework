#include "lyra/components/TextBox.hpp"

#include <algorithm>
#include <string_view>

namespace {
bool isContinuationByte(unsigned char byte) {
    return (byte & 0xC0) == 0x80;
}

bool isUnicodeScalar(unsigned int codepoint) {
    return codepoint <= 0x10FFFF && (codepoint < 0xD800 || codepoint > 0xDFFF);
}

// Returns the byte length of the next Unicode scalar, or zero for invalid UTF-8.
std::size_t utf8SequenceLength(std::string_view text) {
    const auto lead = static_cast<unsigned char>(text.front());
    if (lead < 0x80) return 1;
    if (lead < 0xC2 || lead > 0xF4) return 0;

    const std::size_t length = lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    if (text.size() < length) return 0;
    unsigned int codepoint = lead & (0x7F >> length);
    for (std::size_t i = 1; i < length; ++i) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if (!isContinuationByte(byte)) return 0;
        codepoint = (codepoint << 6) | (byte & 0x3F);
    }

    constexpr unsigned int minimum[] = {0, 0, 0x80, 0x800, 0x10000};
    return codepoint >= minimum[length] && isUnicodeScalar(codepoint) ? length : 0;
}
}

TextBox::TextBox(float boxX, float boxY, float boxWidth, float boxHeight)
    : x(boxX), y(boxY), width(boxWidth), height(boxHeight),
      label{"", boxX + 10.0f, boxY + boxHeight * 0.67f, 0.32f,
            {1.0f, 1.0f, 1.0f, 1.0f}, true},
      m_value{} {
    for (Rectangle& part : outline) {
        part.enabled = false;
        part.textureLayer = -1;
        part.color = {0.85f, 0.85f, 0.85f, 1.0f};
    }
    syncVisuals();
}

bool TextBox::contains(double cursorX, double cursorY) const {
    return enabled && visible &&
           cursorX >= x && cursorX <= x + width &&
           cursorY >= y && cursorY <= y + height;
}

void TextBox::setFocused(bool focused) {
    m_focused = enabled && visible && focused;
    syncVisuals();
}

void TextBox::appendCodepoint(unsigned int codepoint) {
    if (!enabled || !visible || codepoint < 32 || codepoint == 127 ||
        !isUnicodeScalar(codepoint)) {
        return;
    }
    const auto characterCount = std::count_if(m_value.begin(), m_value.end(),
        [](unsigned char byte) { return !isContinuationByte(byte); });
    if (static_cast<std::size_t>(characterCount) >= m_maxCharacters) return;

    std::string encoded;
    if (codepoint <= 0x7F) {
        encoded.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7FF) {
        encoded.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
        encoded.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    } else if (codepoint <= 0xFFFF) {
        encoded.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
        encoded.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        encoded.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    } else {
        encoded.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
        encoded.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
        encoded.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        encoded.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }

    m_value.insert(m_value.end(), encoded.begin(), encoded.end());
    syncVisuals();
}

void TextBox::backspace() {
    if (!enabled || !visible || m_value.empty()) return;

    while (isContinuationByte(m_value.back()))
        m_value.pop_back();
    m_value.pop_back();
    syncVisuals();
}

void TextBox::clear() {
    m_value.clear();
    syncVisuals();
}

void TextBox::setText(const std::string& text) {
    std::vector<char> value;
    std::string_view remaining(text);
    for (std::size_t count = 0; !remaining.empty() && count < m_maxCharacters; ++count) {
        const std::size_t length = utf8SequenceLength(remaining);
        if (length == 0) {
            constexpr std::string_view replacement = "\xEF\xBF\xBD";
            value.insert(value.end(), replacement.begin(), replacement.end());
            remaining.remove_prefix(1);
        } else {
            const auto character = remaining.substr(0, length);
            value.insert(value.end(), character.begin(), character.end());
            remaining.remove_prefix(length);
        }
    }
    m_value.swap(value);
    syncVisuals();
}

void TextBox::setMaxCharacters(std::size_t maxCharacters) {
    m_maxCharacters = maxCharacters;
    std::size_t count = 0;
    auto end = std::find_if(m_value.begin(), m_value.end(), [&](unsigned char byte) {
        if (isContinuationByte(byte)) return false;
        return count++ == m_maxCharacters;
    });
    m_value.erase(end, m_value.end());
    syncVisuals();
}

void TextBox::refresh() {
    syncVisuals();
}

void TextBox::syncVisuals() {
    m_focused = focused();
    const float thickness =
        std::clamp(outlineThickness, 1.0f, std::max(1.0f, height * 0.25f));

    outline[0] = Rectangle(x, y, width, thickness,
                           m_focused
                               ? std::array<float, 4>{0.3f, 0.65f, 1.0f, 1.0f}
                               : std::array<float, 4>{0.85f, 0.85f, 0.85f, 1.0f});
    outline[1] = Rectangle(x, y + height - thickness, width, thickness,
                           outline[0].color);
    outline[2] = Rectangle(x, y, thickness, height, outline[0].color);
    outline[3] = Rectangle(x + width - thickness, y, thickness, height,
                           outline[0].color);
    for (Rectangle& part : outline) {
        part.enabled = false;
        part.visible = visible;
        part.textureLayer = -1;
    }

    label.text.assign(m_value.begin(), m_value.end());
    label.x = x + 10.0f;
    label.baselineY = y + height * 0.67f;
    label.visible = visible;
}
