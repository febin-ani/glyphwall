#include "settings_window.h"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <objidl.h>
#include <shellscalingapi.h>
#include <uxtheme.h>
#include <windowsx.h>

#include <algorithm>
namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwchar>

#include "paths.h"

namespace glyphwall {

namespace {

constexpr wchar_t kClass[] = L"GlyphwallSettings";
constexpr UINT_PTR kTextTimer = 1;

// Layout, in logical pixels (96 DPI).
constexpr int kClientW = 800;
constexpr int kClientH = 680;
constexpr int kSidebarW = 216;
constexpr int kSidePad = 18;                    // sidebar inner padding
constexpr int kNavTop = 214;
constexpr int kNavH = 38;
constexpr int kNavGap = 4;
constexpr int kContentX = kSidebarW + 32;       // left edge of the page content
constexpr int kContentR = kClientW - 32;        // right edge
constexpr int kTitleY = 26;
constexpr int kCardY = 104;
constexpr int kCardPad = 20;
constexpr int kRow = 40;
constexpr int kLabelX = kContentX + kCardPad;
constexpr int kControlX = kContentX + 176;
constexpr int kControlR = kContentR - kCardPad;
constexpr int kValueW = 58;
constexpr int kFooterH = 72;
constexpr int kFooterY = kClientH - kFooterH;

// Colours: black, white and greys only, so the wallpaper's own colours are the only colour on screen.
// The surface colours change with glass mode, so they are variables; SetPalette picks them.
COLORREF kSidebar, kContent, kCard, kCardEdge, kInput, kInputEdge, kTrack, kNavHover, kNavSelected;
constexpr COLORREF kText = RGB(236, 236, 236);
constexpr COLORREF kTextDim = RGB(152, 152, 152);
constexpr COLORREF kTextFaint = RGB(92, 92, 92);
constexpr COLORREF kAccent = RGB(245, 245, 245);    // highlights: white
constexpr COLORREF kAccentDim = RGB(112, 112, 112);
constexpr COLORREF kOnAccent = RGB(10, 10, 10);
constexpr COLORREF kSliderFill = RGB(168, 168, 168);  // grey, so the white knob stands out against it

// Glass mode: the window sits on a frosted (acrylic) backdrop. Everything the window paints is then added on
// top of the backdrop (see ClearAlpha), so black shows pure glass and greys show as lighter panes of it.
bool g_glass = false;

void SetPalette(bool glass) {
  auto grey = [](int v) { return RGB(v, v, v); };
  kSidebar = grey(glass ? 0 : 10);
  kContent = grey(glass ? 6 : 16);
  kCard = grey(glass ? 16 : 23);
  kCardEdge = grey(glass ? 40 : 38);
  kInput = grey(glass ? 26 : 31);
  kInputEdge = grey(glass ? 62 : 56);
  kTrack = grey(glass ? 64 : 50);
  kNavHover = grey(glass ? 14 : 22);
  kNavSelected = grey(glass ? 34 : 32);
}

// A 32-bit top-down buffer to paint into, so its alpha can be fixed before it is copied to the screen.
HBITMAP CreateBuffer(int w, int h, uint32_t** bits) {
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = std::max(1, w);
  info.bmiHeader.biHeight = -std::max(1, h);
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  void* data = nullptr;
  HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, nullptr, 0);
  *bits = static_cast<uint32_t*>(data);
  return bitmap;
}

// GDI leaves alpha at 0 and GDI+ sets it to 255. On glass, DWM adds a pixel with alpha 0 on top of the backdrop
// but covers the backdrop with one at 255, so a mix of the two shows as patches. Clearing alpha everywhere makes
// every painted pixel blend the same way as the plain GDI controls (labels, edits) do.
void ClearAlpha(uint32_t* bits, int w, int h) {
  if (!g_glass || !bits) return;
  GdiFlush();
  for (size_t i = 0, n = static_cast<size_t>(std::max(1, w)) * std::max(1, h); i < n; ++i) bits[i] &= 0x00FFFFFFu;
}

enum : int {
  kIdMonitor = 100,
  kIdPreset,
  kIdName,
  kIdSave = 110,
  kIdSaveAs,
  kIdRevert,
  kIdGlass,
  kIdFieldFirst = 1000,  // + field index: the field's control
  kIdExtraFirst = 2000,  // + field index: its Browse button
};

struct Page {
  const wchar_t* name;
  const wchar_t* glyph;  // an ASCII-ramp character drawn beside the name in the sidebar
  const wchar_t* blurb;
};

const Page kPages[] = {
    {L"Source", L"~", L"What the wallpaper is drawn from: an animated scene, a picture or GIF, or a video."},
    {L"Effect", L"@", L"How the picture becomes characters, dither or halftone dots."},
    {L"Colour", L"%", L"Colours for the glyphs, the background and gradients."},
    {L"Levels", L"=", L"Brightness, contrast and gamma, applied before the effect."},
    {L"Post", L"*", L"Finishing touches on top: grain, scanlines, bloom and the CRT look."},
    {L"Mouse & pace", L"+", L"How the wallpaper reacts to your cursor, and how often it redraws."},
};

const wchar_t* const kDefaultStatus = L"Changes show on the desktop as you make them.";
const wchar_t* const kButtonStyleProp = L"GlyphwallButtonStyle";
const wchar_t* const kHoverProp = L"GlyphwallHover";

ULONG_PTR g_gdiplusToken = 0;

Gdiplus::Color ToGdi(COLORREF c, BYTE alpha = 255) {
  return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

COLORREF Mix(COLORREF a, COLORREF b, float t) {
  auto m = [t](int x, int y) { return static_cast<BYTE>(std::lround(x + (y - x) * t)); };
  return RGB(m(GetRValue(a), GetRValue(b)), m(GetGValue(a), GetGValue(b)), m(GetBValue(a), GetBValue(b)));
}

void RoundedPath(Gdiplus::GraphicsPath* path, float x, float y, float w, float h, float r) {
  r = std::min({r, w / 2, h / 2});
  float d = 2 * r;
  path->AddArc(x, y, d, d, 180, 90);
  path->AddArc(x + w - d, y, d, d, 270, 90);
  path->AddArc(x + w - d, y + h - d, d, d, 0, 90);
  path->AddArc(x, y + h - d, d, d, 90, 90);
  path->CloseFigure();
}

void FillRounded(Gdiplus::Graphics& g, const RECT& r, float radius, COLORREF fill, COLORREF edge = CLR_INVALID,
                 BYTE alpha = 255) {
  Gdiplus::GraphicsPath path;
  RoundedPath(&path, r.left + 0.5f, r.top + 0.5f, static_cast<float>(r.right - r.left) - 1.0f,
              static_cast<float>(r.bottom - r.top) - 1.0f, radius);
  Gdiplus::SolidBrush brush(ToGdi(fill, alpha));
  g.FillPath(&brush, &path);
  if (edge != CLR_INVALID) {
    Gdiplus::Pen pen(ToGdi(edge), 1.0f);
    g.DrawPath(&pen, &path);
  }
}

void DrawTextIn(HDC dc, HFONT font, COLORREF color, const std::wstring& text, RECT r, UINT format) {
  HGDIOBJ old = SelectObject(dc, font);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, color);
  DrawTextW(dc, text.c_str(), -1, &r, format | DT_NOPREFIX);
  SelectObject(dc, old);
}

HFONT MakeFont(const wchar_t* face, int pixels, int weight) {
  LOGFONTW lf{};
  lf.lfHeight = -pixels;
  lf.lfWeight = weight;
  lf.lfQuality = CLEARTYPE_QUALITY;
  lf.lfCharSet = DEFAULT_CHARSET;
  wcsncpy_s(lf.lfFaceName, face, _TRUNCATE);
  return CreateFontIndirectW(&lf);
}

bool FontExists(const wchar_t* face) {
  LOGFONTW lf{};
  lf.lfCharSet = DEFAULT_CHARSET;
  wcsncpy_s(lf.lfFaceName, face, _TRUNCATE);
  bool found = false;
  HDC dc = GetDC(nullptr);
  EnumFontFamiliesExW(
      dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
        *reinterpret_cast<bool*>(p) = true;
        return 0;
      },
      reinterpret_cast<LPARAM>(&found), 0);
  ReleaseDC(nullptr, dc);
  return found;
}

struct NamedCharset {
  const wchar_t* name;
  const char* charset;  // UTF-8, dark to bright
};

const NamedCharset kCharsets[] = {
    {L"Standard", " .:-=+*#%@"},
    {L"Detailed (70 levels)",
     " .'`^\",:;Il!i><~+_-?][}{1)(|\\/tfjrxnuvczXYUJCLQ0OZmwqpdbkhao*#MW&8%B@$"},
    {L"Blocks", " \xE2\x96\x91\xE2\x96\x92\xE2\x96\x93\xE2\x96\x88"},  // light, medium, dark shade, full block
    {L"Minimal", " .oO@"},
    {L"Binary", " 01"},
};

struct NamedPalette {
  const wchar_t* name;
  const char* colors[6];  // nullptr-terminated when shorter
};

const NamedPalette kPalettes[] = {
    {L"Sunset", {"#0b0b2b", "#5b2a86", "#e0457b", "#ffb347", "#fff5d6", nullptr}},
    {L"Ocean", {"#020c1b", "#0a3d62", "#1e81b0", "#76d7ea", "#e8fbff", nullptr}},
    {L"Fire", {"#000000", "#5c0a00", "#d62d00", "#ff9a00", "#fff2b0", nullptr}},
    {L"Matrix", {"#000500", "#003b00", "#008f11", "#00ff41", "#d6ffd9", nullptr}},
    {L"Vaporwave", {"#1a0033", "#ff00c1", "#9600ff", "#4900ff", "#00fff9", nullptr}},
    {L"Thermal", {"#000004", "#3b0f70", "#8c2981", "#de4968", "#fe9f6d", "#fcfdbf"}},
};

std::vector<Rgb> PaletteColors(const NamedPalette& named) {
  std::vector<Rgb> colors;
  for (const char* hex : named.colors) {
    Rgb c;
    if (hex && ParseHexColor(hex, &c)) colors.push_back(c);
  }
  return colors;
}

