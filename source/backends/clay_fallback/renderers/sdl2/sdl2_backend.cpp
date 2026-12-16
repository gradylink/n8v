#include "sdl2_backend.hpp"
#include "sdl2_backend_impl.hpp"

#include "backends/clay_fallback/text/line_layout.hpp"
#include "core/native_widget_meta.hpp"
#include "core/open_url.hpp"
#include "core/pointer_input.hpp"
#include "core/style.hpp"
#include "core/text_style_flags.hpp"
#include "core/ui_core_internal.hpp"

#include <SDL2/SDL_video.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>

namespace n8v::detail {

namespace {
constexpr float WheelScrollScale = 3.0f;
} // namespace

bool Sdl2Backend::initialize(int width, int height, std::string_view title) {
  if (SDL_Init(SDL_INIT_VIDEO) != 0) {
    std::fprintf(stderr, "[n8v] SDL_Init failed: %s\n", SDL_GetError());
    return false;
  }

  Uint32 windowFlags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
#ifndef _WIN32
  SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
  SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);
  windowFlags |= SDL_WINDOW_OPENGL;
#endif
  window_ = SDL_CreateWindow(std::string(title).c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, windowFlags);
  if (!window_) {
    std::fprintf(stderr, "[n8v] SDL_CreateWindow failed: %s\n", SDL_GetError());
    return false;
  }

  for (const Uint32 flags : {(Uint32)(SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC), (Uint32)SDL_RENDERER_ACCELERATED, (Uint32)SDL_RENDERER_SOFTWARE}) {
    renderer_ = SDL_CreateRenderer(window_, -1, flags);
    if (renderer_) break;
    std::fprintf(stderr, "[n8v] SDL_CreateRenderer failed (%u): %s\n", (unsigned)flags, SDL_GetError());
  }
  if (!renderer_) return false;

  pixelRatio_ = pixelRatioOf();
  const float scale = displayScaleOf();
  const float windowUnits = scale / pixelRatio_;
  if (windowUnits != 1.0f) {
    SDL_SetWindowSize(window_, (int)std::lround(width * windowUnits), (int)std::lround(height * windowUnits));
    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
  }
  applyScale(scale);

  SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);

  SDL_StartTextInput();

  return true;
}

float Sdl2Backend::pixelRatioOf() const {
  int windowWidth = 0, windowHeight = 0, outputWidth = 0, outputHeight = 0;
  SDL_GetWindowSize(window_, &windowWidth, &windowHeight);
  if (renderer_) SDL_GetRendererOutputSize(renderer_, &outputWidth, &outputHeight);
  if (windowWidth <= 0 || outputWidth <= 0) return 1.0f;
  return std::max(1.0f, (float)outputWidth / (float)windowWidth);
}

float Sdl2Backend::displayScaleOf() const {
  if (const char *forced = std::getenv("N8V_SCALE")) {
    const float value = (float)std::atof(forced);
    if (value >= 0.25f && value <= 8.0f) return value;
  }
  if (pixelRatio_ > 1.01f) return pixelRatio_;
#ifdef _WIN32
  const int display = SDL_GetWindowDisplayIndex(window_);
  float diagonal = 0.0f, horizontal = 0.0f, vertical = 0.0f;
  if (display >= 0 && SDL_GetDisplayDPI(display, &diagonal, &horizontal, &vertical) == 0 && horizontal > 0.0f) return std::min(4.0f, std::max(1.0f, horizontal / 96.0f));
  return 1.0f;
#else
  float factor = 1.0f;
  for (const char *name : {"GDK_SCALE", "QT_SCALE_FACTOR"}) {
    if (const char *text = std::getenv(name)) {
      const float value = (float)std::atof(text);
      if (value >= 0.25f && value <= 8.0f) {
        factor = value;
        break;
      }
    }
  }
  if (const char *text = std::getenv("GDK_DPI_SCALE")) {
    const float value = (float)std::atof(text);
    if (value >= 0.25f && value <= 8.0f) factor *= value;
  }
  return factor;
#endif
}

