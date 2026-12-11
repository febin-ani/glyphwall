#pragma once
#include <windows.h>

namespace glyphwall {

struct PowerState {
  bool pause = false;          // stop rendering entirely
  bool onBattery = false;      // cap the frame rate
  const wchar_t* reason = L"";  // why we paused, for the tray tooltip
};

// Decides when the wallpaper should stop or slow down: fullscreen apps and games, presentation mode,
// battery saver, remote sessions. Session lock is reported separately through SetLocked().
class PowerMonitor {
 public:
  PowerState Poll() const;
  void SetLocked(bool locked) { locked_ = locked; }

 private:
  bool locked_ = false;
};

}  // namespace glyphwall
