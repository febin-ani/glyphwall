#include "app.h"

#include <mfapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <set>

#include "animation.h"
#include "image_source.h"
#include "log.h"
#include "paths.h"

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace glyphwall {

namespace {

constexpr wchar_t kRenderClass[] = L"Glyphwall.Render";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"Glyphwall";
constexpr int kHotkeyPause = 1;
constexpr double kTimeWrap = 4096.0;   // keeps shader time precise; ripples older than a wrap are dropped
constexpr double kIdleAfter = 30.0;    // seconds without cursor movement before dropping to idleFps
constexpr float kRippleLife = 2.5f;    // seconds
constexpr uint32_t kMaxImageSide = 4096;
constexpr uint32_t kMaxVideoSide = 1920;          // decoded video is scaled to fit; ASCII never needs more
constexpr size_t kMaxAnimationBytes = 384u << 20;  // all GIF frames together
constexpr double kLifeRate = 10.0;     // Game of Life generations per second at speed 1

float WrapTime(double t) { return static_cast<float>(std::fmod(t, kTimeWrap)); }

bool IsStartupEnabled() {
  return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) ==
         ERROR_SUCCESS;
}

void SetStartupEnabled(bool enable) {
  HKEY key;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
  if (enable) {
    wchar_t exe[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    std::wstring value = L"\"" + std::wstring(exe, len) + L"\"";
    RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                   static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
  } else {
    RegDeleteValueW(key, kRunValue);
  }
  RegCloseKey(key);
}

// Explorer keeps showing our last frame after we leave; setting the wallpaper again repaints it.
void RestoreWallpaper() {
  wchar_t path[MAX_PATH] = {};
  if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, path, 0)) {
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, path, SPIF_SENDCHANGE);
  }
}

struct MonitorInfo {
  std::wstring device;
  RECT rect{};
  UINT dpi = 96;
  bool primary = false;
};

BOOL CALLBACK CollectMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
  MONITORINFOEXW mi{};
  mi.cbSize = sizeof(mi);
  if (!GetMonitorInfoW(monitor, &mi)) return TRUE;
  MonitorInfo info;
  info.device = mi.szDevice;
  info.rect = mi.rcMonitor;
  info.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
  UINT dx = 96, dy = 96;
  if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dx, &dy))) info.dpi = dx;
  reinterpret_cast<std::vector<MonitorInfo>*>(data)->push_back(info);
  return TRUE;
}

// Monitors, primary first, then left to right. GLYPHWALL_SPLIT_MONITORS=2..4 splits each monitor into that many
// side-by-side surfaces, which lets the per-monitor code be tested on a single screen.
std::vector<MonitorInfo> EnumerateMonitors() {
  std::vector<MonitorInfo> monitors;
  EnumDisplayMonitors(nullptr, nullptr, CollectMonitor, reinterpret_cast<LPARAM>(&monitors));
  std::stable_sort(monitors.begin(), monitors.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
    if (a.primary != b.primary) return a.primary;
    return a.rect.left != b.rect.left ? a.rect.left < b.rect.left : a.rect.top < b.rect.top;
  });
  wchar_t value[8] = {};
  int split = GetEnvironmentVariableW(L"GLYPHWALL_SPLIT_MONITORS", value, 8) ? _wtoi(value) : 1;
  if (split < 2 || split > 4) return monitors;
  std::vector<MonitorInfo> parts;
  for (const MonitorInfo& m : monitors) {
    LONG width = m.rect.right - m.rect.left;
    for (int i = 0; i < split; ++i) {
      MonitorInfo part = m;
      part.device += L"#" + std::to_wstring(i + 1);
      part.rect.left = m.rect.left + width * i / split;
      part.rect.right = m.rect.left + width * (i + 1) / split;
      part.primary = m.primary && i == 0;
      parts.push_back(part);
    }
  }
  return parts;
}

constexpr wchar_t kEdgeGlyphs[] = L"-|/\\";
constexpr int kEdgeGlyphCount = 4;

std::wstring StripExtension(const std::wstring& file) {
  return file.size() > 6 ? file.substr(0, file.size() - 6) : file;  // ".glyph"
}

// What menus show for each preset file: the preset's own name, so the bundled "12-neon-gradient.glyph" reads as
// "Neon gradient". When two presets share a name, the ones whose file is named differently get the file in
// brackets, so every entry stays distinct.
std::vector<std::wstring> PresetLabels(const std::wstring& dir, const std::vector<std::wstring>& files) {
  std::vector<std::wstring> labels;
  for (const std::wstring& f : files) {
    std::wstring label = StripExtension(f);
    std::string text, error;
    Preset preset;
    if (ReadFileBytes(dir + L"\\" + f, &text) && ParsePreset(text, &preset, &error) && !preset.name.empty()) {
      label = FromUtf8(preset.name);
    }
    labels.push_back(label);
  }
  for (size_t i = 0; i < labels.size(); ++i) {
    bool shared = false;
    for (size_t j = 0; j < labels.size(); ++j) shared |= j != i && _wcsicmp(labels[i].c_str(), labels[j].c_str()) == 0;
    std::wstring stem = StripExtension(files[i]);
    if (shared && _wcsicmp(stem.c_str(), labels[i].c_str()) != 0) labels[i] += L" (" + stem + L")";
  }
  return labels;
}

