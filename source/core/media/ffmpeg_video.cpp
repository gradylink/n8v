#include "core/media/ffmpeg_video.hpp"

#include "core/audio/player.hpp"
#include "core/media/video_source.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace n8v::detail {

namespace {

using Clock = std::chrono::steady_clock;

constexpr double kStalledAudio = 0.5;

double seconds(Clock::duration d) { return std::chrono::duration<double>(d).count(); }

} // namespace

struct FfmpegVideoState {
  std::mutex m;
  std::condition_variable cv;
  std::atomic<bool> stop{false};
  std::shared_ptr<audio::Player> sound;

  bool running = false;
  double clockPos = 0.0;
  Clock::time_point clockAt = Clock::now();
  double audioPos = -1.0;
  Clock::time_point audioMovedAt = Clock::now();

  bool hasSeek = false;
  double seekTo = 0.0;

  bool loop = false;
  bool failed = false;
  bool shown = false;
  bool videoDone = false;
  double duration = 0.0;

  VideoFrame frame;
  uint64_t serial = 0;
  uint64_t taken = 0;
  std::atomic<int> maxWidth{0};
  std::atomic<int> maxHeight{0};

  double clock() {
    const auto now = Clock::now();
    if (sound && running) {
      const audio::PlayerStatus a = sound->status();
      if (!a.failed && a.playing && !a.ended) {
        if (a.position != audioPos) {
          audioPos = a.position;
          audioMovedAt = now;
          clockPos = a.position;
          clockAt = now;
          return clockPos;
        }
        if (!a.loaded || seconds(now - audioMovedAt) < kStalledAudio) {
          clockAt = now;
          return clockPos;
        }
      }
    }
    if (!running) return clockPos;
    return clockPos + seconds(now - clockAt);
  }

  void restartClock(double position) {
    clockPos = position;
    clockAt = audioMovedAt = Clock::now();
    audioPos = -1.0;
  }

  bool ended() {
    if (!videoDone) return false;
    if (sound) {
      const audio::PlayerStatus a = sound->status();
      if (!a.failed && a.loaded && !a.ended && a.playing) return false;
    }
    return true;
  }
};

FfmpegVideo::FfmpegVideo(std::shared_ptr<FfmpegVideoState> state) : state_(std::move(state)) {}

#ifndef N8V_HAVE_FFMPEG

bool FfmpegVideo::available() { return false; }
std::unique_ptr<FfmpegVideo> FfmpegVideo::open(const FfmpegVideoOptions &) { return nullptr; }

#else

namespace {

void publish(FfmpegVideoState &s, VideoSource &source) {
  VideoFrame converted;
  if (!source.convert(converted, s.maxWidth.load(), s.maxHeight.load())) return;
  std::lock_guard<std::mutex> lock(s.m);
  s.frame = std::move(converted);
  ++s.serial;
  s.shown = true;
}

void decodeThread(std::shared_ptr<FfmpegVideoState> state, std::string url) {
  FfmpegVideoState &s = *state;
  VideoSource source(s.stop);
  if (!source.open(url)) {
    std::lock_guard<std::mutex> lock(s.m);
    s.failed = true;
    s.videoDone = true;
    return;
  }
  {
    std::lock_guard<std::mutex> lock(s.m);
    s.duration = source.duration();
  }

  bool showNext = true;
  double skipUntil = -1.0;
  Clock::time_point lastShown = Clock::now();

  for (;;) {
    {
      std::unique_lock<std::mutex> lock(s.m);
      if (s.stop.load()) return;
      if (s.hasSeek) {
        const double target = s.seekTo;
        s.hasSeek = false;
        s.videoDone = false;
        lock.unlock();
        source.seek(target);
        skipUntil = target;
        showNext = true;
        continue;
      }
    }

    const VideoSource::Step step = source.next();
    if (step != VideoSource::Step::Frame) {
      std::unique_lock<std::mutex> lock(s.m);
      s.videoDone = true;
      if (step == VideoSource::Step::Error && !s.shown) s.failed = true;
      s.cv.wait(lock, [&] { return s.stop.load() || s.hasSeek; });
      continue;
    }

    double pts = 0.0, length = 0.0;
    source.timing(pts, length);
    if (length <= 0.0) length = source.fallbackDuration();
    if (skipUntil >= 0.0 && pts + length <= skipUntil) continue;
    skipUntil = -1.0;

    if (showNext) {
      showNext = false;
      publish(s, source);
      lastShown = Clock::now();
      continue;
    }

    bool interrupted = false;
    double late = 0.0;
    {
      std::unique_lock<std::mutex> lock(s.m);
      for (;;) {
        if (s.stop.load()) return;
        if (s.hasSeek) {
          interrupted = true;
          break;
        }
        const double now = s.clock();
        if (now >= pts) {
          late = now - pts;
          break;
        }
        s.cv.wait_for(lock, std::chrono::duration<double>(std::min(pts - now, 0.02)));
      }
    }
    if (interrupted) continue;
    if (late > length * 2.0 && Clock::now() - lastShown < std::chrono::milliseconds(250)) continue;
    publish(s, source);
    lastShown = Clock::now();
  }
}

} // namespace

