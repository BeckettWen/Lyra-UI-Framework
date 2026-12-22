#include "lyra/core/Texture.hpp"
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <limits>

#if defined(LYRA_USE_VULKAN)
#include <cstring>
#include <algorithm>
#include <cstdint>
#include <vulkan/vulkan.h>
#endif

// ---------------------------------------------------------------------------
// PPM P6 loader
// ---------------------------------------------------------------------------
static std::string readToken(std::ifstream& f, bool* endedWithWhitespace = nullptr,
                             int* delimiterChar = nullptr) {
    std::string token;
    int c;
    if (endedWithWhitespace) *endedWithWhitespace = false;
    if (delimiterChar) *delimiterChar = EOF;
    // skip whitespace/comments
    while ((c = f.get()) != EOF) {
        if (c == '#') {  // comment to end of line
            f.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) continue;
        f.unget();
        break;
    }
    while ((c = f.get()) != EOF) {
        if (c == '#') {
            f.unget();
            if (delimiterChar) *delimiterChar = c;
            break;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (endedWithWhitespace) *endedWithWhitespace = true;
            if (delimiterChar) *delimiterChar = c;
            break;
        }
        token += static_cast<char>(c);
    }
    return token;
}

static bool parseStrictInt(const std::string& tok, int& out) {
    if (tok.empty()) return false;
    size_t pos = 0;
    try {
        out = std::stoi(tok, &pos);
    } catch (...) {
        return false;
    }
    return pos == tok.size();
}

static bool readPPMHeader(std::ifstream& f, int& width, int& height, int& maxVal) {
    std::string magic = readToken(f);
    if (magic != "P6") return false;

    std::string wTok = readToken(f);
    std::string hTok = readToken(f);
    bool maxEndedWithWhitespace = false;
    int maxDelimiter = EOF;
    std::string mTok = readToken(f, &maxEndedWithWhitespace, &maxDelimiter);
    if (wTok.empty() || hTok.empty() || mTok.empty()) return false;

    if (!parseStrictInt(wTok, width) ||
        !parseStrictInt(hTok, height) ||
        !parseStrictInt(mTok, maxVal)) {
        return false;
    }
    if (width <= 0 || height <= 0 || maxVal != 255) return false;

    if (maxEndedWithWhitespace) {
        if (maxDelimiter == '\r' && f.peek() == '\n') {
            f.get();
        }
        return true;
    }

    if (maxDelimiter == '#') {
        int c;
        while ((c = f.get()) != EOF) {
            if (c == '\n') return true;
        }
        return false;
    }

    return false;
}

TextureRecord loadPPM(const std::string& path) {
    TextureRecord rec;
    rec.name = path;
    rec.filePath = path;

    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) {
        std::cerr << "Texture: cannot open PPM file: " << path << "\n";
        return rec;
    }

    int width = 0, height = 0, maxVal = 0;
    if (!readPPMHeader(f, width, height, maxVal)) {
        std::cerr << "Texture: invalid PPM header in: " << path << "\n";
        return rec;
    }

    // PPM spec: a single whitespace character after maxVal before binary data.
    // readToken already consumed that whitespace, so no extra skip is needed.

    constexpr int MAX_PPM_DIMENSION = 8192;
    constexpr size_t MAX_PPM_BYTES = static_cast<size_t>(64) << 20; // 64 MiB

    if (width > MAX_PPM_DIMENSION || height > MAX_PPM_DIMENSION) {
        std::cerr << "Texture: PPM dimensions exceed limit (" << width << "x" << height << ")\n";
        return rec;
    }

    size_t rowBytes = static_cast<size_t>(width) * 3;
    size_t totalBytes = rowBytes * static_cast<size_t>(height);

    // Overflow and memory cap guard.
    if (totalBytes / static_cast<size_t>(height) != rowBytes ||
        totalBytes > MAX_PPM_BYTES) {
        std::cerr << "Texture: PPM dimensions overflow or exceed limit (" << width << "x" << height << ")\n";
        return rec;
    }

    rec.pixels.resize(totalBytes);
    f.read(reinterpret_cast<char*>(rec.pixels.data()),
           static_cast<std::streamsize>(totalBytes));
    if (!f) {
        std::cerr << "Texture: short read in PPM file: " << path
                  << " (expected " << totalBytes << " bytes)\n";
        rec.pixels.clear();
        return rec;
    }

    rec.width = width;
    rec.height = height;
    rec.channels = 3;
    std::cerr << "Texture: loaded PPM " << path << " (" << width << "x" << height
              << " RGB, " << totalBytes << " bytes)\n";
    return rec;
}

#if defined(LYRA_USE_VULKAN)
// ---------------------------------------------------------------------------
// TextureManager
// ---------------------------------------------------------------------------
TextureManager::~TextureManager() {
    // Note: device is not stored here; call destroy() explicitly.
}

