#pragma once

#include <memory>
#include <string>

namespace n8v::detail::audio {

struct PlayerOptions {
  std::string source;
  bool loop = false;
  bool autoplay = false;
  bool muted = false;
};

struct PlayerStatus {
  bool loaded = false;
  bool playing = false;
  bool ended = false;
  bool failed = false;
  double position = 0.0;
  double duration = 0.0;
  std::string error;
};

struct PlayerState;

class Player {
public:
  static std::unique_ptr<Player> open(const PlayerOptions &options);
  ~Player();
  Player(const Player &) = delete;
  Player &operator=(const Player &) = delete;

  void play();
  void pause();
  void seek(double seconds);
  void setMuted(bool muted);
  void setVolume(double volume);
  void setLoop(bool loop);
  PlayerStatus status() const;

private:
  explicit Player(std::shared_ptr<PlayerState> state);
  std::shared_ptr<PlayerState> state_;
  bool registered_ = false;
};

} // namespace n8v::detail::audio
