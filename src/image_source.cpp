#include "image_source.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>

#include "animation.h"

namespace glyphwall {

using Microsoft::WRL::ComPtr;

namespace {

UINT ReadMetadataUInt(IWICMetadataQueryReader* reader, const wchar_t* name, UINT fallback) {
  if (!reader) return fallback;
  PROPVARIANT value;
  PropVariantInit(&value);
  UINT result = fallback;
  if (SUCCEEDED(reader->GetMetadataByName(name, &value))) {
    if (value.vt == VT_UI1) result = value.bVal;
    else if (value.vt == VT_UI2) result = value.uiVal;
    else if (value.vt == VT_UI4) result = value.ulVal;
  }
  PropVariantClear(&value);
  return result;
}

// Scales a PBGRA canvas with WIC (Fant filter).
bool ScaleCanvas(IWICImagingFactory* factory, const std::vector<uint8_t>& canvas, UINT w, UINT h, UINT outW,
                 UINT outH, ImageData* out) {
  ComPtr<IWICBitmap> bitmap;
  HRESULT hr = factory->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppPBGRA, w * 4,
                                               static_cast<UINT>(canvas.size()),
                                               const_cast<BYTE*>(canvas.data()), &bitmap);
  ComPtr<IWICBitmapScaler> scaler;
  if (SUCCEEDED(hr)) hr = factory->CreateBitmapScaler(&scaler);
  if (SUCCEEDED(hr)) hr = scaler->Initialize(bitmap.Get(), outW, outH, WICBitmapInterpolationModeFant);
  if (FAILED(hr)) return false;
  out->width = outW;
  out->height = outH;
  out->bgra.resize(static_cast<size_t>(outW) * outH * 4);
  return SUCCEEDED(scaler->CopyPixels(nullptr, outW * 4, static_cast<UINT>(out->bgra.size()), out->bgra.data()));
}

}  // namespace

bool LoadImageFile(const std::wstring& path, uint32_t maxSide, ImageData* out, std::wstring* error) {
  auto fail = [&](const wchar_t* step, HRESULT hr) {
    if (error) {
      wchar_t buffer[160];
      swprintf(buffer, 160, L"%ls failed (0x%08lX)", step, static_cast<unsigned long>(hr));
      *error = buffer;
    }
    return false;
  };

  ComPtr<IWICImagingFactory> factory;
  HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory));
  if (FAILED(hr)) return fail(L"Creating the WIC factory", hr);

  ComPtr<IWICBitmapDecoder> decoder;
  hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                          WICDecodeMetadataCacheOnDemand, &decoder);
  if (FAILED(hr)) return fail(L"Opening the image", hr);

  ComPtr<IWICBitmapFrameDecode> frame;
  hr = decoder->GetFrame(0, &frame);
  if (FAILED(hr)) return fail(L"Reading the first frame", hr);

  UINT w = 0, h = 0;
  frame->GetSize(&w, &h);
  if (w == 0 || h == 0) return fail(L"Reading the image size", E_FAIL);

  ComPtr<IWICBitmapSource> source = frame;
  if (std::max(w, h) > maxSide) {
    double scale = static_cast<double>(maxSide) / std::max(w, h);
    UINT sw = std::max<UINT>(1, static_cast<UINT>(w * scale));
    UINT sh = std::max<UINT>(1, static_cast<UINT>(h * scale));
    ComPtr<IWICBitmapScaler> scaler;
    hr = factory->CreateBitmapScaler(&scaler);
    if (SUCCEEDED(hr)) hr = scaler->Initialize(frame.Get(), sw, sh, WICBitmapInterpolationModeFant);
    if (FAILED(hr)) return fail(L"Scaling the image", hr);
    source = scaler;
    w = sw;
    h = sh;
  }

  ComPtr<IWICFormatConverter> converter;
  hr = factory->CreateFormatConverter(&converter);
  if (SUCCEEDED(hr)) {
    hr = converter->Initialize(source.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                               nullptr, 0.0, WICBitmapPaletteTypeCustom);
  }
  if (FAILED(hr)) return fail(L"Converting the pixel format", hr);

  out->width = w;
  out->height = h;
  out->bgra.resize(static_cast<size_t>(w) * h * 4);
  hr = converter->CopyPixels(nullptr, w * 4, static_cast<UINT>(out->bgra.size()), out->bgra.data());
  if (FAILED(hr)) return fail(L"Copying pixels", hr);
  return true;
}