void OpenWithNotepad(const std::wstring& path) {
  ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

}  // namespace

// ------------------------------------------------------------------ setup

bool App::Init(HINSTANCE instance, bool openSettings) {
  instance_ = instance;
  QueryPerformanceFrequency(&frequency_);
  QueryPerformanceCounter(&start_);
  Log(L"Glyphwall " GLYPHWALL_VERSION L" starting");

  timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  if (!timer_) timer_ = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
  if (!timer_) return false;

  if (!CreateControlWindow()) return false;
  taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");

  RAWINPUTDEVICE mouse{0x01, 0x02, RIDEV_INPUTSINK, control_};
  if (!RegisterRawInputDevices(&mouse, 1, sizeof(mouse))) Log(L"Raw input registration failed; no click ripples");
  if (!RegisterHotKey(control_, kHotkeyPause, MOD_WIN | MOD_ALT | MOD_NOREPEAT, 'W')) {
    Log(L"Win+Alt+W is taken by another app; use the tray menu to pause");
  }
  WTSRegisterSessionNotification(control_, NOTIFY_FOR_THIS_SESSION);
  tray_.Add(control_);

  if (!renderer_.Init()) {
    MessageBoxW(nullptr, L"Glyphwall needs a Direct3D 11 capable GPU.", L"Glyphwall", MB_ICONERROR);
    return false;
  }
  mediaStarted_ = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
  if (!mediaStarted_) Log(L"Media Foundation is unavailable; video presets will fall back to procedural scenes");
  shaderPath_ = ExeDir() + L"\\shaders\\glyphwall.hlsl";
  ReloadShaders();

  SeedPresets();
  LoadState();
  RefreshPresetList();
  AttachToDesktop();  // builds the surfaces and loads their presets
  if (openSettings) PostMessageW(control_, kOpenSettingsMessage, 0, 0);
  return true;
}

bool App::CreateControlWindow() {
  WNDCLASSEXW wc{sizeof(wc)};
  wc.lpfnWndProc = ControlProc;
  wc.hInstance = instance_;
  wc.lpszClassName = kControlClass;
  RegisterClassExW(&wc);

  WNDCLASSEXW rc{sizeof(rc)};
  rc.lpfnWndProc = RenderProc;
  rc.hInstance = instance_;
  rc.lpszClassName = kRenderClass;
  rc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  RegisterClassExW(&rc);

  // A hidden top-level window (not message-only) so it receives broadcasts such as TaskbarCreated.
  control_ = CreateWindowExW(WS_EX_TOOLWINDOW, kControlClass, L"Glyphwall", WS_POPUP, 0, 0, 0, 0, nullptr,
                             nullptr, instance_, this);
  return control_ != nullptr;
}

bool App::CreateRenderWindow() {
  RECT vs = VirtualScreenRect();
  render_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kRenderClass, L"Glyphwall wallpaper",
                            WS_POPUP, vs.left, vs.top, vs.right - vs.left, vs.bottom - vs.top, nullptr,
                            nullptr, instance_, this);
  return render_ != nullptr;
}

void App::DestroyRenderWindow() {
  renderer_.DestroyTarget();
  if (render_ && IsWindow(render_)) {
    host_.Detach(render_);
    DestroyWindow(render_);
  }
  render_ = nullptr;
}

bool App::AttachToDesktop() {
  lastAttachTry_ = Now();
  DestroyRenderWindow();
  if (!CreateRenderWindow()) return false;
  if (!host_.Attach(render_)) {
    DestroyRenderWindow();
    return false;
  }
  RECT client{};
  GetClientRect(render_, &client);
  if (!renderer_.CreateTarget(render_, client.right - client.left, client.bottom - client.top)) {
    DestroyRenderWindow();
    return false;
  }
  needsAttach_ = false;
  BuildSurfaces();
  return true;
}

bool App::RecreateDevice() {
  Log(L"Recreating the Direct3D device");
  DestroyRenderWindow();
  surfaces_.clear();
  if (!renderer_.Init()) return false;
  ReloadShaders();
  needsAttach_ = true;  // re-attaching rebuilds the surfaces on the new device
  lastAttachTry_ = -10.0;
  return true;
}

// ------------------------------------------------------------------ surfaces and presets

