#include "renderer.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstring>

#include "glyph_atlas.h"
#include "image_source.h"
#include "log.h"
#include "paths.h"

namespace glyphwall {

using Microsoft::WRL::ComPtr;

namespace {

ComPtr<ID3D11ShaderResourceView> MakeTexture(ID3D11Device* device, UINT w, UINT h, DXGI_FORMAT format,
                                             const void* pixels, UINT rowPitch) {
  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = w;
  desc.Height = h;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = format;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_IMMUTABLE;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA data{pixels, rowPitch, 0};
  ComPtr<ID3D11Texture2D> texture;
  HRESULT hr = device->CreateTexture2D(&desc, &data, &texture);
  if (FAILED(hr)) {
    LogHr(L"CreateTexture2D", hr);
    return nullptr;
  }
  ComPtr<ID3D11ShaderResourceView> srv;
  hr = device->CreateShaderResourceView(texture.Get(), nullptr, &srv);
  if (FAILED(hr)) LogHr(L"CreateShaderResourceView", hr);
  return srv;
}

}  // namespace

bool Renderer::Init() {
  DestroyTarget();
  device_.Reset();
  context_.Reset();
  vertexShader_.Reset();
  pixelShader_.Reset();
  atlasSrv_.Reset();
  imageSrv_.Reset();

  UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef GLYPHWALL_D3D_DEBUG
  flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
  D3D_FEATURE_LEVEL got{};
  HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 2,
                                 D3D11_SDK_VERSION, &device_, &got, &context_);
  if (hr == E_INVALIDARG) {  // runtimes without 11_1
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels + 1, 1,
                           D3D11_SDK_VERSION, &device_, &got, &context_);
  }
  if (FAILED(hr)) {
    Log(L"Renderer: no hardware device, falling back to WARP");
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels + 1, 1,
                           D3D11_SDK_VERSION, &device_, &got, &context_);
  }
  if (FAILED(hr)) {
    LogHr(L"D3D11CreateDevice", hr);
    return false;
  }

  D3D11_BUFFER_DESC cb{};
  cb.ByteWidth = sizeof(FrameConstants);
  cb.Usage = D3D11_USAGE_DYNAMIC;
  cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  hr = device_->CreateBuffer(&cb, nullptr, &constants_);
  if (FAILED(hr)) {
    LogHr(L"CreateBuffer (constants)", hr);
    return false;
  }

  D3D11_SAMPLER_DESC sd{};
  sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
  sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
  sd.MaxLOD = D3D11_FLOAT32_MAX;
  hr = device_->CreateSamplerState(&sd, &linearClamp_);
  if (FAILED(hr)) {
    LogHr(L"CreateSamplerState", hr);
    return false;
  }

  const uint32_t black = 0xFF000000;
  blankSrv_ = MakeTexture(device_.Get(), 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, &black, 4);
  return blankSrv_ != nullptr;
}

bool Renderer::CreateTarget(HWND hwnd, UINT width, UINT height) {
  DestroyTarget();
  width_ = std::max<UINT>(1, width);
  height_ = std::max<UINT>(1, height);

  ComPtr<IDXGIDevice> dxgiDevice;
  ComPtr<IDXGIAdapter> adapter;
  ComPtr<IDXGIFactory2> factory;
  HRESULT hr = device_.As(&dxgiDevice);
  if (SUCCEEDED(hr)) hr = dxgiDevice->GetAdapter(&adapter);
  if (SUCCEEDED(hr)) hr = adapter->GetParent(IID_PPV_ARGS(&factory));
  if (FAILED(hr)) {
    LogHr(L"Getting the DXGI factory", hr);
    return false;
  }

  DXGI_SWAP_CHAIN_DESC1 desc{};
  desc.Width = width_;
  desc.Height = height_;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  desc.BufferCount = 2;
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  desc.Scaling = DXGI_SCALING_STRETCH;
  desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
  hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd, &desc, nullptr, nullptr, &swapChain_);
  flipModel_ = SUCCEEDED(hr);
  if (FAILED(hr)) {
    LogHr(L"Flip-model swap chain (retrying with blt model)", hr);
    desc.BufferCount = 1;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd, &desc, nullptr, nullptr, &swapChain_);
  }
  if (FAILED(hr)) {
    LogHr(L"CreateSwapChainForHwnd", hr);
    return false;
  }
  factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
  return CreateRenderTargetView();
}

bool Renderer::CreateRenderTargetView() {
  ComPtr<ID3D11Texture2D> backBuffer;
  HRESULT hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
  if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(backBuffer.Get(), nullptr, &rtv_);
  if (FAILED(hr)) {
    LogHr(L"CreateRenderTargetView", hr);
    return false;
  }
  return true;
}