std::string PaletteText(const std::vector<Rgb>& colors) {
  std::string text;
  for (const Rgb& c : colors) text += (text.empty() ? "" : " ") + HexColor(c);
  return text;
}

// "#123 #abcdef, #fff" -> colours; false when fewer than two are valid.
bool ParsePaletteText(const std::string& text, std::vector<Rgb>* out) {
  std::vector<Rgb> colors;
  std::string token;
  auto flush = [&] {
    Rgb c;
    if (!token.empty() && ParseHexColor(token, &c) && static_cast<int>(colors.size()) < Preset::kMaxPalette) {
      colors.push_back(c);
    }
    token.clear();
  };
  for (char ch : text) {
    if (ch == ' ' || ch == ',' || ch == ';' || ch == '\t') flush();
    else token.push_back(ch);
  }
  flush();
  if (colors.size() < 2) return false;
  *out = std::move(colors);
  return true;
}

std::wstring WindowText(HWND hwnd) {
  int length = GetWindowTextLengthW(hwnd);
  std::wstring text(static_cast<size_t>(length) + 1, L'\0');
  GetWindowTextW(hwnd, text.data(), length + 1);
  text.resize(static_cast<size_t>(length));
  return text;
}

std::wstring StripExtension(const std::wstring& file) {
  return file.size() > 6 ? file.substr(0, file.size() - 6) : file;  // ".glyph"
}

bool SameFile(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

COLORREF ToColorRef(const Rgb& c) {
  auto byte = [](float v) { return static_cast<BYTE>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
  return RGB(byte(c.r), byte(c.g), byte(c.b));
}

// A file name for a new preset, from its display name: "My look" -> "My look.glyph", "My look 2.glyph", ...
std::wstring NewPresetFile(const std::wstring& name) {
  std::wstring base;
  for (wchar_t c : name) {
    bool bad = c < 32 || wcschr(L"<>:\"/\\|?*", c) != nullptr;
    base.push_back(bad ? L'-' : c);
  }
  while (!base.empty() && (base.back() == L' ' || base.back() == L'.')) base.pop_back();
  while (!base.empty() && base.front() == L' ') base.erase(0, 1);
  if (base.empty()) base = L"preset";
  std::wstring file = base + L".glyph";
  for (int n = 2; FileExists(PresetDir() + L"\\" + file); ++n) file = base + L" " + std::to_wstring(n) + L".glyph";
  return file;
}

}  // namespace

SettingsWindow::~SettingsWindow() { Destroy(); }

// ------------------------------------------------------------------ fields

void SettingsWindow::BuildFields() {
  fields_.clear();
  auto slider = [this](int page, const wchar_t* label, float min, float max, float step, int decimals,
                       float Preset::*member) -> Field& {
    Field f;
    f.kind = Kind::Slider;
    f.page = page;
    f.label = label;
    f.min = min;
    f.max = max;
    f.step = step;
    f.decimals = decimals;
    f.get = [member](const Preset& p) { return p.*member; };
    f.set = [member](Preset& p, float v) { p.*member = v; };
    fields_.push_back(std::move(f));
    return fields_.back();
  };
  auto intSlider = [this](int page, const wchar_t* label, int min, int max, int Preset::*member) -> Field& {
    Field f;
    f.kind = Kind::Slider;
    f.page = page;
    f.label = label;
    f.min = static_cast<float>(min);
    f.max = static_cast<float>(max);
    f.step = 1.0f;
    f.decimals = 0;
    f.get = [member](const Preset& p) { return static_cast<float>(p.*member); };
    f.set = [member](Preset& p, float v) { p.*member = static_cast<int>(std::lround(v)); };
    fields_.push_back(std::move(f));
    return fields_.back();
  };
  auto combo = [this](int page, const wchar_t* label, std::vector<const wchar_t*> options,
                      std::function<float(const Preset&)> get,
                      std::function<void(Preset&, float)> set) -> Field& {
    Field f;
    f.kind = Kind::Combo;
    f.page = page;
    f.label = label;
    f.options = std::move(options);
    f.get = std::move(get);
    f.set = std::move(set);
    fields_.push_back(std::move(f));
    return fields_.back();
  };
  auto check = [this](int page, const wchar_t* label, bool Preset::*member) -> Field& {
    Field f;
    f.kind = Kind::Check;
    f.page = page;
    f.label = label;
    f.get = [member](const Preset& p) { return p.*member ? 1.0f : 0.0f; };
    f.set = [member](Preset& p, float v) { p.*member = v > 0.5f; };
    fields_.push_back(std::move(f));
    return fields_.back();
  };
  auto text = [this](int page, const wchar_t* label, Kind kind, std::string Preset::*member) -> Field& {
    Field f;
    f.kind = kind;
    f.page = page;
    f.label = label;
    f.getText = [member](const Preset& p) { return p.*member; };
    f.setText = [member](Preset& p, const std::string& v) { p.*member = v; };
    fields_.push_back(std::move(f));
    return fields_.back();
  };
  auto color = [this](int page, const wchar_t* label, Rgb Preset::*member) -> Field& {
    Field f;
    f.kind = Kind::Color;
    f.page = page;
    f.label = label;
    f.color = member;
    fields_.push_back(std::move(f));
    return fields_.back();
  };
  auto isProcedural = [](const Preset& p) { return p.sourceType == SourceType::Procedural; };
  auto isAscii = [](const Preset& p) { return p.effect == Effect::Ascii; };
  auto isDither = [](const Preset& p) { return p.effect == Effect::Dither; };
  auto isHalftone = [](const Preset& p) { return p.effect == Effect::Halftone; };
  auto hasMouse = [](const Preset& p) { return p.mouseMode != MouseMode::None; };

  // Source
  combo(0, L"Source", {L"Procedural scene", L"Image or GIF", L"Video"},
        [](const Preset& p) { return static_cast<float>(p.sourceType); },
        [](Preset& p, float v) { p.sourceType = static_cast<SourceType>(static_cast<int>(v)); });
  combo(0, L"Scene", {L"Flow", L"Plasma", L"Rain", L"Game of Life"},
        [](const Preset& p) { return static_cast<float>(p.scene); },
        [](Preset& p, float v) { p.scene = static_cast<Scene>(static_cast<int>(v)); })
      .enabled = isProcedural;
  text(0, L"Media file", Kind::File, &Preset::imagePath).enabled = [](const Preset& p) {
    return p.sourceType != SourceType::Procedural;
  };
  slider(0, L"Speed", 0.0f, 4.0f, 0.05f, 2, &Preset::speed);

  // Effect
  combo(1, L"Effect", {L"ASCII", L"Dither", L"Halftone"},
        [](const Preset& p) { return static_cast<float>(p.effect); },
        [](Preset& p, float v) { p.effect = static_cast<Effect>(static_cast<int>(v)); });
  {
    std::vector<const wchar_t*> names;
    for (const NamedCharset& c : kCharsets) names.push_back(c.name);
    names.push_back(L"Custom");
    combo(1, L"Character set", std::move(names),
          [](const Preset& p) {
            for (size_t i = 0; i < std::size(kCharsets); ++i) {
              if (p.charset == kCharsets[i].charset) return static_cast<float>(i);
            }
            return static_cast<float>(std::size(kCharsets));
          },
          [](Preset& p, float v) {
            size_t i = static_cast<size_t>(v);
            if (i < std::size(kCharsets)) p.charset = kCharsets[i].charset;
          })
        .enabled = isAscii;
  }
  text(1, L"Characters", Kind::Text, &Preset::charset).enabled = isAscii;
  text(1, L"Font", Kind::Text, &Preset::font).enabled = isAscii;
  slider(1, L"Glyph size", 4.0f, 64.0f, 1.0f, 0, &Preset::cellSize).enabled = isAscii;
  slider(1, L"Outlines", 0.0f, 1.0f, 0.01f, 2, &Preset::edges).enabled = isAscii;
  slider(1, L"Dither block", 1.0f, 16.0f, 1.0f, 0, &Preset::pixelScale).enabled = isDither;
  combo(1, L"Dither pattern", {L"Bayer", L"Blue noise"},
        [](const Preset& p) { return static_cast<float>(p.ditherPattern); },
        [](Preset& p, float v) { p.ditherPattern = static_cast<DitherPattern>(static_cast<int>(v)); })
      .enabled = isDither;
  slider(1, L"Dot size", 3.0f, 64.0f, 1.0f, 0, &Preset::dotSize).enabled = isHalftone;
  slider(1, L"Screen angle", -90.0f, 90.0f, 1.0f, 0, &Preset::angle).enabled = isHalftone;

  // Colour
  auto isMode = [](ColorMode mode) { return [mode](const Preset& p) { return p.colorMode == mode; }; };
  combo(2, L"Colours", {L"Single colour", L"From the picture", L"Grayscale", L"Gradient"},
        [](const Preset& p) { return static_cast<float>(p.colorMode); },
        [](Preset& p, float v) { p.colorMode = static_cast<ColorMode>(static_cast<int>(v)); });
  color(2, L"Foreground", &Preset::foreground).enabled = isMode(ColorMode::Mono);
  color(2, L"Background", &Preset::background);
  {
    std::vector<const wchar_t*> names;
    for (const NamedPalette& n : kPalettes) names.push_back(n.name);
    names.push_back(L"Custom");
    combo(2, L"Gradient", std::move(names),
          [](const Preset& p) {
            for (size_t i = 0; i < std::size(kPalettes); ++i) {
              if (PaletteText(PaletteColors(kPalettes[i])) == PaletteText(p.palette)) return static_cast<float>(i);
            }
            return static_cast<float>(std::size(kPalettes));
          },
          [](Preset& p, float v) {
            size_t i = static_cast<size_t>(v);
            if (i < std::size(kPalettes)) p.palette = PaletteColors(kPalettes[i]);
          })
        .enabled = isMode(ColorMode::Gradient);
  }
  {
    Field f;
    f.kind = Kind::Text;
    f.page = 2;
    f.label = L"Gradient colours";
    f.getText = [](const Preset& p) { return PaletteText(p.palette); };
    f.setText = [](Preset& p, const std::string& v) { ParsePaletteText(v, &p.palette); };  // keeps it if invalid
    f.enabled = isMode(ColorMode::Gradient);
    fields_.push_back(std::move(f));
  }
  slider(2, L"Saturation", 0.0f, 2.0f, 0.05f, 2, &Preset::saturation).enabled = isMode(ColorMode::Source);
  slider(2, L"Cell background", 0.0f, 1.0f, 0.01f, 2, &Preset::cellBackground);
  slider(2, L"Blend with picture", 0.0f, 1.0f, 0.01f, 2, &Preset::blend);

  // Levels
  slider(3, L"Brightness", -1.0f, 1.0f, 0.01f, 2, &Preset::brightness);
  slider(3, L"Contrast", 0.0f, 4.0f, 0.01f, 2, &Preset::contrast);
  slider(3, L"Gamma", 0.1f, 4.0f, 0.01f, 2, &Preset::gamma);
  check(3, L"Invert", &Preset::invert);

  // Post
  slider(4, L"Grain", 0.0f, 1.0f, 0.01f, 2, &Preset::grain);
  slider(4, L"Scanlines", 0.0f, 1.0f, 0.01f, 2, &Preset::scanlines);
  slider(4, L"Vignette", 0.0f, 1.0f, 0.01f, 2, &Preset::vignette);
  slider(4, L"Bloom", 0.0f, 3.0f, 0.05f, 2, &Preset::bloom);
  slider(4, L"Bloom threshold", 0.0f, 0.95f, 0.01f, 2, &Preset::bloomThreshold).enabled = [](const Preset& p) {
    return p.bloom > 0.0f;
  };
  slider(4, L"CRT curvature", 0.0f, 1.0f, 0.01f, 2, &Preset::curvature);
  slider(4, L"Colour fringing", 0.0f, 1.0f, 0.01f, 2, &Preset::chromatic);
  slider(4, L"Aperture mask", 0.0f, 1.0f, 0.01f, 2, &Preset::mask);

  // Mouse and pace
  combo(5, L"Cursor", {L"No effect", L"Repel", L"Attract", L"Vortex"},
        [](const Preset& p) { return static_cast<float>(p.mouseMode); },
        [](Preset& p, float v) { p.mouseMode = static_cast<MouseMode>(static_cast<int>(v)); });
  slider(5, L"Radius", 20.0f, 1200.0f, 10.0f, 0, &Preset::mouseRadius).enabled = hasMouse;
  slider(5, L"Strength", 0.0f, 4.0f, 0.05f, 2, &Preset::mouseStrength).enabled = hasMouse;
  slider(5, L"Spotlight", 0.0f, 2.0f, 0.05f, 2, &Preset::spotlight);
  slider(5, L"Glow", 0.0f, 2.0f, 0.05f, 2, &Preset::glow);
  check(5, L"Click ripples", &Preset::ripples);
  slider(5, L"Ripple speed", 50.0f, 4000.0f, 50.0f, 0, &Preset::rippleSpeed).enabled = [](const Preset& p) {
    return p.ripples;
  };
  slider(5, L"Wake", 0.0f, 3.0f, 0.05f, 2, &Preset::trail);
  slider(5, L"Wake fade (s)", 0.1f, 10.0f, 0.1f, 1, &Preset::trailDecay).enabled = [](const Preset& p) {
    return p.trail > 0.0f;
  };
  intSlider(5, L"Frame rate", 5, 240, &Preset::fps);
  intSlider(5, L"Idle frame rate", 1, 60, &Preset::idleFps);
}

// ------------------------------------------------------------------ window

void SettingsWindow::Open(HINSTANCE instance, SettingsHost* host, int monitor) {
  instance_ = instance;
  host_ = host;
  if (hwnd_) {
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
    return;
  }
  INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&icc);
  if (!g_gdiplusToken) {
    Gdiplus::GdiplusStartupInput input;
    Gdiplus::GdiplusStartup(&g_gdiplusToken, &input, nullptr);
  }
  if (!icon_) icon_ = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE));

  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = Proc;
    wc.hInstance = instance;
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;  // painted in WM_PAINT
    wc.hIcon = icon_ ? icon_ : LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                               GetSystemMetrics(SM_CYSMICON), 0));
    registered = RegisterClassExW(&wc) != 0;
  }

  // Centre on the monitor under the cursor (the one whose taskbar the tray menu was opened from), at its DPI.
  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR hmon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(hmon, &mi);
  UINT dpiX = 96, dpiY = 96;
  if (FAILED(GetDpiForMonitor(hmon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) dpiX = 96;
  dpi_ = dpiX;
  const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
  RECT frame{0, 0, S(kClientW), S(kClientH)};
  AdjustWindowRectExForDpi(&frame, style, FALSE, WS_EX_APPWINDOW, dpi_);
  int w = frame.right - frame.left, h = frame.bottom - frame.top;
  int x = (mi.rcWork.left + mi.rcWork.right - w) / 2, y = (mi.rcWork.top + mi.rcWork.bottom - h) / 2;
  y = std::max(y, static_cast<int>(mi.rcWork.top));

  SetPalette(g_glass);  // SetGlass below settles it once the window exists
  monitor_ = monitor;
  hwnd_ = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_CONTROLPARENT, kClass, L"Glyphwall", style, x, y, w, h, nullptr,
                          nullptr, instance, this);
  if (!hwnd_) return;
  // A dark title bar to match (Windows 10 20H1 and later).
  BOOL dark = TRUE;
  DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
  COLORREF captionText = kText;
  DwmSetWindowAttribute(hwnd_, 36 /* DWMWA_TEXT_COLOR */, &captionText, sizeof(captionText));

  dpi_ = GetDpiForWindow(hwnd_);
  BuildFields();
  CreateControls();
  SetGlass(host_->SettingsGlass());  // also makes the brushes
  Layout();
  FillHeader();
  Load(host_->SettingsPresetFileFor(monitor_));
  ShowPage(0);
  ShowWindow(hwnd_, SW_SHOW);
  SetForegroundWindow(hwnd_);
}