void App::BuildSurfaces() {
  std::vector<MonitorInfo> monitors = EnumerateMonitors();
  surfaces_.clear();
  surfaces_.resize(monitors.size());
  renderer_.SetSurfaceCount(static_cast<int>(monitors.size()));
  for (size_t i = 0; i < monitors.size(); ++i) {
    Surface& s = surfaces_[i];
    const MonitorInfo& m = monitors[i];
    s.device = m.device;
    s.screen = m.rect;
    s.target = m.rect;
    if (render_) MapWindowPoints(nullptr, render_, reinterpret_cast<POINT*>(&s.target), 2);
    s.target.left = std::max<LONG>(0, s.target.left);
    s.target.top = std::max<LONG>(0, s.target.top);
    s.target.right = std::min<LONG>(static_cast<LONG>(renderer_.Width()), s.target.right);
    s.target.bottom = std::min<LONG>(static_cast<LONG>(renderer_.Height()), s.target.bottom);
    s.dpiScale = static_cast<float>(m.dpi) / 96.0f;
    s.label = L"Monitor " + std::to_wstring(i + 1) + L" (" + std::to_wstring(m.rect.right - m.rect.left) +
              L"x" + std::to_wstring(m.rect.bottom - m.rect.top) + L")";
    std::string file = PresetForMonitor(state_, ToUtf8(s.device), PresetNamesUtf8());
    ApplyPresetFile(static_cast<int>(i), FromUtf8(file));
  }
  std::wstring summary = L"Surfaces: " + std::to_wstring(surfaces_.size());
  for (const Surface& s : surfaces_) summary += L"; " + s.device + L" " + FromUtf8(s.preset.name);
  Log(summary);
  UpdateTooltip();
  settings_.Refresh();
}

void App::SeedPresets() {
  std::wstring userDir = PresetDir();
  std::wstring bundled = ExeDir() + L"\\presets";
  // Copy bundled presets the user does not have yet; never overwrite their edits.
  for (const std::wstring& name : ListFiles(bundled, L"*.glyph")) {
    std::wstring target = userDir + L"\\" + name;
    if (!FileExists(target)) CopyFileW((bundled + L"\\" + name).c_str(), target.c_str(), TRUE);
  }
}

void App::RefreshPresetList() {
  presetFiles_ = ListFiles(PresetDir(), L"*.glyph");
  presetLabels_ = PresetLabels(PresetDir(), presetFiles_);
}

std::vector<std::string> App::PresetNamesUtf8() const {
  std::vector<std::string> names;
  for (const std::wstring& f : presetFiles_) names.push_back(ToUtf8(f));
  return names;
}

void App::ApplyPresetFile(int index, const std::wstring& file) {
  Surface& s = surfaces_[index];
  Preset loaded;  // defaults when there is no preset file at all
  if (!file.empty()) {
    std::wstring path = PresetDir() + L"\\" + file;
    std::string text, error;
    if (!ReadFileBytes(path, &text)) {
      Log(L"Cannot read preset " + path);
    } else if (!ParsePreset(text, &loaded, &error)) {
      Log(L"Preset " + file + L" has an error, " + FromUtf8(error) + L"; keeping the last look");
      s.presetMtime = LastWriteTime(path);
      if (s.presetFile == file && s.atlas.count > 0) return;
      loaded = Preset{};  // nothing to keep yet: show the defaults
    }
    s.presetMtime = LastWriteTime(path);
  }
  s.presetFile = file;
  s.preset = loaded;
  LoadSurfaceResources(index);
}

void App::LoadSurfaceResources(int index) {
  Surface& s = surfaces_[index];
  renderer_.ResetSimulations(index);
  renderer_.ClearImage(index);
  s.lifeClock = 0.0;
  s.imageLoaded = false;
  s.video.reset();
  s.videoFrame = VideoFrame{};
  s.animation = Animation{};
  s.animationFrame = -1;
  s.mediaTime = 0.0;
  RebuildAtlas(index);

  std::wstring mediaPath = ResolvePath(PresetDir(), FromUtf8(s.preset.imagePath));
  std::wstring error;
  if (s.preset.sourceType == SourceType::Image) {
    Animation loaded;
    if (LoadAnimation(mediaPath, kMaxImageSide, kMaxAnimationBytes, &loaded, &error) &&
        renderer_.SetImage(index, loaded.frames[0])) {
      s.imageLoaded = true;
      s.animationFrame = 0;
      s.imageSize[0] = static_cast<float>(loaded.frames[0].width);
      s.imageSize[1] = static_cast<float>(loaded.frames[0].height);
      if (loaded.frames.size() > 1) {
        Log(L"Animated image: " + std::to_wstring(loaded.frames.size()) + L" frames");
        s.animation = std::move(loaded);
      }
    } else {
      Log(L"Image source " + mediaPath + L": " + error + L"; using the procedural scene");
    }
  } else if (s.preset.sourceType == SourceType::Video) {
    auto player = std::make_unique<VideoPlayer>();
    if (!mediaStarted_) {
      Log(L"Video source " + mediaPath + L": Media Foundation is unavailable; using the procedural scene");
    } else if (player->Open(mediaPath, kMaxVideoSide, &error)) {
      s.video = std::move(player);  // frames arrive in AdvanceMedia; the scene shows until the first one
    } else {
      Log(L"Video source " + mediaPath + L": " + error + L"; using the procedural scene");
    }
  }
}

