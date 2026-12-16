#include "core/audio/decoder.hpp"

#include <cstdio>
#include <cstring>

namespace n8v::detail::audio {

namespace {

const DecoderModule *const kModules[] = {
  &kWavModule,
  &kFlacModule,
  &kVorbisModule,
  &kMp3Module,
#ifdef N8V_HAVE_FFMPEG
  &kFfmpegModule,
#endif
};

bool isUrl(const std::string &source) {
  const size_t colon = source.find("://");
  if (colon == std::string::npos || colon == 0) return false;
  for (size_t i = 0; i < colon; ++i) {
    const char c = source[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.')) return false;
  }
  return true;
}

} // namespace

std::unique_ptr<Decoder> openDecoder(const std::string &source, std::string &error) {
  std::string path = source;
  if (path.rfind("file://", 0) == 0) path = path.substr(7);
  const bool remote = isUrl(path);

  uint8_t head[64] = {};
  size_t headSize = 0;
  if (!remote) {
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (!file) {
      error = "can't open " + path;
      return nullptr;
    }
    headSize = std::fread(head, 1, sizeof head, file);
    std::fclose(file);
  }

  std::string lastError;
  for (const DecoderModule *module : kModules) {
    if (module->sniff ? remote || !module->sniff(head, headSize) : false) continue;
    std::string moduleError;
    if (std::unique_ptr<Decoder> decoder = module->open(remote ? source : path, moduleError)) return decoder;
    if (!moduleError.empty()) lastError = std::string(module->name) + ": " + moduleError;
  }
  error = !lastError.empty() ? lastError : remote ? "playing from a URL needs FFmpeg" : "no decoder reads this format";
  return nullptr;
}

} // namespace n8v::detail::audio
