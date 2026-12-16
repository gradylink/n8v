#include "core/audio/decoder.hpp"

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define DRWAV_API static
#define DRWAV_PRIVATE static
#define DR_WAV_IMPLEMENTATION
#include <dr_wav.h>
#define DRMP3_API static
#define DRMP3_PRIVATE static
#define DR_MP3_IMPLEMENTATION
#include <dr_mp3.h>
#define DRFLAC_API static
#define DRFLAC_PRIVATE static
#define DR_FLAC_IMPLEMENTATION
#include <dr_flac.h>
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

namespace n8v::detail::audio {

namespace {

uint64_t frameAt(double seconds, int rate) { return (uint64_t)std::llround(std::max(0.0, seconds) * rate); }

class WavDecoder final : public Decoder {
public:
  drwav wav{};
  ~WavDecoder() override { drwav_uninit(&wav); }
  int channels() const override { return (int)wav.channels; }
  int rate() const override { return (int)wav.sampleRate; }
  double duration() const override { return wav.sampleRate ? (double)wav.totalPCMFrameCount / wav.sampleRate : 0.0; }
  int read(float *out, int frames) override { return (int)drwav_read_pcm_frames_f32(&wav, (drwav_uint64)frames, out); }
  bool seek(double seconds) override { return drwav_seek_to_pcm_frame(&wav, frameAt(seconds, rate())); }
};

class Mp3Decoder final : public Decoder {
public:
  drmp3 mp3{};
  double length = 0.0;
  ~Mp3Decoder() override { drmp3_uninit(&mp3); }
  int channels() const override { return (int)mp3.channels; }
  int rate() const override { return (int)mp3.sampleRate; }
  double duration() const override { return length; }
  int read(float *out, int frames) override { return (int)drmp3_read_pcm_frames_f32(&mp3, (drmp3_uint64)frames, out); }
  bool seek(double seconds) override { return drmp3_seek_to_pcm_frame(&mp3, frameAt(seconds, rate())); }
};

class FlacDecoder final : public Decoder {
public:
  drflac *flac = nullptr;
  ~FlacDecoder() override { drflac_close(flac); }
  int channels() const override { return (int)flac->channels; }
  int rate() const override { return (int)flac->sampleRate; }
  double duration() const override { return flac->sampleRate ? (double)flac->totalPCMFrameCount / flac->sampleRate : 0.0; }
  int read(float *out, int frames) override { return (int)drflac_read_pcm_frames_f32(flac, (drflac_uint64)frames, out); }
  bool seek(double seconds) override { return drflac_seek_to_pcm_frame(flac, frameAt(seconds, rate())); }
};

bool sniffWav(const uint8_t *h, size_t n) { return n >= 12 && (!std::memcmp(h, "RIFF", 4) || !std::memcmp(h, "RF64", 4)) && !std::memcmp(h + 8, "WAVE", 4); }

bool sniffFlac(const uint8_t *h, size_t n) { return n >= 4 && !std::memcmp(h, "fLaC", 4); }

bool sniffMp3(const uint8_t *h, size_t n) {
  if (n >= 3 && !std::memcmp(h, "ID3", 3)) return true;
  return n >= 2 && h[0] == 0xFF && (h[1] & 0xE0) == 0xE0 && (h[1] & 0x06) != 0;
}

std::unique_ptr<Decoder> openWav(const std::string &path, std::string &error) {
  auto d = std::make_unique<WavDecoder>();
  if (!drwav_init_file(&d->wav, path.c_str(), nullptr)) {
    error = "not a WAV file it can read";
    return nullptr;
  }
  if (d->wav.channels == 0 || d->wav.sampleRate == 0) return nullptr;
  return d;
}

std::unique_ptr<Decoder> openMp3(const std::string &path, std::string &error) {
  auto d = std::make_unique<Mp3Decoder>();
  if (!drmp3_init_file(&d->mp3, path.c_str(), nullptr)) {
    error = "not an MP3 file it can read";
    return nullptr;
  }
  if (d->mp3.channels == 0 || d->mp3.sampleRate == 0) return nullptr;
  const drmp3_uint64 frames = drmp3_get_pcm_frame_count(&d->mp3);
  d->length = (double)frames / d->mp3.sampleRate;
  drmp3_seek_to_pcm_frame(&d->mp3, 0);
  return d;
}

std::unique_ptr<Decoder> openFlac(const std::string &path, std::string &error) {
  auto d = std::make_unique<FlacDecoder>();
  d->flac = drflac_open_file(path.c_str(), nullptr);
  if (!d->flac) {
    error = "not a FLAC file it can read";
    return nullptr;
  }
  return d;
}

} // namespace

const DecoderModule kWavModule{"wav", sniffWav, openWav};
const DecoderModule kMp3Module{"mp3", sniffMp3, openMp3};
const DecoderModule kFlacModule{"flac", sniffFlac, openFlac};

} // namespace n8v::detail::audio
