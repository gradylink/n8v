#include <n8v/n8v_c.h>

#include "core/backend.hpp"

#include "core/clay_convert.hpp"
#include "core/open_url.hpp"
#include "core/text_style_flags.hpp"
#include "core/tree/emit.hpp"
#include "core/tree/node.hpp"
#include "core/tree/reconcile.hpp"
#include "core/ui_core_internal.hpp"

#include <clay.h>

void Clay_SetExternalScrollHandlingEnabled(bool enabled);

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

using namespace n8v::detail::ui_internal;

bool initialized = false;
std::vector<char> clayMemory;

Clay_Dimensions measureText(Clay_StringSlice text, Clay_TextElementConfig *config, void * /*userData*/) {
  auto *flags = static_cast<n8v::detail::TextStyleFlags *>(config->userData);
  n8v::FontFamily family = flags ? flags->font : n8v::FontFamily::DejaVuSans;
  bool bold = flags && flags->bold;
  bool italic = flags && flags->italic;
  return n8v::activeBackend().measureText(std::string_view(text.chars, (size_t)text.length), family, config->fontSize, bold, italic);
}

void clayErrorHandler(Clay_ErrorData errorData) { std::fprintf(stderr, "[n8v] Clay error: %.*s\n", (int)errorData.errorText.length, errorData.errorText.chars); }

Clay_Vector2 queryScrollOffset(uint32_t elementId, void * /*userData*/) { return n8v::activeBackend().queryScrollOffset(elementId); }

Clay_String toClayStr(const std::string &s) { return Clay_String{false, (int32_t)s.size(), s.data()}; }

struct PendingScrollTarget {
  std::string containerId;
  enum class Kind { Bottom, Top, Left, Right, Offset, Element } kind;
  std::string elementId;
  float offsetX = 0.0f;
  float offsetY = 0.0f;
  float paddingLeft = 0.0f;
  float paddingTop = 0.0f;
  int framesWaited = 0;
};
std::vector<PendingScrollTarget> pendingScrollTargets;
std::vector<std::string> stickyBottomContainerIds;

struct StickyBottomState {
  float lastMaxScrollY = 0.0f;
  float lastContentHeight = -1.0f;
  float lastContainerHeight = -1.0f;
};
std::unordered_map<std::string, StickyBottomState> stickyBottomState;
constexpr float kStickyBottomEpsilonPx = 24.0f;
constexpr int kScrollRequestTimeoutFrames = 60;

void applyScrollY(n8v::Backend &backend, uint32_t containerId, float y, const Clay_ScrollContainerData &scrollData) {
  if (backend.ownsScrollMath()) {
    scrollData.scrollPosition->y = -y;
  } else {
    backend.setScrollOffsetY(containerId, y);
  }
}
void applyScrollX(n8v::Backend &backend, uint32_t containerId, float x, const Clay_ScrollContainerData &scrollData) {
  if (backend.ownsScrollMath()) {
    scrollData.scrollPosition->x = -x;
  } else {
    backend.setScrollOffsetX(containerId, x);
  }
}

void routeWheel(Clay_Vector2 delta) {
  if (delta.x == 0.0f && delta.y == 0.0f) return;
  const Clay_ElementIdArray over = Clay_GetPointerOverIds();
  for (int32_t i = over.length - 1; i >= 0; --i) {
    const Clay_ScrollContainerData data = Clay_GetScrollContainerData(over.internalArray[i]);
    if (!data.found || !data.scrollPosition) continue;
    bool moved = false;
    auto axis = [&](float &position, float step, bool enabled, float content, float view) {
      if (!enabled || step == 0.0f) return;
      const float next = std::clamp(position + step * 10.0f, -std::max(content - view, 0.0f), 0.0f);
      if (next != position) {
        position = next;
        moved = true;
      }
    };
    axis(data.scrollPosition->y, delta.y, data.config.vertical, data.contentDimensions.height, data.scrollContainerDimensions.height);
    axis(data.scrollPosition->x, delta.x, data.config.horizontal, data.contentDimensions.width, data.scrollContainerDimensions.width);
    if (moved) return;
  }
}

