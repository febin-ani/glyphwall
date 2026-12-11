#include "settings_window.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "paths.h"

namespace glyphwall {

namespace {

constexpr wchar_t kClass[] = L"GlyphwallSettings";
constexpr int kClientW = 480;
constexpr int kClientH = 596;
constexpr int kPageTop = 148;
constexpr int kRow = 32;
constexpr UINT_PTR kTextTimer = 1;

enum : int {
  kIdMonitor = 100,
  kIdPreset,
  kIdName,
  kIdTabs,
  kIdSave = 110,
  kIdSaveAs,
  kIdRevert,
  kIdFieldFirst = 1000,  // + field index: the field's control
  kIdExtraFirst = 2000,  // + field index: its Browse button
};

const wchar_t* kPages[] = {L"Source", L"Effect", L"Colour", L"Levels", L"Post", L"Mouse && pace"};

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
  INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_TAB_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&icc);

  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = Proc;
    wc.hInstance = instance;
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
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
  RECT frame{0, 0, MulDiv(kClientW, static_cast<int>(dpi_), 96), MulDiv(kClientH, static_cast<int>(dpi_), 96)};
  AdjustWindowRectExForDpi(&frame, style, FALSE, WS_EX_APPWINDOW, dpi_);
  int w = frame.right - frame.left, h = frame.bottom - frame.top;
  int x = (mi.rcWork.left + mi.rcWork.right - w) / 2, y = (mi.rcWork.top + mi.rcWork.bottom - h) / 2;
  y = std::max(y, static_cast<int>(mi.rcWork.top));

  monitor_ = monitor;
  hwnd_ = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_CONTROLPARENT, kClass, L"Glyphwall settings", style, x, y, w, h,
                          nullptr, nullptr, instance, this);
  if (!hwnd_) return;
  dpi_ = GetDpiForWindow(hwnd_);
  BuildFields();
  CreateControls();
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
  return hwnd_ && (msg->hwnd == hwnd_ || IsChild(hwnd_, msg->hwnd)) && IsDialogMessageW(hwnd_, msg);
}