void App::RebuildAtlas(int index) {
  Surface& s = surfaces_[index];
  int pixelHeight = static_cast<int>(std::lround(s.preset.cellSize * s.dpiScale));
  GlyphAtlas atlas;
  // The outline glyphs for edge detection go after the charset: '-', '|', '/', '\'.
  if (BakeGlyphAtlas(FromUtf8(s.preset.font), pixelHeight, FromUtf8(s.preset.charset) + kEdgeGlyphs, &atlas) &&
      renderer_.SetGlyphAtlas(index, atlas)) {
    s.atlas = std::move(atlas);
  } else {
    Log(L"Glyph atlas could not be built");
  }
}

void App::ChoosePresetForAll(const std::wstring& file) {
  state_.preset = ToUtf8(file);
  state_.monitors.clear();
  for (size_t i = 0; i < surfaces_.size(); ++i) ApplyPresetFile(static_cast<int>(i), file);
  SaveState();
  UpdateTooltip();
  Log(L"Preset for all monitors: " + file);
  settings_.Refresh();
}

void App::ChoosePresetForMonitor(int index, const std::wstring& file) {
  if (index < 0 || index >= static_cast<int>(surfaces_.size())) return;
  state_.monitors[ToUtf8(surfaces_[index].device)] = ToUtf8(file);
  ApplyPresetFile(index, file);
  SaveState();
  UpdateTooltip();
  Log(L"Preset for " + surfaces_[index].device + L": " + file);
  settings_.Refresh();
}

// ------------------------------------------------------------------ settings window

std::vector<std::wstring> App::SettingsPresetFiles() {
  RefreshPresetList();
  return presetFiles_;
}

std::vector<std::wstring> App::SettingsPresetLabels() { return presetLabels_; }

std::vector<std::wstring> App::SettingsMonitorLabels() {
  std::vector<std::wstring> labels;
  for (const Surface& s : surfaces_) labels.push_back(s.label);
  return labels;
}

std::wstring App::SettingsPresetFileFor(int monitor) {
  if (monitor < 0 || monitor >= static_cast<int>(surfaces_.size())) return std::wstring();
  return surfaces_[monitor].presetFile;
}

void App::SettingsChoosePreset(int monitor, const std::wstring& file) {
  if (surfaces_.size() <= 1) ChoosePresetForAll(file);
  else ChoosePresetForMonitor(monitor, file);
}

void App::SettingsPreview(const std::wstring& file, const Preset& preset) {
  for (size_t i = 0; i < surfaces_.size(); ++i) {
    Surface& s = surfaces_[i];
    if (_wcsicmp(s.presetFile.c_str(), file.c_str()) != 0) continue;
    Preset old = s.preset;
    s.preset = preset;
    // Only redo the costly parts that changed: media, the glyph atlas, the simulations.
    int index = static_cast<int>(i);
    if (old.sourceType != preset.sourceType || old.imagePath != preset.imagePath) {
      LoadSurfaceResources(index);
      continue;
    }
    if (old.font != preset.font || old.charset != preset.charset || old.cellSize != preset.cellSize) {
      RebuildAtlas(index);
    }
    if (old.scene != preset.scene || old.effect != preset.effect) renderer_.ResetSimulations(index);
  }
  UpdateTooltip();
}

void App::SettingsRevert(const std::wstring& file) {
  for (size_t i = 0; i < surfaces_.size(); ++i) {
    if (_wcsicmp(surfaces_[i].presetFile.c_str(), file.c_str()) == 0) {
      ApplyPresetFile(static_cast<int>(i), surfaces_[i].presetFile);
    }
  }
  UpdateTooltip();
}

void App::SettingsSaved(const std::wstring& file) {
  RefreshPresetList();
  // The surfaces already show what was written; don't let hot reload load it again.
  for (Surface& s : surfaces_) {
    if (_wcsicmp(s.presetFile.c_str(), file.c_str()) == 0) s.presetMtime = LastWriteTime(PresetDir() + L"\\" + file);
  }
  Log(L"Saved preset " + file);
}

int App::SurfaceAt(POINT p) const {
  for (size_t i = 0; i < surfaces_.size(); ++i) {
    if (PtInRect(&surfaces_[i].screen, p)) return static_cast<int>(i);
  }
  return surfaces_.empty() ? -1 : 0;
}

void App::ReloadShaders() {
  shaderMtime_ = LastWriteTime(shaderPath_);
  std::wstring errors;
  if (renderer_.LoadShaders(shaderPath_, &errors)) {
    shaderOk_ = true;
    Log(L"Shaders compiled");
  } else {
    shaderOk_ = renderer_.HasShaders();
    Log(L"Shader compile failed" + std::wstring(shaderOk_ ? L" (keeping the previous version)" : L"") +
        L":\r\n" + errors);
  }
  UpdateTooltip();
}

void App::LoadState() {
  std::string text;
  if (ReadFileBytes(DataDir() + L"\\state.json", &text)) state_ = ParseAppState(text);
}

void App::SaveState() const { WriteFileBytes(DataDir() + L"\\state.json", SerializeAppState(state_)); }

bool App::SettingsGlass() { return state_.glass; }