void resolvePendingScrollRequests() {
  n8v::Backend &backend = n8v::activeBackend();

  for (const std::string &containerId : stickyBottomContainerIds) {
    Clay_ElementId cid = Clay_GetElementId(toClayStr(containerId));
    Clay_ScrollContainerData scrollData = Clay_GetScrollContainerData(cid);
    if (!scrollData.found) continue;
    float maxScrollY = std::max(scrollData.contentDimensions.height - scrollData.scrollContainerDimensions.height, 0.0f);
    StickyBottomState &state = stickyBottomState[containerId];
    if (scrollData.contentDimensions.height != state.lastContentHeight || scrollData.scrollContainerDimensions.height != state.lastContainerHeight) {
      float currentY = -scrollData.scrollPosition->y;
      bool wasAtBottom = currentY >= state.lastMaxScrollY - kStickyBottomEpsilonPx;
      if (wasAtBottom) {
        applyScrollY(backend, cid.id, maxScrollY, scrollData);
      }
      state.lastContentHeight = scrollData.contentDimensions.height;
      state.lastContainerHeight = scrollData.scrollContainerDimensions.height;
    }
    state.lastMaxScrollY = maxScrollY;
  }
  stickyBottomContainerIds.clear();

  for (auto it = pendingScrollTargets.begin(); it != pendingScrollTargets.end();) {
    PendingScrollTarget &req = *it;
    Clay_ElementId cid = Clay_GetElementId(toClayStr(req.containerId));
    Clay_ScrollContainerData scrollData = Clay_GetScrollContainerData(cid);
    bool resolved = false;
    if (scrollData.found) {
      float maxScrollY = std::max(scrollData.contentDimensions.height - scrollData.scrollContainerDimensions.height, 0.0f);
      float maxScrollX = std::max(scrollData.contentDimensions.width - scrollData.scrollContainerDimensions.width, 0.0f);
      bool ready = true;
      switch (req.kind) {
      case PendingScrollTarget::Kind::Bottom:
        applyScrollY(backend, cid.id, maxScrollY, scrollData);
        break;
      case PendingScrollTarget::Kind::Top:
        applyScrollY(backend, cid.id, 0.0f, scrollData);
        break;
      case PendingScrollTarget::Kind::Left:
        applyScrollX(backend, cid.id, 0.0f, scrollData);
        break;
      case PendingScrollTarget::Kind::Right:
        applyScrollX(backend, cid.id, maxScrollX, scrollData);
        break;
      case PendingScrollTarget::Kind::Offset:
        applyScrollX(backend, cid.id, std::clamp(req.offsetX, 0.0f, maxScrollX), scrollData);
        applyScrollY(backend, cid.id, std::clamp(req.offsetY, 0.0f, maxScrollY), scrollData);
        break;
      case PendingScrollTarget::Kind::Element: {
        Clay_ElementId eid = Clay_GetElementId(toClayStr(req.elementId));
        Clay_ElementData elementData = Clay_GetElementData(eid);
        Clay_ElementData containerData = Clay_GetElementData(cid);
        if (!elementData.found || !containerData.found) {
          ready = false;
          break;
        }
        float contentTopAbsolute = containerData.boundingBox.y + scrollData.scrollPosition->y;
        float contentLeftAbsolute = containerData.boundingBox.x + scrollData.scrollPosition->x;
        float targetY = std::clamp(elementData.boundingBox.y - contentTopAbsolute - req.paddingTop, 0.0f, maxScrollY);
        float targetX = std::clamp(elementData.boundingBox.x - contentLeftAbsolute - req.paddingLeft, 0.0f, maxScrollX);
        applyScrollY(backend, cid.id, targetY, scrollData);
        applyScrollX(backend, cid.id, targetX, scrollData);
        break;
      }
      }
      resolved = ready;
    }
    if (resolved) {
      it = pendingScrollTargets.erase(it);
    } else if (++req.framesWaited > kScrollRequestTimeoutFrames) {
      std::fprintf(stderr, "[n8v] scroll request for container '%s' timed out (container or target element id not found)\n", req.containerId.c_str());
      it = pendingScrollTargets.erase(it);
    } else {
      ++it;
    }
  }
}

