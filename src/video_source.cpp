#include "video_source.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace glyphwall {

using Microsoft::WRL::ComPtr;

namespace {

constexpr DWORD kVideoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr size_t kQueueDepth = 3;

std::wstring HrMessage(const wchar_t* step, HRESULT hr) {
  wchar_t buffer[200];
  swprintf(buffer, 200, L"%ls failed (0x%08lX)", step, static_cast<unsigned long>(hr));
  return buffer;
}

struct Format {
  UINT32 width = 0;
  UINT32 height = 0;
  LONG stride = 0;
};

bool ReadFormat(IMFSourceReader* reader, Format* out) {
  ComPtr<IMFMediaType> type;
  if (FAILED(reader->GetCurrentMediaType(kVideoStream, &type))) return false;
  UINT64 size = 0;
  if (FAILED(type->GetUINT64(MF_MT_FRAME_SIZE, &size))) return false;
  out->width = static_cast<UINT32>(size >> 32);
  out->height = static_cast<UINT32>(size & 0xFFFFFFFFu);
  UINT32 stride = 0;
  out->stride = SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)) ? static_cast<LONG>(stride)
                                                                         : static_cast<LONG>(out->width * 4);
  return out->width > 0 && out->height > 0;
}

// Copies one RGB32 sample into a tightly packed buffer. Handles padded and bottom-up layouts.
bool CopySample(IMFSample* sample, const Format& format, std::vector<uint8_t>* out) {
  ComPtr<IMFMediaBuffer> buffer;
  if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) return false;
  const size_t row = static_cast<size_t>(format.width) * 4;
  out->resize(row * format.height);

  ComPtr<IMF2DBuffer> buffer2d;
  BYTE* scan0 = nullptr;
  LONG pitch = 0;
  if (SUCCEEDED(buffer.As(&buffer2d)) && SUCCEEDED(buffer2d->Lock2D(&scan0, &pitch))) {
    for (UINT32 y = 0; y < format.height; ++y) std::memcpy(&(*out)[y * row], scan0 + y * pitch, row);
    buffer2d->Unlock2D();
    return true;
  }

  BYTE* data = nullptr;
  DWORD maxLength = 0, length = 0;
  if (FAILED(buffer->Lock(&data, &maxLength, &length))) return false;
  LONG absStride = std::abs(format.stride);
  bool ok = absStride >= static_cast<LONG>(row) && length >= static_cast<DWORD>(absStride) * format.height;
  if (ok) {
    BYTE* first = format.stride < 0 ? data + static_cast<size_t>(absStride) * (format.height - 1) : data;
    for (UINT32 y = 0; y < format.height; ++y) std::memcpy(&(*out)[y * row], first + y * format.stride, row);
  }
  buffer->Unlock();
  return ok;
}

}  // namespace

VideoPlayer::~VideoPlayer() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  wake_.notify_all();
  if (thread_.joinable()) thread_.join();
}

bool VideoPlayer::Open(const std::wstring& path, uint32_t maxSide, std::wstring* error) {
  thread_ = std::thread(&VideoPlayer::Run, this, path, maxSide);
  std::unique_lock<std::mutex> lock(mutex_);
  if (!wake_.wait_for(lock, std::chrono::seconds(10), [&] { return finished_; })) {
    if (error) *error = L"opening the video timed out";
    return false;  // the destructor stops the thread
  }
  if (!opened_ && error) *error = error_;
  return opened_;
}

bool VideoPlayer::Failed(std::wstring* message) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!opened_ || error_.empty()) return false;
  if (message) *message = error_;
  error_.clear();
  return true;
}

void VideoPlayer::Fail(const std::wstring& message) {
  std::lock_guard<std::mutex> lock(mutex_);
  error_ = message;
  finished_ = true;
  wake_.notify_all();
}

bool VideoPlayer::Acquire(double mediaTime, VideoFrame* out) {
  bool got = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    while (!queue_.empty() && queue_.front().time <= mediaTime) {
      if (!out->bgra.empty() && spare_.size() < kQueueDepth + 1) spare_.push_back(std::move(out->bgra));
      *out = std::move(queue_.front());
      queue_.pop_front();
      got = true;
    }
  }
  if (got) wake_.notify_all();
  return got;
}