int TextureManager::addTexture(TextureRecord tex) {
    if (!tex.valid()) {
        std::cerr << "Texture: cannot add invalid texture record: " << tex.name << "\n";
        return -1;
    }
    if (tex.channels != 3 && tex.channels != 4) {
        std::cerr << "Texture: unsupported channel count (" << tex.channels << ") for " << tex.name << "\n";
        return -1;
    }
    const size_t w = static_cast<size_t>(tex.width);
    const size_t h = static_cast<size_t>(tex.height);
    const size_t ch = static_cast<size_t>(tex.channels);
    if (w > std::numeric_limits<size_t>::max() / h ||
        w * h > std::numeric_limits<size_t>::max() / ch ||
        tex.pixels.size() < w * h * ch) {
        std::cerr << "Texture: pixel buffer size mismatch for " << tex.name << "\n";
        return -1;
    }

    // Compatibility check: all array members share width/height/channels.
    if (!m_textures.empty()) {
        if (tex.width != m_width || tex.height != m_height || tex.channels != m_channels) {
            std::cerr << "Texture: incompatible dimensions for array: "
                      << tex.name << " (" << tex.width << "x" << tex.height << "x" << tex.channels
                      << ") vs existing (" << m_width << "x" << m_height << "x" << m_channels << ")\n";
            return -1;
        }
    } else {
        m_width = tex.width;
        m_height = tex.height;
        m_channels = tex.channels;
        m_format = VK_FORMAT_R8G8B8A8_UNORM;
    }

    int layer = static_cast<int>(m_textures.size());
    m_textures.push_back(ArrayEntry{std::move(tex), layer});
    std::cerr << "Texture: registered layer " << layer << ": " << m_textures.back().record.name << "\n";
    return layer;
}

const TextureRecord& TextureManager::textureAt(int layer) const {
    static const TextureRecord invalid;
    if (layer < 0 || layer >= static_cast<int>(m_textures.size())) return invalid;
    return m_textures[layer].record;
}

