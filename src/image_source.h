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

// A still image or a decoded animated GIF: every frame fully composited, as it should appear on screen.
struct Animation {
  std::vector<ImageData> frames;
  std::vector<double> delays;  // seconds, one per frame
};

// Loads any image LoadImageFile can. Animated GIFs give all their frames, honouring frame offsets, transparency
// and disposal. Frames are scaled down so that no side exceeds `maxSide` and all frames together fit in
// `maxBytes`. Other formats give one frame.
bool LoadAnimation(const std::wstring& path, uint32_t maxSide, size_t maxBytes, Animation* out,
                   std::wstring* error);

}  // namespace glyphwall