void Sdl2Backend::applyScale(float scale) {
  const float ratio = pixelRatioOf();
  if (renderer_ && std::fabs(scale - scale_) < 0.01f && std::fabs(ratio - pixelRatio_) < 0.01f && scale_ == displayScale()) return;
  scale_ = scale;
  pixelRatio_ = ratio;
  setDisplayScale(scale);
  if (renderer_) SDL_RenderSetScale(renderer_, scale, scale);
}

bool Sdl2Backend::pumpEvents() {
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    switch (event.type) {
    case SDL_QUIT:
      return false;
    case SDL_WINDOWEVENT:
      if (event.window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED || event.window.event == SDL_WINDOWEVENT_MOVED) {
        pixelRatio_ = pixelRatioOf();
        applyScale(displayScaleOf());
      }
      break;
    case SDL_MOUSEMOTION:
      pointerX_ = (float)event.motion.x * windowToLayout();
      pointerY_ = (float)event.motion.y * windowToLayout();
      break;
    case SDL_MOUSEBUTTONDOWN:
      if (event.button.button == SDL_BUTTON_LEFT) {
        pointerDown_ = true;
        justClicked_ = true;
        pressPending_ = true;
        pressX_ = (float)event.button.x * windowToLayout();
        pressY_ = (float)event.button.y * windowToLayout();
      }
      break;
    case SDL_MOUSEBUTTONUP:
      if (event.button.button == SDL_BUTTON_LEFT) {
        pointerDown_ = false;
        mouseSelecting_ = false;
        textMouseSelecting_ = false;
      }
      break;
    case SDL_MOUSEWHEEL:
      if (SDL_GetModState() & KMOD_CTRL) {
        ctrlWheelZoom += event.wheel.preciseY;
        break;
      }
      {
        float x = event.wheel.preciseX, y = event.wheel.preciseY;
        if (x == 0.0f && y == 0.0f) {
          x = (float)event.wheel.x;
          y = (float)event.wheel.y;
        }
        const bool notches = x == std::round(x) && y == std::round(y);
        pendingScrollDelta_.x += x * (notches ? WheelScrollScale : 1.0f);
        pendingScrollDelta_.y += y * (notches ? WheelScrollScale : 1.0f);
      }
      break;
    case SDL_TEXTINPUT:
      if (entry_.value) insertAtCursor(event.text.text);
      break;
    case SDL_KEYDOWN:
      if (event.key.keysym.sym == SDLK_ESCAPE) escapePressed_ = true;
      if (entry_.value) handleEntryKey(event.key.keysym);
      else if (textSel_.active) handleTextKey(event.key.keysym);
      break;
    default:
      break;
    }
  }
  return true;
}

Clay_Dimensions Sdl2Backend::windowSize() const {
  int width = 0, height = 0;
  SDL_GetWindowSize(window_, &width, &height);
  return {(float)width * windowToLayout(), (float)height * windowToLayout()};
}

Clay_Dimensions Sdl2Backend::measureText(std::string_view text, FontFamily family, uint16_t fontSize, bool bold, bool italic) const {
  return measureLine(text, family, fontSize, bold, italic);
}

void Sdl2Backend::beginFrame() {
  if (!debugModeChecked_) {
    debugModeChecked_ = true;
    const char *debug = std::getenv("N8V_DEBUG");
    if (debug && std::string_view(debug) == "1") Clay_SetDebugModeEnabled(true);
  }

  const bool pressedSinceLastFrame = pressPending_ && !pointerDown_;
  frameDown_ = pointerDown_ || pressPending_;
  Clay_SetPointerState(pressedSinceLastFrame ? Clay_Vector2{pressX_, pressY_} : Clay_Vector2{pointerX_, pointerY_}, frameDown_);
  pressPending_ = false;
  const Color window = activePaint().windowBackground();
  SDL_SetRenderDrawColor(renderer_, (Uint8)window.r, (Uint8)window.g, (Uint8)window.b, 255);
  SDL_RenderClear(renderer_);
}

