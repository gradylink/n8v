#include "core/backend.hpp"
#include <cstdlib>
#include <cstring>

#ifdef __EMSCRIPTEN__
#include "backends/html/html_tree_backend.hpp"
#else
#include "renderers/sdl2/sdl2_backend.hpp"
#include "sdl2_lazy_vars.h"
#endif

#ifdef N8V_HAS_GTK4_BACKEND
#include "backends/native_gtk4/gtk4_tree_backend.hpp"
#include "gtk4_lazy_vars.h"
#endif

#ifdef N8V_HAS_QT_BACKEND
#include "backends/native_qt/qt_tree_backend.hpp"
#include "qt6widgets_lazy_vars.h"
#endif

#ifdef N8V_HAS_FTXUI_BACKEND
#include "backends/native_ftxui/ftxui_tree_backend.hpp"
#endif

#ifdef N8V_HAS_WINUI3_BACKEND
#include "backends/native_winui3/winui3_tree_backend.hpp"
#endif

#ifdef N8V_HAS_COCOA_BACKEND
#include "backends/native_cocoa/cocoa_tree_backend.hpp"
#endif

#ifdef _WIN32
#include "core/crash_log.hpp"
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <string>

namespace n8v {
namespace {

class HeadlessBackend final : public Backend {
public:
  bool initialize(int, int, std::string_view) override {
    std::fprintf(stderr, "[n8v] No usable renderer backend found.\n");
    return false;
  }
  bool pumpEvents() override { return false; }
  bool pointerDown() const override { return false; }
  Clay_Dimensions windowSize() const override { return {0, 0}; }
  Clay_Dimensions measureText(std::string_view, FontFamily, uint16_t, bool, bool) const override { return {0, 0}; }
  void beginFrame() override {}
  void present(Clay_RenderCommandArray) override {}
  void setCursor(CursorKind) override {}
  void shutdown() override {}
};

#ifndef __EMSCRIPTEN__
enum class NativeToolkit { Gtk, Qt };

std::string lowercaseEnv(const char *name) {
  const char *value = std::getenv(name);
  std::string out = value ? value : "";
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

NativeToolkit preferredToolkitForDesktop() {
#ifdef _WIN32
  return NativeToolkit::Qt;
#else
  const std::string current = lowercaseEnv("XDG_CURRENT_DESKTOP");
  const std::string session = lowercaseEnv("DESKTOP_SESSION");

  static const char *qtDesktops[] = {"kde", "plasma", "lxqt", "lumina", "dde", "deepin"};
  for (const char *name : qtDesktops) {
    if (current.find(name) != std::string::npos || session.find(name) != std::string::npos) {
      return NativeToolkit::Qt;
    }
  }
  if (lowercaseEnv("KDE_FULL_SESSION") == "true") {
    return NativeToolkit::Qt;
  }
  return NativeToolkit::Gtk;
#endif
}

std::unique_ptr<Backend> tryGtk4Backend() {
#ifdef N8V_HAS_GTK4_BACKEND
  if (lzy_gtk4_lazy_is_available()) {
    return detail::makeGtk4TreeBackend();
  }
#endif
  return nullptr;
}

std::unique_ptr<Backend> tryQtBackend() {
#ifdef N8V_HAS_QT_BACKEND
  if (lzy_qt6widgets_lazy_is_available()) {
    return detail::makeQtTreeBackend();
  }
#endif
  return nullptr;
}

std::unique_ptr<Backend> tryCocoaBackend() {
#ifdef N8V_HAS_COCOA_BACKEND
  if (detail::cocoaAvailable()) {
    return detail::makeCocoaTreeBackend();
  }
#endif
  return nullptr;
}

std::unique_ptr<Backend> tryWinUI3Backend() {
#ifdef N8V_HAS_WINUI3_BACKEND
  if (detail::winui3Available()) {
    return detail::makeWinUI3TreeBackend();
  }
#endif
  return nullptr;
}
#endif

std::unique_ptr<Backend> selectBackend() {
#ifdef __EMSCRIPTEN__
  return detail::makeHtmlTreeBackend();
#else
#ifdef _WIN32
  detail::installCrashHandlers();
#endif
  const char *preferredBackend = std::getenv("N8V_BACKEND");

  const auto is = [&](const char *a, const char *b) { return preferredBackend && (std::strcmp(preferredBackend, a) == 0 || std::strcmp(preferredBackend, b) == 0); };

  const auto automatic = []() -> std::unique_ptr<Backend> {
    if (auto backend = tryWinUI3Backend()) {
      return backend;
    }
    if (auto backend = tryCocoaBackend()) {
      return backend;
    }
    const bool qtFirst = preferredToolkitForDesktop() == NativeToolkit::Qt;
    if (auto backend = qtFirst ? tryQtBackend() : tryGtk4Backend()) {
      return backend;
    }
    if (auto backend = qtFirst ? tryGtk4Backend() : tryQtBackend()) {
      return backend;
    }
    return nullptr;
  };

  if (!preferredBackend) {
    if (auto backend = automatic()) {
      return backend;
    }
  } else if (is("gtk", "gtk4")) {
    if (auto backend = tryGtk4Backend()) {
      return backend;
    }
  } else if (is("qt", "qt6")) {
    if (auto backend = tryQtBackend()) {
      return backend;
    }
  } else if (is("winui3", "winui")) {
    if (auto backend = tryWinUI3Backend()) {
      return backend;
    }
  } else if (is("cocoa", "appkit") || is("macos", "mac")) {
    if (auto backend = tryCocoaBackend()) {
      return backend;
    }
  }
#ifdef N8V_HAS_FTXUI_BACKEND
  if (preferredBackend && (std::strcmp(preferredBackend, "tui") == 0 || std::strcmp(preferredBackend, "ftxui") == 0)) {
    return detail::makeFtxuiTreeBackend();
  }
#endif
  const bool wantsSdl2 = preferredBackend && std::strcmp(preferredBackend, "sdl2") == 0;
  if (wantsSdl2 && lzy_sdl2_lazy_is_available()) {
    return detail::makeSdl2Backend();
  }
  if (preferredBackend && !wantsSdl2) {
    std::fprintf(stderr, "[n8v] The \"%s\" backend is not available; choosing one automatically.\n", preferredBackend);
    if (auto backend = automatic()) {
      return backend;
    }
  } else if (wantsSdl2) {
    std::fprintf(stderr, "[n8v] SDL2 could not be loaded; choosing a backend automatically.\n");
    if (auto backend = automatic()) {
      return backend;
    }
  }
  if (lzy_sdl2_lazy_is_available()) {
    return detail::makeSdl2Backend();
  }
  return std::make_unique<HeadlessBackend>();
#endif
}

} // namespace

namespace {

std::unique_ptr<Backend> &backendSlot() {
  static std::unique_ptr<Backend> backend = selectBackend();
  return backend;
}

} // namespace

Backend &activeBackend() { return *backendSlot(); }

namespace detail {

bool switchToBuiltInBackend() {
#ifdef __EMSCRIPTEN__
  return false;
#else
  std::unique_ptr<Backend> &slot = backendSlot();
  if (!slot || slot->isBuiltIn() || !lzy_sdl2_lazy_is_available()) return false;
  std::fprintf(stderr, "[n8v] the native backend could not start; using the built-in renderer\n");
  slot = detail::makeSdl2Backend();
  return slot != nullptr;
#endif
}

} // namespace detail

} // namespace n8v