void Renderer::DestroyTarget() {
  if (context_) {
    context_->OMSetRenderTargets(0, nullptr, nullptr);
    context_->ClearState();
    context_->Flush();
  }
  rtv_.Reset();
  swapChain_.Reset();
}

void Renderer::Resize(UINT width, UINT height) {
  if (!swapChain_) return;
  width = std::max<UINT>(1, width);
  height = std::max<UINT>(1, height);
  if (width == width_ && height == height_) return;
  context_->OMSetRenderTargets(0, nullptr, nullptr);
  rtv_.Reset();
  HRESULT hr = swapChain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
  if (FAILED(hr)) {
    LogHr(L"ResizeBuffers", hr);
    return;
  }
  width_ = width;
  height_ = height;
  CreateRenderTargetView();
}

bool Renderer::LoadShaders(const std::wstring& path, std::wstring* errors) {
  std::string source;
  if (!ReadFileBytes(path, &source)) {
    if (errors) *errors = L"cannot read " + path;
    return false;
  }
  UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS;
  ComPtr<ID3DBlob> vsBlob, psBlob, log;
  HRESULT hr = D3DCompile(source.data(), source.size(), "glyphwall.hlsl", nullptr, nullptr, "VSMain",
                          "vs_5_0", flags, 0, &vsBlob, &log);
  if (SUCCEEDED(hr)) {
    log.Reset();
    hr = D3DCompile(source.data(), source.size(), "glyphwall.hlsl", nullptr, nullptr, "PSMain",
                    "ps_5_0", flags, 0, &psBlob, &log);
  }
  if (FAILED(hr)) {
    if (errors) {
      *errors = log ? FromUtf8(std::string(static_cast<const char*>(log->GetBufferPointer()),
                                           log->GetBufferSize()))
                    : L"D3DCompile failed";
    }
    return false;
  }

  ComPtr<ID3D11VertexShader> vs;
  ComPtr<ID3D11PixelShader> ps;
  hr = device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs);
  if (SUCCEEDED(hr)) {
    hr = device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps);
  }
  if (FAILED(hr)) {
    if (errors) *errors = L"creating shader objects failed";
    return false;
  }
  vertexShader_ = vs;
  pixelShader_ = ps;
  return true;
}

bool Renderer::SetGlyphAtlas(const GlyphAtlas& atlas) {
  if (atlas.count <= 0) return false;
  auto srv = MakeTexture(device_.Get(), atlas.Width(), atlas.cellH, DXGI_FORMAT_R8_UNORM,
                         atlas.pixels.data(), atlas.Width());
  if (!srv) return false;
  atlasSrv_ = srv;
  return true;
}

bool Renderer::SetImage(const ImageData& image) {
  auto srv = MakeTexture(device_.Get(), image.width, image.height, DXGI_FORMAT_B8G8R8A8_UNORM,
                         image.bgra.data(), image.width * 4);
  if (!srv) return false;
  imageSrv_ = srv;
  return true;
}

void Renderer::ClearImage() { imageSrv_.Reset(); }

bool Renderer::Render(FrameConstants constants) {
  if (!swapChain_ || !rtv_ || !pixelShader_ || !atlasSrv_) return true;

  constants.resolution[0] = static_cast<float>(width_);
  constants.resolution[1] = static_cast<float>(height_);
  if (!imageSrv_) constants.sourceMode = 0.0f;

  D3D11_MAPPED_SUBRESOURCE mapped;
  if (SUCCEEDED(context_->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
    std::memcpy(mapped.pData, &constants, sizeof(constants));
    context_->Unmap(constants_.Get(), 0);
  }

  D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
  ID3D11RenderTargetView* rtv = rtv_.Get();
  ID3D11ShaderResourceView* srvs[2] = {atlasSrv_.Get(), imageSrv_ ? imageSrv_.Get() : blankSrv_.Get()};
  ID3D11Buffer* cb = constants_.Get();
  ID3D11SamplerState* sampler = linearClamp_.Get();

  context_->OMSetRenderTargets(1, &rtv, nullptr);
  context_->RSSetViewports(1, &viewport);
  context_->IASetInputLayout(nullptr);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context_->VSSetShader(vertexShader_.Get(), nullptr, 0);
  context_->PSSetShader(pixelShader_.Get(), nullptr, 0);
  context_->PSSetConstantBuffers(0, 1, &cb);
  context_->PSSetShaderResources(0, 2, srvs);
  context_->PSSetSamplers(0, 1, &sampler);
  context_->Draw(3, 0);

  HRESULT hr = swapChain_->Present(0, 0);
  if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
    LogHr(L"Present (device lost)", device_->GetDeviceRemovedReason());
    return false;
  }
  return true;
}

}  // namespace glyphwall
