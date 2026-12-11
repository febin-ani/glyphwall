#include "app.h"

#include <mfapi.h>
#include <shellapi.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cmath>

#include "animation.h"
#include "image_source.h"
#include "json.h"
#include "log.h"
#include "paths.h"

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace glyphwall {

namespace {

constexpr wchar_t kControlClass[] = L"Glyphwall.Control";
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

void OpenWithNotepad(const std::wstring& path) {
  ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

}  // namespace

// ------------------------------------------------------------------ setup

bool App::Init(HINSTANCE instance) {
  instance_ = instance;
  QueryPerformanceFrequency(&frequency_);
  QueryPerformanceCounter(&start_);
  dpiScale_ = static_cast<float>(GetDpiForSystem()) / 96.0f;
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
  int index = 0;
  for (size_t i = 0; i < presetFiles_.size(); ++i) {
    if (_wcsicmp(presetFiles_[i].c_str(), pendingPresetName_.c_str()) == 0) index = static_cast<int>(i);
  }
  ApplyPreset(presetFiles_.empty() ? -1 : index);

  AttachToDesktop();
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
  return true;
}

bool App::RecreateDevice() {
  Log(L"Recreating the Direct3D device");
  DestroyRenderWindow();
  if (!renderer_.Init()) return false;
  ReloadShaders();
  ApplyCurrentPresetResources();
  needsAttach_ = true;
  lastAttachTry_ = -10.0;
  return true;
}

// ------------------------------------------------------------------ presets

void App::SeedPresets() {
  std::wstring userDir = PresetDir();
  std::wstring bundled = ExeDir() + L"\\presets";
  // Copy bundled presets the user does not have yet; never overwrite their edits.
  for (const std::wstring& name : ListFiles(bundled, L"*.glyph")) {
    std::wstring target = userDir + L"\\" + name;
    if (!FileExists(target)) CopyFileW((bundled + L"\\" + name).c_str(), target.c_str(), TRUE);
  }
}

void App::RefreshPresetList() { presetFiles_ = ListFiles(PresetDir(), L"*.glyph"); }

std::wstring App::CurrentPresetPath() const {
  if (presetIndex_ < 0 || presetIndex_ >= static_cast<int>(presetFiles_.size())) return {};
  return PresetDir() + L"\\" + presetFiles_[presetIndex_];
}

void App::ApplyPreset(int index) {
  presetIndex_ = index;
  std::wstring path = CurrentPresetPath();
  Preset loaded;
  if (!path.empty()) {
    std::string text, error;
    if (!ReadFileBytes(path, &text)) {
      Log(L"Cannot read preset " + path);
    } else if (!ParsePreset(text, &loaded, &error)) {
      Log(L"Preset " + presetFiles_[index] + L" has an error, " + FromUtf8(error) + L"; keeping the last look");
      presetMtime_ = LastWriteTime(path);
      return;
    }
    presetMtime_ = LastWriteTime(path);
  }
  preset_ = loaded;
  ApplyCurrentPresetResources();
  SaveState();
  UpdateTooltip();
  Log(L"Preset: " + FromUtf8(preset_.name));
}

void App::ApplyCurrentPresetResources() {
  renderer_.ResetSimulations();
  lifeClock_ = 0.0;
  RebuildAtlas();
  imageLoaded_ = false;
  renderer_.ClearImage();
  video_.reset();
  videoFrame_ = VideoFrame{};
  animation_ = Animation{};
  animationFrame_ = -1;
  mediaTime_ = 0.0;

  std::wstring mediaPath = ResolvePath(PresetDir(), FromUtf8(preset_.imagePath));
  std::wstring error;
  if (preset_.sourceType == SourceType::Image) {
    Animation loaded;
    if (LoadAnimation(mediaPath, kMaxImageSide, kMaxAnimationBytes, &loaded, &error) &&
        renderer_.SetImage(loaded.frames[0])) {
      imageLoaded_ = true;
      animationFrame_ = 0;
      imageSize_[0] = static_cast<float>(loaded.frames[0].width);
      imageSize_[1] = static_cast<float>(loaded.frames[0].height);
      if (loaded.frames.size() > 1) {
        Log(L"Animated image: " + std::to_wstring(loaded.frames.size()) + L" frames");
        animation_ = std::move(loaded);
      }
    } else {
      Log(L"Image source " + mediaPath + L": " + error + L"; using the procedural scene");
    }
  } else if (preset_.sourceType == SourceType::Video) {
    auto player = std::make_unique<VideoPlayer>();
    if (!mediaStarted_) {
      Log(L"Video source " + mediaPath + L": Media Foundation is unavailable; using the procedural scene");
    } else if (player->Open(mediaPath, kMaxVideoSide, &error)) {
      video_ = std::move(player);  // frames arrive in AdvanceMedia; the scene shows until the first one
    } else {
      Log(L"Video source " + mediaPath + L": " + error + L"; using the procedural scene");
    }
  }
}

void App::AdvanceMedia(float dt) {
  mediaTime_ += static_cast<double>(dt) * preset_.speed;
  if (animation_.frames.size() > 1) {
    int frame = FrameAtTime(animation_.delays, mediaTime_);
    if (frame != animationFrame_ && renderer_.SetImage(animation_.frames[frame])) animationFrame_ = frame;
  }
  if (video_ && video_->Acquire(mediaTime_, &videoFrame_) &&
      renderer_.SetImage(videoFrame_.bgra.data(), videoFrame_.width, videoFrame_.height)) {
    imageLoaded_ = true;
    imageSize_[0] = static_cast<float>(videoFrame_.width);
    imageSize_[1] = static_cast<float>(videoFrame_.height);
  }
}

void App::RebuildAtlas() {
  int pixelHeight = static_cast<int>(std::lround(preset_.cellSize * dpiScale_));
  GlyphAtlas atlas;
  if (BakeGlyphAtlas(FromUtf8(preset_.font), pixelHeight, FromUtf8(preset_.charset), &atlas) &&
      renderer_.SetGlyphAtlas(atlas)) {
    atlas_ = std::move(atlas);
  } else {
    Log(L"Glyph atlas could not be built");
  }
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
  std::string text, error;
  json::Value state;
  if (!ReadFileBytes(DataDir() + L"\\state.json", &text) || !json::Parse(text, &state, &error)) return;
  pendingPresetName_ = FromUtf8(state["preset"].AsString(""));
  mouseEnabled_ = state["mouse"].AsBool(true);
}

void App::SaveState() const {
  std::string name = presetIndex_ >= 0 ? ToUtf8(presetFiles_[presetIndex_]) : "";
  std::string escaped;
  for (char c : name) {
    if (c == '"' || c == '\\') escaped.push_back('\\');
    escaped.push_back(c);
  }
  std::string json = "{\n  \"preset\": \"" + escaped + "\",\n  \"mouse\": " +
                     (mouseEnabled_ ? "true" : "false") + "\n}\n";
  WriteFileBytes(DataDir() + L"\\state.json", json);
}

// ------------------------------------------------------------------ loop

double App::Now() const {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  return static_cast<double>(now.QuadPart - start_.QuadPart) / static_cast<double>(frequency_.QuadPart);
}

int App::CurrentFps(double now) const {
  int fps = preset_.fps;
  if (powerState_.onBattery) fps = std::min(fps, 30);
  // Videos and GIFs keep their own frame rate; only scenes slow down when the desktop is idle.
  bool idle = now - lastMove_ > kIdleAfter && ripples_.empty() && !HasMotionSource();
  if (idle) fps = std::min(fps, preset_.idleFps);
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
  std::wstring presetPath = CurrentPresetPath();
  if (!presetPath.empty() && LastWriteTime(presetPath) != presetMtime_) ApplyPreset(presetIndex_);
  if (LastWriteTime(shaderPath_) != shaderMtime_) ReloadShaders();

  std::wstring videoError;
  if (video_ && video_->Failed(&videoError)) Log(L"Video playback stopped: " + videoError);

  UpdateTooltip();
}

void App::RenderFrame(double now) {
  float dt = static_cast<float>(std::min(0.1, now - lastFrame_));
  lastFrame_ = now;
  AdvanceMedia(dt);

  // Cursor: tracked globally, but it only shapes the wallpaper while it is over bare desktop.
  POINT cursor{};
  GetCursorPos(&cursor);
  if (cursor.x != lastCursor_.x || cursor.y != lastCursor_.y) lastMove_ = now;
  lastCursor_ = cursor;
  bool overDesktop = mouseEnabled_ && IsDesktopAt(cursor);
  float target = overDesktop ? 1.0f : 0.0f;
  mouseActive_ += (target - mouseActive_) * std::min(1.0f, dt * 6.0f);
  POINT local = cursor;
  MapWindowPoints(nullptr, render_, &local, 1);

  while (!ripples_.empty() && now - ripples_.front().start > kRippleLife) ripples_.pop_front();

  const Preset& p = preset_;
  FrameConstants c{};
  c.time = WrapTime(now);
  c.cellW = static_cast<float>(atlas_.cellW);
  c.cellH = static_cast<float>(atlas_.cellH);
  c.glyphCount = static_cast<float>(atlas_.count);
  c.effect = static_cast<float>(p.effect);
  c.colorMode = static_cast<float>(p.colorMode);
  c.mouse[0] = static_cast<float>(local.x);
  c.mouse[1] = static_cast<float>(local.y);
  c.mouseActive = mouseActive_;
  c.mouseRadius = p.mouseRadius * dpiScale_;
  c.mouseStrength = p.mouseStrength;
  c.mouseMode = static_cast<float>(p.mouseMode);
  c.spotlight = p.spotlight;
  c.rippleSpeed = p.rippleSpeed * dpiScale_;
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
  c.sourceMode = imageLoaded_ ? 1.0f : 0.0f;
  c.scene = static_cast<float>(p.scene);
  c.pixelScale = std::max(1.0f, std::round(p.pixelScale * dpiScale_));
  c.imageSize[0] = imageSize_[0];
  c.imageSize[1] = imageSize_[1];
  c.glow = p.glow;
  c.rippleLife = kRippleLife;
  c.halftoneSize = std::max(3.0f, std::round(p.dotSize * dpiScale_));
  c.halftoneAngle = p.angle * 3.14159265f / 180.0f;
  c.ditherPattern = static_cast<float>(p.ditherPattern);
  c.bloom = p.bloom;
  c.bloomThreshold = p.bloomThreshold;
  c.curvature = p.curvature;
  c.chromatic = p.chromatic;
  c.mask = p.mask;

  // Simulations.
  float mx = static_cast<float>(local.x), my = static_cast<float>(local.y);
  if (!haveMousePrev_) {
    mousePrev_[0] = mx;
    mousePrev_[1] = my;
    haveMousePrev_ = true;
  }
  c.dt = std::max(dt, 0.001f);
  c.mousePrev[0] = mousePrev_[0];
  c.mousePrev[1] = mousePrev_[1];
  mousePrev_[0] = mx;
  mousePrev_[1] = my;
  c.trail = p.trail;
  c.trailDecay = p.trailDecay;

  SimulationStep sim;
  sim.trail = p.trail > 0.0f;
  sim.life = p.sourceType == SourceType::Procedural && p.scene == Scene::Life;
  if (sim.life) {
    // One board cell per glyph, dither block or halftone dot.
    float cellW = c.cellW, cellH = c.cellH;
    if (p.effect == Effect::Dither) cellW = cellH = c.pixelScale;
    if (p.effect == Effect::Halftone) cellW = cellH = c.halftoneSize;
    cellW = std::max(cellW, 2.0f);
    cellH = std::max(cellH, 2.0f);
    c.lifeCell[0] = cellW;
    c.lifeCell[1] = cellH;
    c.lifeGrid[0] = std::ceil(static_cast<float>(renderer_.Width()) / cellW);
    c.lifeGrid[1] = std::ceil(static_cast<float>(renderer_.Height()) / cellH);
    lifeClock_ += dt * kLifeRate * p.speed;
    if (lifeClock_ >= 1.0) {
      sim.stepLife = true;
      lifeClock_ = std::min(lifeClock_ - 1.0, 1.0);  // at most one generation per frame; don't pile up
    }
  }
  int count = 0;
  for (const Ripple& r : ripples_) {
    if (count == kMaxRipples) break;
    c.ripples[count][0] = r.x;
    c.ripples[count][1] = r.y;
    c.ripples[count][2] = WrapTime(r.start);
    c.ripples[count][3] = r.strength;
    ++count;
  }
  c.rippleCount = static_cast<float>(count);

  if (!renderer_.Render(c, sim)) RecreateDevice();
}

// ------------------------------------------------------------------ input and UI

void App::OnRawInput(HRAWINPUT input) {
  RAWINPUT raw{};
  UINT size = sizeof(raw);
  if (GetRawInputData(input, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) return;
  if (raw.header.dwType != RIM_TYPEMOUSE) return;
  USHORT buttons = raw.data.mouse.usButtonFlags;
  if (!(buttons & (RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN))) return;
  if (!mouseEnabled_ || !preset_.ripples || !render_ || userPaused_ || powerState_.pause) return;

  POINT cursor{};
  GetCursorPos(&cursor);
  if (!IsDesktopAt(cursor)) return;
  POINT local = cursor;
  MapWindowPoints(nullptr, render_, &local, 1);
  float strength = (buttons & RI_MOUSE_LEFT_BUTTON_DOWN) ? 1.0f : 0.6f;
  ripples_.push_back({static_cast<float>(local.x), static_cast<float>(local.y), Now(), strength});
  while (ripples_.size() > static_cast<size_t>(kMaxRipples)) ripples_.pop_front();
  lastMove_ = Now();
}

void App::UpdateTooltip() {
  std::wstring tip = L"Glyphwall: " + FromUtf8(preset_.name);
  if (!shaderOk_) tip += L" (shader error, see log)";
  else if (userPaused_) tip += L" (paused)";
  else if (powerState_.pause) tip += std::wstring(L" (paused: ") + powerState_.reason + L")";
  if (tip != lastTooltip_) {
    tray_.SetTooltip(tip);
    lastTooltip_ = tip;
  }
}

void App::OnTrayCommand(UINT cmd) {
  if (cmd >= kCmdPresetFirst && cmd < kCmdPresetFirst + presetFiles_.size()) {
    ApplyPreset(static_cast<int>(cmd - kCmdPresetFirst));
    return;
  }
  switch (cmd) {
    case kCmdPause:
      userPaused_ = !userPaused_;
      break;
    case kCmdNextPreset:
      RefreshPresetList();
      if (!presetFiles_.empty()) ApplyPreset((presetIndex_ + 1) % static_cast<int>(presetFiles_.size()));
      break;
    case kCmdEditPreset:
      if (!CurrentPresetPath().empty()) OpenWithNotepad(CurrentPresetPath());
      break;
    case kCmdOpenPresets:
      ShellExecuteW(nullptr, L"open", PresetDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      break;
    case kCmdToggleMouse:
      mouseEnabled_ = !mouseEnabled_;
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
  tray_.Remove();
  DestroyRenderWindow();
  video_.reset();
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
    case WM_HOTKEY:
      if (wp == kHotkeyPause) OnTrayCommand(kCmdPause);
      return 0;
    case kTrayMessage:
      switch (LOWORD(lp)) {
        case WM_CONTEXTMENU:
        case NIN_SELECT:
        case NIN_KEYSELECT: {
          TrayMenuState state;
          state.paused = userPaused_;
          state.mouseEnabled = mouseEnabled_;
          state.startWithWindows = IsStartupEnabled();
          RefreshPresetList();
          for (const std::wstring& f : presetFiles_) state.presets.push_back(f.substr(0, f.size() - 6));
          state.currentPreset = presetIndex_;
          if (UINT cmd = tray_.ShowMenu(state)) OnTrayCommand(cmd);
          break;
        }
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
      dpiScale_ = static_cast<float>(GetDpiForSystem()) / 96.0f;
      if (render_ && host_.IsAttached(render_)) {
        SIZE size = host_.Reposition(render_);
        renderer_.Resize(size.cx, size.cy);
        RebuildAtlas();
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