void Sdl2Backend::present(Clay_RenderCommandArray commands) {
  clipStack_.clear();
  SDL_RenderSetClipRect(renderer_, nullptr);
  textLineTrackOrdinal_ = -1;
  textLineTrackBase_ = nullptr;
  documentLinks_.clear();

  bool pendingIsCheckbox = false;
  bool pendingIsRadio = false;
  NativeWidgetMeta *pendingIndicatorMeta = nullptr;

  NativeWidgetMeta *pendingEntryMeta = nullptr;
  bool pendingEntryClicked = false;
  bool pendingEntryDragging = false;

  multilineMeta_ = nullptr;
  for (int32_t i = 0; i < commands.length; ++i) {
    Clay_RenderCommand *command = Clay_RenderCommandArray_Get(&commands, i);
    if (multilineMeta_) {
      const auto *lineFlags = command->commandType == CLAY_RENDER_COMMAND_TYPE_TEXT ? static_cast<TextStyleFlags *>(command->userData) : nullptr;
      if (!lineFlags || lineFlags->isEntryLabel) finishMultilineEntry();
    }
    switch (command->commandType) {
    case CLAY_RENDER_COMMAND_TYPE_RECTANGLE: {
      auto *meta = static_cast<NativeWidgetMeta *>(command->userData);
      pendingIsCheckbox = meta && meta->kind == NativeWidgetKind::Checkbox;
      pendingIsRadio = meta && meta->kind == NativeWidgetKind::Radio;
      if (meta && meta->kind == NativeWidgetKind::Switch) {
        const Clay_BoundingBox &box = command->boundingBox;
        renderSwitchIndicator(*meta, Clay_BoundingBox{box.x + meta->switchTrackWidth + meta->switchTrackHeight * 0.5f, box.y, 0.0f, box.height});
        pendingIndicatorMeta = nullptr;
        break;
      }
      if (pendingIsCheckbox || pendingIsRadio) {
        pendingIndicatorMeta = meta;
        break;
      }
      if (meta && meta->kind == NativeWidgetKind::DropdownChevron) {
        drawDropdownChevron(command->boundingBox, Clay_Color{meta->chevronColor.r, meta->chevronColor.g, meta->chevronColor.b, meta->chevronColor.a}, meta->chevronPointsUp);
        break;
      }
      if (meta && meta->kind == NativeWidgetKind::Document) {
        renderDocument(*meta, command->boundingBox, command->id);
        break;
      }

      pendingEntryMeta = nullptr;
      pendingEntryClicked = false;
      pendingEntryDragging = false;
      if (meta && meta->kind == NativeWidgetKind::Entry) {
        pendingEntryMeta = meta;
        if (stableWidgetKey(*meta) == entry_.ordinal) refreshFocusedEntryCallbacks(*meta);
        bool hit = Clay_PointerOver(Clay_ElementId{command->id});
        if (justClicked_ && hit) {
          pendingEntryClicked = true;
          textSel_ = TextSelState{};
        } else if (justClicked_ && entry_.ordinal == stableWidgetKey(*meta)) {
          entry_ = EntryEditState{};
        } else if (mouseSelecting_ && entry_.ordinal == stableWidgetKey(*meta)) {
          pendingEntryDragging = true;
        }
        if (meta->entryMultiline) {
          multilineMeta_ = meta;
          multilineBox_ = command->boundingBox;
          multilineId_ = command->id;
          multilineClicked_ = pendingEntryClicked;
          multilineDragging_ = pendingEntryDragging;
          multilineBase_ = nullptr;
          multilineLines_.clear();
          pendingEntryMeta = nullptr;
          pendingEntryClicked = false;
          pendingEntryDragging = false;
        }
      }

      const Clay_Color &color = command->renderData.rectangle.backgroundColor;
      if (color.a > 0.0f) drawRoundedRect(command->boundingBox, color, command->renderData.rectangle.cornerRadius);

      if (meta && meta->kind == NativeWidgetKind::Entry && stableWidgetKey(*meta) == entry_.ordinal && !meta->entryHasCustomBorder) {
        drawFocusRing(command->boundingBox, command->renderData.rectangle.cornerRadius);
      }
      break;
    }
    case CLAY_RENDER_COMMAND_TYPE_TEXT: {
      if ((pendingIsCheckbox || pendingIsRadio) && pendingIndicatorMeta) {
        renderCheckboxOrRadioIndicator(*pendingIndicatorMeta, command->boundingBox, pendingIsRadio);
        pendingIsCheckbox = false;
        pendingIsRadio = false;
        pendingIndicatorMeta = nullptr;
      }

      if (multilineMeta_) {
        renderEntryLine(multilineMeta_, *command);
        break;
      }

      if (pendingEntryMeta) {
        renderEntryText(pendingEntryMeta, *command, pendingEntryClicked, pendingEntryDragging);
        pendingEntryMeta = nullptr;
        pendingEntryClicked = false;
        pendingEntryDragging = false;
        break;
      }

      auto *flags = static_cast<TextStyleFlags *>(command->userData);
      std::string_view text(command->renderData.text.stringContents.chars, (size_t)command->renderData.text.stringContents.length);
      if (flags && !flags->ownedByWidget && !text.empty()) {
        if (renderSelectableText(*command, *flags, text)) break;
      }

      drawText(*command);
      break;
    }
    case CLAY_RENDER_COMMAND_TYPE_IMAGE: {
      auto *meta = static_cast<NativeWidgetMeta *>(command->userData);
      if (meta) drawImage(*meta, command->boundingBox, command->renderData.image.cornerRadius);
      break;
    }
    case CLAY_RENDER_COMMAND_TYPE_BORDER: {
      const Clay_BorderRenderData &border = command->renderData.border;
      const Clay_BoundingBox &box = command->boundingBox;
      const float left = border.width.left, right = border.width.right, top = border.width.top, bottom = border.width.bottom;
      if (border.color.a > 0.0f) {
        const int sides = (left > 0) + (right > 0) + (top > 0) + (bottom > 0);
        if (sides == 1) {
          if (left > 0) drawFilledRect(Clay_BoundingBox{box.x, box.y, left, box.height}, border.color);
          else if (right > 0) drawFilledRect(Clay_BoundingBox{box.x + box.width - right, box.y, right, box.height}, border.color);
          else if (top > 0) drawFilledRect(Clay_BoundingBox{box.x, box.y, box.width, top}, border.color);
          else drawFilledRect(Clay_BoundingBox{box.x, box.y + box.height - bottom, box.width, bottom}, border.color);
        } else if (sides > 1) {
          drawRoundedRectBorder(box, border.color, border.cornerRadius, std::max({left, right, top, bottom}));
        }
      }
      break;
    }
    case CLAY_RENDER_COMMAND_TYPE_SCISSOR_START: {
      const Clay_BoundingBox &box = command->boundingBox;
      SDL_Rect rect{(int)box.x, (int)box.y, (int)box.width, (int)box.height};
      if (!clipStack_.empty()) SDL_IntersectRect(&rect, &clipStack_.back(), &rect);
      clipStack_.push_back(rect);
      SDL_RenderSetClipRect(renderer_, &rect);
      break;
    }
    case CLAY_RENDER_COMMAND_TYPE_SCISSOR_END:
      if (!clipStack_.empty()) clipStack_.pop_back();
      SDL_RenderSetClipRect(renderer_, clipStack_.empty() ? nullptr : &clipStack_.back());
      break;
    default:
      pendingIsCheckbox = false;
      pendingIsRadio = false;
      pendingEntryMeta = nullptr;
      pendingEntryClicked = false;
      pendingEntryDragging = false;
      break;
    }
  }
  if (multilineMeta_) finishMultilineEntry();

  for (const DocumentLink &link : documentLinks_) {
    if (pointerX_ < link.box.x || pointerX_ > link.box.x + link.box.width || pointerY_ < link.box.y || pointerY_ > link.box.y + link.box.height) continue;
    if (!Clay_PointerOver(Clay_ElementId{link.element})) continue;
    ui_internal::pendingCursor = CursorKind::Pointer;
    if (justClicked_) openUrl(link.url);
    break;
  }
  justClicked_ = false;
  SDL_RenderPresent(renderer_);
}