void App::SettingsSetGlass(bool on) {
  state_.glass = on;
  SaveState();
}

// ------------------------------------------------------------------ loop

double App::Now() const {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  return static_cast<double>(now.QuadPart - start_.QuadPart) / static_cast<double>(frequency_.QuadPart);
}

int App::CurrentFps(double now) const {
  // The busiest surface sets the pace.
  int fps = 1, idleFps = 1;
  bool motion = false;
  for (const Surface& s : surfaces_) {
    fps = std::max(fps, s.preset.fps);
    idleFps = std::max(idleFps, s.preset.idleFps);
    motion = motion || s.HasMotionSource();
  }
  if (surfaces_.empty()) fps = 10;
  if (powerState_.onBattery) fps = std::min(fps, 30);
  // Videos and GIFs keep their own frame rate; only scenes slow down when the desktop is idle.
  bool idle = now - lastMove_ > kIdleAfter && ripples_.empty() && !motion;
  if (idle) fps = std::min(fps, idleFps);
  return std::max(1, fps);
}

void App::WaitUntil(double target) {
  double wait = target - Now();
  if (wait <= 0.0) return;
  LARGE_INTEGER due;
  due.QuadPart = -static_cast<LONGLONG>(wait * 1e7);  // relative, 100 ns units
  SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE);
  MsgWaitForMultipleObjectsEx(1, &timer_, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

int App::Run() {
  double nextFrame = Now();
  MSG msg;
  while (running_) {
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) {
        running_ = false;
        break;
      }
      if (settings_.PreTranslate(&msg)) continue;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (!running_) break;

    double now = Now();
    if (now - lastHousekeeping_ >= 1.0) Housekeeping(now);

    bool paused = userPaused_ || powerState_.pause || !render_ || !renderer_.HasTarget() || !shaderOk_;
    if (paused) {
      WaitUntil(now + 0.25);
      nextFrame = Now();
      continue;
    }
    if (now >= nextFrame) {
      RenderFrame(now);
      double interval = 1.0 / CurrentFps(now);
      nextFrame += interval;
      if (nextFrame < now) nextFrame = now + interval;  // fell behind; do not try to catch up
    }
    WaitUntil(nextFrame);
  }
  Shutdown();
  return 0;
}

void App::Housekeeping(double now) {
  lastHousekeeping_ = now;

  PowerState previous = powerState_;
  powerState_ = power_.Poll();
  if (previous.pause != powerState_.pause) {
    Log(powerState_.pause ? std::wstring(L"Auto-paused: ") + powerState_.reason : L"Auto-resumed");
  }

  if (needsAttach_ || !host_.IsAttached(render_)) {
    needsAttach_ = true;
    if (now - lastAttachTry_ >= 2.0) AttachToDesktop();
  }

  // Hot reload: edit a preset or the shader in any editor and see it on the desktop on save.
  for (size_t i = 0; i < surfaces_.size(); ++i) {
    const Surface& s = surfaces_[i];
    if (s.presetFile.empty()) continue;
    if (LastWriteTime(PresetDir() + L"\\" + s.presetFile) != s.presetMtime) {
      ApplyPresetFile(static_cast<int>(i), s.presetFile);
      settings_.Refresh();
    }
  }
  if (LastWriteTime(shaderPath_) != shaderMtime_) ReloadShaders();

  std::wstring videoError;
  for (Surface& s : surfaces_) {
    if (s.video && s.video->Failed(&videoError)) Log(L"Video playback stopped: " + videoError);
  }

  UpdateTooltip();
}

void App::AdvanceMedia(Surface& s, int index, float dt) {
  s.mediaTime += static_cast<double>(dt) * s.preset.speed;
  if (s.animation.frames.size() > 1) {
    int frame = FrameAtTime(s.animation.delays, s.mediaTime);
    if (frame != s.animationFrame && renderer_.SetImage(index, s.animation.frames[frame])) {
      s.animationFrame = frame;
    }
  }
  if (s.video && s.video->Acquire(s.mediaTime, &s.videoFrame) &&
      renderer_.SetImage(index, s.videoFrame.bgra.data(), s.videoFrame.width, s.videoFrame.height)) {
    s.imageLoaded = true;
    s.imageSize[0] = static_cast<float>(s.videoFrame.width);
    s.imageSize[1] = static_cast<float>(s.videoFrame.height);
  }
}