bool LoadAnimation(const std::wstring& path, uint32_t maxSide, size_t maxBytes, Animation* out,
                   std::wstring* error) {
  auto fail = [&](const wchar_t* step, HRESULT hr) {
    if (error) {
      wchar_t buffer[160];
      swprintf(buffer, 160, L"%ls failed (0x%08lX)", step, static_cast<unsigned long>(hr));
      *error = buffer;
    }
    return false;
  };
  auto single = [&]() {
    ImageData image;
    if (!LoadImageFile(path, maxSide, &image, error)) return false;
    out->frames.clear();
    out->delays.clear();
    out->frames.push_back(std::move(image));
    out->delays.push_back(0.0);
    return true;
  };

  ComPtr<IWICImagingFactory> factory;
  HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory));
  if (FAILED(hr)) return fail(L"Creating the WIC factory", hr);
  ComPtr<IWICBitmapDecoder> decoder;
  hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                          &decoder);
  if (FAILED(hr)) return fail(L"Opening the image", hr);
  GUID container{};
  UINT frameCount = 0;
  decoder->GetContainerFormat(&container);
  decoder->GetFrameCount(&frameCount);
  if (container != GUID_ContainerFormatGif || frameCount < 2) return single();
  frameCount = std::min<UINT>(frameCount, 2000);

  // The logical screen is the canvas every frame is drawn onto.
  ComPtr<IWICMetadataQueryReader> global;
  decoder->GetMetadataQueryReader(&global);
  UINT canvasW = ReadMetadataUInt(global.Get(), L"/logscrdesc/Width", 0);
  UINT canvasH = ReadMetadataUInt(global.Get(), L"/logscrdesc/Height", 0);
  if (canvasW == 0 || canvasH == 0) {
    ComPtr<IWICBitmapFrameDecode> first;
    if (FAILED(decoder->GetFrame(0, &first))) return single();
    first->GetSize(&canvasW, &canvasH);
  }
  if (canvasW == 0 || canvasH == 0) return single();

  // Output size: within maxSide, and all frames within the memory budget.
  double scale = std::min(1.0, static_cast<double>(maxSide) / std::max(canvasW, canvasH));
  double bytes = static_cast<double>(canvasW) * canvasH * 4.0 * frameCount * scale * scale;
  if (bytes > static_cast<double>(maxBytes)) scale *= std::sqrt(static_cast<double>(maxBytes) / bytes);
  UINT outW = std::max<UINT>(1, static_cast<UINT>(canvasW * scale));
  UINT outH = std::max<UINT>(1, static_cast<UINT>(canvasH * scale));

  std::vector<uint8_t> canvas(static_cast<size_t>(canvasW) * canvasH * 4, 0);
  std::vector<uint8_t> saved;
  Animation result;
  for (UINT i = 0; i < frameCount; ++i) {
    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(i, &frame);
    if (FAILED(hr)) break;  // keep the frames that decoded
    ComPtr<IWICMetadataQueryReader> meta;
    frame->GetMetadataQueryReader(&meta);
    UINT left = ReadMetadataUInt(meta.Get(), L"/imgdesc/Left", 0);
    UINT top = ReadMetadataUInt(meta.Get(), L"/imgdesc/Top", 0);
    UINT delay = ReadMetadataUInt(meta.Get(), L"/grctlext/Delay", 10);
    UINT disposal = ReadMetadataUInt(meta.Get(), L"/grctlext/Disposal", 0);
    UINT fw = 0, fh = 0;
    frame->GetSize(&fw, &fh);

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(hr)) {
      hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr,
                                 0.0, WICBitmapPaletteTypeCustom);
    }
    std::vector<uint8_t> pixels(static_cast<size_t>(fw) * fh * 4);
    if (SUCCEEDED(hr)) {
      hr = converter->CopyPixels(nullptr, fw * 4, static_cast<UINT>(pixels.size()), pixels.data());
    }
    if (FAILED(hr)) break;

    if (disposal == 3) saved = canvas;  // restore to previous: remember the canvas before this frame

    // Draw the frame over the canvas (premultiplied "over"), clipped to the canvas.
    for (UINT y = 0; y < fh && top + y < canvasH; ++y) {
      for (UINT x = 0; x < fw && left + x < canvasW; ++x) {
        const uint8_t* s = &pixels[(static_cast<size_t>(y) * fw + x) * 4];
        uint8_t* d = &canvas[(static_cast<size_t>(top + y) * canvasW + left + x) * 4];
        unsigned a = s[3];
        if (a == 255) {
          d[0] = s[0], d[1] = s[1], d[2] = s[2], d[3] = 255;
        } else if (a > 0) {
          for (int c = 0; c < 4; ++c) d[c] = static_cast<uint8_t>(s[c] + d[c] * (255 - a) / 255);
        }
      }
    }

    ImageData shown;
    if (outW == canvasW && outH == canvasH) {
      shown.width = canvasW;
      shown.height = canvasH;
      shown.bgra = canvas;
    } else if (!ScaleCanvas(factory.Get(), canvas, canvasW, canvasH, outW, outH, &shown)) {
      return fail(L"Scaling an animation frame", E_FAIL);
    }
    result.frames.push_back(std::move(shown));
    result.delays.push_back(GifDelaySeconds(static_cast<int>(delay)));

    if (disposal == 2 && left < canvasW) {  // restore to background: clear the frame's area
      for (UINT y = 0; y < fh && top + y < canvasH; ++y) {
        uint8_t* row = &canvas[(static_cast<size_t>(top + y) * canvasW + left) * 4];
        std::fill(row, row + std::min(fw, canvasW - left) * 4, static_cast<uint8_t>(0));
      }
    } else if (disposal == 3 && !saved.empty()) {
      canvas = saved;
    }
  }
  if (result.frames.empty()) return fail(L"Decoding the animation", hr);
  *out = std::move(result);
  return true;
}

}  // namespace glyphwall
