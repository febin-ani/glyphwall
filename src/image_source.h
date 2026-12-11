#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace glyphwall {

struct ImageData {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> bgra;  // premultiplied BGRA8, row-major
};

// Decodes PNG, JPEG, BMP, GIF (first frame), TIFF or WebP (if the codec is installed) through WIC.
// Images larger than `maxSide` on either side are scaled down to fit.
bool LoadImageFile(const std::wstring& path, uint32_t maxSide, ImageData* out, std::wstring* error);

}  // namespace glyphwall
