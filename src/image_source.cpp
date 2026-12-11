#include "image_source.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>

namespace glyphwall {

using Microsoft::WRL::ComPtr;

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

}  // namespace glyphwall