void VideoPlayer::Run(std::wstring path, uint32_t maxSide) {
  bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
  [&] {
    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 1);
    // Advanced processing gives colour conversion and scaling in the reader itself.
    if (SUCCEEDED(hr)) hr = attributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    ComPtr<IMFSourceReader> reader;
    if (SUCCEEDED(hr)) hr = MFCreateSourceReaderFromURL(path.c_str(), attributes.Get(), &reader);
    if (FAILED(hr)) return Fail(HrMessage(L"Opening the video", hr));

    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    hr = reader->SetStreamSelection(kVideoStream, TRUE);
    if (FAILED(hr)) return Fail(L"The file has no video stream");

    ComPtr<IMFMediaType> native;
    UINT64 nativeSize = 0;
    hr = reader->GetNativeMediaType(kVideoStream, 0, &native);
    if (SUCCEEDED(hr)) hr = native->GetUINT64(MF_MT_FRAME_SIZE, &nativeSize);
    if (FAILED(hr)) return Fail(HrMessage(L"Reading the video format", hr));
    UINT32 nw = static_cast<UINT32>(nativeSize >> 32), nh = static_cast<UINT32>(nativeSize & 0xFFFFFFFFu);
    double scale = std::min(1.0, static_cast<double>(maxSide) / std::max<UINT32>(1, std::max(nw, nh)));
    UINT32 tw = std::max<UINT32>(2, static_cast<UINT32>(nw * scale) & ~1u);
    UINT32 th = std::max<UINT32>(2, static_cast<UINT32>(nh * scale) & ~1u);

    ComPtr<IMFMediaType> wanted;
    hr = MFCreateMediaType(&wanted);
    if (SUCCEEDED(hr)) hr = wanted->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = wanted->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (SUCCEEDED(hr)) hr = wanted->SetUINT64(MF_MT_FRAME_SIZE, (static_cast<UINT64>(tw) << 32) | th);
    if (SUCCEEDED(hr)) hr = reader->SetCurrentMediaType(kVideoStream, nullptr, wanted.Get());
    if (FAILED(hr) && wanted) {  // some pipelines convert but will not scale
      wanted->DeleteItem(MF_MT_FRAME_SIZE);
      hr = reader->SetCurrentMediaType(kVideoStream, nullptr, wanted.Get());
    }
    if (FAILED(hr)) return Fail(HrMessage(L"Converting the video to RGB", hr));

    Format format;
    if (!ReadFormat(reader.Get(), &format)) return Fail(L"Reading the decoded video size failed");

    double duration = 0.0;
    PROPVARIANT value;
    PropVariantInit(&value);
    if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
                                                   MF_PD_DURATION, &value)) &&
        value.vt == VT_UI8) {
      duration = static_cast<double>(value.uhVal.QuadPart) / 1e7;
    }
    PropVariantClear(&value);

    {
      std::lock_guard<std::mutex> lock(mutex_);
      opened_ = true;
      finished_ = true;
    }
    wake_.notify_all();

    double loopOffset = 0.0;
    double loopEnd = 0.0;  // end of the last frame in this pass, relative to the start of the pass
    bool framesThisPass = false;
    while (true) {
      std::vector<uint8_t> buffer;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        wake_.wait(lock, [&] { return stop_ || queue_.size() < kQueueDepth; });
        if (stop_) return;
        if (!spare_.empty()) {
          buffer = std::move(spare_.back());
          spare_.pop_back();
        }
      }

      DWORD flags = 0;
      LONGLONG timestamp = 0;
      ComPtr<IMFSample> sample;
      hr = reader->ReadSample(kVideoStream, 0, nullptr, &flags, &timestamp, &sample);
      if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR)) {
        std::lock_guard<std::mutex> lock(mutex_);
        error_ = HrMessage(L"Decoding the video", FAILED(hr) ? hr : E_FAIL);
        return;
      }
      if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) ReadFormat(reader.Get(), &format);
      if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
        if (!framesThisPass) {
          std::lock_guard<std::mutex> lock(mutex_);
          error_ = L"The video has no decodable frames";
          return;
        }
        loopOffset += std::max(duration, loopEnd);
        loopEnd = 0.0;
        framesThisPass = false;
        PROPVARIANT start;
        PropVariantInit(&start);
        start.vt = VT_I8;
        start.hVal.QuadPart = 0;
        reader->SetCurrentPosition(GUID_NULL, start);
        continue;
      }
      if (!sample) continue;  // a gap or a format change without data

      VideoFrame frame;
      frame.bgra = std::move(buffer);
      if (!CopySample(sample.Get(), format, &frame.bgra)) continue;
      LONGLONG sampleDuration = 0;
      sample->GetSampleDuration(&sampleDuration);
      double t = static_cast<double>(timestamp) / 1e7;
      loopEnd = std::max(loopEnd, t + (sampleDuration > 0 ? sampleDuration / 1e7 : 1.0 / 30.0));
      frame.time = loopOffset + t;
      frame.width = format.width;
      frame.height = format.height;
      framesThisPass = true;

      std::lock_guard<std::mutex> lock(mutex_);
      queue_.push_back(std::move(frame));
    }
  }();
  if (com) CoUninitialize();
}

}  // namespace glyphwall
