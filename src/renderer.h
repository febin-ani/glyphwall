#pragma once
#include <d3d11.h>
#include <dxgi1_2.h>
#include <windows.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

#include "frame_constants.h"

namespace glyphwall {

struct GlyphAtlas;
struct ImageData;

// Which simulations run this frame. Their state lives on the GPU between frames.
struct SimulationStep {
  bool trail = false;     // advance the cursor's wake (constants.trail > 0)
  bool life = false;      // the source is the Game of Life; constants.lifeGrid holds the board size
  bool stepLife = false;  // advance the board one generation this frame
  bool edges = false;     // ASCII outlines: find each cell's outline glyph (constants.edges > 0)
};

// One surface's part of a frame: usually one monitor, with its own look.
struct SurfaceFrame {
  int surface = 0;
  RECT rect{};  // where it goes, in render-target pixels
  FrameConstants constants{};
  SimulationStep sim;
};

// Draws every wallpaper surface into one swap chain that covers the virtual screen. Each surface owns its glyph
// atlas, source image and simulation state; they share the device, shaders and the scene target.
class Renderer {
 public:
  // Creates the D3D11 device (hardware, else WARP). Feature level 11_0 is required.
  bool Init();

  // Creates a swap chain for `hwnd`. Tries the flip model first and falls back to the blt model, which some
  // desktop layouts need.
  bool CreateTarget(HWND hwnd, UINT width, UINT height);
  void DestroyTarget();
  bool HasTarget() const { return swapChain_ != nullptr; }
  void Resize(UINT width, UINT height);

  // Compiles VSMain, PSMain, PostMain, TrailMain, LifeMain and EdgeMain from the file. Keeps the previous shaders on
  // failure and returns the compiler log.
  bool LoadShaders(const std::wstring& path, std::wstring* errors);
  bool HasShaders() const { return pixelShader_ != nullptr; }

  // Sets how many surfaces there are. Drops every surface's resources; upload them again afterwards.
  void SetSurfaceCount(int count);
  int SurfaceCount() const { return static_cast<int>(surfaces_.size()); }

  bool SetGlyphAtlas(int surface, const GlyphAtlas& atlas);
  // Uploads the surface's source image. Reuses the texture while the size stays the same, so it is cheap
  // enough for every frame of a video or animated GIF.
  bool SetImage(int surface, const ImageData& image);
  bool SetImage(int surface, const uint8_t* bgra, UINT width, UINT height);
  void ClearImage(int surface);
  // Clears the surface's wake and reseeds its Game of Life board, e.g. when its preset changes.
  void ResetSimulations(int surface);

  // Draws one frame and presents it. Returns false when the device was lost; call Init() again.
  bool Render(const std::vector<SurfaceFrame>& frames);

  UINT Width() const { return width_; }
  UINT Height() const { return height_; }

 private:
  // Two textures that swap roles every step: read last state from one, write the next into the other.
  struct PingPong {
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv[2];
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv[2];
    UINT width = 0;
    UINT height = 0;
    int current = 0;
  };

  struct SurfaceResources {
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> atlas;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> imageTexture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> image;
    UINT imageWidth = 0;
    UINT imageHeight = 0;
    PingPong trail;
    PingPong life;
    PingPong edges;  // one texel per ASCII cell; only [0] is used
    bool lifeNeedsSeed = true;
  };

  bool CreateRenderTargetView();
  bool CreateSceneTarget();
  SurfaceResources* Surface(int index);
  void UploadConstants(const FrameConstants& constants);
  // (Re)creates `target` at the given size, cleared to zero. `created` reports whether new textures were made.
  bool EnsurePingPong(PingPong* target, UINT width, UINT height, DXGI_FORMAT format, bool* created);
  void RunSimulationPass(PingPong* target, ID3D11PixelShader* shader);
  // Draws `shader` into target->rtv[0], with the wake bound so the cursor can displace what it samples.
  void RunCellPass(PingPong* target, ID3D11PixelShader* shader, ID3D11ShaderResourceView* trail);

  Microsoft::WRL::ComPtr<ID3D11Device> device_;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
  Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
  Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> postShader_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> trailShader_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> lifeShader_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> edgeShader_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
  Microsoft::WRL::ComPtr<ID3D11SamplerState> linearClamp_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> blankSrv_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> blueNoiseSrv_;
  // PSMain draws every surface here; PostMain reads it (and its mips, for bloom) and writes the back buffer.
  Microsoft::WRL::ComPtr<ID3D11Texture2D> sceneTexture_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> sceneRtv_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sceneSrv_;
  std::vector<SurfaceResources> surfaces_;
  UINT width_ = 0;
  UINT height_ = 0;
  bool flipModel_ = true;
};

}  // namespace glyphwall
