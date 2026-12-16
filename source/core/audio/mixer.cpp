#include "core/audio/mixer.hpp"

#include "core/audio/output.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace n8v::detail::audio {

namespace {

std::mutex g_voicesMutex;
std::vector<Voice *> g_voices;

std::mutex g_outputMutex;
std::unique_ptr<Output> g_output;
bool g_opening = false;

void render(float *stereo, int frames) {
  std::memset(stereo, 0, sizeof(float) * 2 * (size_t)frames);
  std::lock_guard<std::mutex> lock(g_voicesMutex);
  for (Voice *voice : g_voices) voice->mix(stereo, frames);
  for (int i = 0; i < frames * 2; ++i) stereo[i] = std::clamp(stereo[i], -1.0f, 1.0f);
}

bool anyVoices() {
  std::lock_guard<std::mutex> lock(g_voicesMutex);
  return !g_voices.empty();
}

void openInBackground() {
  std::thread([] {
    std::string error;
    std::unique_ptr<Output> output = openOutput(kMixRate, render, error);
    if (!output) std::fprintf(stderr, "[n8v] audio: no sound output (%s)\n", error.c_str());
    std::unique_ptr<Output> unwanted;
    {
      std::lock_guard<std::mutex> lock(g_outputMutex);
      g_opening = false;
      if (anyVoices()) g_output = std::move(output);
      else unwanted = std::move(output);
    }
  }).detach();
}

} // namespace

bool addVoice(Voice *voice) {
  {
    std::lock_guard<std::mutex> lock(g_voicesMutex);
    if (std::find(g_voices.begin(), g_voices.end(), voice) == g_voices.end()) g_voices.push_back(voice);
  }
  std::lock_guard<std::mutex> lock(g_outputMutex);
  if (!g_output && !g_opening) {
    g_opening = true;
    openInBackground();
  }
  return true;
}

void removeVoice(Voice *voice) {
  {
    std::lock_guard<std::mutex> lock(g_voicesMutex);
    g_voices.erase(std::remove(g_voices.begin(), g_voices.end(), voice), g_voices.end());
    if (!g_voices.empty()) return;
  }
  std::unique_ptr<Output> closing;
  {
    std::lock_guard<std::mutex> lock(g_outputMutex);
    if (!anyVoices()) closing = std::move(g_output);
  }
  if (closing) std::thread([output = std::move(closing)]() mutable { output.reset(); }).detach();
}

} // namespace n8v::detail::audio
