#include "core/audio/output.hpp"

#include "sdl2_lazy_vars.h"
#include <SDL2/SDL.h>

namespace n8v::detail::audio {

namespace {

class Sdl2Output final : public Output {
public:
  SDL_AudioDeviceID device = 0;
  RenderFn render = nullptr;

  ~Sdl2Output() override {
    if (device) SDL_CloseAudioDevice(device);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
  }

  static void SDLCALL callback(void *userdata, Uint8 *stream, int bytes) {
    auto *self = static_cast<Sdl2Output *>(userdata);
    self->render(reinterpret_cast<float *>(stream), bytes / (int)(2 * sizeof(float)));
  }
};

std::unique_ptr<Output> openSdl2(int rate, RenderFn render, std::string &error) {
  if (!lzy_sdl2_lazy_is_available()) {
    error = "SDL2 isn't installed";
    return nullptr;
  }
  if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
    error = SDL_GetError();
    return nullptr;
  }
  auto output = std::make_unique<Sdl2Output>();
  output->render = render;
  SDL_AudioSpec want{};
  want.freq = rate;
  want.format = AUDIO_F32SYS;
  want.channels = 2;
  want.samples = 1024;
  want.callback = &Sdl2Output::callback;
  want.userdata = output.get();
  output->device = SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0);
  if (!output->device) {
    error = SDL_GetError();
    return nullptr;
  }
  SDL_PauseAudioDevice(output->device, 0);
  return output;
}

} // namespace

const OutputDriver kSdl2Output{"sdl2", openSdl2};

} // namespace n8v::detail::audio
