#pragma once

#include <n8v/types.hpp>

#include "core/dialogs/file_dialog.hpp"
#include "core/dialogs/message_dialog.hpp"

#include <clay.h>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace n8v {

namespace detail::tree {
struct TreeOps;
}

struct NativeScrollRequest {
  enum class Kind { Bottom, Top, Left, Right, Offset, Element };
  Kind kind = Kind::Top;
  std::string containerId;
  std::string elementId;
  float x = 0.0f;
  float y = 0.0f;
  float paddingLeft = 0.0f;
  float paddingTop = 0.0f;
};

struct Backend {
  virtual ~Backend() = default;

  /**
   * @param width Initial window width in pixels.
   * @param height Initial window height in pixels.
   * @return Whether initialization succeeded.
   */
  virtual bool initialize(int width, int height, std::string_view title) = 0;
  virtual bool isBuiltIn() const { return false; }

  /**
   * @return Whether the window should stay open.
   */
  virtual bool pumpEvents() = 0;

  /** Whether the UI looks dark. Backends that draw everything themselves judge by the active style's window color; native ones ask their toolkit. */
  virtual bool prefersDark() const;

  /** Makes a `pumpEvents` that is waiting return promptly. Safe to call from any thread. */
  virtual void wake() {}

  /** Brings the window to the front, restoring it if it was minimized. Call from the UI thread. */
  virtual void raiseWindow() {}

  /** Whether the window has the user's focus. Backends that cannot tell say yes: the user is assumed to be there. */
  virtual bool windowFocused() const { return true; }

  /** What a named theme color is in the current theme, opaque. Toolkits with a palette answer from it; the rest from the built-in table. */
  virtual n8v_color namedColor(n8v_named_color name) const;

  /** @return Whether the primary pointer button is held this frame. */
  virtual bool pointerDown() const = 0;

  virtual Clay_Dimensions windowSize() const = 0;

  virtual bool windowControlsInset(float & /*left*/, float & /*top*/) const { return false; }

  /**
   * @param bold Whether to measure the bold variant of the font.
   * @param italic Whether to measure the italic variant of the font.
   */
  virtual Clay_Dimensions measureText(std::string_view text, FontFamily family, uint16_t fontSize, bool bold, bool italic) const = 0;

  /** @param iconBoxSize When nonzero, the icon/image should occupy a square box of this many pixels (rather than the
   *  small glyph size implied by `hasIcon` alone) - used for `.image` sidebar pages, which read as too small in a
   *  slot sized for a small glyph icon. */
  virtual Clay_Dimensions measureNativeChrome(NativeWidgetKind, std::string_view, uint16_t, bool hasIcon = false, float iconBoxSize = 0.0f) const {
    (void)hasIcon;
    (void)iconBoxSize;
    return {0, 0};
  }

  // for TUI backend
  virtual Clay_Dimensions cellSize() const { return {0, 0}; }

  virtual bool isEntryFocused(int) const { return false; }

  virtual bool supportsMultilineEntry() const { return true; }
  /** Whether a flex with `wrap` set lays its children out in lines. */
  virtual bool supportsFlexWrap() const { return false; }

  virtual bool rendersNativeChrome() const { return true; }

  virtual bool aliasesSwitchAsCheckbox() const { return false; }

  virtual Clay_Vector2 consumeScrollDelta() { return {0, 0}; }

  virtual bool consumeEscapePress() { return false; }
  virtual bool ownsScrollMath() const { return false; }
  virtual void forgetImage(const void *image) { (void)image; }

  virtual void setScrollOffsetY(uint32_t /*containerId*/, float /*y*/) {}
  virtual void setScrollOffsetX(uint32_t /*containerId*/, float /*x*/) {}

  virtual Clay_Vector2 queryScrollOffset(uint32_t /*elementId*/) const { return {0, 0}; }

  virtual detail::tree::TreeOps *treeOps() { return nullptr; }

  virtual bool rendersFromClay() const { return true; }

  virtual void commitFrame() {}

  virtual bool isHovered(std::string_view /*id*/) const { return false; }

  virtual void requestScroll(const NativeScrollRequest & /*request*/) {}

  /** Where the container with this id is scrolled to and the size of its view, in pixels. False if there is no such container or the backend cannot say. */
  virtual bool scrollState(std::string_view /*containerId*/, float & /*offsetX*/, float & /*offsetY*/, float & /*viewWidth*/, float & /*viewHeight*/) const { return false; }

  virtual bool visibleChildren(std::string_view /*containerId*/, float /*margin*/, const std::function<void(std::string_view, float, float)> & /*visit*/) const {
    return false;
  }

  virtual void requestFocus(std::string_view /*id*/) {}

  virtual bool showMessageDialog(const detail::MessageDialogRequest & /*request*/, detail::MessageDialogDone /*done*/) { return false; }

  virtual bool showFileDialog(const detail::FileDialogRequest & /*request*/, detail::FileDialogDone /*done*/) { return false; }

  virtual void beginFrame() = 0;
  virtual void present(Clay_RenderCommandArray commands) = 0;
  virtual void setCursor(CursorKind cursor) = 0;
  virtual void shutdown() = 0;
};

Backend &activeBackend();

namespace detail {

bool switchToBuiltInBackend();

} // namespace detail

} // namespace n8v