void SettingsWindow::Destroy() {
  dirty_ = false;  // nothing to put back: the app is going away
  if (hwnd_) DestroyWindow(hwnd_);  // WM_DESTROY clears the handles
}

bool SettingsWindow::PreTranslate(MSG* msg) {
  if (!hwnd_ || (msg->hwnd != hwnd_ && !IsChild(hwnd_, msg->hwnd))) return false;
  // Ctrl+Tab and Ctrl+Shift+Tab (or Ctrl+PgDn/PgUp) move between pages, as they did with the tab control.
  if (msg->message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000)) {
    int count = static_cast<int>(std::size(kPages));
    bool back = msg->wParam == VK_PRIOR || (msg->wParam == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000));
    if (msg->wParam == VK_TAB || msg->wParam == VK_NEXT || msg->wParam == VK_PRIOR) {
      ShowPage((page_ + (back ? count - 1 : 1)) % count);
      return true;
    }
  }
  return IsDialogMessageW(hwnd_, msg);
}

HWND SettingsWindow::Add(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id,
                         DWORD exStyle) {
  HWND hwnd = CreateWindowExW(exStyle, cls, text, WS_CHILD | style, 0, 0, 0, 0, hwnd_,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
  placed_.push_back({hwnd, RECT{x, y, x + w, y + h}});
  return hwnd;
}

void SettingsWindow::ApplyTheme(HWND control) {
  // The dark "common file dialog" theme gives combo boxes, edits and scroll bars dark faces (Windows 10 1809+).
  SetWindowTheme(control, L"DarkMode_CFD", nullptr);
}

void SettingsWindow::StyleCombo(HWND combo, COLORREF background) {
  ApplyTheme(combo);  // dark scroll bars in the drop-down list
  SetWindowSubclass(combo, ComboProc, 2, static_cast<DWORD_PTR>(background));
}

// Paints a drop-down list combo box's closed face to match the rounded inputs; the list itself is the system's,
// coloured through WM_CTLCOLORLISTBOX.
LRESULT CALLBACK SettingsWindow::ComboProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
  switch (msg) {
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC target = BeginPaint(hwnd, &ps);
      RECT r;
      GetClientRect(hwnd, &r);
      HDC dc = CreateCompatibleDC(target);
      uint32_t* bits = nullptr;
      HBITMAP bitmap = CreateBuffer(r.right, r.bottom, &bits);
      HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
      HBRUSH back = CreateSolidBrush(static_cast<COLORREF>(data));
      FillRect(dc, &r, back);
      DeleteObject(back);
      bool enabled = IsWindowEnabled(hwnd) != FALSE;
      bool hover = GetPropW(hwnd, kHoverProp) != nullptr;
      bool open = SendMessageW(hwnd, CB_GETDROPPEDSTATE, 0, 0) != 0;
      bool focus = GetFocus() == hwnd;
      UINT dpi = GetDpiForWindow(hwnd);
      auto s = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi), 96); };
      COLORREF fill = !enabled ? static_cast<COLORREF>(data) : (hover || open ? Mix(kInput, RGB(255, 255, 255), 0.05f) : kInput);
      COLORREF edge = !enabled ? kCardEdge : (open || focus ? kAccentDim : (hover ? Mix(kInputEdge, RGB(255, 255, 255), 0.12f) : kInputEdge));
      {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        FillRounded(g, r, static_cast<float>(s(6)), fill, edge);
        // Chevron.
        float cx = static_cast<float>(r.right - s(16)), cy = (r.top + r.bottom) / 2.0f;
        float w = static_cast<float>(s(4));
        Gdiplus::Pen pen(ToGdi(enabled ? kTextDim : kTextFaint), static_cast<float>(s(15)) / 10.0f);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        Gdiplus::PointF points[] = {{cx - w, cy - w / 2}, {cx, cy + w / 2}, {cx + w, cy - w / 2}};
        g.DrawLines(&pen, points, 3);
      }
      int sel = static_cast<int>(SendMessageW(hwnd, CB_GETCURSEL, 0, 0));
      std::wstring text;
      if (sel >= 0) {
        int length = static_cast<int>(SendMessageW(hwnd, CB_GETLBTEXTLEN, sel, 0));
        text.resize(static_cast<size_t>(std::max(0, length)) + 1);
        SendMessageW(hwnd, CB_GETLBTEXT, sel, reinterpret_cast<LPARAM>(text.data()));
        text.resize(wcslen(text.c_str()));
      }
      RECT textRect{r.left + s(12), r.top, r.right - s(30), r.bottom};
      DrawTextIn(dc, reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0)), enabled ? kText : kTextFaint, text,
                 textRect, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
      if (focus && !open && !(SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::GraphicsPath path;
        RoundedPath(&path, r.left + 1.0f, r.top + 1.0f, static_cast<float>(r.right - r.left) - 2.0f,
                    static_cast<float>(r.bottom - r.top) - 2.0f, static_cast<float>(s(6)));
        Gdiplus::Pen pen(ToGdi(kAccent, 200), 1.5f);
        g.DrawPath(&pen, &path);
      }
      ClearAlpha(bits, r.right, r.bottom);
      BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
      SelectObject(dc, oldBitmap);
      DeleteObject(bitmap);
      DeleteDC(dc);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_MOUSEMOVE:
      if (!GetPropW(hwnd, kHoverProp)) {
        SetPropW(hwnd, kHoverProp, reinterpret_cast<HANDLE>(1));
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      break;
    case WM_MOUSELEAVE:
      RemovePropW(hwnd, kHoverProp);
      InvalidateRect(hwnd, nullptr, FALSE);
      break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ENABLE:
    case CB_SETCURSEL: {
      LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
      InvalidateRect(hwnd, nullptr, FALSE);
      return result;
    }
    case WM_NCDESTROY:
      RemovePropW(hwnd, kHoverProp);
      RemoveWindowSubclass(hwnd, ComboProc, id);
      break;
    default:
      break;
  }
  return DefSubclassProc(hwnd, msg, wp, lp);
}