void Sdl2Backend::setCursor(CursorKind cursor) {
  if (cursor == currentCursorKind_) return;
  currentCursorKind_ = cursor;

  SDL_Cursor **handle = &defaultCursor_;
  SDL_SystemCursor sys = SDL_SYSTEM_CURSOR_ARROW;
  if (cursor == CursorKind::Pointer) {
    handle = &pointerCursor_;
    sys = SDL_SYSTEM_CURSOR_HAND;
  } else if (cursor == CursorKind::Text) {
    handle = &textCursor_;
    sys = SDL_SYSTEM_CURSOR_IBEAM;
  }
  if (!*handle) *handle = SDL_CreateSystemCursor(sys);
  if (*handle) SDL_SetCursor(*handle);
}

void Sdl2Backend::shutdown() {
  FontManager::cleanup();
  for (auto &[source, texture] : imageTextures_) SDL_DestroyTexture(texture);
  imageTextures_.clear();
  for (auto &[source, live] : liveTextures_) SDL_DestroyTexture(live.texture);
  liveTextures_.clear();
  for (auto &[key, texture] : emojiTextures_) SDL_DestroyTexture(texture);
  emojiTextures_.clear();
  if (pointerCursor_) {
    SDL_FreeCursor(pointerCursor_);
    pointerCursor_ = nullptr;
  }
  if (defaultCursor_) {
    SDL_FreeCursor(defaultCursor_);
    defaultCursor_ = nullptr;
  }
  if (textCursor_) {
    SDL_FreeCursor(textCursor_);
    textCursor_ = nullptr;
  }
  if (renderer_) {
    SDL_DestroyRenderer(renderer_);
    renderer_ = nullptr;
  }
  if (window_) {
    SDL_DestroyWindow(window_);
    window_ = nullptr;
  }
  SDL_Quit();
}

bool Sdl2Backend::showMessageDialog(const MessageDialogRequest &request, MessageDialogDone done) {
  std::vector<SDL_MessageBoxButtonData> buttons;
  for (size_t i = 0; i < request.buttons.size(); ++i) {
    buttons.push_back({i == 0 ? (Uint32)SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT : 0u, (int)i, request.buttons[i].label.c_str()});
  }
  SDL_MessageBoxData data{};
  data.flags = request.kind == N8V_MESSAGE_DIALOG_ERROR     ? SDL_MESSAGEBOX_ERROR
               : request.kind == N8V_MESSAGE_DIALOG_WARNING ? SDL_MESSAGEBOX_WARNING
                                                            : SDL_MESSAGEBOX_INFORMATION;
  data.window = window_;
  data.title = request.title.c_str();
  data.message = request.message.c_str();
  data.numbuttons = (int)buttons.size();
  data.buttons = buttons.data();

  int pressed = -1;
  if (SDL_ShowMessageBox(&data, &pressed) < 0) return false;
  done(pressed);
  return true;
}

std::unique_ptr<Backend> makeSdl2Backend() { return std::make_unique<Sdl2Backend>(); }

} // namespace n8v::detail
