#pragma once

#include <memory>
#include <string>

namespace n8v::detail::audio {

using RenderFn = void (*)(float *stereo, int frames);

class Output {
public:
  virtual ~Output() = default;
};

struct OutputDriver {
  const char *name;
  std::unique_ptr<Output> (*open)(int rate, RenderFn render, std::string &error);
};

std::unique_ptr<Output> openOutput(int rate, RenderFn render, std::string &error);

#ifndef __EMSCRIPTEN__
extern const OutputDriver kSdl2Output;
#endif
extern const OutputDriver kNullOutput;

} // namespace n8v::detail::audio