bool forwardScrollToNative(n8v::NativeScrollRequest::Kind kind, const char *containerId, std::string_view elementId, float x, float y, float paddingLeft, float paddingTop) {
  n8v::Backend &backend = n8v::activeBackend();
  if (backend.rendersFromClay()) return false;
  n8v::NativeScrollRequest request;
  request.kind = kind;
  request.containerId = containerId;
  request.elementId = std::string(elementId);
  request.x = x;
  request.y = y;
  request.paddingLeft = paddingLeft;
  request.paddingTop = paddingTop;
  backend.requestScroll(request);
  return true;
}

void ensureInitialized() {
  if (initialized) return;
  initialized = true;

  n8v::detail::tree::setNodeDestroyedHook([](const n8v::detail::tree::PNode &node) { n8v::detail::emit::releaseNode(node.ordinal); });

  uint32_t minMemorySize = Clay_MinMemorySize();
  clayMemory.resize(minMemorySize);
  Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(minMemorySize, clayMemory.data());

  Clay_Initialize(arena, n8v::activeBackend().windowSize(), Clay_ErrorHandler{clayErrorHandler, nullptr});
  Clay_SetMeasureTextFunction(measureText, nullptr);
  Clay_SetCullingEnabled(!n8v::activeBackend().rendersNativeChrome());

  if (!n8v::activeBackend().ownsScrollMath()) {
    Clay_SetExternalScrollHandlingEnabled(true);
    Clay_SetQueryScrollOffsetFunction(queryScrollOffset, nullptr);
  }
}

float frameDelta() {
  using clock = std::chrono::steady_clock;
  static clock::time_point last;
  static bool started = false;
  clock::time_point now = clock::now();
  if (!started) {
    started = true;
    last = now;
    return 0.0f;
  }
  float delta = std::chrono::duration<float>(now - last).count();
  last = now;
  return std::min(delta, 0.1f);
}

} // namespace

extern "C" {

void n8v_begin_frame(void) {
  ensureInitialized();
  currentDelta = frameDelta();
  pendingCursor = n8v::CursorKind::Default;

  n8v::Backend &backend = n8v::activeBackend();
  backend.beginFrame();
  {
    static bool pointerWasDown = false;
    const bool down = backend.pointerDown();
    pointerPressedThisFrame = down && !pointerWasDown;
    pointerWasDown = down;
    escapePressedThisFrame = backend.consumeEscapePress();
  }

  textStorage.clear();
  textStyleStorage.clear();
  widgetMetaStorage.clear();
  resetLeafFrameState();
  resetCheckboxFrameState();
  resetToggleFrameState();
  resetRadioFrameState();
  resetEntryFrameState();
  resetDropdownFrameState();
  resetTabsFrameState();
  resetSliderFrameState();
  resetImageFrameState();
  resetSidebarFrameState();

  n8v::detail::tree::beginRecording();
}

void n8v_end_frame(void) {
  n8v::Backend &backend = n8v::activeBackend();

  n8v::detail::tree::reconciler().reconcile(n8v::detail::tree::recordedRoot(), backend.treeOps());

  if (!backend.rendersFromClay()) {
    backend.commitFrame();
    backend.setCursor(pendingCursor);
    return;
  }

  Clay_SetLayoutDimensions(backend.windowSize());
  const Clay_Vector2 wheel = backend.consumeScrollDelta();
  Clay_UpdateScrollContainers(false, Clay_Vector2{0, 0}, currentDelta);
  routeWheel(wheel);
  Clay_BeginLayout();
  n8v::detail::tree::emitTree();
  Clay_RenderCommandArray commands = Clay_EndLayout(currentDelta);
  backend.present(commands);
  backend.setCursor(pendingCursor);
  resolvePendingScrollRequests();
}

namespace {
uint16_t snapToGrid(uint16_t value, float unit) {
  if (unit <= 0.0f || value == 0) return value;
  return (uint16_t)(std::lround((float)value / unit) * unit);
}

uint16_t snapGapToGrid(uint16_t value, float unit) {
  uint16_t rounded = snapToGrid(value, unit);
  if (rounded == 0 && value > 0 && unit > 0.0f) rounded = (uint16_t)unit;
  return rounded;
}
} // namespace

} // extern "C"

