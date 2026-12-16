#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace n8v::detail::audio {

class Decoder {
public:
  virtual ~Decoder() = default;
  virtual int channels() const = 0;
  virtual int rate() const = 0;
  /** Zero when the length isn't known (a live stream). */
  virtual double duration() const { return 0.0; }
  virtual int read(float *out, int frames) = 0;
  virtual bool seek(double seconds) = 0;
};

struct DecoderModule {
  const char *name;
  bool (*sniff)(const uint8_t *head, size_t size);
  std::unique_ptr<Decoder> (*open)(const std::string &source, std::string &error);
};

std::unique_ptr<Decoder> openDecoder(const std::string &source, std::string &error);

extern const DecoderModule kWavModule;
extern const DecoderModule kMp3Module;
extern const DecoderModule kFlacModule;
extern const DecoderModule kVorbisModule;
#ifdef N8V_HAVE_FFMPEG
extern const DecoderModule kFfmpegModule;
#endif

} // namespace n8v::detail::audio
