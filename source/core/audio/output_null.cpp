#include "core/audio/output.hpp"

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

namespace n8v::detail::audio {

namespace {

class NullOutput final : public Output {
public:
  NullOutput(int rate, RenderFn render) {
    thread_ = std::thread([this, rate, render] {
      constexpr int kFrames = 1024;
      std::vector<float> buffer((size_t)kFrames * 2);
      auto next = std::chrono::steady_clock::now();
      while (!stop_) {
        render(buffer.data(), kFrames);
        next += std::chrono::microseconds((long long)kFrames * 1000000 / rate);
        std::this_thread::sleep_until(next);
      }
    });
  }
  ~NullOutput() override {
    stop_ = true;
    thread_.join();
  }

private:
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

std::unique_ptr<Output> openNull(int rate, RenderFn render, std::string &) { return std::make_unique<NullOutput>(rate, render); }

} // namespace

const OutputDriver kNullOutput{"null", openNull};

} // namespace n8v::detail::audio