namespace n8v::detail::emit {

void releaseNode(int ordinal) {
  forgetAnimations(ordinal);
  ui_internal::releaseDropdownState(ordinal);
  ui_internal::releaseSliderState(ordinal);
  ui_internal::releaseSidebarState(ordinal);
  ui_internal::releaseMediaState(ordinal);
}

void openFlex(const n8v_flex_options &options) {
  openElementMaybeWithId(options.id);
  if (options.clip_vertical && options.stick_to_bottom && options.id && *options.id) {
    stickyBottomContainerIds.emplace_back(options.id);
  }

  n8v::Padding pad = toPadding(options.padding);
  uint16_t gap = options.gap;
  Clay_Dimensions cell = n8v::activeBackend().cellSize();
  if (cell.width > 0.0f && cell.height > 0.0f) {
    bool scrollingThisAxis = options.direction == N8V_DIRECTION_HORIZONTAL ? options.clip_horizontal : options.clip_vertical;
    float gapUnit = options.direction == N8V_DIRECTION_HORIZONTAL ? cell.width : cell.height;
    gap = scrollingThisAxis ? snapToGrid(gap, gapUnit) : snapGapToGrid(gap, gapUnit);
    pad.left = snapToGrid(pad.left, cell.width);
    pad.right = snapToGrid(pad.right, cell.width);
    pad.top = snapToGrid(pad.top, cell.height);
    pad.bottom = snapToGrid(pad.bottom, cell.height);
  }

  Clay_ElementDeclaration decl = {};
  decl.layout.layoutDirection = options.direction == N8V_DIRECTION_HORIZONTAL ? CLAY_LEFT_TO_RIGHT : CLAY_TOP_TO_BOTTOM;
  decl.layout.childGap = gap;
  decl.layout.padding = n8v::detail::toClay(pad);
  decl.layout.childAlignment = {n8v::detail::toClayX(toAlign(options.h_align)), n8v::detail::toClayY(toAlign(options.v_align))};
  decl.layout.sizing.width = n8v::detail::toClay(toSizing(options.width));
  decl.layout.sizing.height = n8v::detail::toClay(toSizing(options.height));
  decl.clip.horizontal = options.clip_horizontal;
  decl.clip.vertical = options.clip_vertical;
  if ((options.clip_horizontal || options.clip_vertical) && n8v::activeBackend().ownsScrollMath()) {
    decl.clip.childOffset = Clay_GetScrollOffset();
  }

  Clay__ConfigureOpenElement(decl);

  if (options.on_hover && options.id && *options.id) {
    static std::unordered_map<std::string, bool> hoverStates;
    bool hovered = Clay_Hovered();
    bool &stored = hoverStates[options.id];
    if (stored != hovered) {
      stored = hovered;
      options.on_hover(hovered, options.on_hover_userdata);
    }
  }
}

void closeFlex() { Clay__CloseElement(); }

} // namespace n8v::detail::emit

extern "C" {

bool n8v_flex_wrap_supported(void) { return n8v::activeBackend().supportsFlexWrap(); }

bool n8v_is_hovered(const char *id) {
  if (!id || !*id) return false;
  if (!n8v::activeBackend().rendersFromClay()) return n8v::activeBackend().isHovered(id);
  Clay_ElementId elementId = Clay_GetElementId(Clay_String{false, (int32_t)std::strlen(id), id});
  return Clay_PointerOver(elementId);
}

} // extern "C"

