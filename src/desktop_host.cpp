#include "desktop_host.h"

#include <cwchar>

#include "log.h"

namespace glyphwall {

namespace {

// Undocumented message that makes Progman create the WorkerW wallpaper layer behind the icons.
// Used by every Windows live-wallpaper host; see docs/desktop-embedding.md.
constexpr UINT kSpawnWorkerW = 0x052C;

bool ClassIs(HWND hwnd, const wchar_t* name) {
  wchar_t cls[64] = {};
  GetClassNameW(hwnd, cls, 64);
  return wcscmp(cls, name) == 0;
}

// Classic layout: the top-level window that holds SHELLDLL_DefView is followed (in z-order) by the
// WorkerW that paints the wallpaper. That WorkerW is our parent.
HWND FindClassicWallpaperWorker() {
  HWND result = nullptr;
  EnumWindows(
      [](HWND top, LPARAM param) -> BOOL {
        if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) {
          HWND worker = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
          if (worker) {
            *reinterpret_cast<HWND*>(param) = worker;
            return FALSE;
          }
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&result));
  return result;
}

}  // namespace

RECT VirtualScreenRect() {
  RECT r;
  r.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
  r.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
  r.right = r.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
  r.bottom = r.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
  return r;
}

bool DesktopHost::Attach(HWND child) {
  parent_ = nullptr;
  iconView_ = nullptr;
  layout_ = DesktopLayout::None;

  HWND progman = FindWindowW(L"Progman", nullptr);
  if (!progman) {
    Log(L"Desktop: Progman not found (is Explorer running?)");
    return false;
  }

  DWORD_PTR ignored = 0;
  SendMessageTimeoutW(progman, kSpawnWorkerW, 0xD, 0x1, SMTO_NORMAL, 1000, &ignored);
  SendMessageTimeoutW(progman, kSpawnWorkerW, 0, 0, SMTO_NORMAL, 1000, &ignored);

  if (HWND iconView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr)) {
    // 24H2+: the icon view stays inside Progman and a WorkerW child paints the wallpaper under it.
    // We slot in between them.
    layout_ = DesktopLayout::Raised;
    parent_ = progman;
    iconView_ = iconView;
  } else if (HWND worker = FindClassicWallpaperWorker()) {
    layout_ = DesktopLayout::Classic;
    parent_ = worker;
  } else {
    Log(L"Desktop: no WorkerW wallpaper layer found");
    return false;
  }

  LONG_PTR style = GetWindowLongPtrW(child, GWL_STYLE);
  style &= ~static_cast<LONG_PTR>(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU);
  style |= WS_CHILD | WS_CLIPSIBLINGS;
  SetWindowLongPtrW(child, GWL_STYLE, style);
  LONG_PTR exStyle = GetWindowLongPtrW(child, GWL_EXSTYLE);
  SetWindowLongPtrW(child, GWL_EXSTYLE, exStyle | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT);

  if (!SetParent(child, parent_)) {
    LogHr(L"Desktop: SetParent", HRESULT_FROM_WIN32(GetLastError()));
    layout_ = DesktopLayout::None;
    parent_ = nullptr;
    return false;
  }
  // The wallpaper never takes clicks: the icon view above it must keep every click and drag.
  EnableWindow(child, FALSE);
  Reposition(child);
  Log(layout_ == DesktopLayout::Raised ? L"Desktop: attached (24H2 layout, inside Progman)"
                                       : L"Desktop: attached (classic WorkerW layout)");
  return true;
}

SIZE DesktopHost::Reposition(HWND child) const {
  RECT vs = VirtualScreenRect();
  SIZE size{vs.right - vs.left, vs.bottom - vs.top};
  if (!parent_) return size;
  // The parent's client origin is not always the virtual-screen origin, so map screen to parent.
  MapWindowPoints(nullptr, parent_, reinterpret_cast<POINT*>(&vs), 2);
  HWND insertAfter = layout_ == DesktopLayout::Raised ? iconView_ : HWND_TOP;
  SetWindowPos(child, insertAfter, vs.left, vs.top, size.cx, size.cy,
               SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
  return size;
}

void DesktopHost::Detach(HWND child) {
  if (!child || !IsWindow(child)) return;
  ShowWindow(child, SW_HIDE);
  SetParent(child, nullptr);
  parent_ = nullptr;
  iconView_ = nullptr;
  layout_ = DesktopLayout::None;
}

bool DesktopHost::IsAttached(HWND child) const {
  return parent_ && IsWindow(parent_) && child && IsWindow(child) && GetParent(child) == parent_;
}

bool IsDesktopAt(POINT screenPoint) {
  HWND hit = WindowFromPoint(screenPoint);
  if (!hit) return false;
  HWND root = GetAncestor(hit, GA_ROOT);
  if (!root) return false;
  return ClassIs(root, L"Progman") || ClassIs(root, L"WorkerW");
}

}  // namespace glyphwall
