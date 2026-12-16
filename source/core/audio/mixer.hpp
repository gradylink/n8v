#pragma once

namespace n8v::detail::audio {

constexpr int kMixRate = 48000;

class Voice {
public:
  virtual ~Voice() = default;
  virtual void mix(float *stereo, int frames) = 0;
};

bool addVoice(Voice *voice);
void removeVoice(Voice *voice);

} // namespace n8v::detail::audio