void SettingsWindow::SetButtonStyle(HWND button, ButtonStyle style) {
  SetPropW(button, kButtonStyleProp, reinterpret_cast<HANDLE>(static_cast<INT_PTR>(style) + 1));
  SetWindowSubclass(button, HoverProc, 1, 0);
}

LRESULT CALLBACK SettingsWindow::HoverProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
  switch (msg) {
    case WM_MOUSEMOVE:
      if (!GetPropW(hwnd, kHoverProp)) {
        SetPropW(hwnd, kHoverProp, reinterpret_cast<HANDLE>(1));
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      break;
    case WM_MOUSELEAVE:
      RemovePropW(hwnd, kHoverProp);
      InvalidateRect(hwnd, nullptr, FALSE);
      break;
    case WM_NCDESTROY:
      RemovePropW(hwnd, kHoverProp);
      RemovePropW(hwnd, kButtonStyleProp);
      RemoveWindowSubclass(hwnd, HoverProc, id);
      break;
    default:
      break;
  }
  return DefSubclassProc(hwnd, msg, wp, lp);
}

void SettingsWindow::CreateControls() {
  placed_.clear();
  const DWORD visible = WS_VISIBLE;
  const DWORD tab = WS_TABSTOP | visible;
  const int sideX = kSidePad, sideW = kSidebarW - 2 * kSidePad;

  // Sidebar: which preset, its name, and (with two or more monitors) which monitor.
  Add(WC_STATICW, L"Preset", visible, sideX, 82, sideW, 18, -1);
  presetCombo_ = Add(WC_COMBOBOXW, L"", tab | CBS_DROPDOWNLIST | WS_VSCROLL, sideX, 102, sideW, 400, kIdPreset);
  Add(WC_STATICW, L"Name", visible, sideX, 140, sideW, 18, -1);
  nameEdit_ = Add(WC_EDITW, L"", tab | ES_AUTOHSCROLL, sideX + 9, 166, sideW - 18, 18, kIdName);
  monitorLabel_ = Add(WC_STATICW, L"Monitor", visible, sideX, kClientH - 92, sideW, 18, -1);
  monitorCombo_ =
      Add(WC_COMBOBOXW, L"", tab | CBS_DROPDOWNLIST | WS_VSCROLL, sideX, kClientH - 72, sideW, 300, kIdMonitor);

  int rowOnPage[std::size(kPages)] = {};
  for (size_t i = 0; i < fields_.size(); ++i) {
    Field& f = fields_[i];
    int y = kCardY + kCardPad / 2 + kRow * rowOnPage[f.page]++;
    int id = kIdFieldFirst + static_cast<int>(i);
    f.labelWnd = Add(WC_STATICW, f.label, SS_CENTERIMAGE | SS_NOPREFIX, kLabelX, y + 2, kControlX - kLabelX - 8, kRow - 4, -1);
    const int controlW = kControlR - kControlX;
    switch (f.kind) {
      case Kind::Slider: {
        f.control = Add(TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS | TBS_BOTH, kControlX - 6, y + 6,
                        controlW - kValueW - 2, 28, id);
        SetWindowSubclass(f.control, SliderProc, 3, reinterpret_cast<DWORD_PTR>(this));
        int steps = static_cast<int>(std::lround((f.max - f.min) / f.step));
        SendMessageW(f.control, TBM_SETRANGEMIN, FALSE, 0);
        SendMessageW(f.control, TBM_SETRANGEMAX, FALSE, steps);
        SendMessageW(f.control, TBM_SETPAGESIZE, 0, std::max(1, steps / 10));
        f.value = Add(WC_STATICW, L"", SS_CENTERIMAGE | SS_RIGHT, kControlR - kValueW, y + 2, kValueW, kRow - 4, -1);
        break;
      }
      case Kind::Combo:
        f.control = Add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, kControlX, y + 6, controlW,
                        300, id);
        for (const wchar_t* option : f.options) SendMessageW(f.control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(option));
        StyleCombo(f.control, kCard);
        break;
      case Kind::Check:
        f.control = Add(WC_BUTTONW, f.label, WS_TABSTOP | BS_OWNERDRAW, kControlX, y + 8, 44, 24, id);
        break;
      case Kind::Text:
        f.control = Add(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, kControlX + 10, y + 11, controlW - 20, 18, id);
        ApplyTheme(f.control);
        break;
      case Kind::File:
        f.control = Add(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, kControlX + 10, y + 11, controlW - 120, 18, id);
        ApplyTheme(f.control);
        f.extra = Add(WC_BUTTONW, L"Browse", WS_TABSTOP | BS_OWNERDRAW, kControlR - 92, y + 5, 92, 30,
                      kIdExtraFirst + static_cast<int>(i));
        SetButtonStyle(f.extra, ButtonStyle::Secondary);
        break;
      case Kind::Color:
        f.control = Add(WC_BUTTONW, L"", WS_TABSTOP | BS_OWNERDRAW, kControlX, y + 5, 150, 30, id);
        SetButtonStyle(f.control, ButtonStyle::Secondary);
        break;
    }
    if (f.kind == Kind::Check) SetButtonStyle(f.control, ButtonStyle::Ghost);
  }

  status_ = Add(WC_STATICW, L"", visible | SS_LEFT | SS_NOPREFIX, kContentX, kFooterY + 14, 180, 48, -1);
  HWND revert = Add(WC_BUTTONW, L"Revert", tab | BS_OWNERDRAW, kContentR - 330, kFooterY + 18, 86, 36, kIdRevert);
  HWND saveAs = Add(WC_BUTTONW, L"Save as new", tab | BS_OWNERDRAW, kContentR - 236, kFooterY + 18, 120, 36, kIdSaveAs);
  HWND save = Add(WC_BUTTONW, L"Save", tab | BS_OWNERDRAW, kContentR - 108, kFooterY + 18, 108, 36, kIdSave);
  SetButtonStyle(revert, ButtonStyle::Ghost);
  SetButtonStyle(saveAs, ButtonStyle::Secondary);
  SetButtonStyle(save, ButtonStyle::Primary);
  glassToggle_ = Add(WC_BUTTONW, L"Glass", tab | BS_OWNERDRAW, kSidebarW - kSidePad - 40, kClientH - 38, 40, 24, kIdGlass);
  SetButtonStyle(glassToggle_, ButtonStyle::Ghost);
  StyleCombo(presetCombo_, kSidebar);
  StyleCombo(monitorCombo_, kSidebar);
  ApplyTheme(nameEdit_);
  defaultStatus_ = kDefaultStatus;
}

void SettingsWindow::PlaceGlassToggle(bool multi) {
  for (Placed& p : placed_) {
    if (p.hwnd != glassToggle_) continue;
    int top = multi ? kClientH - 119 : kClientH - 38;
    p.logical = RECT{p.logical.left, top, p.logical.right, top + 24};
    MoveWindow(p.hwnd, S(p.logical.left), S(top), S(p.logical.right - p.logical.left), S(24), TRUE);
  }
}

void SettingsWindow::SetGlass(bool on) {
  // Windows 11 22H2 and later draw a system backdrop behind the window; earlier versions refuse the attribute.
  int backdrop = on ? 3 /* DWMSBT_TRANSIENTWINDOW: acrylic */ : 1 /* DWMSBT_NONE */;
  HRESULT hr = DwmSetWindowAttribute(hwnd_, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &backdrop, sizeof(backdrop));
  if (on && FAILED(hr)) {
    on = false;
    EnableWindow(glassToggle_, FALSE);
    SetStatus(L"Glass needs Windows 11 (22H2 or later).");
  }
  MARGINS margins{on ? -1 : 0, on ? -1 : 0, on ? -1 : 0, on ? -1 : 0};
  DwmExtendFrameIntoClientArea(hwnd_, &margins);
  g_glass = on;
  SetPalette(on);
  COLORREF caption = on ? 0xFFFFFFFF /* DWMWA_COLOR_DEFAULT: let the backdrop show */ : kSidebar;
  DwmSetWindowAttribute(hwnd_, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));

  for (HBRUSH* b : {&sidebarBrush_, &contentBrush_, &cardBrush_, &inputBrush_}) {
    if (*b) DeleteObject(*b);
  }
  sidebarBrush_ = CreateSolidBrush(kSidebar);
  contentBrush_ = CreateSolidBrush(kContent);
  cardBrush_ = CreateSolidBrush(kCard);
  inputBrush_ = CreateSolidBrush(kInput);
  StyleCombo(presetCombo_, kSidebar);
  StyleCombo(monitorCombo_, kSidebar);
  for (const Field& f : fields_) {
    if (f.kind == Kind::Combo) StyleCombo(f.control, kCard);
  }
  RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}

