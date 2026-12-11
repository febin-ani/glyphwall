#include "renderer.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "blue_noise.h"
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
  postShader_.Reset();
  trailShader_.Reset();
  lifeShader_.Reset();
  trail_ = PingPong{};
  life_ = PingPong{};
  lifeNeedsSeed_ = true;
  atlasSrv_.Reset();
  ClearImage();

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

  constexpr int kNoiseSize = 64;
  std::vector<uint16_t> ranks = MakeBlueNoise(kNoiseSize);
  std::vector<uint8_t> noise(ranks.size());
  for (size_t i = 0; i < ranks.size(); ++i) {
    noise[i] = static_cast<uint8_t>((ranks[i] * 256 + 128) / ranks.size());
  }
  blueNoiseSrv_ = MakeTexture(device_.Get(), kNoiseSize, kNoiseSize, DXGI_FORMAT_R8_UNORM, noise.data(), kNoiseSize);
  return blankSrv_ != nullptr && blueNoiseSrv_ != nullptr;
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
  return CreateRenderTargetView() && CreateSceneTarget();
}

bool Renderer::CreateSceneTarget() {
  sceneSrv_.Reset();
  sceneRtv_.Reset();
  sceneTexture_.Reset();
  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = width_;
  desc.Height = height_;
  desc.MipLevels = 0;  // full chain
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
  HRESULT hr = device_->CreateTexture2D(&desc, nullptr, &sceneTexture_);
  if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(sceneTexture_.Get(), nullptr, &sceneRtv_);
  if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(sceneTexture_.Get(), nullptr, &sceneSrv_);
  if (FAILED(hr)) {
    LogHr(L"Creating the scene target", hr);
    return false;
  }
  return true;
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
  sceneSrv_.Reset();
  sceneRtv_.Reset();
  sceneTexture_.Reset();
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
  CreateSceneTarget();
}

bool Renderer::LoadShaders(const std::wstring& path, std::wstring* errors) {
  std::string source;
  if (!ReadFileBytes(path, &source)) {
    if (errors) *errors = L"cannot read " + path;
    return false;
  }
  UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS;
  ComPtr<ID3DBlob> vsBlob, psBlob, postBlob, trailBlob, lifeBlob, log;
  auto compile = [&](const char* entry, const char* target, ComPtr<ID3DBlob>* blob) {
    log.Reset();
    return D3DCompile(source.data(), source.size(), "glyphwall.hlsl", nullptr, nullptr, entry, target, flags, 0,
                      blob->GetAddressOf(), &log);
  };
  HRESULT hr = compile("VSMain", "vs_5_0", &vsBlob);
  if (SUCCEEDED(hr)) hr = compile("PSMain", "ps_5_0", &psBlob);
  if (SUCCEEDED(hr)) hr = compile("PostMain", "ps_5_0", &postBlob);
  if (SUCCEEDED(hr)) hr = compile("TrailMain", "ps_5_0", &trailBlob);
  if (SUCCEEDED(hr)) hr = compile("LifeMain", "ps_5_0", &lifeBlob);
  if (FAILED(hr)) {
    if (errors) {
      *errors = log ? FromUtf8(std::string(static_cast<const char*>(log->GetBufferPointer()),
                                           log->GetBufferSize()))
                    : L"D3DCompile failed";
    }
    return false;
  }

  ComPtr<ID3D11VertexShader> vs;
  ComPtr<ID3D11PixelShader> ps, post, trail, life;
  hr = device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs);
  if (SUCCEEDED(hr)) {
    hr = device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps);
  }
  if (SUCCEEDED(hr)) {
    hr = device_->CreatePixelShader(postBlob->GetBufferPointer(), postBlob->GetBufferSize(), nullptr, &post);
  }
  if (SUCCEEDED(hr)) {
    hr = device_->CreatePixelShader(trailBlob->GetBufferPointer(), trailBlob->GetBufferSize(), nullptr, &trail);
  }
  if (SUCCEEDED(hr)) {
    hr = device_->CreatePixelShader(lifeBlob->GetBufferPointer(), lifeBlob->GetBufferSize(), nullptr, &life);
  }
  if (FAILED(hr)) {
    if (errors) *errors = L"creating shader objects failed";
    return false;
  }
  vertexShader_ = vs;
  pixelShader_ = ps;
  postShader_ = post;
  trailShader_ = trail;
  lifeShader_ = life;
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

