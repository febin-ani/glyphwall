#pragma once
#include <windows.h>

namespace glyphwall {

// How Explorer arranged the desktop after we asked it for a wallpaper layer.
enum class DesktopLayout {
  None,
  Classic,  // Windows 10 / 11 before 24H2: icons move to a top-level WorkerW; we parent into the WorkerW behind it.
  Raised,   // Windows 11 24H2+: Progman keeps the icon view; we parent into Progman, just below the icon view.
};

class DesktopHost {
 public:
  // Puts `child` behind the desktop icons, covering the whole virtual screen. Safe to call again after
  // Explorer restarts. Returns false when no wallpaper layer could be found.
  bool Attach(HWND child);

  // Moves the window back to the top level (hidden) so Explorer can repaint its own wallpaper.
  void Detach(HWND child);

  // True while our parent still exists and `child` is still under it.
  bool IsAttached(HWND child) const;

  // Repositions `child` after a display change. Returns the client size in pixels.
  SIZE Reposition(HWND child) const;

  DesktopLayout Layout() const { return layout_; }

 private:
  HWND parent_ = nullptr;
  HWND iconView_ = nullptr;  // SHELLDLL_DefView, only tracked in the Raised layout
  DesktopLayout layout_ = DesktopLayout::None;
};

// Virtual-screen rectangle (all monitors) in screen coordinates.
RECT VirtualScreenRect();

// True when the window under `screenPoint` is the bare desktop (icons, Progman or WorkerW), not an app.
bool IsDesktopAt(POINT screenPoint);

}  // namespace glyphwall