HWND SettingsWindow::Add(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id,
                         DWORD exStyle) {
  HWND hwnd = CreateWindowExW(exStyle, cls, text, WS_CHILD | style, 0, 0, 0, 0, hwnd_,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
  placed_.push_back({hwnd, RECT{x, y, x + w, y + h}});
  return hwnd;
}

void SettingsWindow::CreateControls() {
  placed_.clear();
  const DWORD visible = WS_VISIBLE;
  const DWORD tab = WS_TABSTOP | visible;
  Add(WC_STATICW, L"Monitor", visible | SS_CENTERIMAGE, 12, 12, 112, 24, -1);
  monitorCombo_ = Add(WC_COMBOBOXW, L"", tab | CBS_DROPDOWNLIST | WS_VSCROLL, 130, 12, 338, 300, kIdMonitor);
  Add(WC_STATICW, L"Preset", visible | SS_CENTERIMAGE, 12, 44, 112, 24, -1);
  presetCombo_ = Add(WC_COMBOBOXW, L"", tab | CBS_DROPDOWNLIST | WS_VSCROLL, 130, 44, 338, 400, kIdPreset);
  Add(WC_STATICW, L"Name", visible | SS_CENTERIMAGE, 12, 76, 112, 24, -1);
  nameEdit_ = Add(WC_EDITW, L"", tab | ES_AUTOHSCROLL, 130, 76, 338, 24, kIdName, WS_EX_CLIENTEDGE);
  tabs_ = Add(WC_TABCONTROLW, L"", tab | WS_CLIPSIBLINGS, 12, 112, 456, 28, kIdTabs);
  for (int i = 0; i < static_cast<int>(std::size(kPages)); ++i) {
    TCITEMW item{};
    item.mask = TCIF_TEXT;
    item.pszText = const_cast<wchar_t*>(kPages[i]);
    TabCtrl_InsertItem(tabs_, i, &item);
  }

  int rowOnPage[std::size(kPages)] = {};
  for (size_t i = 0; i < fields_.size(); ++i) {
    Field& f = fields_[i];
    int y = kPageTop + kRow * rowOnPage[f.page]++;
    int id = kIdFieldFirst + static_cast<int>(i);
    if (f.kind != Kind::Check) f.labelWnd = Add(WC_STATICW, f.label, SS_CENTERIMAGE, 16, y, 128, 26, -1);
    switch (f.kind) {
      case Kind::Slider: {
        f.control = Add(TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, 146, y, 252, 28, id);
        int steps = static_cast<int>(std::lround((f.max - f.min) / f.step));
        SendMessageW(f.control, TBM_SETRANGEMIN, FALSE, 0);
        SendMessageW(f.control, TBM_SETRANGEMAX, FALSE, steps);
        SendMessageW(f.control, TBM_SETPAGESIZE, 0, std::max(1, steps / 10));
        f.value = Add(WC_STATICW, L"", SS_CENTERIMAGE | SS_RIGHT, 400, y, 64, 26, -1);
        break;
      }
      case Kind::Combo:
        f.control = Add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 146, y + 1, 220, 300, id);
        for (const wchar_t* option : f.options) SendMessageW(f.control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(option));
        break;
      case Kind::Check:
        f.control = Add(WC_BUTTONW, f.label, WS_TABSTOP | BS_AUTOCHECKBOX, 146, y, 250, 26, id);
        break;
      case Kind::Text:
        f.control = Add(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, 146, y + 1, 318, 24, id, WS_EX_CLIENTEDGE);
        break;
      case Kind::File:
        f.control = Add(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, 146, y + 1, 230, 24, id, WS_EX_CLIENTEDGE);
        f.extra = Add(WC_BUTTONW, L"Browse...", WS_TABSTOP | BS_PUSHBUTTON, 382, y, 82, 26,
                      kIdExtraFirst + static_cast<int>(i));
        break;
      case Kind::Color:
        f.control = Add(WC_BUTTONW, L"", WS_TABSTOP | BS_OWNERDRAW, 146, y, 120, 26, id);
        break;
    }
  }

  status_ = Add(WC_STATICW, L"", visible | SS_LEFT, 12, 508, 456, 38, -1);
  Add(WC_BUTTONW, L"Save", tab | BS_PUSHBUTTON, 12, 556, 100, 30, kIdSave);
  Add(WC_BUTTONW, L"Save as new", tab | BS_PUSHBUTTON, 118, 556, 120, 30, kIdSaveAs);
  Add(WC_BUTTONW, L"Revert", tab | BS_PUSHBUTTON, 244, 556, 100, 30, kIdRevert);
  Add(WC_BUTTONW, L"Close", tab | BS_PUSHBUTTON, 368, 556, 100, 30, IDCANCEL);
  defaultStatus_ =
      L"Changes show on the desktop as you make them. Save writes them to the preset file (its comments are not "
      L"kept); closing without saving puts the saved look back.";
}

void SettingsWindow::Layout() {
  if (font_) DeleteObject(font_);
  NONCLIENTMETRICSW metrics{sizeof(metrics)};
  SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi_);
  font_ = CreateFontIndirectW(&metrics.lfMessageFont);
  for (const Placed& p : placed_) {
    const RECT& r = p.logical;
    MoveWindow(p.hwnd, MulDiv(r.left, static_cast<int>(dpi_), 96), MulDiv(r.top, static_cast<int>(dpi_), 96), MulDiv(r.right - r.left, static_cast<int>(dpi_), 96),
               MulDiv(r.bottom - r.top, static_cast<int>(dpi_), 96), FALSE);
    SendMessageW(p.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
  }
  InvalidateRect(hwnd_, nullptr, TRUE);
}

void SettingsWindow::ShowPage(int page) {
  page_ = page;
  TabCtrl_SetCurSel(tabs_, page);
  for (Field& f : fields_) {
    int show = f.page == page ? SW_SHOWNA : SW_HIDE;
    for (HWND h : {f.labelWnd, f.control, f.value, f.extra}) {
      if (h) ShowWindow(h, show);
    }
  }
}

// ------------------------------------------------------------------ data