bool Renderer::SetImage(const ImageData& image) { return SetImage(image.bgra.data(), image.width, image.height); }

bool Renderer::SetImage(const uint8_t* bgra, UINT width, UINT height) {
  if (!device_ || !bgra || width == 0 || height == 0) return false;
  if (!imageTexture_ || width != imageWidth_ || height != imageHeight_) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{bgra, width * 4, 0};
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
    HRESULT hr = device_->CreateTexture2D(&desc, &data, &texture);
    if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(texture.Get(), nullptr, &srv);
    if (FAILED(hr)) {
      LogHr(L"Creating the source image texture", hr);
      return false;
    }
    imageTexture_ = texture;
    imageSrv_ = srv;
    imageWidth_ = width;
    imageHeight_ = height;
    return true;
  }
  context_->UpdateSubresource(imageTexture_.Get(), 0, nullptr, bgra, width * 4, 0);
  return true;
}

void Renderer::ClearImage() {
  imageSrv_.Reset();
  imageTexture_.Reset();
  imageWidth_ = imageHeight_ = 0;
}

void Renderer::ResetSimulations() {
  trail_ = PingPong{};
  lifeNeedsSeed_ = true;
}

bool Renderer::EnsurePingPong(PingPong* target, UINT width, UINT height, DXGI_FORMAT format, bool* created) {
  *created = false;
  width = std::max<UINT>(1, width);
  height = std::max<UINT>(1, height);
  if (target->srv[0] && target->width == width && target->height == height) return true;
  PingPong fresh;
  fresh.width = width;
  fresh.height = height;
  for (int i = 0; i < 2; ++i) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> texture;
    HRESULT hr = device_->CreateTexture2D(&desc, nullptr, &texture);
    if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(texture.Get(), nullptr, &fresh.rtv[i]);
    if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(texture.Get(), nullptr, &fresh.srv[i]);
    if (FAILED(hr)) {
      LogHr(L"Creating a simulation target", hr);
      return false;
    }
    const float zero[4] = {0, 0, 0, 0};
    context_->ClearRenderTargetView(fresh.rtv[i].Get(), zero);
  }
  *target = std::move(fresh);
  *created = true;
  return true;
}

void Renderer::RunSimulationPass(PingPong* target, ID3D11PixelShader* shader) {
  int next = 1 - target->current;
  ID3D11ShaderResourceView* none[3] = {};
  context_->PSSetShaderResources(4, 3, none);  // the target may still be bound as an input from last frame
  ID3D11RenderTargetView* rtv = target->rtv[next].Get();
  context_->OMSetRenderTargets(1, &rtv, nullptr);
  D3D11_VIEWPORT viewport{0, 0, static_cast<float>(target->width), static_cast<float>(target->height), 0, 1};
  context_->RSSetViewports(1, &viewport);
  ID3D11ShaderResourceView* previous = target->srv[target->current].Get();
  context_->PSSetShaderResources(6, 1, &previous);
  context_->PSSetShader(shader, nullptr, 0);
  context_->Draw(3, 0);
  context_->PSSetShaderResources(6, 1, none);
  context_->OMSetRenderTargets(0, nullptr, nullptr);
  target->current = next;
}

