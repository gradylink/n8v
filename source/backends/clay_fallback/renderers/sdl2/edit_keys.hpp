#pragma once

#include <SDL2/SDL.h>

namespace n8v::detail {

struct EditKeys {
  bool shift = false;
  bool shortcut = false;
  bool word = false;
  bool line = false;
  bool ctrlLike = false;
  bool alt = false;

  explicit EditKeys(const SDL_Keysym &keysym) {
    const bool ctrl = (keysym.mod & KMOD_CTRL) != 0;
    const bool gui = (keysym.mod & KMOD_GUI) != 0;
    shift = (keysym.mod & KMOD_SHIFT) != 0;
    alt = (keysym.mod & KMOD_ALT) != 0;
#ifdef __APPLE__
    shortcut = gui;
    word = alt;
    line = gui;
    ctrlLike = ctrl || gui;
#else
    (void)gui;
    shortcut = ctrl;
    word = ctrl;
    line = false;
    ctrlLike = ctrl;
#endif
  }
};

} // namespace n8v::detail
