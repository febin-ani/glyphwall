#pragma once
// Video wallpaper source: decodes a video file with Media Foundation on a worker thread and hands frames to
// the render loop as they come due. Loops forever. Audio is ignored.
#include <windows.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace glyphwall {

struct VideoFrame {
  double time = 0.0;  // seconds on the player's looping timeline
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> bgra;  // BGRX8, row-major, tightly packed
};

class VideoPlayer {
 public:
  VideoPlayer() = default;
  VideoPlayer(const VideoPlayer&) = delete;
  VideoPlayer& operator=(const VideoPlayer&) = delete;
  ~VideoPlayer();

  // Opens the file and starts decoding. Frames are scaled so no side exceeds `maxSide`. Blocks until the file
  // is open (or has failed), at most a few seconds. MFStartup must have been called.
  bool Open(const std::wstring& path, uint32_t maxSide, std::wstring* error);

  // If a newer frame is due at `mediaTime` (seconds since playback started, paused whenever the caller stops
  // advancing it), moves it into `out` and returns true. Frames that are already late are skipped.
  bool Acquire(double mediaTime, VideoFrame* out);

  // Reports (once) an error that stopped decoding after the file opened.
  bool Failed(std::wstring* message);

 private:
  void Run(std::wstring path, uint32_t maxSide);
  void Fail(const std::wstring& message);

  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<VideoFrame> queue_;
  std::vector<std::vector<uint8_t>> spare_;  // recycled frame buffers
  bool stop_ = false;
  bool opened_ = false;
  bool finished_ = false;  // open attempt done (opened_ tells how it went)
  std::wstring error_;
};

}  // namespace glyphwall
