#include "glyph_atlas.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

#include "log.h"

namespace glyphwall {

namespace {

constexpr int kMaxTextureWidth = 16384;  // D3D11 feature level 11_0 limit

std::vector<std::wstring> SplitGlyphs(const std::wstring& text) {
  std::vector<std::wstring> glyphs;
  for (size_t i = 0; i < text.size(); ++i) {
    wchar_t c = text[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < text.size()) {
      glyphs.emplace_back(text.substr(i, 2));
      ++i;
    } else if (c != L'\r' && c != L'\n') {
      glyphs.emplace_back(1, c);
    }
  }
  return glyphs;
}

HFONT MakeFont(const std::wstring& name, int pixelHeight) {
  return CreateFontW(-pixelHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                     OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN,
                     name.c_str());
}

}  // namespace

bool BakeGlyphAtlas(const std::wstring& fontName, int pixelHeight, const std::wstring& charset,
                    GlyphAtlas* out) {
  std::vector<std::wstring> glyphs = SplitGlyphs(charset);
  if (glyphs.empty()) glyphs = {L" ", L"#"};
  pixelHeight = std::clamp(pixelHeight, 4, 256);

  HDC screen = GetDC(nullptr);
  HDC dc = CreateCompatibleDC(screen);
  ReleaseDC(nullptr, screen);
  if (!dc) return false;

  HFONT font = MakeFont(fontName, pixelHeight);
  HGDIOBJ oldFont = SelectObject(dc, font);
  wchar_t actualFace[LF_FACESIZE] = {};
  GetTextFaceW(dc, LF_FACESIZE, actualFace);
  if (_wcsicmp(actualFace, fontName.c_str()) != 0) {
    Log(L"Glyph atlas: font '" + fontName + L"' not found, using Consolas");
    SelectObject(dc, oldFont);
    DeleteObject(font);
    font = MakeFont(L"Consolas", pixelHeight);
    oldFont = SelectObject(dc, font);
  }

  TEXTMETRICW tm{};
  GetTextMetricsW(dc, &tm);
  SIZE em{};
  GetTextExtentPoint32W(dc, L"M", 1, &em);
  const int cellW = std::max<int>(1, em.cx);
  const int cellH = std::max<int>(1, tm.tmHeight);
  const int count = std::min<int>(static_cast<int>(glyphs.size()), kMaxTextureWidth / cellW);
  const int width = cellW * count;

  BITMAPINFO bmi{};
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth = width;
  bmi.bmiHeader.biHeight = -cellH;  // top-down rows
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bitmap = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bitmap || !bits) {
    SelectObject(dc, oldFont);
    DeleteObject(font);
    DeleteDC(dc);
    return false;
  }
  HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
  std::memset(bits, 0, static_cast<size_t>(width) * cellH * 4);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, RGB(255, 255, 255));

  for (int i = 0; i < count; ++i) {
    const std::wstring& g = glyphs[i];
    SIZE extent{};
    GetTextExtentPoint32W(dc, g.c_str(), static_cast<int>(g.size()), &extent);
    RECT cell{i * cellW, 0, (i + 1) * cellW, cellH};
    int x = cell.left + (cellW - extent.cx) / 2;
    ExtTextOutW(dc, x, 0, ETO_CLIPPED, &cell, g.c_str(), static_cast<UINT>(g.size()), nullptr);
  }
  GdiFlush();

  out->cellW = cellW;
  out->cellH = cellH;
  out->count = count;
  out->pixels.resize(static_cast<size_t>(width) * cellH);
  const uint8_t* src = static_cast<const uint8_t*>(bits);
  for (size_t i = 0; i < out->pixels.size(); ++i) out->pixels[i] = src[i * 4 + 1];  // green channel

  SelectObject(dc, oldBitmap);
  SelectObject(dc, oldFont);
  DeleteObject(bitmap);
  DeleteObject(font);
  DeleteDC(dc);
  return true;
}

}  // namespace glyphwall
