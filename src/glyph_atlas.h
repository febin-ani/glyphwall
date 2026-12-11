#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace glyphwall {

// A one-row strip of glyph cells, 8-bit coverage. Glyph i occupies x in [i*cellW, (i+1)*cellW).
struct GlyphAtlas {
  int cellW = 0;
  int cellH = 0;
  int count = 0;
  std::vector<uint8_t> pixels;  // (cellW * count) x cellH, row-major

  int Width() const { return cellW * count; }
};

// Renders each glyph of `charset` (ordered dark to bright) with the named font at `pixelHeight`.
// Surrogate pairs count as one glyph. Falls back to Consolas when the font is missing.
bool BakeGlyphAtlas(const std::wstring& fontName, int pixelHeight, const std::wstring& charset,
                    GlyphAtlas* out);

}  // namespace glyphwall
