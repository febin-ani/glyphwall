#pragma once
#include <windows.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "app_state.h"
#include "desktop_host.h"
#include "glyph_atlas.h"
#include "image_source.h"
#include "power_monitor.h"
#include "preset.h"
#include "renderer.h"
#include "settings_window.h"
#include "tray.h"
#include "video_source.h"

namespace glyphwall {

class App : private SettingsHost {
 public:
  bool Init(HINSTANCE instance, bool openSettings = false);
  int Run();

 private:
  struct Ripple {
    float x, y;       // render-target px
    double start;     // seconds since launch
    float strength;
  };

  // One monitor's wallpaper: its own preset, glyph atlas (at its DPI), media and simulation clocks.
  struct Surface {
    std::wstring device;  // monitor device name, e.g. \\.\DISPLAY1 ("#n" appended for test splits)
    std::wstring label;   // for menus, e.g. "Monitor 2 (2560x1440)"
    RECT screen{};        // screen coordinates
    RECT target{};        // render-target pixels
    float dpiScale = 1.0f;

    std::wstring presetFile;  // file name in the presets folder; empty when there are no presets
    uint64_t presetMtime = 0;
    Preset preset;
    GlyphAtlas atlas;

    bool imageLoaded = false;
    float imageSize[2] = {1, 1};
    Animation animation;  // animated GIF frames (empty for still images)
    int animationFrame = -1;
    std::unique_ptr<VideoPlayer> video;
    VideoFrame videoFrame;   // last frame shown; its buffer is recycled
    double mediaTime = 0.0;  // playback clock: advances only while frames are drawn
    double lifeClock = 0.0;  // Game of Life generations owed

    bool HasMotionSource() const { return video != nullptr || animation.frames.size() > 1; }
  };

  static LRESULT CALLBACK ControlProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  static LRESULT CALLBACK RenderProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  LRESULT HandleControl(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

  bool CreateControlWindow();
  bool CreateRenderWindow();
  bool AttachToDesktop();
  void DestroyRenderWindow();
  bool RecreateDevice();

  // Surfaces and presets
  void BuildSurfaces();  // one per monitor; loads every surface's preset
  void SeedPresets();
  void RefreshPresetList();
  std::vector<std::string> PresetNamesUtf8() const;
  void ApplyPresetFile(int surface, const std::wstring& file);
  void LoadSurfaceResources(int surface);
  void RebuildAtlas(int surface);
  void ChoosePresetForAll(const std::wstring& file);
  void ChoosePresetForMonitor(int surface, const std::wstring& file);
  int SurfaceAt(POINT screenPoint) const;
  void ReloadShaders();

  void Housekeeping(double now);
  void RenderFrame(double now);
  void AdvanceMedia(Surface& s, int index, float dt);
  int CurrentFps(double now) const;
  void WaitUntil(double target);

  void OnRawInput(HRAWINPUT input);
  void OnTrayCommand(UINT cmd);
  void ShowTrayMenu();
  void UpdateTooltip();
  void LoadState();
  void SaveState() const;
  void Shutdown();

  double Now() const;

  // SettingsHost
  std::vector<std::wstring> SettingsPresetFiles() override;
  std::vector<std::wstring> SettingsPresetLabels() override;
  std::vector<std::wstring> SettingsMonitorLabels() override;
  std::wstring SettingsPresetFileFor(int monitor) override;
  void SettingsChoosePreset(int monitor, const std::wstring& file) override;
  void SettingsPreview(const std::wstring& file, const Preset& preset) override;
  void SettingsRevert(const std::wstring& file) override;
  void SettingsSaved(const std::wstring& file) override;
  bool SettingsGlass() override;
  void SettingsSetGlass(bool on) override;

  HINSTANCE instance_ = nullptr;
  HWND control_ = nullptr;
  HWND render_ = nullptr;
  HANDLE timer_ = nullptr;
  UINT taskbarCreatedMsg_ = 0;

  DesktopHost host_;
  Renderer renderer_;
  Tray tray_;
  SettingsWindow settings_;
  PowerMonitor power_;
  PowerState powerState_;

  AppState state_;
  std::vector<std::wstring> presetFiles_;
  std::vector<std::wstring> presetLabels_;  // what menus show for each file, from its "name"
  std::vector<Surface> surfaces_;
  bool mediaStarted_ = false;  // Media Foundation is up

  std::wstring shaderPath_;
  uint64_t shaderMtime_ = 0;
  bool shaderOk_ = false;

  std::deque<Ripple> ripples_;
  float mouseActive_ = 0.0f;
  POINT lastCursor_{};
  float mousePrev_[2] = {0, 0};  // render-target px, last frame
  bool haveMousePrev_ = false;
  double lastMove_ = 0.0;
  double lastFrame_ = 0.0;
  double lastHousekeeping_ = -10.0;
  double lastAttachTry_ = -10.0;

  bool running_ = true;
  bool userPaused_ = false;
  bool needsAttach_ = true;
  std::wstring lastTooltip_;

  LARGE_INTEGER frequency_{};
  LARGE_INTEGER start_{};
};

}  // namespace glyphwall
