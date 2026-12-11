#pragma once
#include <d3d11.h>
#include <dxgi1_2.h>
#include <windows.h>
#include <wrl/client.h>

#include <string>

#include "frame_constants.h"

namespace glyphwall {

struct GlyphAtlas;
struct ImageData;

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

  // Compiles VSMain, PSMain and PostMain from the file. Keeps the previous shaders on failure and returns the compiler log.
  bool LoadShaders(const std::wstring& path, std::wstring* errors);
  bool HasShaders() const { return pixelShader_ != nullptr; }

  bool SetGlyphAtlas(const GlyphAtlas& atlas);
  bool SetImage(const ImageData& image);
  void ClearImage();

  // Draws one frame and presents it. Returns false when the device was lost; call Init() again.
  bool Render(FrameConstants constants);

  UINT Width() const { return width_; }
  UINT Height() const { return height_; }

 private:
  bool CreateRenderTargetView();
  bool CreateSceneTarget();

  Microsoft::WRL::ComPtr<ID3D11Device> device_;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
  Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
  Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> postShader_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
  Microsoft::WRL::ComPtr<ID3D11SamplerState> linearClamp_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> atlasSrv_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> imageSrv_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> blankSrv_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> blueNoiseSrv_;
  // PSMain draws here; PostMain reads it (and its mips, for bloom) and writes the back buffer.
  Microsoft::WRL::ComPtr<ID3D11Texture2D> sceneTexture_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> sceneRtv_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sceneSrv_;
  UINT width_ = 0;
  UINT height_ = 0;
  bool flipModel_ = true;
};

}  // namespace glyphwall