bool Renderer::Render(FrameConstants constants, const SimulationStep& sim) {
  if (!swapChain_ || !rtv_ || !sceneRtv_ || !pixelShader_ || !postShader_ || !atlasSrv_) return true;

  constants.resolution[0] = static_cast<float>(width_);
  constants.resolution[1] = static_cast<float>(height_);
  if (!imageSrv_) constants.sourceMode = 0.0f;

  bool runTrail = sim.trail && trailShader_;
  if (runTrail) {
    bool created = false;
    runTrail = EnsurePingPong(&trail_, (width_ + 7) / 8, (height_ + 7) / 8, DXGI_FORMAT_R16G16B16A16_FLOAT,
                              &created);
  }
  constants.trailSize[0] = static_cast<float>(trail_.width);
  constants.trailSize[1] = static_cast<float>(trail_.height);
  if (!runTrail) constants.trail = 0.0f;

  bool runLife = sim.life && lifeShader_;
  if (runLife) {
    bool created = false;
    runLife = EnsurePingPong(&life_, static_cast<UINT>(constants.lifeGrid[0]),
                             static_cast<UINT>(constants.lifeGrid[1]), DXGI_FORMAT_R8G8_UNORM, &created);
    if (created) lifeNeedsSeed_ = true;
  }
  bool stepLife = runLife && (sim.stepLife || lifeNeedsSeed_);
  constants.lifeReset = lifeNeedsSeed_ ? 1.0f : 0.0f;

  D3D11_MAPPED_SUBRESOURCE mapped;
  if (SUCCEEDED(context_->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
    std::memcpy(mapped.pData, &constants, sizeof(constants));
    context_->Unmap(constants_.Get(), 0);
  }

  D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
  ID3D11ShaderResourceView* srvs[3] = {atlasSrv_.Get(), imageSrv_ ? imageSrv_.Get() : blankSrv_.Get(),
                                       blueNoiseSrv_.Get()};
  ID3D11Buffer* cb = constants_.Get();
  ID3D11SamplerState* sampler = linearClamp_.Get();

  context_->IASetInputLayout(nullptr);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context_->VSSetShader(vertexShader_.Get(), nullptr, 0);
  context_->PSSetConstantBuffers(0, 1, &cb);
  context_->PSSetSamplers(0, 1, &sampler);

  // Simulations first: they read last frame's state and write this frame's.
  if (runTrail) RunSimulationPass(&trail_, trailShader_.Get());
  if (stepLife) {
    RunSimulationPass(&life_, lifeShader_.Get());
    lifeNeedsSeed_ = false;
  }

  // Pass 1: the look itself, into the scene texture.
  ID3D11RenderTargetView* sceneRtv = sceneRtv_.Get();
  context_->OMSetRenderTargets(1, &sceneRtv, nullptr);
  context_->RSSetViewports(1, &viewport);
  context_->PSSetShader(pixelShader_.Get(), nullptr, 0);
  context_->PSSetShaderResources(0, 3, srvs);
  ID3D11ShaderResourceView* state[2] = {
      runTrail ? trail_.srv[trail_.current].Get() : blankSrv_.Get(),
      runLife ? life_.srv[life_.current].Get() : blankSrv_.Get()};
  context_->PSSetShaderResources(4, 2, state);
  context_->Draw(3, 0);

  // Pass 2: CRT, bloom and film effects, into the back buffer.
  ID3D11RenderTargetView* rtv = rtv_.Get();
  context_->OMSetRenderTargets(1, &rtv, nullptr);
  if (constants.bloom > 0.0f) context_->GenerateMips(sceneSrv_.Get());
  ID3D11ShaderResourceView* scene = sceneSrv_.Get();
  context_->PSSetShader(postShader_.Get(), nullptr, 0);
  context_->PSSetShaderResources(3, 1, &scene);
  context_->Draw(3, 0);
  ID3D11ShaderResourceView* none[3] = {};
  context_->PSSetShaderResources(3, 3, none);  // these are render targets again next frame

  HRESULT hr = swapChain_->Present(0, 0);
  if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
    LogHr(L"Present (device lost)", device_->GetDeviceRemovedReason());
    return false;
  }
  return true;
}

}  // namespace glyphwall
