#pragma once
#include <windows.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "desktop_host.h"
#include "glyph_atlas.h"
#include "image_source.h"
#include "power_monitor.h"
#include "preset.h"
#include "renderer.h"
#include "tray.h"
#include "video_source.h"

namespace glyphwall {

class App {
 public:
  bool Init(HINSTANCE instance);
  int Run();

 private:
  struct Ripple {
    float x, y;       // render-target px
    double start;     // seconds since launch
    float strength;
  };

  static LRESULT CALLBACK ControlProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  static LRESULT CALLBACK RenderProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  LRESULT HandleControl(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

  bool CreateControlWindow();
  bool CreateRenderWindow();
  bool AttachToDesktop();
  void DestroyRenderWindow();
  bool RecreateDevice();

  void SeedPresets();
  void RefreshPresetList();
  void ApplyPreset(int index);
  void ApplyCurrentPresetResources();
  void RebuildAtlas();
  void ReloadShaders();

  void Housekeeping(double now);
  void RenderFrame(double now);
  void AdvanceMedia(float dt);
  bool HasMotionSource() const { return video_ != nullptr || animation_.frames.size() > 1; }
  int CurrentFps(double now) const;
  void WaitUntil(double target);

  void OnRawInput(HRAWINPUT input);
  void OnTrayCommand(UINT cmd);
  void UpdateTooltip();
  void LoadState();
  void SaveState() const;
  std::wstring CurrentPresetPath() const;
  void Shutdown();

  double Now() const;

  HINSTANCE instance_ = nullptr;
  HWND control_ = nullptr;
  HWND render_ = nullptr;
  HANDLE timer_ = nullptr;
  UINT taskbarCreatedMsg_ = 0;

  DesktopHost host_;
  Renderer renderer_;
  Tray tray_;
  PowerMonitor power_;
  PowerState powerState_;

  Preset preset_;
  std::vector<std::wstring> presetFiles_;
  int presetIndex_ = -1;
  std::wstring pendingPresetName_;  // from state.json, applied after the list loads
  GlyphAtlas atlas_;
  bool imageLoaded_ = false;
  bool mediaStarted_ = false;              // Media Foundation is up
  Animation animation_;                    // animated GIF frames (empty for still images)
  int animationFrame_ = -1;
  std::unique_ptr<VideoPlayer> video_;
  VideoFrame videoFrame_;                  // last frame shown; its buffer is recycled
  double mediaTime_ = 0.0;                 // playback clock: advances only while frames are drawn
  float imageSize_[2] = {1, 1};
  float dpiScale_ = 1.0f;

  std::wstring shaderPath_;
  uint64_t shaderMtime_ = 0;
  uint64_t presetMtime_ = 0;
  bool shaderOk_ = false;

  std::deque<Ripple> ripples_;
  float mouseActive_ = 0.0f;
  POINT lastCursor_{};
  float mousePrev_[2] = {0, 0};  // render-target px, last frame
  bool haveMousePrev_ = false;
  double lifeClock_ = 0.0;       // generations owed to the Game of Life
  double lastMove_ = 0.0;
  double lastFrame_ = 0.0;
  double lastHousekeeping_ = -10.0;
  double lastAttachTry_ = -10.0;

  bool running_ = true;
  bool userPaused_ = false;
  bool mouseEnabled_ = true;
  bool needsAttach_ = true;
  std::wstring lastTooltip_;

  LARGE_INTEGER frequency_{};
  LARGE_INTEGER start_{};
};

}  // namespace glyphwall