namespace n8v {

n8v_color Backend::namedColor(n8v_named_color name) const { return n8v::detail::builtinThemeColor(name, prefersDark()); }

bool Backend::prefersDark() const {
  const Color window = activePaint().windowBackground();
  return (0.2126f * window.r + 0.7152f * window.g + 0.0722f * window.b) < 128.0f;
}

} // namespace n8v

namespace n8v::detail::emit {

namespace {

struct FloatingAdjust {
  float x = 0.0f;
  float y = 0.0f;
};

} // namespace

void openFloating(const n8v_floating_options &options) {
  Clay_ElementId parentId{};
  parentId.id = Clay_GetOpenElementId();
  openElementMaybeWithId(options.id);
  const bool popover = options.keep_on_screen;
  const bool hasId = options.id && *options.id;
  const Clay_ElementId selfId = hasId ? Clay_GetElementId(Clay_String{false, (int32_t)std::strlen(options.id), options.id}) : Clay_ElementId{};

  if (options.on_dismiss) {
    const bool inside = Clay_Hovered() || Clay_PointerOver(parentId);
    if (escapePressedThisFrame || (pointerPressedThisFrame && !inside)) options.on_dismiss(options.on_dismiss_userdata);
  }

  static std::unordered_map<uint32_t, FloatingAdjust> adjusts;
  float nudgeX = 0.0f, nudgeY = 0.0f;
  if (popover && hasId) {
    FloatingAdjust &adjust = adjusts[selfId.id];
    const Clay_ElementData previous = Clay_GetElementData(selfId);
    if (previous.found) {
      const Clay_Dimensions window = n8v::activeBackend().windowSize();
      const float margin = options.screen_margin;
      const float plainX = previous.boundingBox.x - adjust.x, plainY = previous.boundingBox.y - adjust.y;
      const float maxX = std::max(margin, window.width - previous.boundingBox.width - margin);
      const float maxY = std::max(margin, window.height - previous.boundingBox.height - margin);
      adjust.x = std::clamp(plainX, margin, maxX) - plainX;
      adjust.y = std::clamp(plainY, margin, maxY) - plainY;
    }
    nudgeX = adjust.x;
    nudgeY = adjust.y;
  }

  Clay_ElementDeclaration decl = {};
  decl.layout.sizing.width = n8v::detail::toClay(toSizing(options.width));
  decl.layout.sizing.height = n8v::detail::toClay(toSizing(options.height));
  decl.floating.attachTo = CLAY_ATTACH_TO_PARENT;
  decl.floating.clipTo = popover ? CLAY_CLIP_TO_NONE : CLAY_CLIP_TO_ATTACHED_PARENT;
  if (popover) decl.floating.zIndex = 100;
  decl.floating.attachPoints.element = n8v::detail::toClay(toAttachPoint(options.element_attach_point));
  decl.floating.attachPoints.parent = n8v::detail::toClay(toAttachPoint(options.parent_attach_point));
  decl.floating.offset = {options.offset_x + nudgeX, options.offset_y + nudgeY};
  if (options.opaque) decl.backgroundColor = n8v::detail::toClay(n8v::activePaint().windowBackground());
  if (options.scrim) decl.backgroundColor = {0, 0, 0, 115};

  Clay__ConfigureOpenElement(decl);
}

void closeFloating() { Clay__CloseElement(); }

} // namespace n8v::detail::emit

