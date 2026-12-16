#pragma once

#include "core/media/animated_video.hpp"

#include <atomic>
#include <memory>
#include <string>

namespace n8v::detail {

class VideoSource {
public:
  enum class Step { Frame, Eof, Error };

  explicit VideoSource(const std::atomic<bool> &stop);
  ~VideoSource();
  VideoSource(const VideoSource &) = delete;
  VideoSource &operator=(const VideoSource &) = delete;

  bool open(const std::string &url);
  void close();
  bool reopen();
  bool rewind();
  bool seek(double seconds);

  Step next();
  void timing(double &pts, double &duration);
  double fallbackDuration() const;
  double duration() const;
  bool convert(VideoFrame &out, int maxWidth, int maxHeight);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace n8v::detail
