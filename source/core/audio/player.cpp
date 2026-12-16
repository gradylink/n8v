#include "core/audio/player.hpp"

#include "core/audio/decoder.hpp"
#include "core/audio/mixer.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace n8v::detail::audio {

namespace {

constexpr int kAheadFrames = kMixRate / 4;
constexpr int kChunkFrames = 1024;

class Resampler {
public:
  Resampler(int rate, int channels) : step_((double)rate / kMixRate), channels_(channels) {}

  void reset() {
    position_ = 0.0;
    primed_ = false;
  }

  void process(const float *in, int frames, std::vector<float> &out) {
    if (frames <= 0) return;
    stereo_.resize((size_t)(frames + 1) * 2);
    if (!primed_) {
      previous_[0] = left(in, 0);
      previous_[1] = right(in, 0);
      primed_ = true;
    }
    stereo_[0] = previous_[0];
    stereo_[1] = previous_[1];
    for (int i = 0; i < frames; ++i) {
      stereo_[(size_t)(i + 1) * 2] = left(in, i);
      stereo_[(size_t)(i + 1) * 2 + 1] = right(in, i);
    }
    while (position_ < (double)frames) {
      const auto i = (size_t)position_;
      const float f = (float)(position_ - (double)i);
      out.push_back(stereo_[i * 2] + (stereo_[(i + 1) * 2] - stereo_[i * 2]) * f);
      out.push_back(stereo_[i * 2 + 1] + (stereo_[(i + 1) * 2 + 1] - stereo_[i * 2 + 1]) * f);
      position_ += step_;
    }
    position_ -= (double)frames;
    previous_[0] = stereo_[(size_t)frames * 2];
    previous_[1] = stereo_[(size_t)frames * 2 + 1];
  }

private:
  float left(const float *in, int i) const { return in[(size_t)i * channels_]; }
  float right(const float *in, int i) const { return channels_ > 1 ? in[(size_t)i * channels_ + 1] : in[(size_t)i * channels_]; }

  double step_;
  int channels_;
  double position_ = 0.0;
  bool primed_ = false;
  float previous_[2] = {};
  std::vector<float> stereo_;
};

} // namespace

struct PlayerState final : Voice {
  std::mutex m;
  std::condition_variable cv;
  bool stop = false;

  std::vector<float> ring = std::vector<float>((size_t)(kAheadFrames + kChunkFrames * 8) * 2);
  size_t ringStart = 0;
  size_t ringFrames = 0;

  bool hasSeek = false;
  double seekTo = 0.0;
  bool loop = false;
  bool playing = false;
  bool ended = false;
  bool loaded = false;
  bool failed = false;
  bool decoderDone = false;
  std::string error;
  double duration = 0.0;
  double base = 0.0;
  uint64_t heard = 0;

  std::atomic<float> volume{1.0f};
  std::atomic<bool> muted{false};

  size_t capacity() const { return ring.size() / 2; }

  void push(const std::vector<float> &stereo) {
    const size_t frames = stereo.size() / 2;
    for (size_t i = 0; i < frames && ringFrames < capacity(); ++i) {
      const size_t at = (ringStart + ringFrames) % capacity();
      ring[at * 2] = stereo[i * 2];
      ring[at * 2 + 1] = stereo[i * 2 + 1];
      ++ringFrames;
    }
  }

  void mix(float *stereo, int frames) override {
    std::unique_lock<std::mutex> lock(m);
    if (!playing) return;
    const float gain = muted.load() ? 0.0f : volume.load();
    const size_t n = std::min(ringFrames, (size_t)frames);
    for (size_t i = 0; i < n; ++i) {
      const size_t at = (ringStart + i) % capacity();
      stereo[i * 2] += ring[at * 2] * gain;
      stereo[i * 2 + 1] += ring[at * 2 + 1] * gain;
    }
    ringStart = (ringStart + n) % capacity();
    ringFrames -= n;
    heard += n;
    if (ringFrames == 0 && decoderDone && !hasSeek) {
      playing = false;
      ended = true;
    }
    lock.unlock();
    cv.notify_one();
  }
};