void SettingsWindow::FillHeader() {
  loading_ = true;
  std::vector<std::wstring> monitors = host_->SettingsMonitorLabels();
  SendMessageW(monitorCombo_, CB_RESETCONTENT, 0, 0);
  for (const std::wstring& m : monitors) SendMessageW(monitorCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m.c_str()));
  monitor_ = std::clamp(monitor_, 0, std::max(0, static_cast<int>(monitors.size()) - 1));
  SendMessageW(monitorCombo_, CB_SETCURSEL, monitor_, 0);
  EnableWindow(monitorCombo_, monitors.size() > 1);

  files_ = host_->SettingsPresetFiles();
  SendMessageW(presetCombo_, CB_RESETCONTENT, 0, 0);
  for (const std::wstring& f : files_) {
    SendMessageW(presetCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(StripExtension(f).c_str()));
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
        SendMessageW(f.control, BM_SETCHECK, f.get(edit_) > 0.5f ? BST_CHECKED : BST_UNCHECKED, 0);
        break;
      case Kind::Text:
      case Kind::File:
        SetWindowTextW(f.control, FromUtf8(f.getText(edit_)).c_str());
        break;
      case Kind::Color:
        InvalidateRect(f.control, nullptr, TRUE);
        break;
    }
  }
  loading_ = false;
  UpdateEnabled();
}

void SettingsWindow::UpdateEnabled() {
  for (Field& f : fields_) {
    bool on = !f.enabled || f.enabled(edit_);
    for (HWND h : {f.labelWnd, f.control, f.value, f.extra}) {
      if (h) EnableWindow(h, on);
    }
  }
}

void SettingsWindow::UpdateValueText(Field& f) {
  wchar_t text[32];
  std::swprintf(text, std::size(text), L"%.*f", f.decimals, f.get(edit_));
  SetWindowTextW(f.value, text);
}

void SettingsWindow::UpdateTitle() {
  std::wstring title = L"Glyphwall settings - " + FromUtf8(edit_.name) + (dirty_ ? L" (unsaved)" : L"");
  SetWindowTextW(hwnd_, title.c_str());
}

void SettingsWindow::SetStatus(const std::wstring& text) { SetWindowTextW(status_, text.c_str()); }

void SettingsWindow::Changed() {
  dirty_ = true;
  UpdateEnabled();
  UpdateTitle();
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
  if (!field || !field->color) return;
  const Rgb& c = edit_.*(field->color);
  RECT r = draw->rcItem;
  bool enabled = !(draw->itemState & ODS_DISABLED);
  DrawEdge(draw->hDC, &r, (draw->itemState & ODS_SELECTED) ? EDGE_SUNKEN : EDGE_RAISED, BF_RECT | BF_ADJUST);
  HBRUSH brush = CreateSolidBrush(enabled ? ToColorRef(c) : GetSysColor(COLOR_BTNFACE));
  FillRect(draw->hDC, &r, brush);
  DeleteObject(brush);
  float luma = 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
  SetBkMode(draw->hDC, TRANSPARENT);
  SetTextColor(draw->hDC, luma > 0.5f ? RGB(0, 0, 0) : RGB(255, 255, 255));
  std::wstring hex = FromUtf8(HexColor(c));
  HGDIOBJ old = SelectObject(draw->hDC, font_);
  DrawTextW(draw->hDC, hex.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(draw->hDC, old);
  if (draw->itemState & ODS_FOCUS) {
    InflateRect(&r, -2, -2);
    DrawFocusRect(draw->hDC, &r);
  }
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
        f.set(edit_, SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1.0f : 0.0f);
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
      return 0;
    case WM_HSCROLL:
      if (!loading_ && lp) OnSlider(reinterpret_cast<HWND>(lp));
      return 0;
    case WM_NOTIFY: {
      auto* header = reinterpret_cast<NMHDR*>(lp);
      if (header->hwndFrom == tabs_ && header->code == TCN_SELCHANGE) ShowPage(TabCtrl_GetCurSel(tabs_));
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
      if (font_) DeleteObject(font_);
      font_ = nullptr;
      fields_.clear();
      placed_.clear();
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      hwnd_ = nullptr;
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace glyphwall
