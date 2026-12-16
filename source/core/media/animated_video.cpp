#include "core/media/animated_video.hpp"
#include "core/media/video_source.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>

#ifdef N8V_HAVE_FFMPEG
#include "n8v_ffmpeg_names.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/log.h>
#include <libavutil/rational.h>
#include <libswscale/swscale.h>

int lzy_n8v_avutil_lazy_is_available(void);
int lzy_n8v_avcodec_lazy_is_available(void);
int lzy_n8v_avformat_lazy_is_available(void);
int lzy_n8v_swscale_lazy_is_available(void);
}
#endif

namespace n8v::detail {

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kMaxLiveAnimations = 12;
std::atomic<int> g_liveAnimations{0};

} // namespace

struct AnimatedVideoState {
  std::mutex m;
  std::condition_variable cv;
  std::atomic<bool> stop{false};
  bool paused = false;
  bool failed = false;
  bool running = true;
  VideoFrame frame;
  uint64_t serial = 0;
  uint64_t taken = 0;
};

AnimatedVideo::AnimatedVideo(std::shared_ptr<AnimatedVideoState> state) : state_(std::move(state)) {}

AnimatedVideo::~AnimatedVideo() {
  if (!state_) return;
  {
    std::lock_guard<std::mutex> lock(state_->m);
    state_->stop.store(true);
  }
  state_->cv.notify_all();
}

bool AnimatedVideo::takeFrame(VideoFrame &out) {
  std::lock_guard<std::mutex> lock(state_->m);
  if (state_->serial == state_->taken) return false;
  out = std::move(state_->frame);
  state_->frame = VideoFrame{};
  state_->taken = state_->serial;
  return true;
}

void AnimatedVideo::setPaused(bool paused) {
  {
    std::lock_guard<std::mutex> lock(state_->m);
    if (state_->paused == paused) return;
    state_->paused = paused;
  }
  state_->cv.notify_all();
}

bool AnimatedVideo::failed() const {
  std::lock_guard<std::mutex> lock(state_->m);
  return state_->failed;
}

bool AnimatedVideo::running() const {
  std::lock_guard<std::mutex> lock(state_->m);
  return state_->running;
}

#ifndef N8V_HAVE_FFMPEG

bool AnimatedVideo::available() { return false; }

std::unique_ptr<AnimatedVideo> AnimatedVideo::open(const AnimatedVideoOptions &) { return nullptr; }

#else

namespace {

struct Timing {
  bool valid = false;
  Clock::time_point wall0;
  double pts0 = 0.0;
};

bool paceTo(AnimatedVideoState &s, Timing &tm, double ptsSeconds) {
  for (;;) {
    {
      std::unique_lock<std::mutex> lock(s.m);
      if (s.paused && !s.stop.load()) {
        tm.valid = false;
        s.cv.wait(lock, [&] { return s.stop.load() || !s.paused; });
      }
      if (s.stop.load()) return false;
    }

    const auto now = Clock::now();
    if (!tm.valid) {
      tm.wall0 = now;
      tm.pts0 = ptsSeconds;
      tm.valid = true;
    }
    auto due = tm.wall0 + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(ptsSeconds - tm.pts0));
    if (now > due + std::chrono::milliseconds(250)) {
      tm.wall0 = now;
      tm.pts0 = ptsSeconds;
      return true;
    }
    if (now >= due) return true;

    std::unique_lock<std::mutex> lock(s.m);
    s.cv.wait_until(lock, due, [&] { return s.stop.load() || s.paused; });
  }
}

void publish(AnimatedVideoState &s, VideoFrame &&frame) {
  std::lock_guard<std::mutex> lock(s.m);
  s.frame = std::move(frame);
  ++s.serial;
}

void finish(AnimatedVideoState &s, bool failed) {
  std::lock_guard<std::mutex> lock(s.m);
  s.running = false;
  if (failed) s.failed = true;
}

void decodeThread(std::shared_ptr<AnimatedVideoState> state, AnimatedVideoOptions options, bool counted) {
  AnimatedVideoState &s = *state;
  {
    VideoSource source(s.stop);
    if (!source.open(options.source)) {
      finish(s, true);
    } else {
      Timing timing;
      double lastEnd = 0.0;
      int framesInPass = 0;
      bool shownAny = false;
      bool failed = false;

      for (bool done = false; !done;) {
        switch (source.next()) {
        case VideoSource::Step::Frame: {
          double pts = 0.0, duration = 0.0;
          source.timing(pts, duration);
          if (!paceTo(s, timing, pts)) {
            done = true;
            break;
          }
          VideoFrame converted;
          if (source.convert(converted, options.maxWidth, options.maxHeight)) {
            publish(s, std::move(converted));
            shownAny = true;
          }
          ++framesInPass;
          lastEnd = pts + (duration > 0 ? duration : source.fallbackDuration());
          if (!options.play) done = true;
          break;
        }
        case VideoSource::Step::Error:
          failed = !shownAny;
          done = true;
          break;
        case VideoSource::Step::Eof: {
          if (!options.loop || framesInPass <= 1) {
            done = true;
            break;
          }
          if (!paceTo(s, timing, lastEnd)) {
            done = true;
            break;
          }
          if (!source.rewind() && !source.reopen()) {
            failed = !shownAny;
            done = true;
            break;
          }
          framesInPass = 0;
          timing.valid = false;
          break;
        }
        }
      }
      finish(s, failed);
    }
  }
  if (counted) g_liveAnimations.fetch_sub(1);
}

bool ffmpegAvailableNow() {
  return lzy_n8v_avutil_lazy_is_available() && lzy_n8v_avcodec_lazy_is_available() && lzy_n8v_avformat_lazy_is_available() && lzy_n8v_swscale_lazy_is_available();
}

} // namespace

bool AnimatedVideo::available() {
  static const bool ok = ffmpegAvailableNow();
  return ok;
}

std::unique_ptr<AnimatedVideo> AnimatedVideo::open(const AnimatedVideoOptions &requested) {
  if (!available() || requested.source.empty()) return nullptr;

  static std::once_flag quiet;
  std::call_once(quiet, [] { av_log_set_level(AV_LOG_ERROR); });

  AnimatedVideoOptions options = requested;
  bool counted = false;
  if (options.play) {
    if (g_liveAnimations.fetch_add(1) < kMaxLiveAnimations) {
      counted = true;
    } else {
      g_liveAnimations.fetch_sub(1);
      options.play = false;
    }
  }

  auto state = std::make_shared<AnimatedVideoState>();
  try {
    std::thread(decodeThread, state, std::move(options), counted).detach();
  } catch (...) {
    if (counted) g_liveAnimations.fetch_sub(1);
    return nullptr;
  }
  return std::unique_ptr<AnimatedVideo>(new AnimatedVideo(std::move(state)));
}

#endif // N8V_HAVE_FFMPEG

} // namespace n8v::detail
