// SPDX-License-Identifier: Apache-2.0
// Single-file library implementations, compiled once.
#include <volk.h>

#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vk_mem_alloc.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "midgard/render/renderer.h"

namespace midgard::render {

bool write_png(const std::string& path, uint32_t width, uint32_t height,
               const std::vector<uint8_t>& rgba) {
    if (rgba.size() < size_t(width) * height * 4) return false;
    return stbi_write_png(path.c_str(), int(width), int(height), 4, rgba.data(), int(width * 4)) !=
           0;
}

std::vector<uint8_t> thumbnail_png(const Renderer::Capture& c, uint32_t max_width,
                                   uint32_t max_height) {
    if (c.width == 0 || c.height == 0 || c.rgba.size() < size_t(c.width) * c.height * 4 ||
        max_width == 0 || max_height == 0)
        return {};
    const double scale =
        std::min(1.0, std::min(double(max_width) / c.width, double(max_height) / c.height));
    const uint32_t w = std::max<uint32_t>(1, uint32_t(std::lround(c.width * scale)));
    const uint32_t h = std::max<uint32_t>(1, uint32_t(std::lround(c.height * scale)));
    std::vector<uint8_t> small(size_t(w) * h * 4);
    for (uint32_t y = 0; y < h;
         ++y) {  // each pixel the average of the box of the picture it covers
        const uint32_t y0 = uint32_t(uint64_t(y) * c.height / h);
        const uint32_t y1 = std::max(y0 + 1, uint32_t(uint64_t(y + 1) * c.height / h));
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t x0 = uint32_t(uint64_t(x) * c.width / w);
            const uint32_t x1 = std::max(x0 + 1, uint32_t(uint64_t(x + 1) * c.width / w));
            uint64_t sum[3] = {0, 0, 0};
            for (uint32_t sy = y0; sy < y1; ++sy)
                for (uint32_t sx = x0; sx < x1; ++sx) {
                    const uint8_t* p = &c.rgba[(size_t(sy) * c.width + sx) * 4];
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
            const uint64_t n = uint64_t(y1 - y0) * (x1 - x0);
            uint8_t* out = &small[(size_t(y) * w + x) * 4];
            out[0] = uint8_t(sum[0] / n);
            out[1] = uint8_t(sum[1] / n);
            out[2] = uint8_t(sum[2] / n);
            out[3] = 255;
        }
    }
    std::vector<uint8_t> png;
    const auto append = [](void* context, void* data, int size) {
        auto* out = static_cast<std::vector<uint8_t>*>(context);
        const auto* bytes = static_cast<const uint8_t*>(data);
        out->insert(out->end(), bytes, bytes + size);
    };
    if (stbi_write_png_to_func(append, &png, int(w), int(h), 4, small.data(), int(w * 4)) == 0)
        return {};
    return png;
}

}  // namespace midgard::render