void App::RenderFrame(double now) {
  float dt = static_cast<float>(std::min(0.1, now - lastFrame_));
  lastFrame_ = now;

  // Cursor: tracked globally, but it only shapes the wallpaper while it is over bare desktop.
  POINT cursor{};
  GetCursorPos(&cursor);
  if (cursor.x != lastCursor_.x || cursor.y != lastCursor_.y) lastMove_ = now;
  lastCursor_ = cursor;
  bool overDesktop = state_.mouse && IsDesktopAt(cursor);
  float target = overDesktop ? 1.0f : 0.0f;
  mouseActive_ += (target - mouseActive_) * std::min(1.0f, dt * 6.0f);
  POINT local = cursor;
  MapWindowPoints(nullptr, render_, &local, 1);
  float mx = static_cast<float>(local.x), my = static_cast<float>(local.y);
  if (!haveMousePrev_) {
    mousePrev_[0] = mx;
    mousePrev_[1] = my;
    haveMousePrev_ = true;
  }

  while (!ripples_.empty() && now - ripples_.front().start > kRippleLife) ripples_.pop_front();

  std::vector<SurfaceFrame> frames;
  frames.reserve(surfaces_.size());
  for (size_t index = 0; index < surfaces_.size(); ++index) {
    Surface& s = surfaces_[index];
    AdvanceMedia(s, static_cast<int>(index), dt);
    const Preset& p = s.preset;
    float ox = static_cast<float>(s.target.left), oy = static_cast<float>(s.target.top);
    float w = static_cast<float>(s.target.right - s.target.left);
    float h = static_cast<float>(s.target.bottom - s.target.top);

    SurfaceFrame frame;
    frame.surface = static_cast<int>(index);
    frame.rect = s.target;
    FrameConstants& c = frame.constants;
    c.time = WrapTime(now);
    c.cellW = static_cast<float>(s.atlas.cellW);
    c.cellH = static_cast<float>(s.atlas.cellH);
    int charsetGlyphs = std::max(1, s.atlas.count - kEdgeGlyphCount);
    c.glyphCount = static_cast<float>(charsetGlyphs);
    c.edgeGlyph = static_cast<float>(charsetGlyphs);
    c.effect = static_cast<float>(p.effect);
    c.colorMode = static_cast<float>(p.colorMode);
    c.mouse[0] = mx - ox;  // positions are relative to the surface
    c.mouse[1] = my - oy;
    c.mouseActive = mouseActive_;
    c.mouseRadius = p.mouseRadius * s.dpiScale;
    c.mouseStrength = p.mouseStrength;
    c.mouseMode = static_cast<float>(p.mouseMode);
    c.spotlight = p.spotlight;
    c.rippleSpeed = p.rippleSpeed * s.dpiScale;
    c.foreground[0] = p.foreground.r;
    c.foreground[1] = p.foreground.g;
    c.foreground[2] = p.foreground.b;
    c.foreground[3] = 1.0f;
    c.background[0] = p.background.r;
    c.background[1] = p.background.g;
    c.background[2] = p.background.b;
    c.background[3] = 1.0f;
    c.brightness = p.brightness;
    c.contrast = p.contrast;
    c.gamma = p.gamma;
    c.invert = p.invert ? 1.0f : 0.0f;
    c.grain = p.grain;
    c.scanlines = p.scanlines;
    c.vignette = p.vignette;
    c.speed = p.speed;
    c.sourceMode = s.imageLoaded ? 1.0f : 0.0f;
    c.scene = static_cast<float>(p.scene);
    c.pixelScale = std::max(1.0f, std::round(p.pixelScale * s.dpiScale));
    c.imageSize[0] = s.imageSize[0];
    c.imageSize[1] = s.imageSize[1];
    c.glow = p.glow;
    c.rippleLife = kRippleLife;
    c.halftoneSize = std::max(3.0f, std::round(p.dotSize * s.dpiScale));
    c.halftoneAngle = p.angle * 3.14159265f / 180.0f;
    c.ditherPattern = static_cast<float>(p.ditherPattern);
    c.bloom = p.bloom;
    c.bloomThreshold = p.bloomThreshold;
    c.curvature = p.curvature;
    c.chromatic = p.chromatic;
    c.mask = p.mask;
    c.saturation = p.saturation;
    c.cellBackground = p.cellBackground;
    c.sourceBlend = p.blend;
    c.edges = s.atlas.count > kEdgeGlyphCount ? p.edges : 0.0f;
    c.paletteCount = static_cast<float>(std::min<size_t>(p.palette.size(), 8));
    for (size_t i = 0; i < p.palette.size() && i < 8; ++i) {
      c.palette[i][0] = p.palette[i].r;
      c.palette[i][1] = p.palette[i].g;
      c.palette[i][2] = p.palette[i].b;
      c.palette[i][3] = 1.0f;
    }
    int count = 0;
    for (const Ripple& r : ripples_) {
      if (count == kMaxRipples) break;
      c.ripples[count][0] = r.x - ox;
      c.ripples[count][1] = r.y - oy;
      c.ripples[count][2] = WrapTime(r.start);
      c.ripples[count][3] = r.strength;
      ++count;
    }
    c.rippleCount = static_cast<float>(count);

    // Simulations.
    c.dt = std::max(dt, 0.001f);
    c.mousePrev[0] = mousePrev_[0] - ox;
    c.mousePrev[1] = mousePrev_[1] - oy;
    c.trail = p.trail;
    c.trailDecay = p.trailDecay;
    frame.sim.trail = p.trail > 0.0f;
    frame.sim.edges = p.effect == Effect::Ascii && c.edges > 0.0f;
    frame.sim.life = p.sourceType == SourceType::Procedural && p.scene == Scene::Life;
    if (frame.sim.life) {
      // One board cell per glyph, dither block or halftone dot.
      float cellW = c.cellW, cellH = c.cellH;
      if (p.effect == Effect::Dither) cellW = cellH = c.pixelScale;
      if (p.effect == Effect::Halftone) cellW = cellH = c.halftoneSize;
      cellW = std::max(cellW, 2.0f);
      cellH = std::max(cellH, 2.0f);
      c.lifeCell[0] = cellW;
      c.lifeCell[1] = cellH;
      c.lifeGrid[0] = std::ceil(w / cellW);
      c.lifeGrid[1] = std::ceil(h / cellH);
      s.lifeClock += dt * kLifeRate * p.speed;
      if (s.lifeClock >= 1.0) {
        frame.sim.stepLife = true;
        s.lifeClock = std::min(s.lifeClock - 1.0, 1.0);  // at most one generation per frame; don't pile up
      }
    }
    frames.push_back(frame);
  }
  mousePrev_[0] = mx;
  mousePrev_[1] = my;

  if (!renderer_.Render(frames)) RecreateDevice();
}