extern "C" {

void n8v_focus(const char *id) {
  if (!id || !*id) return;
  n8v::activeBackend().requestFocus(id);
}

void n8v_scroll_to_bottom(const char *container_id) {
  if (!container_id || !*container_id) return;
  if (forwardScrollToNative(n8v::NativeScrollRequest::Kind::Bottom, container_id, {}, 0.0f, 0.0f, 0.0f, 0.0f)) return;
  pendingScrollTargets.push_back(PendingScrollTarget{container_id, PendingScrollTarget::Kind::Bottom, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0});
}

void n8v_scroll_to_top(const char *container_id) {
  if (!container_id || !*container_id) return;
  if (forwardScrollToNative(n8v::NativeScrollRequest::Kind::Top, container_id, {}, 0.0f, 0.0f, 0.0f, 0.0f)) return;
  pendingScrollTargets.push_back(PendingScrollTarget{container_id, PendingScrollTarget::Kind::Top, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0});
}

void n8v_scroll_to_left(const char *container_id) {
  if (!container_id || !*container_id) return;
  if (forwardScrollToNative(n8v::NativeScrollRequest::Kind::Left, container_id, {}, 0.0f, 0.0f, 0.0f, 0.0f)) return;
  pendingScrollTargets.push_back(PendingScrollTarget{container_id, PendingScrollTarget::Kind::Left, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0});
}

void n8v_scroll_to_right(const char *container_id) {
  if (!container_id || !*container_id) return;
  if (forwardScrollToNative(n8v::NativeScrollRequest::Kind::Right, container_id, {}, 0.0f, 0.0f, 0.0f, 0.0f)) return;
  pendingScrollTargets.push_back(PendingScrollTarget{container_id, PendingScrollTarget::Kind::Right, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0});
}

void n8v_scroll_to_offset(const char *container_id, float x, float y) {
  if (!container_id || !*container_id) return;
  if (forwardScrollToNative(n8v::NativeScrollRequest::Kind::Offset, container_id, {}, x, y, 0.0f, 0.0f)) return;
  pendingScrollTargets.push_back(PendingScrollTarget{container_id, PendingScrollTarget::Kind::Offset, {}, x, y, 0.0f, 0.0f, 0});
}

bool n8v_scroll_state(const char *container_id, float *offset_x, float *offset_y, float *view_width, float *view_height) {
  if (!container_id || !*container_id) return false;
  float ox = 0.0f, oy = 0.0f, vw = 0.0f, vh = 0.0f;
  n8v::Backend &backend = n8v::activeBackend();
  if (backend.rendersFromClay()) {
    const Clay_ScrollContainerData data = Clay_GetScrollContainerData(Clay_GetElementId(toClayStr(std::string(container_id))));
    if (!data.found || !backend.ownsScrollMath() || !data.scrollPosition) return false;
    ox = -data.scrollPosition->x;
    oy = -data.scrollPosition->y;
    vw = data.scrollContainerDimensions.width;
    vh = data.scrollContainerDimensions.height;
  } else if (!backend.scrollState(container_id, ox, oy, vw, vh)) {
    return false;
  }
  if (vw <= 0.0f || vh <= 0.0f) return false;
  if (offset_x) *offset_x = ox;
  if (offset_y) *offset_y = oy;
  if (view_width) *view_width = vw;
  if (view_height) *view_height = vh;
  return true;
}

void n8v_open_url(const char *url) {
  if (url && *url) n8v::detail::openUrl(url);
}

bool n8v_visible_children(const char *container_id, float margin, n8v_visible_child_fn visit, void *userdata) {
  if (!container_id || !*container_id || !visit) return false;
  return n8v::activeBackend().visibleChildren(container_id, margin, [&](std::string_view id, float top, float height) {
    const std::string idStorage(id);
    visit(idStorage.c_str(), top, height, userdata);
  });
}

void n8v_scroll_to_element(const char *container_id, const char *element_id, float padding_left, float padding_top) {
  if (!container_id || !*container_id || !element_id || !*element_id) return;
  if (forwardScrollToNative(n8v::NativeScrollRequest::Kind::Element, container_id, element_id, 0.0f, 0.0f, padding_left, padding_top)) return;
  pendingScrollTargets.push_back(PendingScrollTarget{container_id, PendingScrollTarget::Kind::Element, element_id, 0.0f, 0.0f, padding_left, padding_top, 0});
}

} // extern "C"