namespace {

void decode(std::shared_ptr<PlayerState> s, std::string source) {
  std::string error;
  std::unique_ptr<Decoder> decoder = openDecoder(source, error);
  {
    std::lock_guard<std::mutex> lock(s->m);
    if (!decoder) {
      s->failed = true;
      s->error = error;
      s->playing = false;
      return;
    }
    s->loaded = true;
    s->duration = decoder->duration();
  }

  Resampler resampler(decoder->rate(), decoder->channels());
  std::vector<float> in((size_t)kChunkFrames * decoder->channels());
  std::vector<float> out;
  for (;;) {
    double seekTo = -1.0;
    bool loop = false;
    {
      std::unique_lock<std::mutex> lock(s->m);
      s->cv.wait(lock, [&] { return s->stop || s->hasSeek || (!s->decoderDone && s->ringFrames < (size_t)kAheadFrames); });
      if (s->stop) return;
      if (s->hasSeek) {
        seekTo = s->seekTo;
        s->hasSeek = false;
      }
      loop = s->loop;
    }

    if (seekTo >= 0.0) {
      const bool ok = decoder->seek(seekTo);
      resampler.reset();
      std::lock_guard<std::mutex> lock(s->m);
      s->ringStart = s->ringFrames = 0;
      s->heard = 0;
      s->base = ok ? seekTo : 0.0;
      s->decoderDone = false;
      s->ended = false;
      continue;
    }

    const int got = decoder->read(in.data(), kChunkFrames);
    if (got <= 0) {
      if (loop && decoder->seek(0.0)) continue;
      std::lock_guard<std::mutex> lock(s->m);
      s->decoderDone = true;
      continue;
    }
    out.clear();
    resampler.process(in.data(), got, out);
    std::lock_guard<std::mutex> lock(s->m);
    s->push(out);
  }
}

} // namespace

Player::Player(std::shared_ptr<PlayerState> state) : state_(std::move(state)) {}

std::unique_ptr<Player> Player::open(const PlayerOptions &options) {
  auto state = std::make_shared<PlayerState>();
  state->loop = options.loop;
  state->muted = options.muted;
  std::thread(decode, state, options.source).detach();
  std::unique_ptr<Player> player(new Player(state));
  if (options.autoplay) player->play();
  return player;
}

Player::~Player() {
  if (registered_) removeVoice(state_.get());
  {
    std::lock_guard<std::mutex> lock(state_->m);
    state_->stop = true;
  }
  state_->cv.notify_all();
}

void Player::play() {
  if (!registered_) registered_ = addVoice(state_.get());
  {
    std::lock_guard<std::mutex> lock(state_->m);
    if (state_->failed) return;
    if (state_->ended) {
      state_->hasSeek = true;
      state_->seekTo = 0.0;
      state_->ended = false;
    }
    state_->playing = true;
  }
  state_->cv.notify_all();
}

void Player::pause() {
  std::lock_guard<std::mutex> lock(state_->m);
  state_->playing = false;
}

void Player::seek(double seconds) {
  {
    std::lock_guard<std::mutex> lock(state_->m);
    state_->hasSeek = true;
    state_->seekTo = std::max(0.0, seconds);
    state_->base = state_->seekTo;
    state_->heard = 0;
    state_->ringStart = state_->ringFrames = 0;
    state_->ended = false;
  }
  state_->cv.notify_all();
}

void Player::setMuted(bool muted) { state_->muted = muted; }

void Player::setVolume(double volume) { state_->volume = (float)std::clamp(volume, 0.0, 1.0); }

void Player::setLoop(bool loop) {
  {
    std::lock_guard<std::mutex> lock(state_->m);
    state_->loop = loop;
  }
  state_->cv.notify_all();
}

PlayerStatus Player::status() const {
  std::lock_guard<std::mutex> lock(state_->m);
  PlayerStatus s;
  s.loaded = state_->loaded;
  s.playing = state_->playing;
  s.ended = state_->ended;
  s.failed = state_->failed;
  s.error = state_->error;
  s.duration = state_->duration;
  double position = state_->base + (double)state_->heard / kMixRate;
  if (state_->loop && state_->duration > 0.0) position = std::fmod(position, state_->duration);
  s.position = s.duration > 0.0 ? std::min(position, s.duration) : position;
  if (s.ended) s.position = s.duration;
  return s;
}

} // namespace n8v::detail::audio
