#include "core/audio/decoder.hpp"

#define STB_VORBIS_HEADER_ONLY
#include <stb_vorbis.c>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace n8v::detail::audio {

namespace {

class VorbisDecoder final : public Decoder {
public:
  stb_vorbis *vorbis = nullptr;
  stb_vorbis_info info{};
  double length = 0.0;
  ~VorbisDecoder() override { stb_vorbis_close(vorbis); }
  int channels() const override { return info.channels; }
  int rate() const override { return (int)info.sample_rate; }
  double duration() const override { return length; }
  int read(float *out, int frames) override { return stb_vorbis_get_samples_float_interleaved(vorbis, info.channels, out, frames * info.channels); }
  bool seek(double seconds) override { return stb_vorbis_seek(vorbis, (unsigned int)std::llround(std::max(0.0, seconds) * info.sample_rate)) != 0; }
};

bool sniffVorbis(const uint8_t *h, size_t n) {
  if (n < 35 || std::memcmp(h, "OggS", 4) != 0) return false;
  for (size_t i = 27; i + 7 <= n; ++i)
    if (!std::memcmp(h + i, "\x01vorbis", 7)) return true;
  return false;
}

std::unique_ptr<Decoder> openVorbis(const std::string &path, std::string &error) {
  int code = 0;
  stb_vorbis *vorbis = stb_vorbis_open_filename(path.c_str(), &code, nullptr);
  if (!vorbis) {
    error = "not an Ogg Vorbis file it can read (error " + std::to_string(code) + ")";
    return nullptr;
  }
  auto d = std::make_unique<VorbisDecoder>();
  d->vorbis = vorbis;
  d->info = stb_vorbis_get_info(vorbis);
  if (d->info.channels <= 0 || d->info.sample_rate == 0) return nullptr;
  d->length = (double)stb_vorbis_stream_length_in_samples(vorbis) / d->info.sample_rate;
  return d;
}

} // namespace

const DecoderModule kVorbisModule{"vorbis", sniffVorbis, openVorbis};

} // namespace n8v::detail::audio
