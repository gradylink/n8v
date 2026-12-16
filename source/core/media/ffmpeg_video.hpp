#pragma once

#include "core/media/animated_video.hpp"

#include <memory>
#include <string>

namespace n8v::detail {

struct FfmpegVideoState;

struct FfmpegVideoOptions {
  std::string source;
  bool loop = false;
  bool autoplay = false;
  bool muted = false;
};

struct FfmpegVideoStatus {
  bool loaded = false;
  bool playing = false;
  bool ended = false;
  bool failed = false;
  double position = 0.0;
  double duration = 0.0;
};

class FfmpegVideo {
public:
  static bool available();
  static std::unique_ptr<FfmpegVideo> open(const FfmpegVideoOptions &options);

  ~FfmpegVideo();
  FfmpegVideo(const FfmpegVideo &) = delete;
  FfmpegVideo &operator=(const FfmpegVideo &) = delete;

  void update();
  bool takeFrame(VideoFrame &out);
  FfmpegVideoStatus status() const;
  bool hasAudio() const;

  void play();
  void pause();
  void seek(double seconds);
  void setMuted(bool muted);
  void setLoop(bool loop);
  void setMaxSize(int width, int height);

private:
  explicit FfmpegVideo(std::shared_ptr<FfmpegVideoState> state);
  std::shared_ptr<FfmpegVideoState> state_;
};

} // namespace n8v::detail