bool FfmpegVideo::available() { return AnimatedVideo::available(); }

std::unique_ptr<FfmpegVideo> FfmpegVideo::open(const FfmpegVideoOptions &options) {
  if (!available() || options.source.empty()) return nullptr;
  auto state = std::make_shared<FfmpegVideoState>();
  state->loop = options.loop;
  audio::PlayerOptions sound;
  sound.source = options.source;
  sound.muted = options.muted;
  state->sound = audio::Player::open(sound);
  try {
    std::thread(decodeThread, state, options.source).detach();
  } catch (...) {
    return nullptr;
  }
  std::unique_ptr<FfmpegVideo> video(new FfmpegVideo(std::move(state)));
  if (options.autoplay) video->play();
  return video;
}

#endif

FfmpegVideo::~FfmpegVideo() {
  if (!state_) return;
  if (state_->sound) state_->sound->pause();
  {
    std::lock_guard<std::mutex> lock(state_->m);
    state_->stop.store(true);
  }
  state_->cv.notify_all();
}

void FfmpegVideo::update() {
  FfmpegVideoState &s = *state_;
  bool restart = false;
  {
    std::lock_guard<std::mutex> lock(s.m);
    if (!s.running || !s.ended()) return;
    s.clockPos = std::max(s.clockPos, s.duration);
    s.running = false;
    restart = s.loop && !s.failed;
  }
  if (s.sound) s.sound->pause();
  if (restart) {
    seek(0.0);
    play();
  }
}

bool FfmpegVideo::takeFrame(VideoFrame &out) {
  std::lock_guard<std::mutex> lock(state_->m);
  if (state_->serial == state_->taken) return false;
  out = std::move(state_->frame);
  state_->frame = VideoFrame{};
  state_->taken = state_->serial;
  return true;
}

FfmpegVideoStatus FfmpegVideo::status() const {
  FfmpegVideoState &s = *state_;
  std::lock_guard<std::mutex> lock(s.m);
  FfmpegVideoStatus status;
  status.failed = s.failed;
  status.loaded = s.shown;
  status.duration = s.duration;
  if (s.sound) {
    const audio::PlayerStatus a = s.sound->status();
    if (!a.failed) status.duration = std::max(status.duration, a.duration);
  }
  status.ended = !s.running && s.ended();
  status.playing = s.running;
  status.position = status.ended ? status.duration : s.clock();
  if (status.duration > 0.0) status.position = std::clamp(status.position, 0.0, status.duration);
  return status;
}

bool FfmpegVideo::hasAudio() const {
  if (!state_->sound) return false;
  const audio::PlayerStatus a = state_->sound->status();
  return a.loaded && !a.failed;
}

void FfmpegVideo::play() {
  FfmpegVideoState &s = *state_;
  bool fromStart = false;
  {
    std::lock_guard<std::mutex> lock(s.m);
    if (s.failed || s.running) return;
    fromStart = s.ended();
  }
  if (fromStart) seek(0.0);
  {
    std::lock_guard<std::mutex> lock(s.m);
    s.running = true;
    s.restartClock(s.clockPos);
  }
  if (s.sound) s.sound->play();
  s.cv.notify_all();
}

void FfmpegVideo::pause() {
  FfmpegVideoState &s = *state_;
  {
    std::lock_guard<std::mutex> lock(s.m);
    if (!s.running) return;
    s.clockPos = s.clock();
    s.running = false;
  }
  if (s.sound) s.sound->pause();
  s.cv.notify_all();
}

void FfmpegVideo::seek(double target) {
  FfmpegVideoState &s = *state_;
  target = std::max(0.0, target);
  {
    std::lock_guard<std::mutex> lock(s.m);
    s.hasSeek = true;
    s.seekTo = target;
    s.videoDone = false;
    s.restartClock(target);
  }
  if (s.sound) s.sound->seek(target);
  s.cv.notify_all();
}

void FfmpegVideo::setMuted(bool muted) {
  if (state_->sound) state_->sound->setMuted(muted);
}

void FfmpegVideo::setLoop(bool loop) {
  std::lock_guard<std::mutex> lock(state_->m);
  state_->loop = loop;
}

void FfmpegVideo::setMaxSize(int width, int height) {
  state_->maxWidth.store(width);
  state_->maxHeight.store(height);
}

} // namespace n8v::detail