void SettingsWindow::Layout() {
  for (HFONT* f : {&font_, &smallFont_, &titleFont_, &brandFont_, &monoFont_, &navFont_}) {
    if (*f) DeleteObject(*f);
  }
  const wchar_t* ui = FontExists(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
  const wchar_t* display = FontExists(L"Segoe UI Variable Display") ? L"Segoe UI Variable Display" : L"Segoe UI";
  const wchar_t* mono = FontExists(L"Cascadia Mono") ? L"Cascadia Mono" : L"Consolas";
  font_ = MakeFont(ui, S(14), FW_NORMAL);
  smallFont_ = MakeFont(ui, S(12), FW_NORMAL);
  navFont_ = MakeFont(ui, S(14), FW_SEMIBOLD);
  titleFont_ = MakeFont(display, S(24), FW_SEMIBOLD);
  brandFont_ = MakeFont(display, S(17), FW_SEMIBOLD);
  monoFont_ = MakeFont(mono, S(13), FW_NORMAL);
  for (const Placed& p : placed_) {
    const RECT& r = p.logical;
    MoveWindow(p.hwnd, S(r.left), S(r.top), S(r.right - r.left), S(r.bottom - r.top), FALSE);
    HFONT font = font_;
    if (p.hwnd == status_) font = smallFont_;
    for (const Field& f : fields_) {
      if (p.hwnd == f.value) font = monoFont_;
    }
    wchar_t cls[32] = {};
    GetClassNameW(p.hwnd, cls, 32);
    if (_wcsicmp(cls, WC_STATICW) == 0 && p.logical.bottom - p.logical.top <= 18) font = smallFont_;  // sidebar labels
    SendMessageW(p.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
  }
  // Combo boxes size their own height from the font; give them a little more room.
  for (HWND combo : {presetCombo_, monitorCombo_}) SendMessageW(combo, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), S(24));
  for (const Field& f : fields_) {
    if (f.kind == Kind::Combo) SendMessageW(f.control, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), S(22));
  }
  InvalidateRect(hwnd_, nullptr, TRUE);
}

