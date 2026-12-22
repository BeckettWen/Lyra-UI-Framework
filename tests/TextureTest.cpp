#include "lyra/core/Texture.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
std::filesystem::path writeTempFile(const std::string& name,
                                    const std::string& header,
                                    const std::vector<unsigned char>& pixels) {
    const auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    assert(out.is_open());
    out.write(header.data(), static_cast<std::streamsize>(header.size()));
    if (!pixels.empty()) {
        out.write(reinterpret_cast<const char*>(pixels.data()),
                  static_cast<std::streamsize>(pixels.size()));
    }
    out.close();
    return path;
}
}  // namespace

int main() {
    std::vector<std::filesystem::path> created;
    auto cleanup = [&]() {
        std::error_code ec;
        for (const auto& p : created) {
            std::filesystem::remove(p, ec);
        }
    };

    // Standard LF header.
    {
        const std::vector<unsigned char> expected = {1, 2, 3, 4, 5, 6};
        auto path = writeTempFile("lyra_texture_test_lf.ppm",
                                  "P6\n2 1\n255\n", expected);
        created.push_back(path);
        TextureRecord rec = loadPPM(path.string());
        assert(rec.valid());
        assert(rec.width == 2 && rec.height == 1 && rec.channels == 3);
        assert(rec.pixels == expected);
    }

    // Inline comments attached directly to tokens.
    {
        const std::vector<unsigned char> expected = {11, 22, 33, 44, 55, 66};
        auto path = writeTempFile("lyra_texture_test_comments.ppm",
                                  "P6#hdr\n2#w\n1#h\n255\n", expected);
        created.push_back(path);
        TextureRecord rec = loadPPM(path.string());
        assert(rec.valid());
        assert(rec.width == 2 && rec.height == 1 && rec.channels == 3);
        assert(rec.pixels == expected);
    }

    // Inline comment immediately after maxVal.
    {
        const std::vector<unsigned char> expected = {7, 8, 9};
        auto path = writeTempFile("lyra_texture_test_maxcomment.ppm",
                                  "P6\n1 1\n255#max\n", expected);
        created.push_back(path);
        TextureRecord rec = loadPPM(path.string());
        assert(rec.valid());
        assert(rec.width == 1 && rec.height == 1 && rec.channels == 3);
        assert(rec.pixels == expected);
    }

    // CRLF line ending after maxVal must not shift RGB channels.
    {
        const std::vector<unsigned char> expected = {10, 20, 30};
        auto path = writeTempFile("lyra_texture_test_crlf.ppm",
                                  "P6\r\n1 1\r\n255\r\n", expected);
        created.push_back(path);
        TextureRecord rec = loadPPM(path.string());
        assert(rec.valid());
        assert(rec.width == 1 && rec.height == 1 && rec.channels == 3);
        assert(rec.pixels == expected);
    }

    // Reject trailing garbage in width, height, or maxVal.
    {
        const std::vector<unsigned char> pixels = {1, 2, 3, 4, 5, 6};
        auto p1 = writeTempFile("lyra_texture_test_badw.ppm",
                                "P6\n2abc 1\n255\n", pixels);
        auto p2 = writeTempFile("lyra_texture_test_badh.ppm",
                                "P6\n2 1x\n255\n", pixels);
        auto p3 = writeTempFile("lyra_texture_test_badm.ppm",
                                "P6\n2 1\n255foo\n", pixels);
        created.push_back(p1);
        created.push_back(p2);
        created.push_back(p3);
        assert(!loadPPM(p1.string()).valid());
        assert(!loadPPM(p2.string()).valid());
        assert(!loadPPM(p3.string()).valid());
    }

    // Reject missing whitespace after maxVal and truncated pixel data.
    {
        auto pNoWs = writeTempFile("lyra_texture_test_nows.ppm",
                                   "P6\n1 1\n255", {});
        auto pShort = writeTempFile("lyra_texture_test_short.ppm",
                                    "P6\n1 1\n255\n", {1, 2});
        created.push_back(pNoWs);
        created.push_back(pShort);
        assert(!loadPPM(pNoWs.string()).valid());
        assert(!loadPPM(pShort.string()).valid());
    }

    cleanup();
    std::cout << "Texture PPM P6 parser tests passed\n";
    return 0;
}