// ------------------------------------------------------------------ input and UI

void App::OnRawInput(HRAWINPUT input) {
  RAWINPUT raw{};
  UINT size = sizeof(raw);
  if (GetRawInputData(input, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) return;
  if (raw.header.dwType != RIM_TYPEMOUSE) return;
  USHORT buttons = raw.data.mouse.usButtonFlags;
  if (!(buttons & (RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN))) return;
  if (!state_.mouse || !render_ || userPaused_ || powerState_.pause) return;

  POINT cursor{};
  GetCursorPos(&cursor);
  if (!IsDesktopAt(cursor)) return;
  int surface = SurfaceAt(cursor);
  if (surface < 0 || !surfaces_[surface].preset.ripples) return;
  POINT local = cursor;
  MapWindowPoints(nullptr, render_, &local, 1);
  float strength = (buttons & RI_MOUSE_LEFT_BUTTON_DOWN) ? 1.0f : 0.6f;
  ripples_.push_back({static_cast<float>(local.x), static_cast<float>(local.y), Now(), strength});
  while (ripples_.size() > static_cast<size_t>(kMaxRipples)) ripples_.pop_front();
  lastMove_ = Now();
}

void App::UpdateTooltip() {
  std::wstring names;
  std::set<std::string> seen;
  for (const Surface& s : surfaces_) {
    if (!seen.insert(s.preset.name).second) continue;
    if (!names.empty()) names += L" | ";
    names += FromUtf8(s.preset.name);
  }
  std::wstring tip = L"Glyphwall: " + (names.empty() ? std::wstring(L"starting") : names);
  if (!shaderOk_) tip += L" (shader error, see log)";
  else if (userPaused_) tip += L" (paused)";
  else if (powerState_.pause) tip += std::wstring(L" (paused: ") + powerState_.reason + L")";
  if (tip != lastTooltip_) {
    tray_.SetTooltip(tip);
    lastTooltip_ = tip;
  }
}

void App::ShowTrayMenu() {
  RefreshPresetList();
  TrayMenuState state;
  state.paused = userPaused_;
  state.mouseEnabled = state_.mouse;
  state.startWithWindows = IsStartupEnabled();
  state.presets = presetLabels_;
  auto indexOf = [&](const std::wstring& file) {
    for (size_t i = 0; i < presetFiles_.size(); ++i) {
      if (_wcsicmp(presetFiles_[i].c_str(), file.c_str()) == 0) return static_cast<int>(i);
    }
    return -1;
  };
  // "All monitors" shows a check only while every monitor shows the same preset.
  state.currentPreset = surfaces_.empty() ? -1 : indexOf(surfaces_[0].presetFile);
  for (const Surface& s : surfaces_) {
    if (indexOf(s.presetFile) != state.currentPreset) state.currentPreset = -1;
  }
  if (surfaces_.size() > 1) {
    for (const Surface& s : surfaces_) {
      state.monitors.push_back({s.label + L": " + FromUtf8(s.preset.name), indexOf(s.presetFile)});
    }
  }
  if (UINT cmd = tray_.ShowMenu(state)) OnTrayCommand(cmd);
}

void App::OnTrayCommand(UINT cmd) {
  if (cmd >= kCmdPresetFirst && cmd < kCmdPresetFirst + presetFiles_.size()) {
    ChoosePresetForAll(presetFiles_[cmd - kCmdPresetFirst]);
    return;
  }
  if (cmd >= kCmdMonitorPresetFirst && cmd < kCmdMonitorPresetFirst + kMaxMenuMonitors * kMaxMenuPresets) {
    UINT offset = cmd - kCmdMonitorPresetFirst;
    UINT monitor = offset / kMaxMenuPresets, preset = offset % kMaxMenuPresets;
    if (preset < presetFiles_.size()) ChoosePresetForMonitor(static_cast<int>(monitor), presetFiles_[preset]);
    return;
  }
  switch (cmd) {
    case kCmdPause:
      userPaused_ = !userPaused_;
      break;
    case kCmdNextPreset: {
      RefreshPresetList();
      if (presetFiles_.empty() || surfaces_.empty()) break;
      int current = -1;
      for (size_t i = 0; i < presetFiles_.size(); ++i) {
        if (_wcsicmp(presetFiles_[i].c_str(), surfaces_[0].presetFile.c_str()) == 0) current = static_cast<int>(i);
      }
      ChoosePresetForAll(presetFiles_[(current + 1) % static_cast<int>(presetFiles_.size())]);
      break;
    }
    case kCmdEditPreset: {
      // The monitor whose taskbar the menu was opened from.
      POINT cursor{};
      GetCursorPos(&cursor);
      int surface = SurfaceAt(cursor);
      if (surface >= 0 && !surfaces_[surface].presetFile.empty()) {
        OpenWithNotepad(PresetDir() + L"\\" + surfaces_[surface].presetFile);
      }
      break;
    }
    case kCmdSettings: {
      POINT cursor{};
      GetCursorPos(&cursor);
      settings_.Open(instance_, this, std::max(0, SurfaceAt(cursor)));
      break;
    }
    case kCmdOpenPresets:
      ShellExecuteW(nullptr, L"open", PresetDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      break;
    case kCmdToggleMouse:
      state_.mouse = !state_.mouse;
      SaveState();
      break;
    case kCmdStartup:
      SetStartupEnabled(!IsStartupEnabled());
      break;
    case kCmdOpenLog:
      OpenWithNotepad(DataDir() + L"\\glyphwall.log");
      break;
    case kCmdQuit:
      running_ = false;
      PostQuitMessage(0);
      break;
    default:
      break;
  }
  UpdateTooltip();
}

void App::Shutdown() {
  Log(L"Shutting down");
  settings_.Destroy();
  tray_.Remove();
  DestroyRenderWindow();
  surfaces_.clear();  // stops video threads
  if (mediaStarted_) MFShutdown();
  RestoreWallpaper();
  UnregisterHotKey(control_, kHotkeyPause);
  WTSUnRegisterSessionNotification(control_);
  if (control_) DestroyWindow(control_);
  if (timer_) CloseHandle(timer_);
}

// ------------------------------------------------------------------ window procedures

LRESULT CALLBACK App::ControlProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* create = reinterpret_cast<CREATESTRUCTW*>(lp);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
  }
  auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return app ? app->HandleControl(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT App::HandleControl(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == taskbarCreatedMsg_ && taskbarCreatedMsg_ != 0) {
    // Explorer restarted: our wallpaper window died with its parent, and the tray icon is gone.
    Log(L"Explorer restarted; re-attaching");
    tray_.Add(hwnd);
    needsAttach_ = true;
    lastAttachTry_ = -10.0;
    lastTooltip_.clear();
    return 0;
  }
  switch (msg) {
    case WM_INPUT:
      OnRawInput(reinterpret_cast<HRAWINPUT>(lp));
      break;  // DefWindowProc must still run for WM_INPUT
    case kOpenSettingsMessage:
      OnTrayCommand(kCmdSettings);
      return 0;
    case WM_HOTKEY:
      if (wp == kHotkeyPause) OnTrayCommand(kCmdPause);
      return 0;
    case kTrayMessage:
      switch (LOWORD(lp)) {
        case WM_CONTEXTMENU:
        case NIN_SELECT:
        case NIN_KEYSELECT:
          ShowTrayMenu();
          break;
        default:
          break;
      }
      return 0;
    case WM_WTSSESSION_CHANGE:
      if (wp == WTS_SESSION_LOCK) power_.SetLocked(true);
      if (wp == WTS_SESSION_UNLOCK) power_.SetLocked(false);
      lastHousekeeping_ = -10.0;  // re-evaluate now
      return 0;
    case WM_DISPLAYCHANGE:
      // Monitors were added, removed, moved or rescaled: resize the target and rebuild every surface.
      if (render_ && host_.IsAttached(render_)) {
        SIZE size = host_.Reposition(render_);
        renderer_.Resize(size.cx, size.cy);
        BuildSurfaces();
      } else {
        needsAttach_ = true;
      }
      return 0;
    case WM_POWERBROADCAST:
      if (wp == PBT_APMRESUMEAUTOMATIC) {
        needsAttach_ = true;
        lastHousekeeping_ = -10.0;
      }
      return TRUE;
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK App::RenderProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* create = reinterpret_cast<CREATESTRUCTW*>(lp);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
  }
  auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  switch (msg) {
    case WM_ERASEBKGND:
      return 1;
    case WM_NCHITTEST:
      return HTTRANSPARENT;
    case WM_DESTROY:
      // Also reached when Explorer dies and takes its child windows with it.
      if (app && app->render_ == hwnd) {
        app->renderer_.DestroyTarget();
        app->render_ = nullptr;
        app->needsAttach_ = true;
      }
      break;
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace glyphwall