void SettingsWindow::ShowPage(int page) {
  page_ = page;
  for (Field& f : fields_) {
    int show = f.page == page ? SW_SHOWNA : SW_HIDE;
    for (HWND h : {f.labelWnd, f.control, f.value, f.extra}) {
      if (h) ShowWindow(h, show);
    }
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
}

RECT SettingsWindow::NavRect(int page) const {
  int top = kNavTop + page * (kNavH + kNavGap);
  return RECT{S(10), S(top), S(kSidebarW - 10), S(top + kNavH)};
}

int SettingsWindow::NavHit(POINT client) const {
  for (int i = 0; i < static_cast<int>(std::size(kPages)); ++i) {
    RECT r = NavRect(i);
    if (PtInRect(&r, client)) return i;
  }
  return -1;
}

// ------------------------------------------------------------------ painting

void SettingsWindow::Paint(HDC target) {
  RECT client;
  GetClientRect(hwnd_, &client);
  HDC dc = CreateCompatibleDC(target);
  uint32_t* bits = nullptr;
  HBITMAP bitmap = CreateBuffer(client.right, client.bottom, &bits);
  HGDIOBJ oldBitmap = SelectObject(dc, bitmap);

  RECT side{0, 0, S(kSidebarW), client.bottom};
  RECT content{side.right, 0, client.right, client.bottom};
  FillRect(dc, &side, sidebarBrush_);
  FillRect(dc, &content, contentBrush_);
  {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

    // Brand mark.
    if (icon_) DrawIconEx(dc, S(kSidePad), S(22), icon_, S(32), S(32), 0, nullptr, DI_NORMAL);

    // The name field's frame (the edit inside is borderless).
    RECT nameFrame{S(kSidePad), S(158), S(kSidebarW - kSidePad), S(192)};
    bool nameFocus = GetFocus() == nameEdit_;
    FillRounded(g, nameFrame, static_cast<float>(S(6)), kInput, nameFocus ? kAccentDim : kInputEdge);

    // Navigation.
    for (int i = 0; i < static_cast<int>(std::size(kPages)); ++i) {
      RECT r = NavRect(i);
      if (i == page_) {
        FillRounded(g, r, static_cast<float>(S(7)), kNavSelected);
        RECT bar{r.left, r.top + S(10), r.left + S(3), r.bottom - S(10)};
        FillRounded(g, bar, static_cast<float>(S(2)), kAccent);
      } else if (i == navHover_) {
        FillRounded(g, r, static_cast<float>(S(7)), kNavHover);
      }
    }

    // Card behind the current page's fields.
    int rows = 0;
    for (const Field& f : fields_) rows += f.page == page_ ? 1 : 0;
    RECT card{S(kContentX), S(kCardY), S(kContentR), S(kCardY + kCardPad + rows * kRow)};
    FillRounded(g, card, static_cast<float>(S(10)), kCard, kCardEdge);

    // Frames for the borderless edits on this page, and dividers between rows.
    Gdiplus::Pen divider(ToGdi(kCardEdge), 1.0f);
    int row = 0;
    for (const Field& f : fields_) {
      if (f.page != page_) continue;
      int y = S(kCardY + kCardPad / 2 + kRow * row);
      if (row > 0) {
        g.DrawLine(&divider, static_cast<float>(S(kLabelX)), static_cast<float>(y) + 0.5f,
                   static_cast<float>(S(kControlR)), static_cast<float>(y) + 0.5f);
      }
      if (f.kind == Kind::Text || f.kind == Kind::File) {
        RECT frame{S(kControlX), y + S(5), S(f.kind == Kind::File ? kControlR - 100 : kControlR), y + S(35)};
        bool focus = GetFocus() == f.control;
        FillRounded(g, frame, static_cast<float>(S(6)), f.on ? kInput : kCard,
                    focus ? kAccentDim : (f.on ? kInputEdge : kCardEdge));
      }
      ++row;
    }

    // Footer divider.
    Gdiplus::Pen line(ToGdi(kCardEdge), 1.0f);
    g.DrawLine(&line, static_cast<float>(content.left), static_cast<float>(S(kFooterY)) + 0.5f,
               static_cast<float>(content.right), static_cast<float>(S(kFooterY)) + 0.5f);
  }

  // Text: brand, navigation, page title and blurb.
  DrawTextIn(dc, brandFont_, kText, L"Glyphwall", RECT{S(kSidePad + 44), S(20), side.right, S(42)},
             DT_LEFT | DT_SINGLELINE | DT_VCENTER);
  DrawTextIn(dc, smallFont_, kTextDim, L"Wallpaper settings", RECT{S(kSidePad + 44), S(40), side.right, S(58)},
             DT_LEFT | DT_SINGLELINE | DT_VCENTER);
  for (int i = 0; i < static_cast<int>(std::size(kPages)); ++i) {
    RECT r = NavRect(i);
    bool selected = i == page_;
    RECT glyph{r.left + S(14), r.top, r.left + S(34), r.bottom};
    DrawTextIn(dc, monoFont_, selected ? kAccent : kTextFaint, kPages[i].glyph, glyph,
               DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    RECT label{r.left + S(40), r.top, r.right - S(8), r.bottom};
    DrawTextIn(dc, selected ? navFont_ : font_, selected ? kText : (i == navHover_ ? kText : kTextDim),
               kPages[i].name, label, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
  }
  wchar_t version[64];
  std::swprintf(version, std::size(version), L"Version %hs", GLYPHWALL_VERSION);
  bool multi = (GetWindowLongPtrW(monitorCombo_, GWL_STYLE) & WS_VISIBLE) != 0;
  RECT versionRow{S(kSidePad), S(multi ? kClientH - 116 : kClientH - 36), S(kSidebarW - kSidePad),
                  S(multi ? kClientH - 98 : kClientH - 16)};
  DrawTextIn(dc, smallFont_, kTextFaint, version, versionRow, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
  RECT glassLabel = versionRow;
  glassLabel.right -= S(48);
  DrawTextIn(dc, smallFont_, kTextDim, L"Glass", glassLabel, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
  DrawTextIn(dc, titleFont_, kText, kPages[page_].name, RECT{S(kContentX), S(kTitleY), S(kContentR), S(kTitleY + 34)},
             DT_LEFT | DT_SINGLELINE | DT_VCENTER);
  DrawTextIn(dc, font_, kTextDim, kPages[page_].blurb, RECT{S(kContentX), S(kTitleY + 38), S(kContentR), S(kTitleY + 62)},
             DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
  if (dirty_) {
    RECT pill{S(kContentR - 88), S(kTitleY + 6), S(kContentR), S(kTitleY + 30)};
    {
      Gdiplus::Graphics g(dc);
      g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      FillRounded(g, pill, static_cast<float>(S(12)), kNavSelected, kAccentDim);
    }
    DrawTextIn(dc, smallFont_, kAccent, L"Unsaved", pill, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
  }

  ClearAlpha(bits, client.right, client.bottom);
  BitBlt(target, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(dc);
}

void SettingsWindow::DrawButton(const DRAWITEMSTRUCT* draw) {
  auto style = static_cast<ButtonStyle>(reinterpret_cast<INT_PTR>(GetPropW(draw->hwndItem, kButtonStyleProp)) - 1);
  bool hover = GetPropW(draw->hwndItem, kHoverProp) != nullptr;
  bool pressed = (draw->itemState & ODS_SELECTED) != 0;
  bool disabled = (draw->itemState & ODS_DISABLED) != 0;
  RECT r = draw->rcItem;
  COLORREF back = kCard;
  // Buttons in the footer sit on the content colour; the rest sit on a card.
  RECT inParent = r;
  MapWindowPoints(draw->hwndItem, hwnd_, reinterpret_cast<POINT*>(&inParent), 2);
  if (inParent.top >= S(kFooterY)) back = kContent;

  HDC dc = CreateCompatibleDC(draw->hDC);
  uint32_t* bits = nullptr;
  HBITMAP bitmap = CreateBuffer(r.right, r.bottom, &bits);
  HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
  HBRUSH backBrush = CreateSolidBrush(back);
  FillRect(dc, &r, backBrush);
  DeleteObject(backBrush);

  COLORREF fill, edge = CLR_INVALID, text;
  switch (style) {
    case ButtonStyle::Primary:
      fill = pressed ? Mix(kAccent, RGB(0, 0, 0), 0.25f) : (hover ? Mix(kAccent, RGB(0, 0, 0), 0.1f) : kAccent);
      text = kOnAccent;
      break;
    case ButtonStyle::Secondary:
      fill = pressed ? Mix(kInput, RGB(0, 0, 0), 0.2f) : (hover ? Mix(kInput, RGB(255, 255, 255), 0.06f) : kInput);
      edge = hover ? Mix(kInputEdge, RGB(255, 255, 255), 0.12f) : kInputEdge;
      text = kText;
      break;
    default:
      fill = pressed ? kInput : (hover ? kNavHover : back);
      text = hover ? kText : kTextDim;
      break;
  }
  if (disabled) {
    fill = style == ButtonStyle::Ghost ? back : Mix(fill, back, 0.6f);
    text = kTextFaint;
  }
  {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    FillRounded(g, r, static_cast<float>(S(7)), fill, edge);
    if ((draw->itemState & ODS_FOCUS) && !(draw->itemState & ODS_NOFOCUSRECT)) {
      RECT ring = r;
      InflateRect(&ring, -1, -1);
      Gdiplus::GraphicsPath path;
      RoundedPath(&path, ring.left + 0.5f, ring.top + 0.5f, static_cast<float>(ring.right - ring.left) - 1.0f,
                  static_cast<float>(ring.bottom - ring.top) - 1.0f, static_cast<float>(S(6)));
      Gdiplus::Pen pen(ToGdi(style == ButtonStyle::Primary ? RGB(255, 255, 255) : kAccent, 200), 1.5f);
      g.DrawPath(&pen, &path);
    }
  }
  wchar_t label[64] = {};
  GetWindowTextW(draw->hwndItem, label, 64);
  DrawTextIn(dc, style == ButtonStyle::Primary ? navFont_ : font_, text, label, r,
             DT_CENTER | DT_SINGLELINE | DT_VCENTER);
  ClearAlpha(bits, r.right, r.bottom);
  BitBlt(draw->hDC, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(dc);
}

void SettingsWindow::DrawToggle(const DRAWITEMSTRUCT* draw, bool checked, HBRUSH back) {
  RECT r = draw->rcItem;
  bool hover = GetPropW(draw->hwndItem, kHoverProp) != nullptr;
  bool disabled = (draw->itemState & ODS_DISABLED) != 0;
  HDC dc = CreateCompatibleDC(draw->hDC);
  uint32_t* bits = nullptr;
  HBITMAP bitmap = CreateBuffer(r.right, r.bottom, &bits);
  HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
  FillRect(dc, &r, back);
  {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    RECT track{r.left, r.top + S(2), r.left + S(40), r.top + S(22)};
    COLORREF on = disabled ? kAccentDim : kAccent;
    COLORREF off = hover ? Mix(kTrack, RGB(255, 255, 255), 0.08f) : kTrack;
    FillRounded(g, track, static_cast<float>(S(10)), checked ? on : off);
    int d = S(14);
    int cx = checked ? track.right - S(3) - d : track.left + S(3);
    Gdiplus::SolidBrush knob(ToGdi(checked ? kOnAccent : (disabled ? kTextFaint : kText)));
    g.FillEllipse(&knob, static_cast<float>(cx), static_cast<float>(track.top + S(3)), static_cast<float>(d),
                  static_cast<float>(d));
    if ((draw->itemState & ODS_FOCUS) && !(draw->itemState & ODS_NOFOCUSRECT)) {
      Gdiplus::GraphicsPath path;
      RoundedPath(&path, track.left - 1.5f, track.top - 1.5f, static_cast<float>(track.right - track.left) + 3.0f,
                  static_cast<float>(track.bottom - track.top) + 3.0f, static_cast<float>(S(11)));
      Gdiplus::Pen pen(ToGdi(kAccent, 160), 1.5f);
      g.DrawPath(&pen, &path);
    }
  }
  ClearAlpha(bits, r.right, r.bottom);
  BitBlt(draw->hDC, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(dc);
}

// Sliders are painted here, in full, in place of the trackbar's own WM_PAINT. The themed trackbar asks the parent
// for its background (which this window ignores, so old knobs stayed behind) and, on glass, paints through its own
// opaque buffer; painting the whole control ourselves, into a buffer that ClearAlpha fixes, avoids both.
void SettingsWindow::PaintSlider(HWND hwnd, HDC target) {
  bool enabled = IsWindowEnabled(hwnd) != FALSE;
  RECT client;
  GetClientRect(hwnd, &client);
  RECT thumb{}, channel{};
  SendMessageW(hwnd, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
  SendMessageW(hwnd, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&channel));
  POINT cursor;
  GetCursorPos(&cursor);
  ScreenToClient(hwnd, &cursor);
  bool hot = GetCapture() == hwnd || PtInRect(&thumb, cursor);
  int w = client.right, h = client.bottom;
  HDC dc = CreateCompatibleDC(target);
  uint32_t* bits = nullptr;
  HBITMAP bitmap = CreateBuffer(w, h, &bits);
  HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
  FillRect(dc, &client, cardBrush_);
  {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    float cy = h / 2.0f;
    float cx = (thumb.left + thumb.right) / 2.0f;
    float th = static_cast<float>(S(4));
    float left = static_cast<float>(channel.left), right = static_cast<float>(channel.right);
    Gdiplus::GraphicsPath track;
    RoundedPath(&track, left, cy - th / 2, right - left, th, th / 2);
    Gdiplus::SolidBrush trackBrush(ToGdi(kTrack));
    g.FillPath(&trackBrush, &track);
    if (cx > left) {
      Gdiplus::GraphicsPath fill;
      RoundedPath(&fill, left, cy - th / 2, cx - left, th, th / 2);
      Gdiplus::SolidBrush fillBrush(ToGdi(enabled ? kSliderFill : kAccentDim));
      g.FillPath(&fillBrush, &fill);
    }
    // No glow on hover: it was wider than the control and got cut off. The knob just grows a little.
    float d = static_cast<float>(S(enabled && hot ? 16 : 14));
    Gdiplus::SolidBrush knob(ToGdi(enabled ? kText : kTextFaint));
    g.FillEllipse(&knob, cx - d / 2, cy - d / 2, d, d);
    if (GetFocus() == hwnd) {
      Gdiplus::Pen ring(ToGdi(kTextDim), 2.0f);
      g.DrawEllipse(&ring, cx - d / 2 - 2, cy - d / 2 - 2, d + 4, d + 4);
    }
  }
  ClearAlpha(bits, w, h);
  BitBlt(target, 0, 0, w, h, dc, 0, 0, SRCCOPY);
  SelectObject(dc, oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(dc);
}

LRESULT CALLBACK SettingsWindow::SliderProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
  auto* self = reinterpret_cast<SettingsWindow*>(data);
  switch (msg) {
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
      PAINTSTRUCT ps{};
      HDC dc = msg == WM_PAINT ? BeginPaint(hwnd, &ps) : reinterpret_cast<HDC>(wp);
      self->PaintSlider(hwnd, dc);
      if (msg == WM_PAINT) EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ENABLE: {
      // The knob's size and ring depend on hover and focus: repaint it all when they may have changed.
      LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
      if (msg == WM_MOUSEMOVE) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      return result;
    }
    default:
      break;
  }
  return DefSubclassProc(hwnd, msg, wp, lp);
}

// ------------------------------------------------------------------ data

void SettingsWindow::FillHeader() {
  loading_ = true;
  std::vector<std::wstring> monitors = host_->SettingsMonitorLabels();
  SendMessageW(monitorCombo_, CB_RESETCONTENT, 0, 0);
  for (const std::wstring& m : monitors) SendMessageW(monitorCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m.c_str()));
  monitor_ = std::clamp(monitor_, 0, std::max(0, static_cast<int>(monitors.size()) - 1));
  SendMessageW(monitorCombo_, CB_SETCURSEL, monitor_, 0);
  // The monitor picker only matters with two or more monitors.
  bool multi = monitors.size() > 1;
  bool shown = (GetWindowLongPtrW(monitorCombo_, GWL_STYLE) & WS_VISIBLE) != 0;  // the window itself may be hidden
  if (shown != multi) {
    ShowWindow(monitorCombo_, multi ? SW_SHOWNA : SW_HIDE);
    ShowWindow(monitorLabel_, multi ? SW_SHOWNA : SW_HIDE);
    PlaceGlassToggle(multi);
    InvalidateRect(hwnd_, nullptr, FALSE);
  }

  files_ = host_->SettingsPresetFiles();
  std::vector<std::wstring> labels = host_->SettingsPresetLabels();
  SendMessageW(presetCombo_, CB_RESETCONTENT, 0, 0);
  for (size_t i = 0; i < files_.size(); ++i) {
    std::wstring label = i < labels.size() ? labels[i] : StripExtension(files_[i]);
    SendMessageW(presetCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
  }
  int current = -1;
  for (size_t i = 0; i < files_.size(); ++i) {
    if (SameFile(files_[i], file_)) current = static_cast<int>(i);
  }
  SendMessageW(presetCombo_, CB_SETCURSEL, current, 0);
  loading_ = false;
}

void SettingsWindow::Load(const std::wstring& file) {
  file_ = file;
  Preset loaded;
  std::wstring status = defaultStatus_;
  if (!file.empty()) {
    std::string text, error;
    if (!ReadFileBytes(PresetDir() + L"\\" + file, &text)) {
      status = L"Cannot read " + file + L"; you are editing the defaults.";
    } else if (!ParsePreset(text, &loaded, &error)) {
      status = L"This preset has an error (" + FromUtf8(error) + L"). You are editing the defaults; Save replaces "
               L"the file.";
      loaded = Preset{};
    }
  } else {
    status = L"There are no presets yet; Save as new creates one.";
  }
  saved_ = loaded;
  edit_ = loaded;
  dirty_ = false;
  FillHeader();
  ShowValues();
  SetStatus(status);
  UpdateTitle();
}

void SettingsWindow::ShowValues() {
  loading_ = true;
  SetWindowTextW(nameEdit_, FromUtf8(edit_.name).c_str());
  for (Field& f : fields_) {
    switch (f.kind) {
      case Kind::Slider: {
        int pos = static_cast<int>(std::lround((f.get(edit_) - f.min) / f.step));
        SendMessageW(f.control, TBM_SETPOS, TRUE, pos);
        UpdateValueText(f);
        break;
      }
      case Kind::Combo:
        SendMessageW(f.control, CB_SETCURSEL, static_cast<WPARAM>(f.get(edit_)), 0);
        break;
      case Kind::Check:
      case Kind::Color:
        InvalidateRect(f.control, nullptr, FALSE);
        break;
      case Kind::Text:
      case Kind::File:
        SetWindowTextW(f.control, FromUtf8(f.getText(edit_)).c_str());
        break;
    }
  }
  loading_ = false;
  UpdateEnabled();
}

void SettingsWindow::UpdateEnabled() {
  bool repaint = false;
  for (Field& f : fields_) {
    bool on = !f.enabled || f.enabled(edit_);
    // Labels and values stay enabled and are dimmed in WM_CTLCOLORSTATIC: disabled static text is drawn embossed.
    for (HWND h : {f.control, f.extra}) {
      if (h) EnableWindow(h, on);
    }
    if (f.on != on) {
      f.on = on;
      for (HWND h : {f.labelWnd, f.value}) {
        if (h) InvalidateRect(h, nullptr, TRUE);
      }
      repaint = repaint || f.page == page_;
    }
  }
  if (repaint) InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::UpdateValueText(Field& f) {
  wchar_t text[32];
  std::swprintf(text, std::size(text), L"%.*f", f.decimals, f.get(edit_));
  SetWindowTextW(f.value, text);
}

void SettingsWindow::UpdateTitle() {
  std::wstring title = L"Glyphwall - " + FromUtf8(edit_.name) + (dirty_ ? L" (unsaved)" : L"");
  SetWindowTextW(hwnd_, title.c_str());
  InvalidateRect(hwnd_, nullptr, FALSE);  // the Unsaved badge
}

void SettingsWindow::SetStatus(const std::wstring& text) {
  statusIsDefault_ = text == defaultStatus_;
  SetWindowTextW(status_, text.c_str());
}

void SettingsWindow::Changed() {
  bool wasDirty = dirty_;
  dirty_ = true;
  UpdateEnabled();
  if (!wasDirty) {
    UpdateTitle();
    SetStatus(L"Showing on the desktop now. Save keeps it; closing puts the saved look back.");
  }
  host_->SettingsPreview(file_, edit_);
}

void SettingsWindow::ReadTextFields() {
  edit_.name = ToUtf8(WindowText(nameEdit_));
  for (Field& f : fields_) {
    if (f.kind == Kind::Text || f.kind == Kind::File) f.setText(edit_, ToUtf8(WindowText(f.control)));
  }
  if (edit_.charset.empty()) edit_.charset = " #";  // as the parser does
  if (edit_.font.empty()) edit_.font = "Consolas";
}

void SettingsWindow::Refresh() {
  if (!hwnd_) return;
  std::vector<std::wstring> monitors = host_->SettingsMonitorLabels();
  monitor_ = std::clamp(monitor_, 0, std::max(0, static_cast<int>(monitors.size()) - 1));
  std::wstring file = host_->SettingsPresetFileFor(monitor_);
  if (!SameFile(file, file_)) {
    if (dirty_) host_->SettingsRevert(file_);  // the monitor moved on to another preset; drop the edits
    Load(file);
  } else if (!dirty_) {
    Load(file);  // picks up edits made in a text editor
  } else {
    FillHeader();
  }
}

// ------------------------------------------------------------------ actions

bool SettingsWindow::Save() {
  KillTimer(hwnd_, kTextTimer);
  ReadTextFields();
  if (file_.empty()) return SaveAsNew();
  if (!WriteFileBytes(PresetDir() + L"\\" + file_, SerializePreset(edit_))) {
    MessageBoxW(hwnd_, (L"Could not write " + file_ + L".").c_str(), L"Glyphwall", MB_ICONERROR);
    return false;
  }
  saved_ = edit_;
  dirty_ = false;
  host_->SettingsPreview(file_, edit_);  // in case the name field was the last change
  host_->SettingsSaved(file_);
  UpdateTitle();
  SetStatus(L"Saved " + file_ + L".");
  return true;
}

bool SettingsWindow::SaveAsNew() {
  KillTimer(hwnd_, kTextTimer);
  ReadTextFields();
  if (!file_.empty() && SameFile(StripExtension(file_), FromUtf8(edit_.name))) {
    edit_.name += " copy";  // a copy needs a name of its own
  }
  std::wstring file = NewPresetFile(FromUtf8(edit_.name));
  if (!WriteFileBytes(PresetDir() + L"\\" + file, SerializePreset(edit_))) {
    MessageBoxW(hwnd_, (L"Could not write " + file + L".").c_str(), L"Glyphwall", MB_ICONERROR);
    return false;
  }
  std::wstring old = file_;
  host_->SettingsSaved(file);
  if (!old.empty()) host_->SettingsRevert(old);  // other monitors on the old preset keep its saved look
  dirty_ = false;
  file_ = file;
  host_->SettingsChoosePreset(monitor_, file);  // calls Refresh, which loads the new file
  SetStatus(L"Saved as " + file + L".");
  return true;
}

bool SettingsWindow::ResolveUnsaved() {
  if (!dirty_) return true;
  std::wstring question = L"Save your changes to " + (file_.empty() ? std::wstring(L"a new preset") : file_) + L"?";
  int answer = MessageBoxW(hwnd_, question.c_str(), L"Glyphwall", MB_YESNOCANCEL | MB_ICONQUESTION);
  if (answer == IDCANCEL) return false;
  if (answer == IDYES) return Save();
  host_->SettingsRevert(file_);
  dirty_ = false;
  return true;
}

void SettingsWindow::PickColor(Field& f) {
  static COLORREF custom[16] = {};
  CHOOSECOLORW cc{sizeof(cc)};
  cc.hwndOwner = hwnd_;
  cc.rgbResult = ToColorRef(edit_.*(f.color));
  cc.lpCustColors = custom;
  cc.Flags = CC_FULLOPEN | CC_RGBINIT;
  if (!ChooseColorW(&cc)) return;
  Rgb& c = edit_.*(f.color);
  c.r = GetRValue(cc.rgbResult) / 255.0f;
  c.g = GetGValue(cc.rgbResult) / 255.0f;
  c.b = GetBValue(cc.rgbResult) / 255.0f;
  InvalidateRect(f.control, nullptr, TRUE);
  Changed();
}

void SettingsWindow::BrowseMedia(Field& f) {
  wchar_t path[MAX_PATH * 2] = {};
  std::wstring current = ResolvePath(PresetDir(), FromUtf8(f.getText(edit_)));
  if (!f.getText(edit_).empty()) wcsncpy_s(path, current.c_str(), _TRUNCATE);
  OPENFILENAMEW ofn{sizeof(ofn)};
  ofn.hwndOwner = hwnd_;
  ofn.lpstrFilter =
      L"Images, GIFs and videos\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.webp;*.mp4;*.m4v;*.mov;*.wmv;*.avi;"
      L"*.mkv;*.webm\0All files\0*.*\0";
  ofn.lpstrFile = path;
  ofn.nMaxFile = static_cast<DWORD>(std::size(path));
  ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  if (!GetOpenFileNameW(&ofn)) return;
  std::wstring chosen = path;
  loading_ = true;
  SetWindowTextW(f.control, chosen.c_str());
  loading_ = false;
  f.setText(edit_, ToUtf8(chosen));
  // Pick the matching source type for the file.
  std::wstring ext = chosen.substr(chosen.find_last_of(L'.') == std::wstring::npos ? chosen.size()
                                                                                  : chosen.find_last_of(L'.'));
  for (wchar_t& c : ext) c = static_cast<wchar_t>(towlower(c));
  bool video = ext == L".mp4" || ext == L".m4v" || ext == L".mov" || ext == L".wmv" || ext == L".avi" ||
               ext == L".mkv" || ext == L".webm";
  edit_.sourceType = video ? SourceType::Video : SourceType::Image;
  ShowValues();
  Changed();
}

void SettingsWindow::DrawColorButton(const DRAWITEMSTRUCT* draw) {
  const Field* field = nullptr;
  for (const Field& f : fields_) {
    if (f.control == draw->hwndItem) field = &f;
  }
  if (draw->hwndItem == glassToggle_) {
    DrawToggle(draw, g_glass, sidebarBrush_);
    return;
  }
  if (!field) {
    DrawButton(draw);
    return;
  }
  if (field->kind == Kind::Check) {
    DrawToggle(draw, field->get(edit_) > 0.5f, cardBrush_);
    return;
  }
  if (!field->color) return;
  const Rgb& c = edit_.*(field->color);
  RECT r = draw->rcItem;
  bool enabled = !(draw->itemState & ODS_DISABLED);
  bool hover = GetPropW(draw->hwndItem, kHoverProp) != nullptr;
  HDC dc = CreateCompatibleDC(draw->hDC);
  uint32_t* bits = nullptr;
  HBITMAP bitmap = CreateBuffer(r.right, r.bottom, &bits);
  HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
  FillRect(dc, &r, cardBrush_);
  {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    FillRounded(g, r, static_cast<float>(S(7)), hover && enabled ? Mix(kInput, RGB(255, 255, 255), 0.06f) : kInput,
                hover && enabled ? Mix(kInputEdge, RGB(255, 255, 255), 0.12f) : kInputEdge);
    RECT swatch{r.left + S(6), r.top + S(6), r.left + S(6) + (r.bottom - r.top) - S(12), r.bottom - S(6)};
    FillRounded(g, swatch, static_cast<float>(S(4)), enabled ? ToColorRef(c) : kCard, RGB(80, 86, 94),
                enabled ? 255 : 120);
    if ((draw->itemState & ODS_FOCUS) && !(draw->itemState & ODS_NOFOCUSRECT)) {
      Gdiplus::GraphicsPath path;
      RoundedPath(&path, r.left + 1.5f, r.top + 1.5f, static_cast<float>(r.right - r.left) - 3.0f,
                  static_cast<float>(r.bottom - r.top) - 3.0f, static_cast<float>(S(6)));
      Gdiplus::Pen pen(ToGdi(kAccent, 200), 1.5f);
      g.DrawPath(&pen, &path);
    }
  }
  std::wstring hex = FromUtf8(HexColor(c));
  for (wchar_t& ch : hex) ch = static_cast<wchar_t>(towupper(ch));
  RECT text{r.left + (r.bottom - r.top) + S(2), r.top, r.right - S(8), r.bottom};
  DrawTextIn(dc, monoFont_, enabled ? kText : kTextFaint, hex, text, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
  ClearAlpha(bits, r.right, r.bottom);
  BitBlt(draw->hDC, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(dc);
}

void SettingsWindow::OnSlider(HWND control) {
  for (Field& f : fields_) {
    if (f.control != control || f.kind != Kind::Slider) continue;
    int pos = static_cast<int>(SendMessageW(control, TBM_GETPOS, 0, 0));
    float value = std::min(f.max, f.min + pos * f.step);
    if (f.get(edit_) == value) return;
    f.set(edit_, value);
    if (edit_.idleFps > edit_.fps) {  // keep the idle rate at or below the full rate
      edit_.idleFps = edit_.fps;
      ShowValues();
    }
    UpdateValueText(f);
    Changed();
    return;
  }
}

void SettingsWindow::OnCommand(int id, int code, HWND control) {
  if (id == IDCANCEL) {
    SendMessageW(hwnd_, WM_CLOSE, 0, 0);
    return;
  }
  if (loading_) return;
  switch (id) {
    case kIdSave:
      Save();
      return;
    case kIdSaveAs:
      SaveAsNew();
      return;
    case kIdGlass:
      SetGlass(!g_glass);
      host_->SettingsSetGlass(g_glass);
      return;
    case kIdRevert:
      if (dirty_) host_->SettingsRevert(file_);
      Load(file_);
      return;
    case kIdName:
      if (code == EN_CHANGE) SetTimer(hwnd_, kTextTimer, 400, nullptr);
      return;
    case kIdMonitor:
      if (code == CBN_SELCHANGE) {
        int chosen = static_cast<int>(SendMessageW(monitorCombo_, CB_GETCURSEL, 0, 0));
        if (chosen == monitor_ || chosen < 0) return;
        if (!ResolveUnsaved()) {
          FillHeader();
          return;
        }
        monitor_ = chosen;
        Load(host_->SettingsPresetFileFor(monitor_));
      }
      return;
    case kIdPreset:
      if (code == CBN_SELCHANGE) {
        int chosen = static_cast<int>(SendMessageW(presetCombo_, CB_GETCURSEL, 0, 0));
        if (chosen < 0 || chosen >= static_cast<int>(files_.size()) || SameFile(files_[chosen], file_)) return;
        std::wstring file = files_[chosen];
        if (!ResolveUnsaved()) {
          FillHeader();
          return;
        }
        host_->SettingsChoosePreset(monitor_, file);  // calls Refresh, which loads it
        Load(file);
      }
      return;
    default:
      break;
  }

  if (id >= kIdExtraFirst && id < kIdExtraFirst + static_cast<int>(fields_.size())) {
    BrowseMedia(fields_[id - kIdExtraFirst]);
    return;
  }
  if (id < kIdFieldFirst || id >= kIdFieldFirst + static_cast<int>(fields_.size())) return;
  Field& f = fields_[id - kIdFieldFirst];
  switch (f.kind) {
    case Kind::Combo:
      if (code == CBN_SELCHANGE) {
        f.set(edit_, static_cast<float>(SendMessageW(control, CB_GETCURSEL, 0, 0)));
        // A media source with no file yet: ask for one.
        if (f.get && &f == &fields_[0] && edit_.sourceType != SourceType::Procedural && edit_.imagePath.empty()) {
          for (Field& other : fields_) {
            if (other.kind == Kind::File) BrowseMedia(other);
          }
          if (edit_.imagePath.empty()) {
            edit_.sourceType = SourceType::Procedural;
            ShowValues();
            return;
          }
        }
        ShowValues();
        Changed();
      }
      break;
    case Kind::Check:
      if (code == BN_CLICKED) {
        f.set(edit_, f.get(edit_) > 0.5f ? 0.0f : 1.0f);
        InvalidateRect(control, nullptr, FALSE);
        Changed();
      }
      break;
    case Kind::Text:
    case Kind::File:
      // Typing a font name letter by letter should not rebuild the glyphs on every key.
      if (code == EN_CHANGE) SetTimer(hwnd_, kTextTimer, 400, nullptr);
      break;
    case Kind::Color:
      if (code == BN_CLICKED) PickColor(f);
      break;
    default:
      break;
  }
}

// ------------------------------------------------------------------ window procedure

LRESULT CALLBACK SettingsWindow::Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* create = reinterpret_cast<CREATESTRUCTW*>(lp);
    auto* self = reinterpret_cast<SettingsWindow*>(create->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->Handle(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SettingsWindow::Handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_COMMAND:
      OnCommand(LOWORD(wp), HIWORD(wp), reinterpret_cast<HWND>(lp));
      // Edit frames are drawn by the window, so repaint them when focus moves.
      if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) InvalidateRect(hwnd_, nullptr, FALSE);
      if (HIWORD(wp) == CBN_DROPDOWN || HIWORD(wp) == CBN_CLOSEUP) InvalidateRect(reinterpret_cast<HWND>(lp), nullptr, FALSE);
      return 0;
    case WM_HSCROLL:
      if (lp) {
        // The drawn knob and focus ring are wider than the trackbar's own thumb rect, and the trackbar only
        // repaints that rect as the thumb moves. Repaint the whole control so the old knob is erased.
        InvalidateRect(reinterpret_cast<HWND>(lp), nullptr, TRUE);
        if (!loading_) OnSlider(reinterpret_cast<HWND>(lp));
      }
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd_, &ps);
      Paint(dc);
      EndPaint(hwnd_, &ps);
      return 0;
    }
    case WM_CTLCOLORSTATIC: {
      HDC dc = reinterpret_cast<HDC>(wp);
      HWND control = reinterpret_cast<HWND>(lp);
      RECT r;
      GetWindowRect(control, &r);
      MapWindowPoints(nullptr, hwnd_, reinterpret_cast<POINT*>(&r), 2);
      bool inSidebar = r.right <= S(kSidebarW);
      bool inFooter = r.top >= S(kFooterY);
      COLORREF color = inSidebar ? kTextDim : kText;
      for (const Field& f : fields_) {
        if (control == f.labelWnd) color = f.on ? kText : kTextFaint;
        if (control == f.value) color = f.on ? kAccent : kTextFaint;
        if (control == f.control) color = kText;  // trackbars ask for their background here too
      }
      if (control == status_) color = statusIsDefault_ && !dirty_ ? kTextFaint : kTextDim;
      SetTextColor(dc, color);
      SetBkMode(dc, TRANSPARENT);
      SetBkColor(dc, inSidebar ? kSidebar : (inFooter ? kContent : kCard));
      return reinterpret_cast<LRESULT>(inSidebar ? sidebarBrush_ : (inFooter ? contentBrush_ : cardBrush_));
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
      HDC dc = reinterpret_cast<HDC>(wp);
      SetTextColor(dc, kText);
      SetBkColor(dc, kInput);
      return reinterpret_cast<LRESULT>(inputBrush_);
    }
    case WM_MOUSEMOVE: {
      POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      int hover = NavHit(p);
      if (!trackingMouse_) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        trackingMouse_ = TrackMouseEvent(&tme) != FALSE;
      }
      if (hover != navHover_) {
        navHover_ = hover;
        RECT side{0, 0, S(kSidebarW), S(kClientH)};
        InvalidateRect(hwnd_, &side, FALSE);
      }
      SetCursor(LoadCursorW(nullptr, hover >= 0 ? IDC_HAND : IDC_ARROW));
      return 0;
    }
    case WM_MOUSELEAVE:
      trackingMouse_ = false;
      if (navHover_ >= 0) {
        navHover_ = -1;
        InvalidateRect(hwnd_, nullptr, FALSE);
      }
      return 0;
    case WM_SETCURSOR:
      if (LOWORD(lp) == HTCLIENT && reinterpret_cast<HWND>(wp) == hwnd_) {
        POINT p;
        GetCursorPos(&p);
        ScreenToClient(hwnd_, &p);
        SetCursor(LoadCursorW(nullptr, NavHit(p) >= 0 ? IDC_HAND : IDC_ARROW));
        return TRUE;
      }
      break;
    case WM_LBUTTONDOWN: {
      POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      int page = NavHit(p);
      if (page >= 0 && page != page_) ShowPage(page);
      return 0;
    }
    case WM_TIMER:
      if (wp == kTextTimer) {
        KillTimer(hwnd_, kTextTimer);
        ReadTextFields();
        Changed();
      }
      return 0;
    case WM_DRAWITEM:
      DrawColorButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
      return TRUE;
    case WM_DPICHANGED: {
      dpi_ = HIWORD(wp);
      auto* suggested = reinterpret_cast<const RECT*>(lp);
      SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                   suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
      Layout();
      return 0;
    }
    case WM_CLOSE:
      if (ResolveUnsaved()) DestroyWindow(hwnd_);
      return 0;
    case WM_DESTROY:
      KillTimer(hwnd_, kTextTimer);
      if (dirty_ && host_) host_->SettingsRevert(file_);
      dirty_ = false;
      for (HFONT* f : {&font_, &smallFont_, &titleFont_, &brandFont_, &monoFont_, &navFont_}) {
        if (*f) DeleteObject(*f);
        *f = nullptr;
      }
      for (HBRUSH* b : {&sidebarBrush_, &contentBrush_, &cardBrush_, &inputBrush_}) {
        if (*b) DeleteObject(*b);
        *b = nullptr;
      }
      fields_.clear();
      placed_.clear();
      navHover_ = -1;
      trackingMouse_ = false;
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      hwnd_ = nullptr;
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace glyphwall
