#include "core/audio/output.hpp"

#include <cstdlib>

namespace n8v::detail::audio {

namespace {

const OutputDriver *const kDrivers[] = {
#ifndef __EMSCRIPTEN__
  &kSdl2Output,
#endif
  &kNullOutput,
};

} // namespace

std::unique_ptr<Output> openOutput(int rate, RenderFn render, std::string &error) {
  const char *wanted = std::getenv("N8V_AUDIO_OUTPUT");
  std::string lastError = "no audio output is built in";
  for (const OutputDriver *driver : kDrivers) {
    const bool named = wanted && *wanted;
    if ((named && std::string(wanted) != driver->name) || (!named && driver == &kNullOutput)) continue;
    std::string driverError;
    if (std::unique_ptr<Output> output = driver->open(rate, render, driverError)) return output;
    lastError = std::string(driver->name) + ": " + driverError;
  }
  error = lastError;
  return nullptr;
}

} // namespace n8v::detail::audio
