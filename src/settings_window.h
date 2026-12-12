#pragma once
// The settings window, opened from the tray: edits one monitor's preset with every change shown live on the
// desktop. Nothing is written until Save; closing without saving puts the file's look back.
#include <windows.h>
#include <commctrl.h>

#include <functional>
#include <string>
#include <vector>

#include "preset.h"

namespace glyphwall {

// What the settings window needs from the app.
class SettingsHost {
 public:
  virtual ~SettingsHost() = default;
  virtual std::vector<std::wstring> SettingsPresetFiles() = 0;     // file names in the presets folder, re-read
  virtual std::vector<std::wstring> SettingsPresetLabels() = 0;    // display names, one per file above
  virtual std::vector<std::wstring> SettingsMonitorLabels() = 0;   // one per monitor
  virtual std::wstring SettingsPresetFileFor(int monitor) = 0;
  // Shows `file` on that monitor (on every monitor when there is only one).
  virtual void SettingsChoosePreset(int monitor, const std::wstring& file) = 0;
  // Shows unsaved edits on every monitor that uses `file`.
  virtual void SettingsPreview(const std::wstring& file, const Preset& preset) = 0;
  // Drops unsaved edits: every monitor that uses `file` shows the file again.
  virtual void SettingsRevert(const std::wstring& file) = 0;
  // `file` was written; the monitors using it already show its contents.
  virtual void SettingsSaved(const std::wstring& file) = 0;
  // The window's look: a frosted-glass backdrop or plain greys. Remembered between launches.
  virtual bool SettingsGlass() = 0;
  virtual void SettingsSetGlass(bool on) = 0;
};

class SettingsWindow {
 public:
  ~SettingsWindow();

  // Opens the window (or brings it forward) on the preset of `monitor`.
  void Open(HINSTANCE instance, SettingsHost* host, int monitor);
  bool IsOpen() const { return hwnd_ != nullptr; }
  // Keyboard navigation (Tab, arrows, Esc). Returns true when the message was handled.
  bool PreTranslate(MSG* msg);
  // Presets or monitors changed outside the window: follow them.
  void Refresh();
  // Closes at once, dropping unsaved edits (used when the app quits).
  void Destroy();

 private:
  enum class Kind { Slider, Combo, Check, Text, File, Color };
  enum class ButtonStyle { Primary, Secondary, Ghost };

  struct Field {
    Kind kind = Kind::Slider;
    int page = 0;
    const wchar_t* label = L"";
    // Slider: value = min + position * step, shown with `decimals` places.
    float min = 0, max = 1, step = 0.01f;
    int decimals = 2;
    std::vector<const wchar_t*> options;  // Combo
    std::function<float(const Preset&)> get;          // Slider, Combo (index), Check (0/1)
    std::function<void(Preset&, float)> set;
    std::function<std::string(const Preset&)> getText;  // Text, File
    std::function<void(Preset&, const std::string&)> setText;
    Rgb Preset::*color = nullptr;                      // Color
    std::function<bool(const Preset&)> enabled;        // greyed out when it has no effect

    HWND labelWnd = nullptr, control = nullptr, value = nullptr, extra = nullptr;
    bool on = true;  // last enabled state, for drawing
  };

  struct Placed {
    HWND hwnd;
    RECT logical;  // at 96 DPI, client coordinates
  };

  static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  LRESULT Handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

  void BuildFields();
  void CreateControls();
  HWND Add(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id,
           DWORD exStyle = 0);
  void Layout();
  void ShowPage(int page);
  int S(int logical) const { return MulDiv(logical, static_cast<int>(dpi_), 96); }

  // Drawing: the window paints its own background, sidebar, cards and navigation; controls are themed dark.
  void Paint(HDC dc);
  RECT NavRect(int page) const;  // client pixels
  int NavHit(POINT client) const;
  void DrawButton(const DRAWITEMSTRUCT* draw);
  void DrawToggle(const DRAWITEMSTRUCT* draw, bool checked, HBRUSH back);
  void SetGlass(bool on);       // applies the backdrop, palette and brushes, and repaints
  void PlaceGlassToggle(bool multi);
  void PaintSlider(HWND slider, HDC dc);
  static LRESULT CALLBACK SliderProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data);
  void SetButtonStyle(HWND button, ButtonStyle style);
  void ApplyTheme(HWND control);
  void StyleCombo(HWND combo, COLORREF background);
  static LRESULT CALLBACK ComboProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data);
  static LRESULT CALLBACK HoverProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data);

  void FillHeader();
  void Load(const std::wstring& file);
  void ShowValues();
  void UpdateEnabled();
  void UpdateValueText(Field& f);
  void UpdateTitle();
  void Changed();  // the user edited something: preview it
  void ReadTextFields();

  void OnCommand(int id, int code, HWND control);
  void OnSlider(HWND control);
  void PickColor(Field& f);
  void BrowseMedia(Field& f);
  void DrawColorButton(const DRAWITEMSTRUCT* draw);

  bool Save();
  bool SaveAsNew();
  bool ResolveUnsaved();  // asks about unsaved edits; false when the user cancels
  void SetStatus(const std::wstring& text);

  HINSTANCE instance_ = nullptr;
  SettingsHost* host_ = nullptr;
  HWND hwnd_ = nullptr;
  HWND monitorCombo_ = nullptr, monitorLabel_ = nullptr, presetCombo_ = nullptr, nameEdit_ = nullptr;
  HWND status_ = nullptr;
  HWND glassToggle_ = nullptr;
  HFONT font_ = nullptr, smallFont_ = nullptr, titleFont_ = nullptr, brandFont_ = nullptr, monoFont_ = nullptr,
        navFont_ = nullptr;
  HBRUSH sidebarBrush_ = nullptr, contentBrush_ = nullptr, cardBrush_ = nullptr, inputBrush_ = nullptr;
  HICON icon_ = nullptr;
  UINT dpi_ = 96;
  int page_ = 0;
  int navHover_ = -1;
  bool trackingMouse_ = false;
  bool statusIsDefault_ = true;

  std::vector<Field> fields_;
  std::vector<Placed> placed_;
  std::vector<std::wstring> files_;
  int monitor_ = 0;
  std::wstring file_;  // the preset being edited; empty when there are no preset files
  Preset saved_;       // as in the file
  Preset edit_;        // as shown
  bool dirty_ = false;
  bool loading_ = false;  // filling controls; ignore their change notifications
  std::wstring defaultStatus_;
};

}  // namespace glyphwall