bool TextureManager::uploadToVulkan(VkDevice device, VkPhysicalDevice physicalDevice,
                                    VkQueue transferQueue, VkCommandPool commandPool,
                                    VkDescriptorSet descriptorSet) {
    const bool usePlaceholder = m_textures.empty();
    if (usePlaceholder && descriptorSet == VK_NULL_HANDLE) {
        std::cerr << "Texture: nothing to upload\n";
        return false;
    }
    const uint32_t width = usePlaceholder ? 1 : static_cast<uint32_t>(m_width);
    const uint32_t height = usePlaceholder ? 1 : static_cast<uint32_t>(m_height);
    const VkFormat format = usePlaceholder ? VK_FORMAT_R8G8B8A8_UNORM : m_format;

    // Determine required array layers and check device limits.
    const uint32_t layerCount = usePlaceholder ? 1 : static_cast<uint32_t>(m_textures.size());
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(physicalDevice, &props);
    if (layerCount > props.limits.maxImageArrayLayers) {
        std::cerr << "Texture: requested " << layerCount
                  << " array layers, device max is " << props.limits.maxImageArrayLayers << "\n";
        return false;
    }
    if (width == 0 || height == 0 || width > props.limits.maxImageDimension2D ||
        height > props.limits.maxImageDimension2D) {
        std::cerr << "Texture: dimensions exceed maxImageDimension2D\n";
        return false;
    }

    const VkDeviceSize pixelsPerLayer = static_cast<VkDeviceSize>(width) * height;
    if (pixelsPerLayer > std::numeric_limits<VkDeviceSize>::max() / 4) {
        std::cerr << "Texture: layer size overflow\n";
        return false;
    }
    VkDeviceSize layerSize = pixelsPerLayer * 4; // RGBA8
    if (layerCount > std::numeric_limits<VkDeviceSize>::max() / layerSize) {
        std::cerr << "Texture: total upload size overflow\n";
        return false;
    }
    VkDeviceSize uploadSize = layerSize * layerCount;
    if (uploadSize > std::numeric_limits<size_t>::max()) {
        std::cerr << "Texture: upload exceeds host address space\n";
        return false;
    }

    // Convert all pixels to RGBA8 (alpha = 255) and interleave into one upload buffer.
    std::vector<unsigned char> uploadData(static_cast<size_t>(uploadSize), 255);
    for (const auto& entry : m_textures) {
        const auto& rec = entry.record;
        int layer = entry.layerIndex;
        unsigned char* dst = uploadData.data() + static_cast<size_t>(layer) * static_cast<size_t>(layerSize);
        if (rec.channels == 3) {
            for (int y = 0; y < rec.height; ++y) {
                for (int x = 0; x < rec.width; ++x) {
                    size_t src = static_cast<size_t>(y) * rec.width * 3 + static_cast<size_t>(x) * 3;
                    size_t dstIdx = static_cast<size_t>(y) * rec.width * 4 + static_cast<size_t>(x) * 4;
                    dst[dstIdx + 0] = rec.pixels[src + 0];
                    dst[dstIdx + 1] = rec.pixels[src + 1];
                    dst[dstIdx + 2] = rec.pixels[src + 2];
                    dst[dstIdx + 3] = 255;
                }
            }
        } else { // 4 channels, already RGBA
            std::memcpy(dst, rec.pixels.data(), static_cast<size_t>(layerSize));
        }
    }

    // ---- staging buffer ----
    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
    auto destroyStaging = [&]() {
        if (stagingBuffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device, stagingBuffer, nullptr);
            stagingBuffer = VK_NULL_HANDLE;
        }
        if (stagingMemory != VK_NULL_HANDLE) {
            vkFreeMemory(device, stagingMemory, nullptr);
            stagingMemory = VK_NULL_HANDLE;
        }
    };
    {
        VkBufferCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        ci.size = uploadSize;
        ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device, &ci, nullptr, &stagingBuffer) != VK_SUCCESS) {
            std::cerr << "Texture: vkCreateBuffer (staging) failed\n";
            return false;
        }
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device, stagingBuffer, &req);
        // Find host-visible coherent memory.
        VkPhysicalDeviceMemoryProperties memProps;
        vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProps);
        uint32_t mt = std::numeric_limits<uint32_t>::max();
        for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
            if ((req.memoryTypeBits & (1u << i)) &&
                (memProps.memoryTypes[i].propertyFlags &
                 (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
                (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
                mt = i;
                break;
            }
        }
        if (mt == std::numeric_limits<uint32_t>::max()) {
            std::cerr << "Texture: no host-visible coherent memory type\n";
            destroyStaging();
            return false;
        }
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = mt;
        if (vkAllocateMemory(device, &ai, nullptr, &stagingMemory) != VK_SUCCESS ||
            vkBindBufferMemory(device, stagingBuffer, stagingMemory, 0) != VK_SUCCESS) {
            destroyStaging();
            return false;
        }
        void* data = nullptr;
        if (vkMapMemory(device, stagingMemory, 0, uploadSize, 0, &data) != VK_SUCCESS ||
            data == nullptr) {
            std::cerr << "Texture: vkMapMemory (staging) failed\n";
            destroyStaging();
            return false;
        }
        std::memcpy(data, uploadData.data(), static_cast<size_t>(uploadSize));
        vkUnmapMemory(device, stagingMemory);
    }

    TextureArray replacement;
    // ---- device image (2D array) ----
    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent = {width, height, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = layerCount;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (vkCreateImage(device, &ci, nullptr, &replacement.image) != VK_SUCCESS) {
        std::cerr << "Texture: vkCreateImage failed\n";
        destroyStaging();
        return false;
    }

    VkMemoryRequirements imgReq;
    vkGetImageMemoryRequirements(device, replacement.image, &imgReq);
    VkPhysicalDeviceMemoryProperties imgMemProps;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &imgMemProps);
    uint32_t imgMt = std::numeric_limits<uint32_t>::max();
    for (uint32_t i = 0; i < imgMemProps.memoryTypeCount; ++i) {
        if ((imgReq.memoryTypeBits & (1u << i)) &&
            (imgMemProps.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            imgMt = i;
            break;
        }
    }
    if (imgMt == std::numeric_limits<uint32_t>::max()) {
        std::cerr << "Texture: no device-local memory type\n";
        replacement.destroy(device);
        destroyStaging();
        return false;
    }
    VkMemoryAllocateInfo imgAi{};
    imgAi.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    imgAi.allocationSize = imgReq.size;
    imgAi.memoryTypeIndex = imgMt;
    if (vkAllocateMemory(device, &imgAi, nullptr, &replacement.memory) != VK_SUCCESS ||
        vkBindImageMemory(device, replacement.image, replacement.memory, 0) != VK_SUCCESS) {
        replacement.destroy(device);
        destroyStaging();
        return false;
    }

    // ---- one-time transfer command buffer ----
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    {
        VkCommandBufferAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = commandPool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(device, &ai, &cmd) != VK_SUCCESS) {
            std::cerr << "Texture: vkAllocateCommandBuffers failed\n";
            destroyStaging();
            replacement.destroy(device);
            return false;
        }
    }

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(cmd, &bi) != VK_SUCCESS) {
        vkFreeCommandBuffers(device, commandPool, 1, &cmd);
        replacement.destroy(device);
        destroyStaging();
        return false;
    }

    // Transition UNDEFINED -> TRANSFER_DST_OPTIMAL for all layers.
    {
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = replacement.image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layerCount};
        vkCmdPipelineBarrier(cmd,
                             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &barrier);
    }

    // Copy each layer from the staging buffer.
    VkBufferImageCopy region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageOffset = {0, 0, 0};
    region.imageExtent = {width, height, 1};

    for (uint32_t layer = 0; layer < layerCount; ++layer) {
        region.bufferOffset = static_cast<VkDeviceSize>(layer) * layerSize;
        region.imageSubresource.baseArrayLayer = layer;
        vkCmdCopyBufferToImage(cmd, stagingBuffer, replacement.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    }

    // Transition TRANSFER_DST_OPTIMAL -> SHADER_READ_ONLY_OPTIMAL for all layers.
    {
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = replacement.image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layerCount};
        vkCmdPipelineBarrier(cmd,
                             VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &barrier);
    }

    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    VkFence fence = VK_NULL_HANDLE;
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkResult submitResult = vkEndCommandBuffer(cmd);
    bool submitted = false;
    if (submitResult == VK_SUCCESS)
        submitResult = vkCreateFence(device, &fci, nullptr, &fence);
    if (submitResult == VK_SUCCESS) {
        submitResult = vkQueueSubmit(transferQueue, 1, &submit, fence);
        if (submitResult == VK_SUCCESS) {
            submitted = true;
            submitResult = vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
        }
    }
    if (submitted && submitResult != VK_SUCCESS) {
        if (vkQueueWaitIdle(transferQueue) != VK_SUCCESS) {
            vkDeviceWaitIdle(device);
        }
    }
    if (fence != VK_NULL_HANDLE) vkDestroyFence(device, fence, nullptr);
    vkFreeCommandBuffers(device, commandPool, 1, &cmd);

    // ---- staging cleanup ----
    destroyStaging();
    if (submitResult != VK_SUCCESS) {
        std::cerr << "Texture: transfer submit failed with VkResult " << submitResult << "\n";
        replacement.destroy(device);
        return false;
    }

    // ---- image view (2D array) ----
    {
        VkImageViewCreateInfo iv{};
        iv.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        iv.image = replacement.image;
        iv.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        iv.format = format;
        iv.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                         VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
        iv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layerCount};
        if (vkCreateImageView(device, &iv, nullptr, &replacement.view) != VK_SUCCESS) {
            std::cerr << "Texture: vkCreateImageView failed\n";
            replacement.destroy(device);
            return false;
        }
    }

    // ---- sampler ----
    {
        VkSamplerCreateInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        si.magFilter = VK_FILTER_NEAREST;
        si.minFilter = VK_FILTER_NEAREST;
        si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.anisotropyEnable = VK_FALSE;
        si.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
        si.compareEnable = VK_FALSE;
        si.compareOp = VK_COMPARE_OP_ALWAYS;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.mipLodBias = 0.0f;
        si.maxAnisotropy = 1.0f;
        si.minLod = 0.0f;
        si.maxLod = 0.0f;
        if (vkCreateSampler(device, &si, nullptr, &replacement.sampler) != VK_SUCCESS) {
            std::cerr << "Texture: vkCreateSampler failed\n";
            replacement.destroy(device);
            return false;
        }
    }

    // The existing descriptor may still be referenced by in-flight draws.
    if (m_uploaded.image != VK_NULL_HANDLE && vkDeviceWaitIdle(device) != VK_SUCCESS) {
        replacement.destroy(device);
        return false;
    }
    if (descriptorSet != VK_NULL_HANDLE) {
        VkDescriptorImageInfo imageInfo{replacement.sampler, replacement.view,
                                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = descriptorSet;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &imageInfo;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    }

    replacement.width = static_cast<int>(width);
    replacement.height = static_cast<int>(height);
    replacement.format = format;
    replacement.layerCount = usePlaceholder ? 0 : static_cast<int>(layerCount);
    m_uploaded.destroy(device);
    m_uploaded = replacement;
    std::cerr << "Texture: uploaded " << layerCount << " layer(s) to Vulkan 2D-array ("
              << width << "x" << height << ")\n";
    return true;
}

void TextureManager::destroy(VkDevice device) {
    m_uploaded.destroy(device);
}

void TextureManager::TextureArray::destroy(VkDevice device) {
    if (sampler != VK_NULL_HANDLE) vkDestroySampler(device, sampler, nullptr);
    if (view != VK_NULL_HANDLE) vkDestroyImageView(device, view, nullptr);
    if (image != VK_NULL_HANDLE) vkDestroyImage(device, image, nullptr);
    if (memory != VK_NULL_HANDLE) vkFreeMemory(device, memory, nullptr);
    *this = {};
}
#endif
